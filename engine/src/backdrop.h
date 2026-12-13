/*
 * A full-screen 2D backdrop drawn with sprites, in place of the ring and the
 * scenery: an original picture (a courtyard at dusk: sky, mountains, a low
 * wall, a stone floor in perspective), 512 x 240, 4 bpp, generated at start-up
 * into two texture pages. Each frame it is two SPRTs (one per page, each after
 * the DR_TPAGE that selects it), scrolled sideways with the camera.
 */

#pragma once

#include "gfx.h"

void backdrop_init(int vram_x, int clut_y);

/* Draws it behind everything. Returns its primitive count (sprites). */
int backdrop_draw(DrawContext *ctx, int cam_x);
