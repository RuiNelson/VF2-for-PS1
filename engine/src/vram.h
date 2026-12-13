/*
 * The VRAM layout (1024 x 512 16-bit units), in one place.
 *
 *   x 0-319,   y 0-479   the two framebuffers (320 x 240 each)
 *   x 320-575, y 0-255   fighter 0's four 4 bpp texture pages (64 units wide each)
 *   x 320-575, y 256-511 fighter 1's four texture pages
 *   x 576-639, y 0-127   the 3D stage's texture page (top half)
 *   x 640-767, y 0-127   the panorama's two texture pages (top halves)
 *   x 768-895, y 0-239   the sprite backdrop's two texture pages
 *   x 960-1023           the debug font (PSn00bSDK's FntLoad)
 *   y 480-484            palettes (CLUTs), one row each; a fighter's row has up to 64 of 16 colours
 */

#pragma once

#define VRAM_FIGHTER_TEX_X     320
#define VRAM_FIGHTER_TEX_Y(i)  (256 * (i))
#define VRAM_FIGHTER_CLUT_Y(i) (480 + (i))
#define VRAM_STAGE_TEX_X       576
#define VRAM_STAGE_CLUT_Y      482
#define VRAM_PANORAMA_TEX_X    640
#define VRAM_PANORAMA_CLUT_Y   483
#define VRAM_BACKDROP_TEX_X    768
#define VRAM_BACKDROP_CLUT_Y   484
#define VRAM_FONT_X            960
