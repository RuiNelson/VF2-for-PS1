#include <stddef.h>
#include <psxgpu.h>
#include <inline_c.h>
#include "stage.h"

#define MAX_SV   1900
#define MAX_SF   1200
#define MAX_OBJ  200
#define MAX_OBJ_VERTS 64   /* the largest grid's vertices (scratchpad: 7 bytes each) */

/* Ground level around the ring: the ring is a platform, its top at y = 0. */
#define GROUND   300
#define RING     5000

typedef struct {
	uint16_t v[4];
	uint32_t colour;     /* the GPU's command and colour word, lit when built */
	uint32_t uv01, uv23; /* texture coordinates (textured faces), CLUT and page added when drawn */
} StageFace;

/* An object: one flat grid (a wall, a side of a block, a slab of ground):
 * a range of vertices and faces, its plane and a bounding sphere. Skipped
 * whole, before any vertex is transformed, when the camera is behind its
 * plane or the sphere is out of view. */
typedef struct {
	uint16_t v0, v1, f0, f1;
	SVECTOR  centre;
	int      radius;
	int      px, py, pz;      /* a point on its plane */
	int16_t  nx, ny, nz;      /* its outward normal (4096 = 1.0) */
} StageObject;

static SVECTOR     verts[MAX_SV];
static StageFace   faces[MAX_SF];
static StageObject objects[MAX_OBJ];
static int         n_verts, n_faces, n_objects;
static uint32_t    clut_word, tpage_word;
static int         n_near;   /* the groups near the ring: drawn in both modes */

/* Groups of objects (a block's five sides; otherwise one object each), with a
 * bounding sphere tested once for all of them. */
typedef struct {
	uint16_t o0, o1;
	SVECTOR  centre;
	int      radius;
} StageGroup;
static StageGroup groups[MAX_OBJ];
static int        n_groups, group_open = -1;

static void sphere_of(int v0, int v1, SVECTOR *centre, int *radius) {
	int lo[3] = { 99999, 99999, 99999 }, hi[3] = { -99999, -99999, -99999 };
	for (int i = v0; i < v1; i++) {
		int c[3] = { verts[i].vx, verts[i].vy, verts[i].vz };
		for (int k = 0; k < 3; k++) {
			if (c[k] < lo[k]) lo[k] = c[k];
			if (c[k] > hi[k]) hi[k] = c[k];
		}
	}
	*centre = (SVECTOR) { (int16_t) ((lo[0] + hi[0]) / 2), (int16_t) ((lo[1] + hi[1]) / 2),
		(int16_t) ((lo[2] + hi[2]) / 2), 0 };
	int dx = (hi[0] - lo[0]) / 2, dy = (hi[1] - lo[1]) / 2, dz = (hi[2] - lo[2]) / 2;
	*radius = SquareRoot0(dx * dx + dy * dy + dz * dz) + 1;
}

static void begin_group(void) {
	group_open = n_groups;
	groups[n_groups].o0 = (uint16_t) n_objects;
}

static void end_group(void) {
	StageGroup *g = &groups[n_groups++];
	g->o1 = (uint16_t) n_objects;
	sphere_of(objects[g->o0].v0, objects[g->o1 - 1].v1, &g->centre, &g->radius);
	group_open = -1;
}

/* The light, as the fighters' (towards the scene, 4096 = 1.0). */
static const int LIGHT[3] = { -2365, -2365, -2365 };

static void begin_object(void) {
	objects[n_objects].v0 = (uint16_t) n_verts;
	objects[n_objects].f0 = (uint16_t) n_faces;
}

static void end_object(void) {
	StageObject *o = &objects[n_objects++];
	o->v1 = (uint16_t) n_verts;
	o->f1 = (uint16_t) n_faces;
	sphere_of(o->v0, o->v1, &o->centre, &o->radius);
	if (group_open < 0) {   /* on its own: a group of one */
		groups[n_groups].o0 = (uint16_t) (n_objects - 1);
		groups[n_groups].o1 = (uint16_t) n_objects;
		groups[n_groups].centre = o->centre;
		groups[n_groups].radius = o->radius;
		n_groups++;
	}
}

/* Texture tiles in the stage's page (64 x 64 texels each). */
enum { T_NONE = -1, T_STONE = 0, T_STONE2 = 1, T_WINDOWS = 2, T_WINDOWS2 = 3 };

/*
 * A flat grid of nu x nv quads from corner o along u and v (whole lengths),
 * facing n_out (outward, roughly unit, 4096 = 1.0). Lit once, here.
 */
static void add_grid(const int o[3], const int u[3], const int v[3], int nu, int nv,
	const int n_out[3], int r, int g, int b, int tile) {
	/* Visible faces have (b - a) x (c - a) pointing into the solid, the same
	 * winding as the fighters': swap u and v if the cross points outwards. */
	int cx = u[1] * v[2] / 64 - u[2] * v[1] / 64;
	int cy = u[2] * v[0] / 64 - u[0] * v[2] / 64;
	int cz = u[0] * v[1] / 64 - u[1] * v[0] / 64;
	const int *U = u, *V = v;
	if (cx / 64 * n_out[0] + cy / 64 * n_out[1] + cz / 64 * n_out[2] > 0) {
		U = v; V = u;
		int t = nu; nu = nv; nv = t;
	}

	begin_object();
	StageObject *ob = &objects[n_objects];
	ob->px = o[0]; ob->py = o[1]; ob->pz = o[2];
	ob->nx = (int16_t) n_out[0]; ob->ny = (int16_t) n_out[1]; ob->nz = (int16_t) n_out[2];

	int base = n_verts;
	for (int j = 0; j <= nv; j++)
		for (int i = 0; i <= nu; i++)
			verts[n_verts++] = (SVECTOR) {
				(int16_t) (o[0] + U[0] * i / nu + V[0] * j / nv),
				(int16_t) (o[1] + U[1] * i / nu + V[1] * j / nv),
				(int16_t) (o[2] + U[2] * i / nu + V[2] * j / nv), 0 };

	/* Flat lighting as on the fighters: lit when the inward normal meets the light. */
	int dot = -(n_out[0] * LIGHT[0] + n_out[1] * LIGHT[1] + n_out[2] * LIGHT[2]) >> 12;
	int lum = 70 + (dot > 0 ? dot * 150 / 4096 : 0);
	uint32_t rgb = (uint32_t) (r * lum >> 8) | (uint32_t) (g * lum >> 8) << 8 | (uint32_t) (b * lum >> 8) << 16;

	for (int j = 0; j < nv; j++) {
		for (int i = 0; i < nu; i++) {
			StageFace *f = &faces[n_faces++];
			int a = base + j * (nu + 1) + i;
			f->v[0] = (uint16_t) a;
			f->v[1] = (uint16_t) (a + 1);
			f->v[2] = (uint16_t) (a + nu + 1);
			f->v[3] = (uint16_t) (a + nu + 2);
			if (tile == T_NONE) {
				f->colour = 0x28000000u | rgb;
				f->uv01 = f->uv23 = 0;
			} else {
				int tu = (tile & 1) * 64, tv = (tile >> 1) * 64;
				uint32_t u0 = (uint32_t) tu, u1 = (uint32_t) (tu + 63);
				uint32_t v0 = (uint32_t) tv, v1 = (uint32_t) (tv + 63);
				f->colour = 0x2c000000u | rgb;
				f->uv01 = (u0 | v0 << 8) | (u1 | v0 << 8) << 16;
				f->uv23 = (u0 | v1 << 8) | (u1 | v1 << 8) << 16;
			}
		}
	}
	end_object();
}

/* A box standing on y = top + height, its four sides and its top. */
static void add_box(int x0, int z0, int x1, int z1, int top, int bottom, int rows,
	int r, int g, int b, int tile) {
	const int sx = x1 - x0, sz_ = z1 - z0, h = bottom - top;
	int cols_x = sx / 1500 + 1, cols_z = sz_ / 1500 + 1;
	begin_group();
	add_grid((int[]) { x0, top, z0 }, (int[]) { sx, 0, 0 }, (int[]) { 0, h, 0 }, cols_x, rows, (int[]) { 0, 0, -4096 }, r, g, b, tile);
	add_grid((int[]) { x0, top, z1 }, (int[]) { sx, 0, 0 }, (int[]) { 0, h, 0 }, cols_x, rows, (int[]) { 0, 0, 4096 }, r, g, b, tile);
	add_grid((int[]) { x0, top, z0 }, (int[]) { 0, 0, sz_ }, (int[]) { 0, h, 0 }, cols_z, rows, (int[]) { -4096, 0, 0 }, r, g, b, tile);
	add_grid((int[]) { x1, top, z0 }, (int[]) { 0, 0, sz_ }, (int[]) { 0, h, 0 }, cols_z, rows, (int[]) { 4096, 0, 0 }, r, g, b, tile);
	add_grid((int[]) { x0, top, z0 }, (int[]) { sx, 0, 0 }, (int[]) { 0, 0, sz_ }, 1, 1, (int[]) { 0, -4096, 0 }, r - 30, g - 30, b - 30, T_NONE);
	end_group();
}

/* ---- Texture: generated stone and windows --------------------------------- */

static inline uint16_t bgr15(int r, int g, int b) {
	uint16_t c = (uint16_t) ((r >> 3) | (g >> 3) << 5 | (b >> 3) << 10);
	return c ? c : 0x0421;
}

static inline int noise(int x, int y) {
	uint32_t h = (uint32_t) (x * 374761393 + y * 668265263);
	h = (h ^ (h >> 13)) * 1274126177u;
	return (int) (h >> 28);
}

/* Palette: 0 mortar, 1-6 stone, 7-9 concrete, 10-11 dark windows, 12-13 lit, 14-15 trim. */
static int stage_texel(int x, int y) {
	int tile = (x >> 6) + ((y >> 6) << 1), tx = x & 63, ty = y & 63;
	switch (tile) {
	case T_STONE: case T_STONE2: {
		/* Courses of stone blocks, offset every other course. */
		int course = ty / 16, off = (course & 1) * 12 + (tile == T_STONE2) * 6;
		if ((ty & 15) == 0 || ((tx + off) % 24) == 0)
			return 0;
		int shade = ((tx + off) / 24 * 5 + course * 3) % 4;
		return 1 + shade + (noise(x, y) > 12);
	}
	case T_WINDOWS: case T_WINDOWS2: {
		/* A building's face: floors of windows, some lit. */
		int wx = tx % 16, wy = ty % 16;
		if (wx < 3 || wx > 12 || wy < 4 || wy > 12)
			return 7 + (noise(x >> 2, y >> 2) > 12);
		int lit = noise(tx / 16 + tile * 7, ty / 16) > 9;
		return lit ? 12 + (wy > 8) : 10 + (wy > 8);
	}
	default:
		return 14;
	}
}

static void upload_texture(int vram_x, int clut_y) {
	static uint32_t page[256 * 128 / 8];   /* only the top half of the page is used */
	uint16_t clut[16];

	clut[0] = bgr15(40, 34, 30);
	for (int i = 1; i <= 6; i++)
		clut[i] = bgr15(110 + i * 16, 100 + i * 14, 88 + i * 12);
	clut[7]  = bgr15(96, 92, 100);  clut[8]  = bgr15(112, 108, 116); clut[9] = bgr15(80, 76, 84);
	clut[10] = bgr15(30, 36, 60);   clut[11] = bgr15(22, 26, 46);
	clut[12] = bgr15(250, 210, 120); clut[13] = bgr15(220, 170, 90);
	clut[14] = bgr15(60, 56, 52);   clut[15] = bgr15(140, 130, 120);

	RECT cr = { 0, (int16_t) clut_y, 16, 1 };
	LoadImage(&cr, (const uint32_t *) clut);
	DrawSync(0);

	for (int y = 0; y < 128; y++)
		for (int x = 0; x < 256; x += 8) {
			uint32_t w = 0;
			for (int k = 0; k < 8; k++)
				w |= (uint32_t) stage_texel(x + k, y) << (4 * k);
			page[(y * 256 + x) / 8] = w;
		}
	RECT pr = { (int16_t) vram_x, 0, 64, 128 };
	LoadImage(&pr, page);
	DrawSync(0);

	clut_word  = (uint32_t) getClut(0, clut_y) << 16;
	tpage_word = (uint32_t) getTPage(0, 0, vram_x, 0) << 16;
}

/* ---- Building the stage ------------------------------------------------- */

int stage_init(int vram_x, int clut_y) {
	n_verts = n_faces = n_objects = n_groups = 0;
	upload_texture(vram_x, clut_y);

	/* The ring's platform: its four sides, from its top (y = 0) down to the ground. */
	const int side_n[4][3] = { { 0, 0, -4096 }, { 0, 0, 4096 }, { -4096, 0, 0 }, { 4096, 0, 0 } };
	add_grid((int[]) { -RING, 0, -RING }, (int[]) { 2 * RING, 0, 0 }, (int[]) { 0, GROUND, 0 }, 16, 1, side_n[0], 150, 120, 100, T_STONE2);
	add_grid((int[]) { -RING, 0,  RING }, (int[]) { 2 * RING, 0, 0 }, (int[]) { 0, GROUND, 0 }, 16, 1, side_n[1], 150, 120, 100, T_STONE2);
	add_grid((int[]) { -RING, 0, -RING }, (int[]) { 0, 0, 2 * RING }, (int[]) { 0, GROUND, 0 }, 16, 1, side_n[2], 150, 120, 100, T_STONE2);
	add_grid((int[]) {  RING, 0, -RING }, (int[]) { 0, 0, 2 * RING }, (int[]) { 0, GROUND, 0 }, 16, 1, side_n[3], 150, 120, 100, T_STONE2);

	/* The arena's ground, around the platform: four slabs, each a grid. */
	const int G = 15000;
	/* (No slab on the camera's side of the ring: from the fight camera the ring
	 * hides it, or it's behind the camera.) */
	add_grid((int[]) { -G, GROUND, RING }, (int[]) { 2 * G, 0, 0 }, (int[]) { 0, 0, G - RING }, 6, 2, (int[]) { 0, -4096, 0 }, 120, 100, 80, T_NONE);
	add_grid((int[]) { -G, GROUND, -RING }, (int[]) { G - RING, 0, 0 }, (int[]) { 0, 0, 2 * RING }, 2, 2, (int[]) { 0, -4096, 0 }, 112, 94, 76, T_NONE);
	add_grid((int[]) { RING, GROUND, -RING }, (int[]) { G - RING, 0, 0 }, (int[]) { 0, 0, 2 * RING }, 2, 2, (int[]) { 0, -4096, 0 }, 112, 94, 76, T_NONE);

	n_near = n_groups;

	/* Four stone pillars at the ring's corners. */
	for (int i = 0; i < 4; i++) {
		int x = (i & 1) ? RING + 400 : -RING - 900, z = (i & 2) ? RING + 400 : -RING - 900;
		add_box(x, z, x + 500, z + 500, GROUND - 3200, GROUND, 4, 160, 140, 120, T_STONE);
	}

	/* The arena wall, all round, facing in. */
	const int W = G, top = GROUND - 1800;   /* low: a long lens magnifies the background */
	add_grid((int[]) { -W, top, -W }, (int[]) { 2 * W, 0, 0 }, (int[]) { 0, 1800, 0 }, 10, 2, (int[]) { 0, 0, 4096 }, 150, 130, 110, T_STONE);
	add_grid((int[]) { -W, top, W }, (int[]) { 2 * W, 0, 0 }, (int[]) { 0, 1800, 0 }, 10, 2, (int[]) { 0, 0, -4096 }, 150, 130, 110, T_STONE);
	add_grid((int[]) { -W, top, -W }, (int[]) { 0, 0, 2 * W }, (int[]) { 0, 1800, 0 }, 10, 2, (int[]) { 4096, 0, 0 }, 140, 122, 104, T_STONE);
	add_grid((int[]) { W, top, -W }, (int[]) { 0, 0, 2 * W }, (int[]) { 0, 1800, 0 }, 10, 2, (int[]) { -4096, 0, 0 }, 140, 122, 104, T_STONE);

	/* A skyline of blocks beyond the wall, all round. */
	for (int i = 0; i < 28; i++) {
		int a = 4096 * i / 28 + noise(i, 1) * 20;
		int dist = 22000 + noise(i, 2) * 300;
		int cx = icos(a) * dist / 4096, cz = isin(a) * dist / 4096;
		int w = 1600 + noise(i, 3) * 120, d = 1600 + noise(i, 4) * 120;
		int h = 4000 + noise(i, 5) * 420;
		/* Only what shows over the arena wall from the fight camera: below
		 * GROUND - 1500 the wall always hides it, so it isn't built. */
		add_box(cx - w / 2, cz - d / 2, cx + w / 2, cz + d / 2, GROUND - h, GROUND - 1500, 1,
			130 + noise(i, 6) * 2, 128, 140, (i & 1) ? T_WINDOWS : T_WINDOWS2);
	}
	return n_faces;
}

/* ---- Drawing ------------------------------------------------------------- */

int stage_draw(DrawContext *ctx, int near_only) {
	uint32_t *ot = ctx->ot, *prim = ctx->next_prim, *end = ctx->prim_end - 12;
	const int ot_last = ctx->ot_length - 1;
	int drawn = 0;

	gte_SetRotMatrix(&ctx->camera);
	gte_SetTransMatrix(&ctx->camera);

	const int ng = near_only ? n_near : n_groups;
	for (int gi = 0; gi < ng; gi++) {
		const StageGroup *g = &groups[gi];

		/* Skip groups whose bounding sphere is behind the camera or off the
		 * sides of the view (the projection's centre is the screen's). */
		uint32_t c_xy;
		int16_t  c_z;
		gte_ldv0(&g->centre);
		gte_rtps();
		gte_stsxy(&c_xy);
		gte_stsz(&c_z);
		int r = g->radius;
		if (c_z + r < 100)
			continue;
		if (c_z > r) {
			int sx = (int16_t) c_xy, reach = r * 800 / (c_z - r) + 1;   /* (any focal length used) */
			if (sx + reach < 0 || sx - reach > 320)
				continue;
		}

	for (int ob = g->o0; ob < g->o1; ob++) {
		const StageObject *o = &objects[ob];

		/* Skip objects the camera is behind (their plane faces away): none of
		 * their faces could be seen. */
		if ((ctx->eye.vx - o->px) * o->nx + (ctx->eye.vy - o->py) * o->ny + (ctx->eye.vz - o->pz) * o->nz <= 0)
			continue;

		/* The object's vertices into the scratchpad (main RAM has no data
		 * cache), each with a flag: in front of the camera and near enough the
		 * screen for the GPU to draw a polygon reaching it. */
		const SVECTOR *vv = &verts[o->v0];
		const int nv = o->v1 - o->v0;
		uint32_t *const sxy = (uint32_t *) 0x1f800000;
		int16_t  *const sz  = (int16_t *) (0x1f800000 + 4 * MAX_OBJ_VERTS);
		uint8_t  *const ok  = (uint8_t *) (0x1f800000 + 6 * MAX_OBJ_VERTS);
		int i = 0;
		for (; i + 3 <= nv; i += 3) {
			gte_ldv3(&vv[i], &vv[i + 1], &vv[i + 2]);
			gte_rtpt();
			gte_stsxy3(&sxy[i], &sxy[i + 1], &sxy[i + 2]);
			gte_stsz3(&sz[i], &sz[i + 1], &sz[i + 2]);
		}
		for (; i < nv; i++) {
			gte_ldv0(&vv[i]);
			gte_rtps();
			gte_stsxy(&sxy[i]);
			gte_stsz(&sz[i]);
		}
		for (i = 0; i < nv; i++) {
			const int x = (int16_t) sxy[i], y = (int32_t) sxy[i] >> 16;
			ok[i] = sz[i] >= 64 && x > -600 && x < 900 && y > -300 && y < 500;
		}

		const int base = o->v0;
		for (const StageFace *f = &faces[o->f0], *fe = &faces[o->f1]; f < fe; f++) {
			const int ia = f->v[0] - base, ib = f->v[1] - base, ic = f->v[2] - base, id = f->v[3] - base;
			if (!(ok[ia] & ok[ib] & ok[ic] & ok[id]))
				continue;
			const uint32_t a = sxy[ia], b = sxy[ib], c = sxy[ic], d = sxy[id];

			/* Back-face culling, as the fighters'. */
			const int ax = (int16_t) a, ay = (int32_t) a >> 16;
			if (((int16_t) b - ax) * (((int32_t) c >> 16) - ay) - (((int32_t) b >> 16) - ay) * ((int16_t) c - ax) <= 0)
				continue;
			if (prim >= end)
				goto full;

			int z = (sz[ia] + sz[ib] + sz[ic] + sz[id]) >> 5;
			if (z > ot_last)
				z = ot_last;

			if (f->uv01) {
				prim[0] = (9u << 24) | (ot[z] & 0x00ffffff);
				prim[1] = f->colour;
				prim[2] = a; prim[3] = (f->uv01 & 0xffff) | clut_word;
				prim[4] = b; prim[5] = (f->uv01 >> 16) | tpage_word;
				prim[6] = c; prim[7] = f->uv23 & 0xffff;
				prim[8] = d; prim[9] = f->uv23 >> 16;
				ot[z] = (uint32_t) prim & 0x00ffffff;
				prim += 10;
			} else {
				prim[0] = (5u << 24) | (ot[z] & 0x00ffffff);
				prim[1] = (f->colour & 0x00ffffff) | 0x28000000u;
				prim[2] = a; prim[3] = b; prim[4] = c; prim[5] = d;
				ot[z] = (uint32_t) prim & 0x00ffffff;
				prim += 6;
			}
			drawn++;
		}
	}
	}
full:
	ctx->next_prim = prim;
	return drawn;
}

static uint32_t *gradient(uint32_t *prim, uint32_t *ot, int width, int y0, int y1, uint32_t c0, uint32_t c1) {
	prim[0] = (8u << 24) | (*ot & 0x00ffffff);
	prim[1] = 0x38000000u | c0;
	prim[2] = (uint32_t) y0 << 16;
	prim[3] = c0;
	prim[4] = (uint32_t) y0 << 16 | (uint32_t) width;
	prim[5] = c1;
	prim[6] = (uint32_t) y1 << 16;
	prim[7] = c1;
	prim[8] = (uint32_t) y1 << 16 | (uint32_t) width;
	*ot = (uint32_t) prim & 0x00ffffff;
	return prim + 9;
}

void stage_sky(DrawContext *ctx, int width, int horizon, int haze) {
	uint32_t *ot = &ctx->ot[ctx->ot_length - 1];
	if (horizon < 8)
		horizon = 8;
	if (horizon > 200)
		horizon = 200;

	/* Two gradient quads (POLY_G4), added last to the deepest slot so they're
	 * drawn first: the sky above the horizon, and haze below it down to where
	 * the ground or the arena wall take over. With these, the screen needs no
	 * clearing. */
	const uint32_t top = 0x5a2c3c, low = 0x5090e6, haze_c = 0x6078a0, ground = 0x405870;   /* BGR */
	uint32_t *prim = ctx->next_prim;
	prim = gradient(prim, ot, width, horizon, horizon + haze, haze_c, ground);
	prim = gradient(prim, ot, width, 0, horizon, top, low);
	ctx->next_prim = prim;
}

/* ---- 2D panorama ----------------------------------------------------------- */

/*
 * An original 512 x 128 panorama, 4 bpp, in two texture pages: far mountains,
 * nearer hills, a town's blocks with lit windows, and haze at its foot. Texel 0
 * is see-through, so the sky gradient shows above the skyline. It repeats
 * eight times round the full circle, so with the fight camera's long lens a
 * texel is about a pixel.
 */
#define PANO_W     512
#define PANO_H     128
#define PANO_TURN  (8 * PANO_W)   /* texels for 360 degrees */
#define PANO_TOP   40              /* rows above this are all see-through: not drawn */

static uint32_t pano_clut, pano_tpage[2];

/* A height profile that wraps round the panorama: sums of whole sine waves. */
static int ridge(int x, int base, const int *amp, int n) {
	int h = base;
	for (int k = 0; k < n; k++)
		h += amp[k] * isin(x * 4096 * (k * 2 + 1) / PANO_W + k * 700) / 4096;
	return h;
}

static int pano_texel(int x, int y) {
	static const int far_amp[]  = { 14, 9, 5, 3 };
	static const int near_amp[] = { 6, 5, 3 };
	const int from_bottom = PANO_H - 1 - y;

	if (from_bottom < 8)
		return 12 + (from_bottom > 4) + (from_bottom > 6);   /* haze at the foot */

	/* A town in two stretches of the panorama. */
	int in_town = (x > 60 && x < 190) || (x > 330 && x < 440);
	if (in_town) {
		int block = x / 11, bh = 14 + noise(block, 9) * 2;
		if (from_bottom < bh) {
			int wx = x % 11, wy = from_bottom % 5;
			if (wx > 2 && wx < 9 && wy == 2 && noise(x / 3, from_bottom) > 10)
				return 10 + (noise(x, y) > 12);
			return 7 + (wx == 0) + (from_bottom == bh - 1);
		}
	}
	int near_h = ridge(x, 22, near_amp, 3);
	if (from_bottom < near_h)
		return 4 + (from_bottom > near_h - 3) + (noise(x, y) > 13);
	int far_h = ridge(x, 52, far_amp, 4);
	if (from_bottom < far_h)
		return from_bottom > far_h - 4 ? 3 : 1 + (from_bottom > far_h * 2 / 3);
	return 0;
}

void stage_panorama_init(int vram_x, int clut_y) {
	static uint32_t page[256 * PANO_H / 8];
	uint16_t clut[16];

	clut[0]  = 0x0000;                  /* see-through */
	clut[1]  = bgr15(96, 72, 120);  clut[2]  = bgr15(118, 88, 136); clut[3]  = bgr15(196, 140, 150);
	clut[4]  = bgr15(52, 40, 64);   clut[5]  = bgr15(70, 54, 80);   clut[6]  = bgr15(44, 34, 56);
	clut[7]  = bgr15(36, 30, 46);   clut[8]  = bgr15(26, 22, 34);   clut[9]  = bgr15(60, 50, 70);
	clut[10] = bgr15(250, 200, 110); clut[11] = bgr15(220, 160, 90);
	clut[12] = bgr15(150, 110, 120); clut[13] = bgr15(176, 128, 126); clut[14] = bgr15(200, 146, 128);
	clut[15] = bgr15(255, 255, 255);

	RECT cr = { 0, (int16_t) clut_y, 16, 1 };
	LoadImage(&cr, (const uint32_t *) clut);
	DrawSync(0);

	for (int pg = 0; pg < 2; pg++) {
		for (int y = 0; y < PANO_H; y++)
			for (int x = 0; x < 256; x += 8) {
				uint32_t w = 0;
				for (int k = 0; k < 8; k++)
					w |= (uint32_t) pano_texel(pg * 256 + x + k, y) << (4 * k);
				page[(y * 256 + x) / 8] = w;
			}
		RECT pr = { (int16_t) (vram_x + 64 * pg), 0, 64, PANO_H };
		LoadImage(&pr, page);
		DrawSync(0);
		pano_tpage[pg] = (uint32_t) getTPage(0, 0, vram_x + 64 * pg, 0) << 16;
	}
	pano_clut = (uint32_t) getClut(0, clut_y) << 16;
}

/*
 * Draws the panorama behind everything, its foot on the horizon, scrolled by
 * the camera's heading (yaw, 4096 = 360 degrees) and, a little, by its sideways
 * position (parallax). Its scale follows the lens, so it turns at the same rate
 * as the 3D world: texels per radian = PANO_TURN / 2 pi.
 */
int stage_panorama(DrawContext *ctx, int yaw, int cam_x, int focal, int horizon, int width) {
	uint32_t *ot = &ctx->ot[ctx->ot_length - 1], *prim = ctx->next_prim;
	/* Screen pixels per texel, in 1/256: focal / (PANO_TURN / 2 pi). */
	const int scale = focal * 256 * 6283 / (PANO_TURN * 1000);
	const int col_w = 32 * scale >> 8;                     /* a 32-texel column, on screen */
	const int scroll = (yaw * PANO_TURN / 4096 + cam_x / 64) % PANO_W;
	const int left = (scroll - (width / 2) * 256 / scale + 4 * PANO_W) % PANO_W;   /* texel at x = 0 */
	const int top = horizon + 4 * scale / 256 - ((PANO_H - PANO_TOP) * scale >> 8);
	const int bottom = horizon + 4 * scale / 256;
	int drawn = 0;

	/* Columns aligned to 32 texels, so each lies in one texture page. */
	int first = left & ~31;
	int x = -((left - first) * scale >> 8);
	for (int u = first; x < width; u += 32, x += col_w) {
		int uu = u % PANO_W, pg = uu >> 8, u0 = uu & 255, u1 = u0 + 31;
		prim[0] = (9u << 24) | (*ot & 0x00ffffff);
		prim[1] = 0x2c808080u;   /* textured, the texture's own colours */
		prim[2] = (uint32_t) (top & 0xffff) << 16 | (uint32_t) (x & 0xffff);
		prim[3] = pano_clut | (uint32_t) (u0 | PANO_TOP << 8);
		prim[4] = (uint32_t) (top & 0xffff) << 16 | (uint32_t) ((x + col_w) & 0xffff);
		prim[5] = pano_tpage[pg] | (uint32_t) (u1 | PANO_TOP << 8);
		prim[6] = (uint32_t) (bottom & 0xffff) << 16 | (uint32_t) (x & 0xffff);
		prim[7] = (uint32_t) (u0 | (PANO_H - 1) << 8);
		prim[8] = (uint32_t) (bottom & 0xffff) << 16 | (uint32_t) ((x + col_w) & 0xffff);
		prim[9] = (uint32_t) (u1 | (PANO_H - 1) << 8);
		*ot = (uint32_t) prim & 0x00ffffff;
		prim += 10;
		drawn++;
	}
	ctx->next_prim = prim;
	return drawn;
}
