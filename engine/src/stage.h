/*
 * A 3D stage around the ring for the benchmark: an original design (a stone
 * arena at dusk). A raised edge round the ring, corner pillars, an arena wall
 * of textured stone and a skyline of distant blocks, plus a sky gradient.
 * Static: lit once when built, transformed once per frame with the camera.
 */

#pragma once

#include "fighter.h"

/* Builds the stage and uploads its texture page (vram_x: a multiple of 64)
 * and palette (row clut_y). Returns its polygon count. */
int stage_init(int vram_x, int clut_y);

/* Sorts the stage's visible polygons into the OT. Returns how many. */
int stage_draw(DrawContext *ctx);

/* The sky: one gradient quad behind everything (call last). */
void stage_sky(DrawContext *ctx, int width, int height);
