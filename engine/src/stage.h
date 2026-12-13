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

/* Sorts the stage's visible polygons into the OT (near_only: only the ring's
 * platform and the ground, for the panorama mode). Returns how many. */
int stage_draw(DrawContext *ctx, int near_only);

/* The sky above the horizon and `haze` lines of haze below it (down to where
 * the scenery takes over), behind everything (call last). */
void stage_sky(DrawContext *ctx, int width, int horizon, int haze);

/* The 2D panorama (as Tekken 3 used on the PS1 in place of 3D scenery):
 * generated and uploaded once, then drawn behind everything, before the sky
 * call. Returns its polygon count. */
void stage_panorama_init(int vram_x, int clut_y);
int  stage_panorama(DrawContext *ctx, int yaw, int cam_x, int focal, int horizon, int width);
