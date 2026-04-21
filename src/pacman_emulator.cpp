// =============================================================================
// pacman_emulator.cpp  —  Midway Pac-Man auf ESP32-S3
// =============================================================================
//
// GFX: Tiles und Sprites sind im Konverter VORDECODIERT.
//   pacman_tiles  [tile_code * 64  + row * 8  + col] = 2bpp-Pixelwert 0..3
//   pacman_sprites[spr_code  * 256 + row * 16 + col] = 2bpp-Pixelwert 0..3
// Kein Bit-Gefummel im Hotpath!
//
// Bildschirm: Native 288x224 px (36x28 Tiles), zentriert in 320x240 LCD.
//   Kein Software-Rotate noetig — LCD per MADCTL=0x28 schon gedreht.
//   Border: X=16 px, Y=8 px.
//
// =============================================================================

#include <Arduino.h>
#include <esp_log.h>
#include <string.h>

#include "lcd_spi.h"
#include "video_framebuffer.h"
#include "pacman_input.h"

#undef word
extern "C" {
#include "Z80.h"
#include "pacman_embedded_assets.h"
}

static const char* TAG = "PACMAN";

// =============================================================================
// Bildschirm-Geometrie
// =============================================================================
#define NATIVE_W    288
#define NATIVE_H    224
#define TILE_COLS    36
#define TILE_ROWS    28
#define TILE_SZ       8
#define LCD_W        320
#define LCD_H        240
#define BORDER_X      16    // (320-288)/2
#define BORDER_Y       8    // (240-224)/2

// =============================================================================
// RAM
// =============================================================================
static uint8_t g_vram[0x400];    // 0x4000-0x43FF  Tile-Codes
static uint8_t g_cram[0x400];    // 0x4400-0x47FF  Farb-Attribute
static uint8_t g_wram[0x600];    // 0x4C00-0x4FFF  Work-RAM + spriteram
                                  //   spriteram @ g_wram[0x3F0] (= 0x4FF0)
static uint8_t g_spriteram2[16]; // 0x5060-0x506F  Sprite-Koordinaten

static uint8_t g_irq_enable   = 0;
static uint8_t g_sound_enable = 0;
static uint8_t g_flip_screen  = 0;
static uint8_t g_sound_regs[32];
static uint8_t g_int_vector   = 0xFF;

static Z80              g_cpu;
static VideoFramebuffer g_fb;

// =============================================================================
// VRAM-Adressen-Mapper  (MAME pacman_scan_rows, 36 cols x 28 rows)
// =============================================================================
static IRAM_ATTR inline uint16_t vram_idx(int col, int row) {
    int c = col - 2, r = row + 2;
    return (c & 0x20) ? (uint16_t)(r + ((c & 0x1F) << 5))
                      : (uint16_t)(c + (r << 5));
}

// =============================================================================
// Farb-Lookup
// =============================================================================
// pen = pacman_clut[(cram & 0x1F) * 4 + pixel_value]
// color = pacman_palette565[pen & 0x1F]
static IRAM_ATTR inline uint16_t pen_color(uint8_t cram_byte, uint8_t pix) {
    const uint8_t pen = pacman_clut[((cram_byte & 0x1Fu) << 2) | pix];
    return pacman_palette565[pen & 0x1Fu];
}

// =============================================================================
// Z80 Memory-Callbacks
// =============================================================================
extern "C" IRAM_ATTR byte RdZ80(uint16_t addr) {
    if (addr < 0x4000) return pacman_prog_rom[addr];
    if (addr < 0x4400) return g_vram[addr - 0x4000];
    if (addr < 0x4800) return g_cram[addr - 0x4400];
    if (addr < 0x4C00) return 0x00;
    if (addr < 0x5000) return g_wram[addr - 0x4C00];
    switch (addr & 0x00C0u) {
        case 0x00u: return pacman_read_in0();
        case 0x40u: return pacman_read_in1();
        case 0x80u: return pacman_read_dsw1();
        default:    return 0xFFu;
    }
}

extern "C" IRAM_ATTR void WrZ80(uint16_t addr, byte val) {
    if (addr < 0x4000) return;
    if (addr < 0x4400) { g_vram[addr - 0x4000] = val; return; }
    if (addr < 0x4800) { g_cram[addr - 0x4400] = val; return; }
    if (addr < 0x4C00) return;
    if (addr < 0x5000) { g_wram[addr - 0x4C00] = val; return; }
    const uint8_t lo = (uint8_t)addr;
    if (lo <= 0x07u) {
        switch (lo) {
            case 0: g_irq_enable   = val & 1u; break;
            case 1: g_sound_enable = val & 1u; break;
            case 3: g_flip_screen  = val & 1u; break;
        }
        return;
    }
    if (lo >= 0x40u && lo <= 0x5Fu) { g_sound_regs[lo - 0x40u] = val & 0x0Fu; return; }
    if (lo >= 0x60u && lo <= 0x6Fu) { g_spriteram2[lo - 0x60u] = val; return; }
}

extern "C" IRAM_ATTR byte InZ80(uint16_t port)            { return 0xFFu; }
extern "C" IRAM_ATTR void OutZ80(uint16_t port, byte val) {
    if ((port & 0xFFu) == 0u) g_int_vector = val;
}

// =============================================================================
// Tile-Renderer  (opak, kein Transparency-Check)
// =============================================================================
static IRAM_ATTR void render_tile(uint16_t* fb, int lx, int ly,
                                   uint8_t tile_code, uint8_t cram_byte)
{
    // Vordecodiert: pacman_tiles[tile_code * 64 + row * 8 + col] = 2bpp value
    const uint8_t* tile_px = &pacman_tiles[(uint16_t)tile_code * 64u];
    const uint8_t  cc = cram_byte & 0x1Fu;

    for (int row = 0; row < TILE_SZ; row++) {
        uint16_t*       line = fb + (ly + row) * LCD_W + lx;
        const uint8_t*  row_px = tile_px + row * 8;
        for (int col = 0; col < TILE_SZ; col++)
            line[col] = pen_color(cc, row_px[col]);
    }
}

// =============================================================================
// Sprite-Renderer  (transparent pen 0, Tunnel-Wraparound)
// =============================================================================
// spriteram  @ g_wram[0x3F0]  (0x4FF0 - 0x4C00 = 0x3F0)
// spriteram2 @ g_spriteram2[]
//
// Flip-Variante V = flipY*2 + flipX  (pre-decoded im Konverter)
// -> pacman_sprites[(code*4 + V)*256 + row*16 + col]  kein Bit-Gefummel!
//
// MAME: fx = attr0 & 1  (flipX),  fy = (attr0 >> 1) & 1  (flipY)
//
// Zeichenreihenfolge:
//   Pass 0 (niedrige Prioritaet): Sprites 7..3  (offs 14,12,10,8,6)
//   Pass 1 (hohe Prioritaet):     Sprites 2..0  (offs 4,2,0) + xoffsethack
static IRAM_ATTR void render_sprites(uint16_t* fb) {
    const uint8_t* spr  = g_wram + 0x3F0u;
    const uint8_t* spr2 = g_spriteram2;

    for (int pass = 0; pass < 2; pass++) {
        const int start = (pass == 0) ? 14 : 4;
        const int end   = (pass == 0) ?  6 : 0;

        for (int offs = start; offs >= end; offs -= 2) {
            const uint8_t attr0 = spr[offs];
            const uint8_t attr1 = spr[offs + 1];
            const uint8_t rawY  = spr2[offs];
            const uint8_t rawX  = spr2[offs + 1];

            int sx = 272 - (int)rawX;
            int sy = (int)rawY - 31;
            if (pass == 1) sy += 1;   // xoffsethack: Sprites 0,1,2

            const uint8_t flip_x = (attr0 >> 0) & 1u;   // bit0
            const uint8_t flip_y = (attr0 >> 1) & 1u;   // bit1
            const uint8_t code   = attr0 >> 2;           // 6-bit Code (0..63)
            const uint8_t col    = attr1 & 0x1Fu;

            if (sx > 271 || sx < -15) continue;
            if (sy > (int)NATIVE_H || sy < -15) continue;

            // Flip-Variante direkt als Array-Offset — kein if/branch beim Rendern!
            // V = flipY*2 + flipX  (0=normal, 1=flipX, 2=flipY, 3=beide)
            const uint8_t variant = flip_y * 2u + flip_x;
            const uint8_t* sp = &pacman_sprites[((uint32_t)code * 4u + variant) * 256u];

            for (int pr = 0; pr < 16; pr++) {
                const int py = sy + pr;
                if ((unsigned)py >= (unsigned)NATIVE_H) continue;

                // Zeile direkt adressieren — row bereits korrekt geflippt
                const uint8_t* row_px = sp + pr * 16;
                uint16_t*      line   = fb + (py + BORDER_Y) * LCD_W;

                for (int pc = 0; pc < 16; pc++) {
                    const uint8_t pix = row_px[pc];
                    if (pix == 0) continue;

                    const uint16_t color = pen_color(col, pix);
                    const int px = sx + pc;

                    if (px >= 16 && px <= 271)
                        line[px + BORDER_X] = color;

                    const int wpx = px - 256;
                    if (wpx >= 16 && wpx <= 271)
                        line[wpx + BORDER_X] = color;
                }
            }
        }
    }
}

// =============================================================================
// Frame-Render
// =============================================================================
static void render_screen() {
    uint16_t* fb = g_fb.begin_write();
    if (!fb) return;

    memset(fb, 0, VideoFramebuffer::kBytes);

    // Tilemap (opak, wird zuerst gezeichnet)
    for (int row = 0; row < TILE_ROWS; row++) {
        for (int col = 0; col < TILE_COLS; col++) {
            const uint16_t idx = vram_idx(col, row);
            const uint8_t  tc  = (idx < 0x400u) ? g_vram[idx] : 0u;
            const uint8_t  cc  = (idx < 0x400u) ? g_cram[idx] : 0u;
            render_tile(fb,
                        col * TILE_SZ + BORDER_X,
                        row * TILE_SZ + BORDER_Y,
                        tc, cc);
        }
    }

    // Sprites (transparent, darueber)
    render_sprites(fb);

    g_fb.publish_write(LCD_W, LCD_H);
    tft_send_frame(g_fb.front_buffer());
}

// =============================================================================
// LoopZ80 — einmal pro Frame
// =============================================================================
extern "C" IRAM_ATTR uint16_t LoopZ80(Z80* R) {
    render_screen();
    if (g_irq_enable)
        return (uint16_t)(0xFF00u | g_int_vector);
    return INT_NONE;
}

extern "C" void PatchZ80(Z80* R) {}

// =============================================================================
// Arduino Entry-Points
// =============================================================================
static void z80_reset() {
    memset(&g_cpu, 0, sizeof(g_cpu));
    g_cpu.IPeriod = 51000;   // 3.072 MHz / ~60 Hz
    g_int_vector  = 0xFFu;
    ResetZ80(&g_cpu);
}

void setup() {
    Serial.begin(115200);
    delay(100);
    tft_init();
    if (!g_fb.begin()) {
        Serial.println("[PACMAN] Framebuffer-Alloc fehlgeschlagen");
        for (;;) delay(1000);
    }
    memset(g_vram, 0, sizeof(g_vram));
    memset(g_cram, 0, sizeof(g_cram));
    memset(g_wram, 0, sizeof(g_wram));
    memset(g_spriteram2, 0, sizeof(g_spriteram2));
    memset(g_sound_regs, 0, sizeof(g_sound_regs));
    g_irq_enable = g_sound_enable = g_flip_screen = 0;
    g_int_vector = 0xFFu;

    pacman_input_init();
    ESP_LOGI(TAG, "Pac-Man %dx%d -> LCD %dx%d (+%d+%d)",
             NATIVE_W, NATIVE_H, LCD_W, LCD_H, BORDER_X, BORDER_Y);
    z80_reset();
}

void loop() {
    RunZ80(&g_cpu);
}
