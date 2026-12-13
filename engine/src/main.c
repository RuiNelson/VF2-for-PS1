/*
 * VF2-for-PS1: polygon-budget benchmark.
 *
 * Two original stand-in fighters (fighter.c), each with the arcade fighters'
 * near-detail polygon count, on a flat-shaded ring, at 320x240. The screen
 * shows what the frame costs: polygons drawn, frame rate, and how far into the
 * frame (in scanlines, 263 per NTSC frame) the CPU and the GPU finish.
 *
 * The fighters play their own keyframed moves (fighter.c) in a loop.
 *
 * Player 1: d-pad left/right orbits the camera, up/down zooms, Cross pauses
 * the animation.
 */

#include <stdint.h>
#include <psxapi.h>
#include <psxgpu.h>
#include <psxpad.h>
#include <psxgte.h>
#include <inline_c.h>
#include <stdio.h>
#include "fighter.h"


#define SCREEN_W    320
#define SCREEN_H    240
#define OT_LENGTH   2048
#define PRIM_BYTES  (96 * 1024)
#define FRAME_LINES 263

typedef struct {
	DISPENV  disp;
	DRAWENV  draw;
	uint32_t ot[OT_LENGTH];
	uint8_t  prims[PRIM_BYTES] __attribute__((aligned(4)));
} Frame;

static Frame   frames[2];
static int     cur;
static uint8_t pad_buf[2][34];

/* Ring: a flat grid, checkered. */
#define RING_CELLS 16
#define RING_HALF  2600
#define RING_VERTS ((RING_CELLS + 1) * (RING_CELLS + 1))
static SVECTOR  ring_verts[RING_VERTS];
static uint32_t ring_sxy[RING_VERTS];
static int16_t  ring_sz[RING_VERTS];

static void video_init(void) {
	ResetGraph(0);
	for (int i = 0; i < 2; i++) {
		SetDefDrawEnv(&frames[i].draw, 0, i ? 0 : SCREEN_H, SCREEN_W, SCREEN_H);
		SetDefDispEnv(&frames[i].disp, 0, i ? SCREEN_H : 0, SCREEN_W, SCREEN_H);
		setRGB0(&frames[i].draw, 24, 28, 44);
		frames[i].draw.isbg = 1;
		frames[i].draw.dtd  = 1;
	}

	InitGeom();
	gte_SetGeomOffset(SCREEN_W / 2, SCREEN_H / 2);
	gte_SetGeomScreen(300);

	FntLoad(960, 0);
	SetDispMask(1);
}

static void pads_init(void) {
	InitPAD(pad_buf[0], sizeof(pad_buf[0]), pad_buf[1], sizeof(pad_buf[1]));
	StartPAD();
	ChangeClearPAD(0);
}

static uint16_t pad_buttons(int port) {
	const PADTYPE *pad = (const PADTYPE *) pad_buf[port];
	if (pad->stat != 0)
		return 0;
	return (uint16_t) ~pad->btn;
}

static void ring_init(void) {
	int n = 0;
	for (int z = 0; z <= RING_CELLS; z++)
		for (int x = 0; x <= RING_CELLS; x++)
			ring_verts[n++] = (SVECTOR) {
				(int16_t) (-RING_HALF + 2 * RING_HALF * x / RING_CELLS), 0,
				(int16_t) (-RING_HALF + 2 * RING_HALF * z / RING_CELLS), 0
			};
}


static int ring_draw(DrawContext *ctx) {
	static uint8_t visible[RING_VERTS];
	uint32_t *ot = ctx->ot, *prim = ctx->next_prim;
	const int ot_last = ctx->ot_length - 1;
	int drawn = 0, i = 0;

	gte_SetRotMatrix(&ctx->camera);
	gte_SetTransMatrix(&ctx->camera);
	for (; i + 3 <= RING_VERTS; i += 3) {
		gte_ldv3(&ring_verts[i], &ring_verts[i + 1], &ring_verts[i + 2]);
		gte_rtpt();
		gte_stsxy3(&ring_sxy[i], &ring_sxy[i + 1], &ring_sxy[i + 2]);
		gte_stsz3(&ring_sz[i], &ring_sz[i + 1], &ring_sz[i + 2]);
	}
	for (; i < RING_VERTS; i++) {
		gte_ldv0(&ring_verts[i]);
		gte_rtps();
		gte_stsxy(&ring_sxy[i]);
		gte_stsz(&ring_sz[i]);
	}
	/* Which vertices the GPU can reach: cells using any other are skipped. */
	for (i = 0; i < RING_VERTS; i++) {
		int sx = (int16_t) ring_sxy[i], sy = (int32_t) ring_sxy[i] >> 16;
		visible[i] = sx > -500 && sx < 820 && sy > -250 && sy < 490 && ring_sz[i] > 0;
	}

	for (int z = 0; z < RING_CELLS; z++) {
		for (int x = 0; x < RING_CELLS; x++) {
			int a = z * (RING_CELLS + 1) + x, b = a + 1;
			int c = a + RING_CELLS + 1, d = c + 1;
			if (!(visible[a] & visible[b] & visible[c] & visible[d]))
				continue;

			/* The floor goes behind everything standing on it. */
			int depth = ((ring_sz[a] + ring_sz[b] + ring_sz[c] + ring_sz[d]) >> 4) + 32;
			if (depth > ot_last)
				depth = ot_last;

			uint32_t rgb;
			if (x == 0 || z == 0 || x == RING_CELLS - 1 || z == RING_CELLS - 1)
				rgb = 0x323c5a;            /* edge: (90, 60, 50) as BGR */
			else if ((x + z) & 1)
				rgb = 0x788c96;
			else
				rgb = 0x607078;
			prim[0] = (5u << 24) | (ot[depth] & 0x00ffffff);
			prim[1] = 0x28000000u | rgb;
			prim[2] = ring_sxy[a]; prim[3] = ring_sxy[b];
			prim[4] = ring_sxy[c]; prim[5] = ring_sxy[d];
			ot[depth] = (uint32_t) prim & 0x00ffffff;
			prim += 6;
			drawn++;
		}
	}
	ctx->next_prim = prim;
	return drawn;
}

int main(int argc, const char **argv) {
	(void) argc;
	(void) argv;

	video_init();
	pads_init();
	ring_init();

	int quads, tris;
	int per_fighter = fighter_mesh_init(&quads, &tris);

	static Fighter fighters[2];
	fighter_init(&fighters[0], -800,  1024, 210, 75, 60, 0);
	fighter_init(&fighters[1],  800, -1024, 60, 110, 215, 8);

	SVECTOR cam_rot  = { 180, 300, 0, 0 };
	int     cam_dist = 4300;
	int     paused = 0, cross_was = 0;

	/* Frame-rate and timing statistics. */
	int fps = 0, frames_this_second = 0, last_second = VSync(-1);
	int cpu_lines = 0, gpu_lines = 0, drawn = 0, ring_polys = 0;
	int t_start = 0, t_ring = 0, t_a = 0, t_b = 0;   /* scanlines since the last VSync() */

	for (;;) {
		Frame *f = &frames[cur];
		uint16_t btn = pad_buttons(0);

		if (btn & PAD_LEFT)  cam_rot.vy -= 24;
		if (btn & PAD_RIGHT) cam_rot.vy += 24;
		if ((btn & PAD_UP)   && cam_dist > 1800) cam_dist -= 40;
		if ((btn & PAD_DOWN) && cam_dist < 8000) cam_dist += 40;
		if ((btn & PAD_CROSS) && !cross_was)
			paused ^= 1;
		cross_was = btn & PAD_CROSS;
		if (!paused)
			cam_rot.vy += 2;

		ClearOTagR(f->ot, OT_LENGTH);

		DrawContext ctx = {
			.ot        = f->ot,
			.ot_length = OT_LENGTH,
			.next_prim = (uint32_t *) f->prims,
			.prim_end  = (uint32_t *) (f->prims + PRIM_BYTES),
			.light     = { -2365, -2365, -2365, 0 },   /* from above, front left */
		};
		RotMatrix(&cam_rot, &ctx.camera);
		ctx.camera.t[0] = 0;
		ctx.camera.t[1] = 520;
		ctx.camera.t[2] = cam_dist;

		t_start = VSync(1);
		ring_polys = ring_draw(&ctx);
		t_ring = VSync(1);
		if (!paused)
			fighter_update(&fighters[0], &fighters[1]);
		fighter_draw(&fighters[0], &ctx);
		t_a = VSync(1);
		if (!paused)
			fighter_update(&fighters[1], &fighters[0]);
		fighter_draw(&fighters[1], &ctx);
		t_b = cpu_lines = VSync(1);

		/* Debug text, from the last frame's measurements, sorted in front of
		 * the scene (FntFlush would wait for the GPU to finish first). */
		static char text[256];
		sprintf(text,
			"BUDGET 2X%d (%dQ+%dT)\n"
			"DRAWN %d + RING %d   FPS %d\n"
			"CPU %d  GPU DONE %d / %d LINES\n"
			"RING %d  F1 %d  F2 %d",
			per_fighter, quads, tris, drawn, ring_polys, fps,
			cpu_lines, gpu_lines, FRAME_LINES, t_ring - t_start, t_a - t_ring, t_b - t_a);
		ctx.next_prim = (uint32_t *) FntSort(&f->ot[0], ctx.next_prim, 8, 8, text);

		DrawSync(0);
		gpu_lines = VSync(1);
		VSync(0);
		PutDispEnv(&f->disp);
		PutDrawEnv(&f->draw);
		DrawOTag(&f->ot[OT_LENGTH - 1]);
		drawn = ctx.drawn;

		frames_this_second++;
		int now = VSync(-1);
		if (now - last_second >= 60) {
			fps = frames_this_second * 60 / (now - last_second);
			frames_this_second = 0;
			last_second = now;
		}


		cur ^= 1;
	}
	return 0;
}
