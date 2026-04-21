# Pac-Man ESP32-S3 — PlatformIO Project

Midway Pac-Man arcade emulator for the Lolin S3 with ILI9341 320×240 LCD.

## Hardware

| Part | Detail |
|------|--------|
| MCU  | ESP32-S3 (Lolin S3) |
| LCD  | ILI9341, 320×240, physically rotated 90° in cabinet |
| MADCTL | 0x28 (MV+BGR) → framebuffer landscape, display portrait |

**GPIO — ILI9341 SPI**

| Signal | GPIO |
|--------|------|
| MOSI   | 5    |
| SCLK   | 6    |
| CS     | 7    |
| DC     | 8    |
| RST    | 9    |
| MISO   | 13   |

**GPIO — Buttons** (10k pull-up to VCC, active-LOW)

| Function | GPIO |
|----------|------|
| UP       | 12   |
| DOWN     | 14   |
| LEFT     | 3    |
| RIGHT    | 10   |
| COIN1    | 46   |
| START1   | 18   |

## Screen Geometry

The Pac-Man hardware produces a **288×224 landscape signal** (36×28 tiles of
8×8 px). The original cabinet CRT is rotated 90° — so the player sees it
portrait. Our LCD is also rotated 90° (MADCTL MV bit), so:

- No software rotation needed
- Framebuffer is addressed as 320 wide × 240 tall (landscape)
- 288×224 native image is centered: 16 px border left/right, 8 px top/bottom
- `native(nx, ny)  →  fb[(ny + 8) * 320 + (nx + 16)]`

## ROM Setup (required before build)

You must provide the original Midway Pac-Man ROM files (not included):

```
pacman.6e   pacman.6f   pacman.6h   pacman.6j   (CPU, 4KB each)
pacman.5e   pacman.5f                            (GFX, 4KB each)
82s123.7f                                        (palette PROM, 32B)
82s126.4a                                        (color LUT PROM, 256B)
82s126.1m   82s126.3m                            (sound PROMs, 256B each)
```

Run the ROM converter to produce `pacman_embedded_assets.c`:

```bash
python3 make_embedded_roms.py  /path/to/roms  src/pacman_embedded_assets.c
```

Then place `pacman_embedded_assets.c` in the `src/` folder and build:

```bash
pio run --target upload
```

## File List

```
platformio.ini              — PlatformIO build config
make_embedded_roms.py       — ROM → C array converter
src/
  pacman_emulator.cpp       — Main emulator (Z80 bus, video, sprites)
  pacman_input.h            — Button input (IN0/IN1/DSW1)
  pacman_embedded_assets.h  — Asset declarations (generated .c goes here too)
  Z80.c / Z80.h             — Z80 CPU core (fMSX/Marat Fayzullin)
  Codes.h / CodesCB.h /     — Z80 opcode tables
  CodesED.h / CodesXCB.h /
  CodesXX.h / Tables.h
  lcd_spi.cpp / lcd_spi.h   — ILI9341 SPI DMA driver
  lcd.h                     — LCD geometry defines
  video_framebuffer.cpp /   — Double-buffered 320×240 RGB565 framebuffer
  video_framebuffer.h
```

## DIP Switch Defaults (DSW1 = 0xC9)

| Setting | Value |
|---------|-------|
| Difficulty | Normal |
| Ghost names | Normal (Blinky/Pinky/Inky/Clyde) |
| Bonus life | 10 000 pts |
| Lives | 3 |
| Coinage | 1 coin = 1 credit |

## Interrupt Model

Pac-Man uses Z80 **mode 2** interrupts. The ROM writes its vector byte
via `OUT(0, A)`. Our `OutZ80()` captures this into `g_int_vector`.
`LoopZ80` fires once per frame (51 000 cycles @ 3.072 MHz ≈ 60 Hz):
renders the current VRAM, then returns the vector so the ROM's own
interrupt handler runs (it handles watchdog, sound register updates, etc.).
