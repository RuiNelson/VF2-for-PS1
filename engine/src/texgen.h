/* Helpers for textures generated at start-up (all of the stand-ins' art is). */

#pragma once

#include <stdint.h>

/* A 15-bit VRAM colour. 0 is a see-through texel, so a black is nudged off it. */
static inline uint16_t bgr15(int r, int g, int b) {
	r = r > 255 ? 255 : r; g = g > 255 ? 255 : g; b = b > 255 ? 255 : b;
	uint16_t c = (uint16_t) ((r >> 3) | (g >> 3) << 5 | (b >> 3) << 10);
	return c ? c : 0x0421;
}

/* A small hash for texel noise: 0..15. */
static inline int noise(int x, int y) {
	uint32_t h = (uint32_t) (x * 374761393 + y * 668265263);
	h = (h ^ (h >> 13)) * 1274126177u;
	return (int) (h >> 28);
}
