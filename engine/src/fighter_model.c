#include <stddef.h>
#include <psxgpu.h>
#include <inline_c.h>
#include "fighter_internal.h"
#include "profile.h"
#include "scratch.h"
#include "texgen.h"

/* Where a fighter's time goes (timer 2 ticks), summed until the overlay reads it. */
FighterProfile fighter_profile;

/* Every part is a tapered, slightly bulging tube along its local Y axis,
 * closed at both ends by triangle fans. */
#define SIDES 8

typedef struct {
	int8_t  parent;
	int16_t ox, oy, oz;   /* joint position in the parent's space */
	int16_t length;       /* along local +Y (negative: upwards) */
	int16_t r0, r1;       /* radius at the joint and at the far end */
	int16_t bulge;        /* extra radius at the middle */
	uint8_t rings;        /* segments along the length */
	uint8_t sx, sz;       /* cross-section scale, 16 = round */
} PartDef;

/* Units: millimetres; Y down (negative is up), as on the PS1's screen. */
static const PartDef parts[FIGHTER_PARTS] = {
	/*            parent   ox    oy  oz  length  r0   r1 bulge rings sx  sz */
	[P_HIPS]   = { -1,      0,    0,  0,   160, 150, 160,  10,  8, 16, 11 },
	[P_WAIST]  = { P_HIPS,  0,    0,  0,  -180, 140, 135,   0,  6, 16, 11 },
	[P_CHEST]  = { P_WAIST, 0, -180,  0,  -320, 135, 195,  25, 12, 16, 10 },
	[P_HEAD]   = { P_CHEST, 0, -330,  0,  -235,  40,  30,  62, 12, 14, 16 },
	[P_RUARM]  = { P_CHEST, -235, -285, 0, 300,  72,  58,   8,  7, 16, 16 },
	[P_RFARM]  = { P_RUARM, 0,  300,  0,   270,  58,  46,   6,  7, 16, 16 },
	[P_RHAND]  = { P_RFARM, 0,  270,  0,   160,  40,  31,  10,  5, 16,  9 },
	[P_LUARM]  = { P_CHEST, 235, -285, 0,  300,  72,  58,   8,  7, 16, 16 },
	[P_LFARM]  = { P_LUARM, 0,  300,  0,   270,  58,  46,   6,  7, 16, 16 },
	[P_LHAND]  = { P_LFARM, 0,  270,  0,   160,  40,  31,  10,  5, 16,  9 },
	[P_RTHIGH] = { P_HIPS, -95, 140,  0,   440, 105,  72,  10,  8, 16, 16 },
	[P_RSHIN]  = { P_RTHIGH, 0, 440,  0,   440,  70,  50,  12,  8, 16, 16 },
	[P_RFOOT]  = { P_RSHIN,  0, 440,  0,   250,  52,  40,   5,  6, 16, 10 },
	[P_LTHIGH] = { P_HIPS,  95, 140,  0,   440, 105,  72,  10,  8, 16, 16 },
	[P_LSHIN]  = { P_LTHIGH, 0, 440,  0,   440,  70,  50,  12,  8, 16, 16 },
	[P_LFOOT]  = { P_LSHIN,  0, 440,  0,   250,  52,  40,   5,  6, 16, 10 },
};

#define MAX_VERTS 1200
#define MAX_FACES 1300
#define MAX_PART_VERTS 128

/*
 * A face packed into words, so the per-face loop makes few loads:
 *   w0: vertex indices within the part (8 bits each; the 4th unused by triangles)
 *   w1: normal x, y, z (signed 8 bits, 127 = 1.0), bit 24 quad, bit 25 texture
 *       page, bit 26 textured, bits 28-31 shade
 *   w2: texture coordinates of corners 0 and 1 (u, v bytes), w3: corners 2 and 3
 */
typedef struct {
	uint32_t w0, w1, w2, w3;
} Face;

static SVECTOR verts[MAX_VERTS];
static Face    faces[MAX_FACES];

/*
 * Per part, for lighting and culling whole groups of faces at once. A part's
 * faces are stored side by side: SIDES columns of `rings` quads each (a
 * column's quads all face about the same way), then the two end caps' fans.
 *   side_n: each column's outward normal, across (x, z; 127 = 1.0)
 *   ring_ny: each ring's outward normal's y (the taper and bulge's tilt)
 *   cap_ny: each cap's outward normal's y
 * A face's normal is then about (side_n[s].x, ring_ny[r], side_n[s].z): its
 * light is side_term[s] + ring_term[r], with no multiply per face.
 */
#define MAX_RINGS 12
static int8_t side_nx[FIGHTER_PARTS][SIDES], side_nz[FIGHTER_PARTS][SIDES];
static int8_t ring_ny[FIGHTER_PARTS][MAX_RINGS], cap_ny[FIGHTER_PARTS][2];
/* Each part's texture rows, one per ring edge (v << 8), worked out once. */
static uint32_t part_vrow[FIGHTER_PARTS][MAX_RINGS + 1];
static int     part_vert[FIGHTER_PARTS + 1], part_face[FIGHTER_PARTS + 1];
static int     n_verts, n_faces;

/* The current part's screen positions and depths, and its per-ring light terms,
 * in the scratchpad (see scratch.h). */
#define SCRATCH_SXY  ((uint32_t *) SCRATCHPAD)
#define SCRATCH_SZ   ((uint16_t *) (SCRATCHPAD + 4 * MAX_PART_VERTS))
#define SCRATCH_RING ((int *) (SCRATCHPAD + 6 * MAX_PART_VERTS))
_Static_assert(6 * MAX_PART_VERTS + 4 * MAX_RINGS <= SCRATCHPAD_SIZE, "a part's vertices must fit the scratchpad");

static void add_face(int base, int a, int b, int c, int d, int quad, int page, const uint16_t *uv) {
	const SVECTOR *va = &verts[a], *vb = &verts[b], *vc = &verts[c];
	int ux = vb->vx - va->vx, uy = vb->vy - va->vy, uz = vb->vz - va->vz;
	int wx = vc->vx - va->vx, wy = vc->vy - va->vy, wz = vc->vz - va->vz;
	int nx = uy * wz - uz * wy, ny = uz * wx - ux * wz, nz = ux * wy - uy * wx;

	/* Scale down before squaring to stay within 32 bits. */
	while (nx > 30000 || nx < -30000 || ny > 30000 || ny < -30000 || nz > 30000 || nz < -30000) {
		nx >>= 1; ny >>= 1; nz >>= 1;
	}
	int len = SquareRoot0(nx * nx + ny * ny + nz * nz);
	if (len == 0)
		len = 1;
	nx = nx * 127 / len; ny = ny * 127 / len; nz = nz * 127 / len;

	Face *f = &faces[n_faces++];
	f->w0 = (uint32_t) (a - base) | (uint32_t) (b - base) << 8 |
		(uint32_t) (c - base) << 16 | (uint32_t) (quad ? d - base : 0) << 24;
	f->w1 = (uint32_t) (nx & 0xff) | (uint32_t) (ny & 0xff) << 8 | (uint32_t) (nz & 0xff) << 16 |
		(quad ? 1u << 24 : 0) | (uint32_t) (n_faces * 7 % 16) << 28;
	if (uv) {
		f->w1 |= (uint32_t) page << 25 | 1u << 26;
		f->w2 = uv[0] | (uint32_t) uv[1] << 16;
		f->w3 = uv[2] | (uint32_t) uv[3] << 16;
	} else {
		f->w2 = f->w3 = 0;
	}
}

/* Each part's texture: a 128 x 64 cell, 8 to a 256 x 256 page (parts 0-7 on the
 * first page, 8-15 on the second). Around the tube, 16 texels a side. */
static inline uint16_t part_uv(int p, int s, int r, int rings) {
	int cell = p & 7;
	int u = (cell & 1) * 128 + (s == SIDES ? 127 : s * 16);
	int v = (cell >> 1) * 64 + r * 63 / rings;
	return (uint16_t) (u | v << 8);
}

int fighter_mesh_init(int *quads, int *triangles) {
	int q = 0, t = 0;

	n_verts = n_faces = 0;
	for (int p = 0; p < FIGHTER_PARTS; p++) {
		const PartDef *d = &parts[p];
		const int base = n_verts;

		part_vert[p] = n_verts;
		part_face[p] = n_faces;

		/* Rings of vertices: around (0..4096), then along the length. */
		for (int r = 0; r <= d->rings; r++) {
			int y      = d->length * r / d->rings;
			int radius = d->r0 + (d->r1 - d->r0) * r / d->rings +
				d->bulge * isin(2048 * r / d->rings) / 4096;
			for (int s = 0; s < SIDES; s++) {
				int a = 4096 * s / SIDES;
				SVECTOR *v = &verts[n_verts++];
				v->vx = (int16_t) (icos(a) * radius / 4096 * d->sx / 16);
				v->vy = (int16_t) y;
				v->vz = (int16_t) (isin(a) * radius / 4096 * d->sz / 16);
			}
		}
		const int cap0 = n_verts, cap1 = n_verts + 1;
		verts[n_verts++] = (SVECTOR) { 0, 0, 0, 0 };
		verts[n_verts++] = (SVECTOR) { 0, (int16_t) d->length, 0, 0 };

		/* Upward parts are built the other way round, so every face's
		 * winding is the same seen from outside. */
		const int flip = d->length < 0;

		for (int s = 0; s < SIDES; s++) {
			for (int r = 0; r < d->rings; r++) {
				int s1 = (s + 1) % SIDES;
				int a = base + r * SIDES + s,       b = base + r * SIDES + s1;
				int c = base + (r + 1) * SIDES + s, e = base + (r + 1) * SIDES + s1;
				uint16_t ua = part_uv(p, s, r, d->rings), ub = part_uv(p, s + 1, r, d->rings);
				uint16_t uc = part_uv(p, s, r + 1, d->rings), ue = part_uv(p, s + 1, r + 1, d->rings);
				if (flip)
					add_face(base, b, a, e, c, 1, p >> 3, (const uint16_t[]) { ub, ua, ue, uc });
				else
					add_face(base, a, b, c, e, 1, p >> 3, (const uint16_t[]) { ua, ub, uc, ue });
				q++;
			}
		}
		for (int cap = 0; cap < 2; cap++) {
			for (int s = 0; s < SIDES; s++) {
				int s1 = (s + 1) % SIDES;
				if (cap == 0) {
					int a0 = base + s, b0 = base + s1;
					if (flip)
						add_face(base, cap0, a0, b0, 0, 0, 0, NULL);
					else
						add_face(base, cap0, b0, a0, 0, 0, 0, NULL);
				} else {
					int a1 = base + d->rings * SIDES + s, b1 = base + d->rings * SIDES + s1;
					if (flip)
						add_face(base, cap1, b1, a1, 0, 0, 0, NULL);
					else
						add_face(base, cap1, a1, b1, 0, 0, 0, NULL);
				}
				t++;
			}
		}

		/* The groups' normals, from the faces themselves (outward: the faces'
		 * own are inward). Columns: their middle ring's face, across only. */
		const Face *pf = &faces[part_face[p]];
		for (int s = 0; s < SIDES; s++) {
			uint32_t w1 = pf[s * d->rings + d->rings / 2].w1;
			int hx = -(int8_t) w1, hz = -(int8_t) (w1 >> 16);
			int len = SquareRoot0(hx * hx + hz * hz);
			if (len == 0)
				len = 1;
			side_nx[p][s] = (int8_t) (hx * 127 / len);
			side_nz[p][s] = (int8_t) (hz * 127 / len);
		}
		for (int r = 0; r < d->rings; r++)
			ring_ny[p][r] = (int8_t) -(int8_t) (pf[r].w1 >> 8);
		for (int k = 0; k < 2; k++)
			cap_ny[p][k] = (int8_t) -(int8_t) (pf[SIDES * d->rings + k * SIDES].w1 >> 8);
		for (int r = 0; r <= d->rings; r++)
			part_vrow[p][r] = (uint32_t) (((p & 7) >> 1) * 64 + r * 63 / d->rings) << 8;
	}
	part_vert[FIGHTER_PARTS] = n_verts;
	part_face[FIGHTER_PARTS] = n_faces;

	*quads     = q;
	*triangles = t;
	return q + t;
}

/* ---- Textures: generated, original patterns ------------------------------- */

/* Palette: 1-7 cloth (the fighter's colour, dark to light), 8-11 skin,
 * 12-13 belt, 14-15 boots. */
static int texel(int part, int x, int y) {
	int cx = x & 127, cy = y & 63;
	switch (part) {
	case P_HEAD: case P_RHAND: case P_LHAND:
		return 8 + (cy * 3 >> 6) + (noise(x, y) > 13);
	case P_RFOOT: case P_LFOOT:
		return (cy & 7) == 3 && (cx & 15) > 4 && (cx & 15) < 12 ? 13 : 14 + ((noise(x, y) & 3) == 0);
	default: {
		/* Woven cloth: a fine weave, folds across, a seam down one side. */
		int weave = ((x >> 1) ^ (y >> 1)) & 1;
		int fold  = ((cy * 5 + (cx >> 4) * 11) >> 4) & 3;
		int t = 2 + fold + weave + (noise(x, y) > 12);
		if (cx < 2 || cx > 125)
			t = 1;
		if (part == P_HIPS && cy >= 18 && cy < 34)
			t = 12 + ((cx >> 3) & 1);   /* belt */
		return t > 7 ? 7 : t;
	}
	}
}

static void upload_textures(Fighter *f, int r, int g, int b, int vram_x, int clut_y) {
	static uint32_t page[256 * 256 / 8];   /* 4 bits a texel */
	uint16_t clut[16];

	clut[0] = bgr15(8, 8, 8);
	for (int i = 1; i < 8; i++) {
		int k = 70 + i * 26;   /* 96 .. 252: dark to light, as a percentage of 256 */
		clut[i] = bgr15(r * k >> 8, g * k >> 8, b * k >> 8);
	}
	clut[8]  = bgr15(150, 112, 88);  clut[9]  = bgr15(178, 136, 108);
	clut[10] = bgr15(200, 160, 128); clut[11] = bgr15(222, 184, 150);
	clut[12] = bgr15(40, 36, 30);    clut[13] = bgr15(200, 170, 60);
	clut[14] = bgr15(45, 42, 48);    clut[15] = bgr15(70, 66, 74);

	RECT cr = { 0, (int16_t) clut_y, 16, 1 };
	LoadImage(&cr, (const uint32_t *) clut);
	DrawSync(0);

	for (int pg = 0; pg < 2; pg++) {
		for (int y = 0; y < 256; y++) {
			for (int x = 0; x < 256; x += 8) {
				uint32_t w = 0;
				for (int k = 0; k < 8; k++) {
					int part = pg * 8 + ((y >> 6) << 1) + ((x + k) >> 7);
					w |= (uint32_t) texel(part, x + k, y) << (4 * k);
				}
				page[(y * 256 + x) / 8] = w;
			}
		}
		RECT pr = { (int16_t) (vram_x + 64 * pg), 0, 64, 256 };
		LoadImage(&pr, page);
		DrawSync(0);
		f->tpage[pg] = (uint16_t) getTPage(0, 0, vram_x + 64 * pg, 0);
	}
	f->clut = (uint16_t) getClut(0, clut_y);
}

/* ---- Pre-built GPU packets ------------------------------------------------
 *
 * Each face has a packet of its own, one set per frame buffer (the GPU reads one
 * frame's while the next is written). What never changes (a quad's texture
 * coordinates, palette and texture page) is written once, here; each frame only
 * writes the OT link, the colour and the corners' screen positions: 6 words of
 * a textured quad's 10. A face not drawn this frame is simply not linked.
 */
#define MAX_FIGHTERS  2
#define PACKET_WORDS  10   /* the largest: a textured quad (POLY_FT4) with its tag */

static uint32_t packets[MAX_FIGHTERS][2][MAX_FACES * PACKET_WORDS];
static int      n_models;

static void prefill_packets(Fighter *f) {
	f->model = (uint8_t) n_models++;
	const uint32_t clut = (uint32_t) f->clut << 16;
	for (int buf = 0; buf < 2; buf++) {
		for (int p = 0; p < FIGHTER_PARTS; p++) {
			const PartDef *d = &parts[p];
			const int flip = d->length < 0, cell_u = (p & 1) * 128;
			const uint32_t tpage = (uint32_t) f->tpage[p >> 3] << 16;
			for (int s = 0; s < SIDES; s++) {
				const uint32_t u0 = (uint32_t) (cell_u + s * 16);
				const uint32_t u1 = (uint32_t) (s == SIDES - 1 ? cell_u + 127 : cell_u + s * 16 + 16);
				const uint32_t uL = flip ? u1 : u0, uR = flip ? u0 : u1;   /* corners 0/2 and 1/3 */
				for (int r = 0; r < d->rings; r++) {
					uint32_t *pk = &packets[f->model][buf][(part_face[p] + s * d->rings + r) * PACKET_WORDS];
					const uint32_t top = part_vrow[p][r], bottom = part_vrow[p][r + 1];
					pk[3] = uL | top | clut;
					pk[5] = uR | top | tpage;
					pk[7] = uL | bottom;
					pk[9] = uR | bottom;
				}
			}
		}
	}
}
/* ---- Look: colour ramps, textures, pre-built packets ---------------------- */

void fighter_model_init(Fighter *f, int r, int g, int b, int vram_x, int clut_y) {
	/* Brightness 0-255 to the GPU's colour word for a flat polygon. */
	for (int l = 0; l < 256; l++) {
		f->ramp[l] = (uint32_t) (r * l >> 8) | (uint32_t) (g * l >> 8) << 8 | (uint32_t) (b * l >> 8) << 16;
		int m = l * 150 >> 8;   /* 128 = the texture's own colours */
		f->tex_ramp[l] = (uint32_t) m | (uint32_t) m << 8 | (uint32_t) m << 16;
	}
	upload_textures(f, r, g, b, vram_x, clut_y);
	prefill_packets(f);
}

/* ---- Drawing ------------------------------------------------------------- */

/* Transforms the part's vertices with the GTE, three at a time, into the scratchpad. */
static void transform_part(int p) {
	const SVECTOR *v = &verts[part_vert[p]];
	int n = part_vert[p + 1] - part_vert[p], i = 0;
	uint32_t *sxy = SCRATCH_SXY;
	uint16_t *sz  = SCRATCH_SZ;

	for (; i + 3 <= n; i += 3) {
		gte_ldv3(&v[i], &v[i + 1], &v[i + 2]);
		gte_rtpt();
		gte_stsxy3(&sxy[i], &sxy[i + 1], &sxy[i + 2]);
		gte_stsz3(&sz[i], &sz[i + 1], &sz[i + 2]);
	}
	for (; i < n; i++) {
		gte_ldv0(&v[i]);
		gte_rtps();
		gte_stsxy(&sxy[i]);
		gte_stsz(&sz[i]);
	}
}

/*
 * Drawing. A part is a regular grid (SIDES columns x rings, then two fans), so
 * a face's vertex indices follow from its column and ring, and its packet's
 * place from its index: nothing is read from memory per face but the screen
 * positions (in the scratchpad), the OT slot and the colour word. Light is one term per column
 * plus one per ring; whole columns facing away are skipped, and columns facing
 * the camera skip the per-face test.
 */

static inline int back_facing(uint32_t a, uint32_t b, uint32_t c) {
	const int ax = (int16_t) a, ay = (int32_t) a >> 16;
	return ((int16_t) b - ax) * (((int32_t) c >> 16) - ay) - (((int32_t) b >> 16) - ay) * ((int16_t) c - ax) <= 0;
}

void fighter_draw(const Fighter *f, DrawContext *ctx) {
	MATRIX view[FIGHTER_PARTS];
	uint32_t *ot = ctx->ot;
	uint32_t *const packet_set = packets[f->model][ctx->buffer];
	const uint32_t ot_max = (uint32_t) ctx->ot_length;
	const uint32_t *sxy = SCRATCH_SXY;
	const uint16_t *sz  = SCRATCH_SZ;
	int drawn = 0;

	/* The light, towards it, in camera space (the parts' matrices are). */
	const MATRIX *cam = &ctx->camera;
	const int Lw[3] = { -ctx->light.vx, -ctx->light.vy, -ctx->light.vz };
	const int Lc[3] = {
		(cam->m[0][0] * Lw[0] + cam->m[0][1] * Lw[1] + cam->m[0][2] * Lw[2]) >> 12,
		(cam->m[1][0] * Lw[0] + cam->m[1][1] * Lw[1] + cam->m[1][2] * Lw[2]) >> 12,
		(cam->m[2][0] * Lw[0] + cam->m[2][1] * Lw[1] + cam->m[2][2] * Lw[2]) >> 12 };

	for (int p = 0; p < FIGHTER_PARTS; p++) {
		const PartDef *d = &parts[p];
		const int rings = d->rings;
		MATRIX local;
		const uint16_t t0 = PROFILE_NOW();

		/* Straight into camera space: each part's matrix is its parent's
		 * times its own joint (the root: the camera's times the fighter's). */
		RotMatrix((SVECTOR *) &f->joint[p], &local);
		local.t[0] = d->ox;
		local.t[1] = d->oy;
		local.t[2] = d->oz;
		if (d->parent < 0) {
			MATRIX root, root_view;
			RotMatrix((SVECTOR *) &f->facing, &root);
			root.t[0] = f->pos.vx;
			root.t[1] = f->pos.vy;
			root.t[2] = f->pos.vz;
			CompMatrixLV((MATRIX *) cam, &root, &root_view);
			CompMatrixLV(&root_view, &local, &view[p]);
		} else {
			CompMatrixLV(&view[d->parent], &local, &view[p]);
		}
		const MATRIX *v = &view[p];
		gte_SetRotMatrix(v);
		gte_SetTransMatrix(v);
		const uint16_t t1 = PROFILE_NOW();
		transform_part(p);
		const uint16_t t2 = PROFILE_NOW();
		fighter_profile.matrix += (uint16_t) (t1 - t0);
		fighter_profile.transform += (uint16_t) (t2 - t1);

		#define TO_PART(vec, j) ((v->m[0][j] * (vec)[0] + v->m[1][j] * (vec)[1] + v->m[2][j] * (vec)[2]) >> 12)
		/* Light in the part's space, scaled so a 127-long normal's dot >> 8 is 0..150. */
		const int lx = TO_PART(Lc, 0) * 302 >> 12, ly = TO_PART(Lc, 1) * 302 >> 12, lz = TO_PART(Lc, 2) * 302 >> 12;
		/* The view: the camera (at the origin) to the part's middle, in its space. */
		const int mid = d->length / 2;
		const int centre[3] = { v->t[0] + (v->m[0][1] * mid >> 12), v->t[1] + (v->m[1][1] * mid >> 12),
			v->t[2] + (v->m[2][1] * mid >> 12) };
		const int vx = TO_PART(centre, 0), vy = TO_PART(centre, 1), vz = TO_PART(centre, 2);
		#undef TO_PART
		const int cull = p != P_HEAD;   /* the head is nearly a sphere: tested face by face */
		const int margin = cull ? 44 * SquareRoot0(vx * vx + vy * vy + vz * vz) : 0;   /* 0.35 x 127 x |v| */

		/* Per ring: the light's term, into the scratchpad. */
		int *const ring_term = SCRATCH_RING;
		for (int r = 0; r < rings; r++)
			ring_term[r] = ring_ny[p][r] * ly >> 8;
		const int flip = d->length < 0;
		uint32_t *const part_packets = &packet_set[part_face[p] * PACKET_WORDS];

		for (int s = 0; s < SIDES; s++) {
			int test = 1;
			if (cull) {
				const int facing = -(side_nx[p][s] * vx + side_nz[p][s] * vz);
				if (facing < -margin)
					continue;
				test = facing <= margin;
			}
			const int lum0 = (side_nx[p][s] * lx + side_nz[p][s] * lz) >> 8;
			const int s1 = (s + 1) & (SIDES - 1);
			int iL = flip ? s1 : s, iR = flip ? s : s1;   /* corners 0 and 1's columns */
			uint32_t *pk = &part_packets[s * rings * PACKET_WORDS];

			for (int r = 0; r < rings; r++, iL += SIDES, iR += SIDES, pk += PACKET_WORDS) {
				const uint32_t a = sxy[iL], b = sxy[iR], c = sxy[iL + SIDES];
				if (test && back_facing(a, b, c))
					continue;
				const uint32_t z = (uint32_t) (sz[iL] + sz[iR] + sz[iL + SIDES] + sz[iR + SIDES]) >> 5;
				if (z - 1 >= ot_max - 1)
					continue;
				const int light = lum0 + ring_term[r];
				/* POLY_FT4: texture coordinates, palette and page are already there. */
				pk[1] = 0x2c000000u | f->tex_ramp[70 + (light > 0 ? light : 0)];
				pk[2] = a; pk[4] = b; pk[6] = c; pk[8] = sxy[iR + SIDES];
				gfx_link(&ot[z], pk, 9);
				drawn++;
			}
		}

		/* The two caps' fans: flat. */
		const int cap_v0 = (rings + 1) * SIDES;
		for (int k = 0; k < 2; k++) {
			int test = 1;
			if (cull) {
				const int facing = -(cap_ny[p][k] * vy);
				if (facing < -margin)
					continue;
				test = facing <= margin;
			}
			const int light = cap_ny[p][k] * ly >> 8;
			const uint32_t colour = f->ramp[70 + (light > 0 ? light : 0)];
			const int centre_i = cap_v0 + k, ring0 = k ? rings * SIDES : 0;
			/* Winding as built: cap 0 (centre, s+1, s), cap 1 (centre, s, s+1); flipped parts the other way. */
			const int swap = k ^ flip;
			uint32_t *pk = &part_packets[(SIDES * rings + k * SIDES) * PACKET_WORDS];
			for (int s = 0; s < SIDES; s++, pk += PACKET_WORDS) {
				const int i1 = ring0 + (swap ? s : (s + 1) & (SIDES - 1));
				const int i2 = ring0 + (swap ? (s + 1) & (SIDES - 1) : s);
				const uint32_t a = sxy[centre_i], b = sxy[i1], c = sxy[i2];
				if (test && back_facing(a, b, c))
					continue;
				const uint32_t z = (uint32_t) ((sz[centre_i] + sz[i1] + sz[i2]) * 21) >> 9;
				if (z - 1 >= ot_max - 1)
					continue;
				pk[1] = 0x20000000u | colour;   /* POLY_F3 */
				pk[2] = a; pk[3] = b; pk[4] = c;
				gfx_link(&ot[z], pk, 4);
				drawn++;
			}
		}
		fighter_profile.faces += (uint16_t) (PROFILE_NOW() - t2);
	}
	ctx->drawn += drawn;
}
