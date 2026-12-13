#include <stddef.h>
#include <psxgpu.h>
#include <inline_c.h>
#include "fighter.h"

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

enum {
	P_HIPS, P_WAIST, P_CHEST, P_HEAD,
	P_RUARM, P_RFARM, P_RHAND, P_LUARM, P_LFARM, P_LHAND,
	P_RTHIGH, P_RSHIN, P_RFOOT, P_LTHIGH, P_LSHIN, P_LFOOT
};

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

/* Root (hips) height when standing: the legs' length plus the feet. */
#define STAND_Y (-1060)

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
static int     part_vert[FIGHTER_PARTS + 1], part_face[FIGHTER_PARTS + 1];
static int     n_verts, n_faces;

/* The current part's screen positions and depths, in the 1 KB scratchpad. */
#define SCRATCH_SXY ((uint32_t *) 0x1f800000)
#define SCRATCH_SZ  ((uint16_t *) (0x1f800000 + 4 * MAX_PART_VERTS))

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

		for (int r = 0; r < d->rings; r++) {
			for (int s = 0; s < SIDES; s++) {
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
		for (int s = 0; s < SIDES; s++) {
			int s1 = (s + 1) % SIDES;
			int a0 = base + s, b0 = base + s1;
			int a1 = base + d->rings * SIDES + s, b1 = base + d->rings * SIDES + s1;
			if (flip) {
				add_face(base, cap0, a0, b0, 0, 0, 0, NULL);
				add_face(base, cap1, b1, a1, 0, 0, 0, NULL);
			} else {
				add_face(base, cap0, b0, a0, 0, 0, 0, NULL);
				add_face(base, cap1, a1, b1, 0, 0, 0, NULL);
			}
			t += 2;
		}
	}
	part_vert[FIGHTER_PARTS] = n_verts;
	part_face[FIGHTER_PARTS] = n_faces;

	*quads     = q;
	*triangles = t;
	return q + t;
}

/* ---- Moves: original keyframed poses ------------------------------------ */

/* A pose: the guard stance plus a few joints changed (4096 = 360 degrees). */
typedef struct { uint8_t part; int16_t x, y, z; } JointSet;

typedef struct {
	int16_t        root_dy;    /* hips raised (-) or lowered (+) */
	uint8_t        n;
	const JointSet *set;
} Pose;

static const JointSet guard_set[] = {
	{ P_WAIST,  0, -150,  0 }, { P_HEAD,   50,  150, 0 },
	{ P_RUARM, -350, 0, -180 }, { P_RFARM, -1250, 0, 0 },
	{ P_LUARM, -550, 0,  180 }, { P_LFARM, -1150, 0, 0 },
	{ P_RTHIGH, -280, 0,  60 }, { P_RSHIN, 330, 0, 0 }, { P_RFOOT, -1000, 0, 0 },
	{ P_LTHIGH,  180, 0, -60 }, { P_LSHIN, 260, 0, 0 }, { P_LFOOT, -1000, 0, 0 },
};
/* Lead hand out: a quick jab. */
static const JointSet jab_set[] = {
	{ P_WAIST, 0, -60, 0 }, { P_CHEST, 0, -120, 0 },
	{ P_LUARM, -1000, 0, 60 }, { P_LFARM, -80, 0, 0 },
};
/* Rear hand out, hips turned: a straight. */
static const JointSet straight_set[] = {
	{ P_WAIST, 0, 120, 0 }, { P_CHEST, 0, 220, 0 },
	{ P_RUARM, -1000, 0, -40 }, { P_RFARM, -60, 0, 0 },
	{ P_LUARM, -450, 0, 250 }, { P_LFARM, -1300, 0, 0 },
	{ P_RTHIGH, -150, 0, 60 }, { P_RSHIN, 150, 0, 0 },
};
/* Knee up, ready to kick. */
static const JointSet chamber_set[] = {
	{ P_CHEST, 120, 0, 0 },
	{ P_RTHIGH, -1300, 0, 40 }, { P_RSHIN, 1350, 0, 0 }, { P_RFOOT, -700, 0, 0 },
	{ P_LTHIGH, 40, 0, -40 }, { P_LSHIN, 120, 0, 0 },
};
/* Leg out: a front kick. */
static const JointSet kick_set[] = {
	{ P_CHEST, 300, 0, 0 }, { P_WAIST, 80, 0, 0 },
	{ P_RTHIGH, -1150, 0, 40 }, { P_RSHIN, 60, 0, 0 }, { P_RFOOT, -400, 0, 0 },
	{ P_LTHIGH, 60, 0, -40 }, { P_LSHIN, 60, 0, 0 },
	{ P_RUARM, -200, 0, -300 }, { P_LUARM, -300, 0, 300 },
};
/* Crouched low, guard up. */
static const JointSet crouch_set[] = {
	{ P_CHEST, 250, 0, 0 },
	{ P_RTHIGH, -900, 0, 80 }, { P_RSHIN, 1500, 0, 0 }, { P_RFOOT, -1550, 0, 0 },
	{ P_LTHIGH, -350, 0, -80 }, { P_LSHIN, 1300, 0, 0 }, { P_LFOOT, -1900, 0, 0 },
};
/* Low sweep: the rear leg out along the floor. */
static const JointSet sweep_set[] = {
	{ P_CHEST, 400, -300, 0 }, { P_WAIST, 0, -300, 0 },
	{ P_RTHIGH, -900, 0, 700 }, { P_RSHIN, 100, 0, 0 }, { P_RFOOT, -900, 0, 0 },
	{ P_LTHIGH, -500, 0, -100 }, { P_LSHIN, 1400, 0, 0 }, { P_LFOOT, -1850, 0, 0 },
};
/* Hit: knocked back. */
static const JointSet hurt_set[] = {
	{ P_CHEST, -350, 80, 0 }, { P_HEAD, -300, 0, 0 },
	{ P_RUARM, 100, 0, -500 }, { P_RFARM, -300, 0, 0 },
	{ P_LUARM, 150, 0, 500 }, { P_LFARM, -300, 0, 0 },
};

#define POSE(dy, s) { dy, sizeof(s) / sizeof(s[0]), s }
enum { PO_GUARD, PO_JAB, PO_STRAIGHT, PO_CHAMBER, PO_KICK, PO_CROUCH, PO_SWEEP, PO_HURT };
static const Pose poses[] = {
	[PO_GUARD]    = { 0, 0, NULL },
	[PO_JAB]      = POSE(0, jab_set),
	[PO_STRAIGHT] = POSE(20, straight_set),
	[PO_CHAMBER]  = POSE(-40, chamber_set),
	[PO_KICK]     = POSE(-30, kick_set),
	[PO_CROUCH]   = POSE(330, crouch_set),
	[PO_SWEEP]    = POSE(360, sweep_set),
	[PO_HURT]     = POSE(30, hurt_set),
};

/* A move: poses to reach, each in a number of frames, and a step (mm a frame,
 * towards the opponent) while it plays. */
typedef struct { uint8_t pose, frames; int8_t step; } Key;
typedef struct { uint8_t n; const Key *keys; } Move;

static const Key k_idle[]     = { { PO_GUARD, 40, 0 } };
static const Key k_forward[]  = { { PO_GUARD, 24, 12 } };
static const Key k_back[]     = { { PO_GUARD, 24, -12 } };
static const Key k_jab[]      = { { PO_JAB, 4, 6 }, { PO_JAB, 3, 0 }, { PO_GUARD, 9, -2 } };
static const Key k_onetwo[]   = { { PO_JAB, 4, 6 }, { PO_GUARD, 5, 0 }, { PO_STRAIGHT, 5, 6 },
                                  { PO_STRAIGHT, 4, 0 }, { PO_GUARD, 12, -3 } };
static const Key k_frontkick[] = { { PO_CHAMBER, 7, 0 }, { PO_KICK, 5, 8 }, { PO_KICK, 5, 0 },
                                   { PO_CHAMBER, 7, 0 }, { PO_GUARD, 10, -4 } };
static const Key k_sweep[]    = { { PO_CROUCH, 6, 0 }, { PO_SWEEP, 8, 0 }, { PO_SWEEP, 4, 0 },
                                  { PO_CROUCH, 8, 0 }, { PO_GUARD, 12, 0 } };
static const Key k_hurt[]     = { { PO_HURT, 4, -16 }, { PO_HURT, 8, -4 }, { PO_GUARD, 14, 0 } };

#define MOVE(k) { sizeof(k) / sizeof(k[0]), k }
enum { M_IDLE, M_FORWARD, M_BACK, M_JAB, M_ONETWO, M_FRONTKICK, M_SWEEP, M_HURT };
static const Move moves[] = {
	[M_IDLE] = MOVE(k_idle), [M_FORWARD] = MOVE(k_forward), [M_BACK] = MOVE(k_back),
	[M_JAB] = MOVE(k_jab), [M_ONETWO] = MOVE(k_onetwo), [M_FRONTKICK] = MOVE(k_frontkick),
	[M_SWEEP] = MOVE(k_sweep), [M_HURT] = MOVE(k_hurt),
};

/* What each fighter does, in a loop (started at different points). */
static const uint8_t script[] = {
	M_IDLE, M_FORWARD, M_JAB, M_IDLE, M_ONETWO, M_BACK, M_IDLE, M_FRONTKICK,
	M_HURT, M_IDLE, M_FORWARD, M_SWEEP, M_IDLE, M_BACK, M_JAB, M_HURT,
};

static void pose_joints(int pose, SVECTOR *j, int *root_dy) {
	for (int i = 0; i < FIGHTER_PARTS; i++)
		j[i] = (SVECTOR) { 0, 0, 0, 0 };
	for (unsigned i = 0; i < sizeof(guard_set) / sizeof(guard_set[0]); i++)
		j[guard_set[i].part] = (SVECTOR) { guard_set[i].x, guard_set[i].y, guard_set[i].z, 0 };
	const Pose *p = &poses[pose];
	for (int i = 0; i < p->n; i++)
		j[p->set[i].part] = (SVECTOR) { p->set[i].x, p->set[i].y, p->set[i].z, 0 };
	*root_dy = p->root_dy;
}

/* ---- Textures: generated, original patterns ------------------------------- */

static inline uint16_t bgr15(int r, int g, int b) {
	r = r > 255 ? 255 : r; g = g > 255 ? 255 : g; b = b > 255 ? 255 : b;
	uint16_t c = (uint16_t) ((r >> 3) | (g >> 3) << 5 | (b >> 3) << 10);
	return c ? c : 0x0421;   /* 0 would be a transparent texel */
}

/* A small hash for texel noise. */
static inline int noise(int x, int y) {
	uint32_t h = (uint32_t) (x * 374761393 + y * 668265263);
	h = (h ^ (h >> 13)) * 1274126177u;
	return (int) (h >> 28);
}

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

void fighter_init(Fighter *f, int x, int facing, int r, int g, int b, int script_offset,
	int vram_x, int clut_y) {
	f->pos        = (VECTOR) { x, STAND_Y, 0 };
	f->facing     = (SVECTOR) { 0, (int16_t) facing, 0, 0 };
	f->script_pos = script_offset;
	f->move       = script[script_offset];
	f->key        = 0;
	f->key_time   = 0;
	f->clock      = script_offset * 37;
	f->hits       = 0;

	/* Brightness 0-255 to the GPU's colour word for a flat polygon. */
	for (int l = 0; l < 256; l++) {
		f->ramp[l] = (uint32_t) (r * l >> 8) | (uint32_t) (g * l >> 8) << 8 | (uint32_t) (b * l >> 8) << 16;
		int m = l * 150 >> 8;   /* 128 = the texture's own colours */
		f->tex_ramp[l] = (uint32_t) m | (uint32_t) m << 8 | (uint32_t) m << 16;
	}
	upload_textures(f, r, g, b, vram_x, clut_y);
}

/* Plays the current move: eases from the previous key's pose to this key's,
 * every joint, every frame. */
void fighter_update(Fighter *f, const Fighter *opponent) {
	const Move *m = &moves[f->move];
	const Key  *k = &m->keys[f->key];
	int from_pose = f->key > 0 ? m->keys[f->key - 1].pose : PO_GUARD;

	SVECTOR a[FIGHTER_PARTS], b[FIGHTER_PARTS];
	int dy_a, dy_b;
	pose_joints(from_pose, a, &dy_a);
	pose_joints(k->pose, b, &dy_b);

	/* Ease in and out: (1 - cos) / 2, 0..4096. */
	int t = (4096 - icos(2048 * (f->key_time + 1) / k->frames)) / 2;
	for (int i = 0; i < FIGHTER_PARTS; i++) {
		f->joint[i].vx = (int16_t) (a[i].vx + (b[i].vx - a[i].vx) * t / 4096);
		f->joint[i].vy = (int16_t) (a[i].vy + (b[i].vy - a[i].vy) * t / 4096);
		f->joint[i].vz = (int16_t) (a[i].vz + (b[i].vz - a[i].vz) * t / 4096);
	}
	int dy = dy_a + (dy_b - dy_a) * t / 4096;

	/* Breathing on top of any move. */
	f->clock++;
	int s = isin(f->clock * 40), c = icos(f->clock * 40);
	f->joint[P_CHEST].vx += (int16_t) (c * 40 / 4096);
	f->joint[P_RUARM].vx += (int16_t) (s * 50 / 4096);
	f->joint[P_LUARM].vx += (int16_t) (c * 50 / 4096);
	f->pos.vy = STAND_Y + dy + s * 14 / 4096;

	/* Step towards (or away from) the opponent, staying apart and in the ring. */
	int dir = opponent->pos.vx > f->pos.vx ? 1 : -1;
	int gap = (opponent->pos.vx - f->pos.vx) * dir;
	int step = k->step;
	if (step > 0 && gap < 1100)
		step = 0;
	if (step < 0 && gap > 3400)
		step = 0;
	f->pos.vx += step * dir;

	if (++f->key_time >= k->frames) {
		f->key_time = 0;
		if (++f->key >= m->n) {
			f->key = 0;
			f->script_pos = (f->script_pos + 1) % (int) sizeof(script);
			f->move = script[f->script_pos];
			if (f->move == M_HURT)
				f->hits++;
		}
	}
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

void fighter_draw(const Fighter *f, DrawContext *ctx) {
	MATRIX world[FIGHTER_PARTS];
	uint32_t *ot = ctx->ot, *prim = ctx->next_prim, *end = ctx->prim_end - 12;
	const uint32_t ot_max = (uint32_t) ctx->ot_length;
	const uint32_t *ramp = f->ramp, *tex_ramp = f->tex_ramp;
	const uint32_t clut = (uint32_t) f->clut << 16;
	const uint32_t tpage[2] = { (uint32_t) f->tpage[0] << 16, (uint32_t) f->tpage[1] << 16 };
	const uint32_t *sxy = SCRATCH_SXY;
	const uint16_t *sz  = SCRATCH_SZ;
	int drawn = 0;

	for (int p = 0; p < FIGHTER_PARTS; p++) {
		const PartDef *d = &parts[p];
		MATRIX local;

		RotMatrix((SVECTOR *) &f->joint[p], &local);
		local.t[0] = d->ox;
		local.t[1] = d->oy;
		local.t[2] = d->oz;

		if (d->parent < 0) {
			MATRIX root;
			RotMatrix((SVECTOR *) &f->facing, &root);
			root.t[0] = f->pos.vx;
			root.t[1] = f->pos.vy;
			root.t[2] = f->pos.vz;
			CompMatrixLV(&root, &local, &world[p]);
		} else {
			CompMatrixLV(&world[d->parent], &local, &world[p]);
		}

		/* Camera-space transform for the GTE. */
		MATRIX view;
		CompMatrixLV(&ctx->camera, &world[p], &view);
		gte_SetRotMatrix(&view);
		gte_SetTransMatrix(&view);
		transform_part(p);

		/* The light in the part's own space (the world rotation's transpose),
		 * scaled so a dot product with a 127-long normal, >> 8, gives 0..150. */
		const MATRIX *w = &world[p];
		const int lx = ((w->m[0][0] * ctx->light.vx + w->m[1][0] * ctx->light.vy + w->m[2][0] * ctx->light.vz) >> 12) * 302 >> 12;
		const int ly = ((w->m[0][1] * ctx->light.vx + w->m[1][1] * ctx->light.vy + w->m[2][1] * ctx->light.vz) >> 12) * 302 >> 12;
		const int lz = ((w->m[0][2] * ctx->light.vx + w->m[1][2] * ctx->light.vy + w->m[2][2] * ctx->light.vz) >> 12) * 302 >> 12;

		const Face *fc = &faces[part_face[p]], *fc_end = &faces[part_face[p + 1]];
		for (; fc < fc_end; fc++) {
			const uint32_t w0 = fc->w0;
			const uint32_t i0 = w0 & 0xff, i1 = (w0 >> 8) & 0xff, i2 = (w0 >> 16) & 0xff;
			const uint32_t a = sxy[i0], b = sxy[i1], c = sxy[i2];

			/* Back-face culling on screen. */
			const int ax = (int16_t) a, ay = (int32_t) a >> 16;
			const int cross = ((int16_t) b - ax) * (((int32_t) c >> 16) - ay) -
				(((int32_t) b >> 16) - ay) * ((int16_t) c - ax);
			if (cross <= 0)
				continue;
			if (prim >= end)
				goto full;

			const uint32_t w1 = fc->w1;
			const int quad = (w1 >> 24) & 1;
			uint32_t z;
			if (quad) {
				const uint32_t i3 = w0 >> 24;
				z = (uint32_t) (sz[i0] + sz[i1] + sz[i2] + sz[i3]) >> 5;   /* OT: depth / 8 */
				if (z - 1 >= ot_max - 1)
					continue;
				/* Flat lighting: ambient + per-face variation + diffuse. */
				int dot = (int8_t) w1 * lx + (int8_t) (w1 >> 8) * ly + (int8_t) (w1 >> 16) * lz;
				int lum = 70 + (int) (w1 >> 28) + (dot > 0 ? dot >> 8 : 0);
				if (w1 & (1u << 26)) {
					/* Textured, lit by modulating the texture: POLY_FT4. */
					const uint32_t w2 = fc->w2, w3 = fc->w3;
					prim[0] = (9u << 24) | (ot[z] & 0x00ffffff);
					prim[1] = 0x2c000000u | tex_ramp[lum];
					prim[2] = a; prim[3] = (w2 & 0xffff) | clut;
					prim[4] = b; prim[5] = (w2 >> 16) | tpage[(w1 >> 25) & 1];
					prim[6] = c; prim[7] = w3 & 0xffff;
					prim[8] = sxy[i3]; prim[9] = w3 >> 16;
					ot[z] = (uint32_t) prim & 0x00ffffff;
					prim += 10;
				} else {
					prim[0] = (5u << 24) | (ot[z] & 0x00ffffff);
					prim[1] = 0x28000000u | ramp[lum];
					prim[2] = a; prim[3] = b; prim[4] = c; prim[5] = sxy[i3];
					ot[z] = (uint32_t) prim & 0x00ffffff;
					prim += 6;
				}
			} else {
				z = (uint32_t) ((sz[i0] + sz[i1] + sz[i2]) * 21) >> 9;
				if (z - 1 >= ot_max - 1)
					continue;
				int dot = (int8_t) w1 * lx + (int8_t) (w1 >> 8) * ly + (int8_t) (w1 >> 16) * lz;
				int lum = 70 + (int) (w1 >> 28) + (dot > 0 ? dot >> 8 : 0);
				prim[0] = (4u << 24) | (ot[z] & 0x00ffffff);
				prim[1] = 0x20000000u | ramp[lum];
				prim[2] = a; prim[3] = b; prim[4] = c;
				ot[z] = (uint32_t) prim & 0x00ffffff;
				prim += 5;
			}
			drawn++;
		}
	}
full:
	ctx->next_prim = prim;
	ctx->drawn += drawn;
}
