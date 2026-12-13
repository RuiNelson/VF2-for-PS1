/*
 * VF2-for-PS1: the polygon-budget benchmark.
 *
 * Two original stand-in fighters (generic meshes drawn by the vfm renderer) fight on a 10 m ring in front
 * of a 3D stage or a 2D panorama, at 320 x 240, 60 fps. The overlay shows what
 * each part of the frame costs.
 *
 * Controls (player 1):
 *   Circle    scenery: 2D panorama, 3D stage, full-screen sprite backdrop (no ring)
 *   Triangle  fight camera / orbiting camera (d-pad: turn, move in and out)
 *   Select    timings overlay on / off
 *   Cross     pause the fighters
 *
 * The frame, in order: input; camera; ring, stage and fighters (moves, then
 * drawing); the match's rules; HUD; panorama and sky; overlay; then the GPU.
 * See engine/README.md for the modules.
 */

#include <stdint.h>
#include "backdrop.h"
#include "camera.h"
#include "fighter.h"
#include "gfx.h"
#include "hud.h"
#include "input.h"
#include "match.h"
#include "panorama.h"
#include "profile.h"
#include "ring.h"
#include "stage.h"
#include "stats.h"
#include "vram.h"

/* The demo's models, embedded from build/assets (tools/extract/mannequin_vfm.py). */
extern const uint8_t mannequin_a[], mannequin_b[];

int main(int argc, const char **argv) {
	(void) argc;
	(void) argv;

	gfx_init();
	input_init();
	profile_init();

	ring_init();
	const int stage_polygons = stage_init(VRAM_STAGE_TEX_X, VRAM_STAGE_CLUT_Y);
	panorama_init(VRAM_PANORAMA_TEX_X, VRAM_PANORAMA_CLUT_Y);
	backdrop_init(VRAM_BACKDROP_TEX_X, VRAM_BACKDROP_CLUT_Y);

	/* Each faces the other (a model's front is -Z). */
	static Fighter fighters[2];
	fighter_init(&fighters[0], -1200, -1024, 0, mannequin_a, 0, VRAM_FIGHTER_TEX_X, VRAM_FIGHTER_TEX_Y(0), VRAM_FIGHTER_CLUT_Y(0));
	fighter_init(&fighters[1],  1200,  1024, 8, mannequin_b, 1, VRAM_FIGHTER_TEX_X, VRAM_FIGHTER_TEX_Y(1), VRAM_FIGHTER_CLUT_Y(1));
	const int fighter_polygons = fighters[0].model.faces;

	Camera   camera;
	Match    match;
	Stats    stats;
	PadState pads[2] = { 0 };
	camera_init(&camera);
	match_init(&match);
	stats_init(&stats);

	enum { SCENERY_PANORAMA, SCENERY_STAGE, SCENERY_SPRITES, N_SCENERIES };
	static const char *const scenery_names[N_SCENERIES] = { "PANO", "3D", "SPRITES" };
#if defined(START_IN_3D)
	int scenery = SCENERY_STAGE;
#elif defined(START_IN_SPRITES)
	int scenery = SCENERY_SPRITES;
#else
	int scenery = SCENERY_PANORAMA;
#endif
	int show_stats = 1, paused = 0;

	for (;;) {
		input_poll(pads);
		if (pads[0].pressed & PAD_TRIANGLE)
			camera.mode = camera.mode == CAMERA_FIGHT ? CAMERA_ORBIT : CAMERA_FIGHT;
		if (pads[0].pressed & PAD_CIRCLE) scenery = (scenery + 1) % N_SCENERIES;
		if (pads[0].pressed & PAD_SELECT) show_stats ^= 1;
		if (pads[0].pressed & PAD_CROSS)  paused ^= 1;
		camera_control(&camera, &pads[0], paused);

		DrawContext *ctx = gfx_begin_frame();
		camera_update(&camera, fighters, ctx);

		/* The scene. */
		stats_mark(&stats, MARK_START);
		const int ring_drawn = scenery != SCENERY_SPRITES ? ring_draw(ctx) : 0;
		stats_mark(&stats, MARK_RING);
		int scenery_drawn = scenery != SCENERY_SPRITES ? stage_draw(ctx, scenery == SCENERY_PANORAMA) : 0;
		stats_mark(&stats, MARK_STAGE);
		for (int i = 0; i < 2; i++) {
			if (!paused)
				fighter_update(&fighters[i], &fighters[i ^ 1]);
			fighter_draw(&fighters[i], ctx);
			stats_mark(&stats, MARK_FIGHTER1 + i);
		}

		/* The rules, the HUD, and what's behind everything. */
		match_update(&match, fighters, paused);
		hud_draw(ctx, &match);
		if (scenery == SCENERY_SPRITES) {
			/* The backdrop covers the whole screen: nothing else behind the fighters. */
			scenery_drawn += backdrop_draw(ctx, camera.x);
		} else {
			const int horizon = camera_horizon(ctx);
			if (scenery == SCENERY_PANORAMA)
				scenery_drawn += panorama_draw(ctx, camera_yaw(&camera), camera.x, horizon);
			/* Haze below the horizon: down to the arena wall (3D), or to the
			 * ground beyond the ring (panorama). */
			stage_sky(ctx, horizon, scenery == SCENERY_PANORAMA ? 64 : 40);
		}

		if (show_stats) {
			const StatsScene scene = {
				.fighter_polygons = fighter_polygons,
				.scenery_drawn    = scenery_drawn + ring_drawn,
				.scenery_polygons = scenery == SCENERY_SPRITES ? 2 : stage_polygons + RING_POLYGONS,
				.scenery          = scenery_names[scenery],
				.camera           = camera.mode == CAMERA_ORBIT ? "ORBIT" : "FIGHT",
			};
			stats_draw(&stats, ctx, &scene);
		}
		stats.drawn = ctx->drawn;
		stats_mark(&stats, MARK_FRAME);

		/* The fight camera's screen is all covered (sky, haze, scenery, ring);
		 * the orbit can look anywhere, so its screen is cleared first. */
		stats_frame_done(&stats, gfx_end_frame(camera.mode == CAMERA_ORBIT));
	}
	return 0;
}
