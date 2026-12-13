/*
 * VF2-for-PS1: polygon-budget benchmark.
 *
 * Two original stand-in fighters (fighter.c), each with the arcade fighters'
 * near-detail polygon count and share of textured polygons, on a flat-shaded ring, at 320x240. The screen
 * shows what the frame costs: polygons drawn, frame rate, and how far into the
 * frame (in scanlines, 263 per NTSC frame) the CPU and the GPU finish.
 *
 * The fighters play their own keyframed moves (fighter.c) in a loop.
 *
 * The camera is a side-on fighting-game view that follows the fighters; a
 * fighting-game HUD (energy bars, clock, rounds) is drawn over it.
 *
 * Player 1: Circle switches the scenery between 3D and a 2D panorama,
 * Triangle switches to an orbiting camera (benchmark / debug: d-pad
 * left/right orbits, up/down zooms), Select shows or hides the timings, Cross
 * pauses the fighters.
 */

#include <stdint.h>
#include <psxapi.h>
#include <psxgpu.h>
#include <psxpad.h>
#include <psxgte.h>
#include <inline_c.h>
#include <hwregs_c.h>
#include "fighter.h"
#include "stage.h"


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
#define RING_CELLS 12
#define RING_HALF  5000   /* a 10 m ring: about five body lengths across */
#define RING_VERTS ((RING_CELLS + 1) * (RING_CELLS + 1))
static SVECTOR  ring_verts[RING_VERTS];
/* Its screen positions and depths in the 1 KB scratchpad (the fighters reuse it later). */
#define ring_sxy ((uint32_t *) 0x1f800000)
#define ring_sz  ((int16_t *) (0x1f800000 + 4 * RING_VERTS))
_Static_assert(RING_VERTS * 6 <= 1024, "the ring's vertices must fit the scratchpad");

static void video_init(void) {
	ResetGraph(0);
	for (int i = 0; i < 2; i++) {
		SetDefDrawEnv(&frames[i].draw, 0, i ? 0 : SCREEN_H, SCREEN_W, SCREEN_H);
		SetDefDispEnv(&frames[i].disp, 0, i ? SCREEN_H : 0, SCREEN_W, SCREEN_H);
		setRGB0(&frames[i].draw, 44, 60, 88);
		frames[i].draw.isbg = 1;   /* cleared; the sky covers the top */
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
			int depth = ((ring_sz[a] + ring_sz[b] + ring_sz[c] + ring_sz[d]) >> 5) + 16;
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

/* ---- HUD: an original design (energy bars, clock, rounds) ---------------- */

/* A plain rectangle (TILE), opaque or half see-through, sorted into ot[slot]. */
static uint32_t *hud_rect(uint32_t *prim, uint32_t *ot, int x, int y, int w, int h,
	int r, int g, int b, int translucent) {
	prim[0] = (3u << 24) | (ot[0] & 0x00ffffff);
	prim[1] = (translucent ? 0x62000000u : 0x60000000u) | (uint32_t) r | (uint32_t) g << 8 | (uint32_t) b << 16;
	prim[2] = (uint32_t) (y & 0xffff) << 16 | (uint32_t) (x & 0xffff);
	prim[3] = (uint32_t) h << 16 | (uint32_t) w;
	ot[0] = (uint32_t) prim & 0x00ffffff;
	return prim + 4;
}

/* A seven-segment digit, 14 x 24 pixels. */
static uint32_t *hud_digit(uint32_t *prim, uint32_t *ot, int x, int y, int d, int r, int g, int b) {
	static const uint8_t seg[10] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
	const int w = 14, h = 24, t = 3, m = h / 2;
	uint8_t s = seg[d % 10];
	if (s & 0x01) prim = hud_rect(prim, ot, x, y, w, t, r, g, b, 0);               /* a: top */
	if (s & 0x02) prim = hud_rect(prim, ot, x + w - t, y, t, m, r, g, b, 0);       /* b */
	if (s & 0x04) prim = hud_rect(prim, ot, x + w - t, y + m, t, h - m, r, g, b, 0); /* c */
	if (s & 0x08) prim = hud_rect(prim, ot, x, y + h - t, w, t, r, g, b, 0);       /* d: bottom */
	if (s & 0x10) prim = hud_rect(prim, ot, x, y + m, t, h - m, r, g, b, 0);       /* e */
	if (s & 0x20) prim = hud_rect(prim, ot, x, y, t, m, r, g, b, 0);               /* f */
	if (s & 0x40) prim = hud_rect(prim, ot, x, y + m - 1, w, t, r, g, b, 0);       /* g: middle */
	return prim;
}

#define ENERGY_MAX 200
#define BAR_W      124

/* One side's energy bar; it drains from the centre outwards, as is usual. */
static uint32_t *hud_bar(uint32_t *prim, uint32_t *ot, int left, int energy) {
	int x = left ? 12 : SCREEN_W - 12 - BAR_W, y = 14;
	int fill = BAR_W * energy / ENERGY_MAX;
	int fx = left ? x + BAR_W - fill : x;
	/* Primitives in one OT slot are drawn last-added first: fill, then frame. */
	if (fill > 0) {
		int low = energy < ENERGY_MAX / 4;
		prim = hud_rect(prim, ot, fx, y + 2, fill, 3, low ? 255 : 255, low ? 120 : 236, low ? 90 : 150, 0);
		prim = hud_rect(prim, ot, fx, y, fill, 10, low ? 220 : 240, low ? 40 : 170, low ? 30 : 20, 0);
	}
	prim = hud_rect(prim, ot, x - 2, y - 2, BAR_W + 4, 14, 230, 230, 230, 0);
	prim = hud_rect(prim, ot, x - 1, y - 1, BAR_W + 2, 12, 20, 20, 28, 0);
	return prim;
}

/* A minimal text builder for the timings overlay: sprintf costs a frame's worth
 * of scanlines on this CPU, and would make the frame it runs in miss 60 fps. */
static char *put_str(char *p, const char *s) {
	while (*s)
		*p++ = *s++;
	return p;
}

static char *put_int(char *p, int v) {
	char digits[12];
	int n = 0;
	if (v < 0) {
		*p++ = '-';
		v = -v;
	}
	do {
		digits[n++] = (char) ('0' + v % 10);
		v /= 10;
	} while (v && n < 11);
	while (n)
		*p++ = digits[--n];
	return p;
}

int main(int argc, const char **argv) {
	(void) argc;
	(void) argv;

	video_init();
	pads_init();
	TIMER_CTRL(2) = 0x0200;   /* timer 2: free-running at the system clock / 8 (profiling) */
	ring_init();

	int quads, tris;
	int per_fighter = fighter_mesh_init(&quads, &tris);
	int stage_polys = stage_init(576, 482);
	stage_panorama_init(640, 483);

	/* Each faces the other: the model's front is -Z. */
	static Fighter fighters[2];
	fighter_init(&fighters[0], -1200, -1024, 210, 75, 60, 0, 320, 480);
	fighter_init(&fighters[1],  1200,  1024, 60, 110, 215, 8, 448, 481);

	/* Cameras: the fight's side view (following the fighters), or an orbit. */
	int orbit = 0, show_stats = 1, paused = 0;
#ifdef START_IN_3D
	int panorama = 0;
#else
	int panorama = 1;   /* Circle switches to the 3D stage */
#endif
	int focal = 700;
	uint16_t btn_was = 0;
	int orbit_angle = 300, orbit_dist = 9000;
	int cam_x = 0, cam_dist = 12000;

	/* Round state. */
	int round = 1, round_frames = 0, clock = 99 * 60, wins[2] = { 0, 0 };
	int hits_at_start[2] = { 0, 0 };

	/* Frame-rate and timing statistics. */
	int fps = 0, frames_this_second = 0, last_second = VSync(-1);
	int cpu_lines = 0, gpu_lines = 0, drawn = 0, ring_polys = 0;
	int t_start = 0, t_ring = 0, t_a = 0, t_b = 0;   /* scanlines since the last VSync() */
	int t_stage = 0, stage_drawn = 0;
	int frame_cpu = 0;

	for (;;) {
		Frame *f = &frames[cur];
		uint16_t btn = pad_buttons(0), pressed = btn & ~btn_was;
		btn_was = btn;

		if (pressed & PAD_TRIANGLE) orbit ^= 1;
		if (pressed & PAD_CIRCLE)   panorama ^= 1;
		if (pressed & PAD_SELECT)   show_stats ^= 1;
		if (pressed & PAD_CROSS)    paused ^= 1;
		if (orbit) {
			if (btn & PAD_LEFT)  orbit_angle -= 24;
			if (btn & PAD_RIGHT) orbit_angle += 24;
			if ((btn & PAD_UP)   && orbit_dist > 3000) orbit_dist -= 80;
			if ((btn & PAD_DOWN) && orbit_dist < 16000) orbit_dist += 80;
			if (!paused)
				orbit_angle += 2;
		}

		ClearOTagR(f->ot, OT_LENGTH);

		DrawContext ctx = {
			.ot        = f->ot,
			.ot_length = OT_LENGTH,
			.next_prim = (uint32_t *) f->prims,
			.prim_end  = (uint32_t *) (f->prims + PRIM_BYTES),
			.light     = { -2365, -2365, -2365, 0 },   /* from above, front left */
		};

		/* The camera looks at a target from a distance: T = R * -target + (0, 0, dist). */
		VECTOR  target;
		SVECTOR rot;
		int     dist;
		if (orbit) {
			target = (VECTOR) { 0, -900, 0 };
			rot    = (SVECTOR) { 180, (int16_t) orbit_angle, 0, 0 };
			dist   = orbit_dist;
			focal  = 400;
		} else {
			/* Side-on, a little above, centred between the fighters and backing
			 * off as they part; eased so it doesn't jerk. A long lens (narrow
			 * view, the camera far back) keeps the perspective flat, as a
			 * telephoto would: about 26 degrees across. */
			int mid = (fighters[0].pos.vx + fighters[1].pos.vx) / 2;
			int gap = fighters[1].pos.vx - fighters[0].pos.vx;
			if (gap < 0) gap = -gap;
			int want = 9500 + gap;
			cam_x    += (mid - cam_x) / 8;
			cam_dist += (want - cam_dist) / 16;
			target = (VECTOR) { cam_x, -930, 0 };
			rot    = (SVECTOR) { 60, 0, 0, 0 };
			dist   = cam_dist;
			focal  = 700;
		}
		gte_SetGeomScreen(focal);
		RotMatrix(&rot, &ctx.camera);
		for (int i = 0; i < 3; i++)
			ctx.camera.t[i] = -((ctx.camera.m[i][0] * target.vx + ctx.camera.m[i][1] * target.vy +
				ctx.camera.m[i][2] * target.vz) >> 12) + (i == 2 ? dist : 0);
		/* The camera's position in the world: -R^T t (for culling what faces away). */
		ctx.eye.vx = -((ctx.camera.m[0][0] * ctx.camera.t[0] + ctx.camera.m[1][0] * ctx.camera.t[1] + ctx.camera.m[2][0] * ctx.camera.t[2]) >> 12);
		ctx.eye.vy = -((ctx.camera.m[0][1] * ctx.camera.t[0] + ctx.camera.m[1][1] * ctx.camera.t[1] + ctx.camera.m[2][1] * ctx.camera.t[2]) >> 12);
		ctx.eye.vz = -((ctx.camera.m[0][2] * ctx.camera.t[0] + ctx.camera.m[1][2] * ctx.camera.t[1] + ctx.camera.m[2][2] * ctx.camera.t[2]) >> 12);

		t_start = VSync(1);
		ring_polys = ring_draw(&ctx);
		t_ring = VSync(1);
		stage_drawn = stage_draw(&ctx, panorama);
		t_stage = VSync(1);
		if (!paused)
			fighter_update(&fighters[0], &fighters[1]);
		fighter_draw(&fighters[0], &ctx);
		t_a = VSync(1);
		if (!paused)
			fighter_update(&fighters[1], &fighters[0]);
		fighter_draw(&fighters[1], &ctx);
		t_b = cpu_lines = VSync(1);

		/* Round: the clock runs down; a round ends at 0 or when an energy bar
		 * empties, and the one with more energy left wins it. */
		int energy[2];
		for (int i = 0; i < 2; i++) {
			energy[i] = ENERGY_MAX - (fighters[i].hits - hits_at_start[i]) * 22;
			if (energy[i] < 0)
				energy[i] = 0;
		}
		if (!paused) {
			round_frames++;
			if (clock > 0)
				clock--;
			if (clock == 0 || energy[0] == 0 || energy[1] == 0) {
				int winner = energy[0] >= energy[1] ? 0 : 1;
				if (++wins[winner] > 2)
					wins[0] = wins[1] = 0;
				round++;
				round_frames = 0;
				clock = 99 * 60;
				hits_at_start[0] = fighters[0].hits;
				hits_at_start[1] = fighters[1].hits;
			}
		}

		/* HUD, in front of everything (OT slot 0). */
		uint32_t *prim = ctx.next_prim;
		prim = hud_bar(prim, f->ot, 1, energy[0]);
		prim = hud_bar(prim, f->ot, 0, energy[1]);
		int secs = (clock + 59) / 60;
		prim = hud_digit(prim, f->ot, SCREEN_W / 2 - 16, 8, secs / 10, 255, 240, 200);
		prim = hud_digit(prim, f->ot, SCREEN_W / 2 + 2, 8, secs % 10, 255, 240, 200);
		prim = hud_rect(prim, f->ot, SCREEN_W / 2 - 21, 5, 42, 30, 10, 10, 20, 1);
		for (int i = 0; i < 2; i++)   /* rounds won: two lamps a side */
			for (int k = 0; k < 2; k++) {
				int x = i == 0 ? 12 + BAR_W - 12 - k * 12 : SCREEN_W - 12 - BAR_W + 4 + k * 12;
				int lit = wins[i] > k;
				prim = hud_rect(prim, f->ot, x, 29, 8, 6, lit ? 255 : 60, lit ? 210 : 60, lit ? 60 : 70, 0);
			}
		ctx.next_prim = prim;

		static char text[32];
		ctx.next_prim = (uint32_t *) FntSort(&f->ot[0], ctx.next_prim, 12, 29, "P1");
		ctx.next_prim = (uint32_t *) FntSort(&f->ot[0], ctx.next_prim, SCREEN_W - 28, 29, "P2");
		if (round_frames < 90) {
			*put_int(put_str(text, "ROUND "), round) = 0;
			ctx.next_prim = (uint32_t *) FntSort(&f->ot[0], ctx.next_prim, SCREEN_W / 2 - 28, 96, text);
		}

		/* The horizon: where a direction straight ahead, at infinity, lands:
		 * the screen's centre plus focal x (rotation's row 2 / row 3, z column). */
		int horizon = SCREEN_H / 2 + focal * ctx.camera.m[1][2] / ctx.camera.m[2][2];
		if (panorama)
			stage_drawn += stage_panorama(&ctx, orbit ? orbit_angle : 0, cam_x, focal, horizon, SCREEN_W);
		/* Haze below the horizon: down to the arena wall (3D), or to the ground
		 * beyond the ring (panorama). */
		stage_sky(&ctx, SCREEN_W, horizon, panorama ? 64 : 40);

		/* Timings (FntSort: FntFlush would wait for the GPU to finish first).
		 * The text is built twice a second and sorted every frame; the
		 * fighters' profile is averaged over that time. */
		static char stats[320];
		static int stats_frames;
		if (show_stats) {
			if (++stats_frames >= 30) {
				const int n = stats_frames * 2146 / 8;   /* ticks per scanline, per frame */
				char *p = stats;
				p = put_str(p, "2X"); p = put_int(p, per_fighter);
				p = put_str(p, panorama ? " + PANO " : " + 3D "); p = put_int(p, stage_drawn + ring_polys);
				p = put_str(p, "/"); p = put_int(p, stage_polys + RING_CELLS * RING_CELLS);
				p = put_str(p, orbit ? " ORBIT FPS " : " FIGHT FPS "); p = put_int(p, fps);
				p = put_str(p, "\nCPU "); p = put_int(p, cpu_lines);
				p = put_str(p, " (RING "); p = put_int(p, t_ring - t_start);
				p = put_str(p, " STG "); p = put_int(p, t_stage - t_ring);
				p = put_str(p, " F1 "); p = put_int(p, t_a - t_stage);
				p = put_str(p, " F2 "); p = put_int(p, t_b - t_a);
				p = put_str(p, ")\nFRAME CPU "); p = put_int(p, frame_cpu);
				p = put_str(p, "  GPU DONE "); p = put_int(p, gpu_lines);
				p = put_str(p, " / "); p = put_int(p, FRAME_LINES);
				p = put_str(p, "\nFTRS: ANIM "); p = put_int(p, (int) (fighter_profile.update / n));
				p = put_str(p, " MTX "); p = put_int(p, (int) (fighter_profile.matrix / n));
				p = put_str(p, " XFORM "); p = put_int(p, (int) (fighter_profile.transform / n));
				p = put_str(p, " FACES "); p = put_int(p, (int) (fighter_profile.faces / n));
				*p = 0;
				fighter_profile = (FighterProfile) { 0 };
				stats_frames = 0;
			}
			ctx.next_prim = (uint32_t *) FntSort(&f->ot[0], ctx.next_prim, 8, SCREEN_H - 38, stats);
		}
		frame_cpu = VSync(1);   /* the whole frame's CPU work, overlay included */

		DrawSync(0);
		gpu_lines = VSync(1);
		VSync(0);
		PutDispEnv(&f->disp);
		/* The fight camera's view is covered by sky, haze, scenery and ring: no
		 * clearing (a full-screen fill saved). The orbit can look anywhere. */
		f->draw.isbg = orbit;
		PutDrawEnv(&f->draw);
		DrawOTag(&f->ot[OT_LENGTH - 1]);
		drawn = ctx.drawn;
		(void) drawn;
		(void) ring_polys;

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
