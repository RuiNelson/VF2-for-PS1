/*
 * The timings overlay (Select shows or hides it): frame rate, where each stage
 * of the frame ends (in scanlines since the last vertical blank), when the GPU
 * finished, and the fighters' profile. The text is rebuilt twice a second and
 * sorted into the OT every frame (FntSort: FntFlush would wait for the GPU).
 */

#pragma once

#include "gfx.h"

enum { MARK_START, MARK_RING, MARK_STAGE, MARK_FIGHTER1, MARK_FIGHTER2, MARK_FRAME, N_MARKS };

typedef struct {
	int  mark[N_MARKS];   /* this frame's marks */
	int  gpu_done;        /* when the GPU finished the frame before */
	int  fps, frames, last_second, since_text;
	int  drawn;           /* fighters' polygons drawn, last frame */
	char text[320];
} Stats;

/* What the overlay says about the scene. */
typedef struct {
	int         fighter_polygons, scenery_drawn, scenery_polygons;
	const char *scenery, *camera;
} StatsScene;

void stats_init(Stats *s);
void stats_mark(Stats *s, int mark);
void stats_draw(Stats *s, DrawContext *ctx, const StatsScene *scene);
void stats_frame_done(Stats *s, int gpu_done);
