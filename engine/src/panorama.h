/*
 * A 2D panorama in place of distant 3D scenery, as Tekken 3 did on the PS1:
 * an original 512 x 128 image (far mountains, hills, a town with lit windows,
 * haze at its foot), 4 bpp, generated at start-up. It repeats eight times round
 * the circle, so through the fight camera's long lens a texel is about a pixel,
 * and scrolls with the camera's heading and, a little, its sideways position.
 */

#pragma once

#include "gfx.h"

void panorama_init(int vram_x, int clut_y);

/* Draws it behind everything, its foot on the horizon (before stage_sky, which
 * goes behind it). Returns its polygon count. */
int panorama_draw(DrawContext *ctx, int yaw, int cam_x, int horizon);
