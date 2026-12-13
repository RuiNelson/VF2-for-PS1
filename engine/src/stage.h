/*
 * A 3D stage around the ring for the benchmark: an original design (a stone
 * arena at dusk). The ring as a raised platform, the ground, corner pillars, an
 * arena wall of textured stone and a skyline of distant blocks, plus a sky
 * gradient. Static: lit once when built, transformed once per frame with the
 * camera. Every surface is culled whole when the camera is behind it, and
 * blocks and pillars as a group when out of view.
 */

#pragma once

#include "gfx.h"

/* Builds the stage and uploads its texture page (vram_x: a multiple of 64)
 * and palette (row clut_y). Returns its polygon count. */
int stage_init(int vram_x, int clut_y);

/* Sorts the stage's visible polygons into the OT (near_only: only the ring's
 * platform and the ground, under a 2D panorama). Returns how many. */
int stage_draw(DrawContext *ctx, int near_only);

/* The sky above the horizon and `haze` lines of haze below it, behind
 * everything. */
void stage_sky(DrawContext *ctx, int horizon, int haze);
