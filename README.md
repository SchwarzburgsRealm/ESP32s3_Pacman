# ESP32-S3 Pac-Man Arcade Emulator 
(C) 2025 Marc Schwarzburg

A cycle-accurate Z80 emulator running the original 1980 Namco Pac-Man arcade ROM — unmodified, bit-perfect — on an ESP32-S3 microcontroller with ILI9341 SPI display.

---

## Hardware

| Component | Details |
|-----------|---------|
| MCU | Lolin S3 (ESP32-S3 @ 240MHz, 320KB SRAM, 16MB Flash, 8MB PSRAM) |
| Display | ILI9341 320×240 SPI LCD |
| Z80 Core | fMSX Z80 by Marat Fayzullin |
| Framework | Arduino / PlatformIO |

### Wiring

| Signal | GPIO |
|--------|------|
| MOSI | 5 |
| SCLK | 6 |
| CS | 7 |
| DC | 8 |
| RST | 9 |
| MISO | 13 |

### Buttons

| Function | GPIO |
|----------|------|
| UP | 12 |
| DOWN | 14 |
| LEFT | 3 |
| RIGHT | 10 |
| COIN | 46 |
| START | 18 |

---

## ROM Files Required

> **You must supply your own ROM dumps from hardware you own. No ROM data is included.**

Place these files in a folder and run the converter (see Build below):

```
pacman.6e   4096 bytes  CRC: c1e6ab10   (CPU ROM 0x0000)
pacman.6f   4096 bytes  CRC: 1a6fb2d4   (CPU ROM 0x1000)
pacman.6h   4096 bytes  CRC: bcdd1beb   (CPU ROM 0x2000)
pacman.6j   4096 bytes  CRC: 817d94e3   (CPU ROM 0x3000)
pacman.5e   4096 bytes  CRC: 0c944964   (GFX tiles)
pacman.5f   4096 bytes  CRC: 958fedf9   (GFX sprites)
82s123.7f     32 bytes  CRC: 2fc650bd   (palette PROM)
82s126.4a    256 bytes  CRC: 3eb3a8e4   (color lookup PROM)
82s126.1m    256 bytes  CRC: a9cc86bf   (sound PROM, optional)
82s126.3m    256 bytes  CRC: 77245b66   (sound PROM, optional)
```

---

## Build

### Requirements

- [PlatformIO](https://platformio.org/)
- Python 3.8+
- Original Pac-Man ROM files (see above)

### Steps

```bash
# 1. Convert ROMs to C asset file
python3 make_embedded_roms.py <path_to_rom_folder> src/pacman_embedded_assets.c

# 2. Build and flash
pio run --target upload

# 3. Monitor serial output
pio device monitor
```

The `pacman_embedded_assets.c` file is generated from your ROMs and is **not** included in this repository.

---

## How It Works

### ROM Conversion

`make_embedded_roms.py` reads the original arcade ROM files and produces a C source file with pre-processed, ESP32-optimized data arrays:

- **GFX tiles & sprites** are fully pre-decoded at build time — the renderer does a simple array lookup at runtime, no bit manipulation per frame
- **All 4 sprite flip variants** (normal / flipX / flipY / flipX+flipY) are pre-computed and stored — zero runtime cost for flipping
- **Palette** is pre-converted to RGB565 for direct SPI output
- **Bit order fix**: Pac-Man hardware shifts pixels MSB-first within each 4-pixel group (`{67,66,65,64, 3,2,1,0}` bit ordering)

### Video Pipeline

```
Z80 writes tile codes  →  VRAM  @ 0x4000–0x43FF
Z80 writes color attrs →  CRAM  @ 0x4400–0x47FF
              ↓  every frame  (LoopZ80 callback)
pacman_scan_rows() maps (col, row) → VRAM offset
Tile/sprite lookup  →  pre-decoded asset arrays
Color lookup  →  CLUT → palette RGB565
Double-buffered framebuffer  →  DMA SPI → ILI9341
```

### Memory Map

| Address | Description |
|---------|-------------|
| 0x0000–0x3FFF | ROM (16KB, 4 × 4KB) |
| 0x4000–0x43FF | VRAM (tile codes, 36×28 tilemap) |
| 0x4400–0x47FF | CRAM (color attributes) |
| 0x4C00–0x4FEF | Work RAM |
| 0x4FF0–0x4FFF | Sprite RAM (8 sprites × 2 bytes) |
| 0x5000–0x5007 | Mainlatch (IRQ / sound / flip / coin) |
| 0x5040–0x505F | Namco WSG sound registers |
| 0x5060–0x506F | Sprite coordinate RAM |
| 0x5000/5040/5080/50C0 | IN0 / IN1 / DSW1 / DSW2 (read) |

### Key Facts

- **Z80 clock**: 3.072 MHz (18.432 MHz ÷ 6)
- **IRQ**: Mode 2, vector set via `OUT(0, A)`, ~60 Hz (51000 cycles/frame)
- **Display**: Native 288×224 px, centred in 320×240 framebuffer (16 px border X, 8 px border Y)
- **Tilemap**: 36 cols × 28 rows × 8 px tiles, scanned via `pacman_scan_rows()`
- **Sprites**: 8 sprites, 16×16 px, drawn in two passes with xoffsethack (+1 px) for sprites 0–2
- **Color**: 2bpp pixel → CLUT (256 entries) → 32-color palette → RGB565

---

## Project Structure

```
pacman_esp32/
├── make_embedded_roms.py        ← ROM converter (run this first!)
├── platformio.ini
└── src/
    ├── pacman_emulator.cpp      ← Z80 memory map, renderer, main loop
    ├── pacman_input.h           ← GPIO button mapping
    ├── pacman_embedded_assets.h ← Asset declarations
    ├── pacman_embedded_assets.c ← Generated from ROMs (not in repo!)
    ├── Z80.c / Z80.h            ← fMSX Z80 core
    ├── lcd_spi.cpp / .h         ← ILI9341 SPI driver
    └── video_framebuffer.cpp    ← Double-buffered RGB565 framebuffer
```

---

## Legal

This project contains **no ROM data**. You must supply your own ROM dumps from arcade hardware you own. The emulator code, ROM converter, and all other original work in this repository is released under the MIT License.

The fMSX Z80 core is © Marat Fayzullin and used under its original license terms.

---

## Acknowledgements

- **MAME** — for the exhaustively documented Pac-Man hardware: memory maps, GFX decode layouts, tilemap scanner, sprite rendering and color system, used as reference throughout
- **Marat Fayzullin** — fMSX Z80 core
- **Toru Iwatani / Namco** — for creating Pac-Man in 1980
