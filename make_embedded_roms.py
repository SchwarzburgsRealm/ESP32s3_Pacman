#!/usr/bin/env python3
"""
make_embedded_roms.py  —  Pac-Man ROM -> ESP32 C asset converter

GFX werden VORDECODIERT gespeichert:
  pacman_tiles[]   : 256 tiles   x 64 bytes  (8x8  pixel, je 1 Byte = 2bpp Wert 0..3)
  pacman_sprites[] : 64  sprites x 256 bytes (16x16 pixel, je 1 Byte = 2bpp Wert 0..3)

  Zugriff: pacman_tiles  [tile_code * 64  + row * 8  + col] = pixel
           pacman_sprites[spr_code  * 256 + row * 16 + col] = pixel

Kein Bit-Gefummel mehr im ESP32-Hotpath.

Decode-Logik exakt nach MAME tilelayout / spritelayout:
  planes:  { 0, 4 }  — beide Planes im selben Byte, nibble-gepackt
  tile xoff:   { 64,65,66,67,  0, 1, 2, 3 }  (MAME: 8*8+0..3, dann 0..3)
  tile yoff:   { 0,8,16,24,32,40,48,56 }      (row * 8)
  sprite xoff: { 64,65,66,67, 128,129,130,131, 192,193,194,195, 0,1,2,3 }
  sprite yoff: { 0,8,16,24,32,40,48,56, 256,264,272,280,288,296,304,312 }
  tile modulo:   16 bytes,  sprite modulo: 64 bytes

  bit N in MAME = (byte >> N) & 1  (LSB-first)
  p0 = bit at (base_bit + 0)
  p1 = bit at (base_bit + 4)
  pixel = (p1 << 1) | p0
"""

from __future__ import annotations
from pathlib import Path
import sys

CPU_ROMS  = [("pacman.6e", 0x1000), ("pacman.6f", 0x1000),
             ("pacman.6h", 0x1000), ("pacman.6j", 0x1000)]
GFX_5E    = ("pacman.5e", 0x1000)   # Tile-Daten
GFX_5F    = ("pacman.5f", 0x1000)   # Sprite-Daten
PROM_PAL  = ("82s123.7f", 0x0020)
PROM_CLUT = ("82s126.4a", 0x0100)
PROM_SND1 = ("82s126.1m", 0x0100)
PROM_SND3 = ("82s126.3m", 0x0100)

# ---------------------------------------------------------------------------
# GFX Decoder  (MAME-exakt, LSB-first)
# ---------------------------------------------------------------------------

def _decode_element(rom: bytes, base_offset: int, modulo_bytes: int,
                    x_off: list[int], y_off: list[int],
                    w: int, h: int) -> list[int]:
    """Dekodiert ein einzelnes GFX-Element (Tile oder Sprite) zu Pixel-Liste."""
    pixels = []
    for row in range(h):
        for col in range(w):
            base_bit = x_off[col] + y_off[row]
            # Absolute Byte-Adresse im ROM-Array
            p0_abs = base_offset * 8 + base_bit
            p1_abs = p0_abs + 4
            p0 = (rom[p0_abs >> 3] >> (p0_abs & 7)) & 1
            p1 = (rom[p1_abs >> 3] >> (p1_abs & 7)) & 1
            pixels.append((p1 << 1) | p0)
    return pixels


def decode_tiles(gfx5e: bytes) -> bytes:
    """
    256 Tiles 8x8 aus pacman.5e.
    MAME tilelayout:
      xoff = { 8*8+0..3, 0..3 } = { 64,65,66,67, 0,1,2,3 }
      yoff = { 0*8, 1*8, ..., 7*8 }
      modulo = 16 bytes
    """
    x_off = [67, 66, 65, 64,  3,  2,  1,  0]   # bit3=leftmost (MSB-first)
    y_off  = [r * 8 for r in range(8)]
    out = bytearray()
    for tile in range(256):
        base = tile * 16   # byte-Offset in gfx5e
        px = _decode_element(gfx5e, base, 16, x_off, y_off, 8, 8)
        out.extend(px)     # 64 Bytes pro Tile
    return bytes(out)


def decode_sprites(gfx5f: bytes) -> bytes:
    """
    64 Sprites 16x16 aus pacman.5f — alle 4 Flip-Varianten pre-gebaut.

    Output: 64 * 4 * 256 = 65536 Bytes
    Zugriff: pacman_sprites[(code * 4 + flip_y * 2 + flip_x) * 256 + row * 16 + col]

    flip_x = attr0 bit0  (MAME: fx = spriteram[offs] & 1)
    flip_y = attr0 bit1  (MAME: fy = spriteram[offs] & 2, dann >>1)

    Varianten-Index V = flip_y*2 + flip_x:
      V=0: normal       V=1: flipX       V=2: flipY       V=3: flipX+flipY
    """
    x_off = [67, 66, 65, 64,
             131,130,129,128,
             195,194,193,192,
               3,  2,  1,  0]   # bit3=leftmost (MSB-first)
    y_off  = [r * 8 for r in range(8)] + [(32 + r) * 8 for r in range(8)]

    out = bytearray()
    for spr in range(64):
        base = spr * 64
        px = _decode_element(gfx5f, base, 64, x_off, y_off, 16, 16)
        # px[row*16+col] = Pixelwert 0..3

        # 4 Varianten: flip_y=0,1 x flip_x=0,1
        for flip_y in range(2):
            for flip_x in range(2):
                for row in range(16):
                    src_row = (15 - row) if flip_y else row
                    for col in range(16):
                        src_col = (15 - col) if flip_x else col
                        out.append(px[src_row * 16 + src_col])

    return bytes(out)  # 64 * 4 * 256 = 65536 Bytes


# ---------------------------------------------------------------------------
# Palette
# ---------------------------------------------------------------------------

def make_palette565(pal_prom: bytes) -> list[int]:
    """32 RGB565-Farben aus 82s123.7f.  MAME-Widerstandsnetz-Gewichte."""
    out = []
    for b in pal_prom:
        r = min(0x21*((b>>0)&1) + 0x47*((b>>1)&1) + 0x97*((b>>2)&1), 255)
        g = min(0x21*((b>>3)&1) + 0x47*((b>>4)&1) + 0x97*((b>>5)&1), 255)
        bv= min(0x51*((b>>6)&1) + 0xAE*((b>>7)&1), 255)
        out.append(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (bv >> 3))
    return out


# ---------------------------------------------------------------------------
# Emit helpers
# ---------------------------------------------------------------------------

def emit_u8(name: str, data: bytes, cmt: str = "") -> str:
    lines = [f"/* {cmt} */"] if cmt else []
    lines.append(f"const uint8_t {name}[0x{len(data):04X}] = {{")
    for off in range(0, len(data), 16):
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in data[off:off+16]) + ",")
    lines.append("};")
    return "\n".join(lines)


def emit_u16(name: str, data: list[int], cmt: str = "") -> str:
    lines = [f"/* {cmt} */"] if cmt else []
    lines.append(f"const uint16_t {name}[{len(data)}] = {{")
    for off in range(0, len(data), 8):
        lines.append("    " + ", ".join(f"0x{v:04X}" for v in data[off:off+8]) + ",")
    lines.append("};")
    return "\n".join(lines)


def load(rom_dir: Path, name: str, size: int) -> bytes:
    p = rom_dir / name
    if not p.exists():
        raise SystemExit(f"Fehlt: {p}")
    d = p.read_bytes()
    if len(d) != size:
        raise SystemExit(f"Groesse falsch {name}: {len(d):#x} != {size:#x}")
    return d


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main() -> int:
    if len(sys.argv) != 3:
        print("usage: make_embedded_roms.py <rom_dir> <output.c>", file=sys.stderr)
        print("", file=sys.stderr)
        print("Benoetigt:", file=sys.stderr)
        print("  pacman.6e/6f/6h/6j  (CPU, je 4KB)", file=sys.stderr)
        print("  pacman.5e           (Tile-GFX, 4KB)", file=sys.stderr)
        print("  pacman.5f           (Sprite-GFX, 4KB)", file=sys.stderr)
        print("  82s123.7f           (Palette-PROM, 32B)", file=sys.stderr)
        print("  82s126.4a           (CLUT-PROM, 256B)", file=sys.stderr)
        print("  82s126.1m/3m        (Sound-PROMs, je 256B, optional)", file=sys.stderr)
        return 2

    rom_dir = Path(sys.argv[1])
    out_c   = Path(sys.argv[2])

    # ROMs laden
    cpu     = b"".join(load(rom_dir, n, s) for n, s in CPU_ROMS)
    gfx_5e  = load(rom_dir, *GFX_5E)
    gfx_5f  = load(rom_dir, *GFX_5F)
    pal_raw = load(rom_dir, *PROM_PAL)
    clut    = bytes(b & 0x0F for b in load(rom_dir, *PROM_CLUT))

    # GFX vordecodieren
    tiles   = decode_tiles(gfx_5e)    # 256 * 64 = 16384 Bytes
    sprites = decode_sprites(gfx_5f)  # 64  * 256 = 16384 Bytes

    pal565  = make_palette565(pal_raw)

    # Sound-PROMs (optional)
    snd = bytearray(0x200)
    for name, size in [(PROM_SND1[0], PROM_SND1[1]), (PROM_SND3[0], PROM_SND3[1])]:
        p = rom_dir / name
        off = 0x000 if "1m" in name else 0x100
        if p.exists():
            snd[off:off + size] = p.read_bytes()[:size]
        else:
            print(f"[warn] optionales Sound-PROM fehlt: {name}", file=sys.stderr)

    lines = [
        '#include "pacman_embedded_assets.h"', "",

        "/* CPU ROM: 6e@0x0000 6f@0x1000 6h@0x2000 6j@0x3000 */",
        emit_u8("pacman_prog_rom", cpu,
                "16KB Z80 CPU ROM"), "",

        "/* Tiles vordecodiert: 256 tiles x 64 bytes                        */",
        "/* Zugriff: pacman_tiles[tile_code * 64 + row * 8 + col] = 0..3   */",
        "/* Pixel 0 = transparent (Sprites), opak (Tiles)                   */",
        emit_u8("pacman_tiles", tiles,
                "256 x 8x8 Tiles, pre-decoded (1 Byte = 2bpp Pixelwert)"), "",

        "/* Sprites vordecodiert: 64 sprites x 4 varianten x 256 bytes      */",
        "/* Zugriff: pacman_sprites[(code*4 + flipY*2 + flipX)*256 + row*16 + col] */",
        "/* flipX = attr0 & 1,  flipY = (attr0 >> 1) & 1                   */",
        emit_u8("pacman_sprites", sprites,
                "64 sprites x 4 flip-variants x 256 px (65536 Bytes total)"), "",

        "/* Palette: 32 RGB565-Farben aus 82s123.7f */",
        emit_u16("pacman_palette565", pal565,
                 "32 Farben: R=bits[2:0] G=bits[5:3] B=bits[7:6]"), "",

        "/* CLUT: pen = pacman_clut[(colorram & 0x1F) * 4 + pixel] -> Palettenindex */",
        emit_u8("pacman_clut", clut,
                "256-Entry Color-Lookup-Table (low nibble von 82s126.4a)"), "",

        "/* Sound-PROMs: 1m@0x000, 3m@0x100 */",
        emit_u8("pacman_sound_proms", bytes(snd)), "",
    ]

    out_c.write_text("\n".join(lines), encoding="utf-8")

    print(f"Geschrieben: {out_c}")
    print(f"  CPU:     0x{len(cpu):04X} Bytes")
    print(f"  Tiles:   {len(tiles)} Bytes  (256 tiles x 64)")
    print(f"  Sprites: {len(sprites)} Bytes  (64 sprites x 4 variants x 256)")
    print(f"  Palette: {len(pal565)} Eintraege")
    print(f"  CLUT:    {len(clut)} Eintraege")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
