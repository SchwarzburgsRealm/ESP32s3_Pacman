#pragma once
/* pacman_embedded_assets.h — generiert von make_embedded_roms.py */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* CPU ROM: 16KB */
extern const uint8_t pacman_prog_rom[0x4000];

/* Tiles vordecodiert: 256 tiles x 64 bytes
 * Zugriff: pacman_tiles[tile_code * 64 + row * 8 + col] = 2bpp (0..3) */
extern const uint8_t pacman_tiles[256 * 64];

/* Sprites vordecodiert inkl. alle 4 Flip-Varianten: 64 * 4 * 256 = 65536 Bytes
 *
 * MAME: fx = spriteram[offs] & 1      (bit0 = flipX)
 *        fy = (spriteram[offs] >> 1) & 1  (bit1 = flipY)
 *
 * Varianten-Index V = flipY*2 + flipX:
 *   V=0  normal        V=1  flipX
 *   V=2  flipY         V=3  flipX+flipY
 *
 * Zugriff: pacman_sprites[(code * 4 + flipY*2 + flipX) * 256 + row*16 + col]
 * Pixel 0 = transparent */
extern const uint8_t pacman_sprites[64 * 4 * 256];

/* Palette: 32 RGB565-Farben */
extern const uint16_t pacman_palette565[32];

/* CLUT: pen = pacman_clut[(colorram & 0x1F) * 4 + pixel] -> Palettenindex */
extern const uint8_t pacman_clut[0x100];

/* Namco WSG Sound-PROMs */
extern const uint8_t pacman_sound_proms[0x200];

#ifdef __cplusplus
}
#endif
