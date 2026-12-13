#include <stddef.h>
#include <psxgpu.h>
#include <inline_c.h>
#include <hwregs_c.h>
#include "fighter.h"

/* Profiling (timer 2 at the system clock / 8): where a fighter's time goes. */
FighterProfile fighter_profile;
#define NOW() ((uint16_t) TIMER_VALUE(2))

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

/* How far from the ring's centre a fighter's hips may go (the ring is 5 m each way). */
#define FIGHT_AREA 4400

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

/* The current part's screen positions and depths, and its per-ring light terms
 * and texture rows, in the 1 KB scratchpad (fast: main RAM has no data cache). */
#define SCRATCH_SXY  ((uint32_t *) 0x1f800000)
#define SCRATCH_SZ   ((uint16_t *) (0x1f800000 + 4 * MAX_PART_VERTS))
#define SCRATCH_RING ((int *) (0x1f800000 + 6 * MAX_PART_VERTS))
#define SCRATCH_VROW ((uint32_t *) (0x1f800000 + 6 * MAX_PART_VERTS + 4 * MAX_RINGS))
_Static_assert(6 * MAX_PART_VERTS + 4 * MAX_RINGS + 4 * (MAX_RINGS + 1) <= 1024, "scratchpad");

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

/* ---- Moves: original keyframed poses ------------------------------------ */

/* A pose: the guard stance plus a few joints changed (4096 = 360 degrees).
 * The hips' joint turns the whole body (everything hangs from it): that is how
 * a fighter leans, turns, falls and lies on the mat. */
typedef struct { uint8_t part; int16_t x, y, z; } JointSet;

typedef struct {
	int16_t        root_dy;    /* hips raised (-) or lowered (+), mm */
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
/* Leg up high, the hips turned into it: a high kick. */
static const JointSet highkick_set[] = {
	{ P_HIPS, 0, 250, 0 }, { P_CHEST, 380, -150, 0 }, { P_HEAD, -200, 0, 0 },
	{ P_RTHIGH, -1650, 0, 120 }, { P_RSHIN, 120, 0, 0 }, { P_RFOOT, -300, 0, 0 },
	{ P_LTHIGH, 100, 0, -60 }, { P_LSHIN, 100, 0, 0 },
	{ P_RUARM, -100, 0, -500 }, { P_LUARM, -500, 0, 400 },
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
/* A low kick at the shin, from the guard. */
static const JointSet lowkick_set[] = {
	{ P_CHEST, 150, 80, 0 },
	{ P_RTHIGH, -650, 0, 150 }, { P_RSHIN, 120, 0, 0 }, { P_RFOOT, -600, 0, 0 },
	{ P_LTHIGH, 120, 0, -60 }, { P_LSHIN, 300, 0, 0 },
};
/* Dipping in, the rear fist low: an uppercut's wind-up. */
static const JointSet upload_set[] = {
	{ P_CHEST, 280, 150, 0 }, { P_HEAD, 150, 0, 0 },
	{ P_RUARM, -250, 0, -150 }, { P_RFARM, -1600, 0, 0 },
	{ P_RTHIGH, -600, 0, 60 }, { P_RSHIN, 800, 0, 0 },
	{ P_LTHIGH, -100, 0, -60 }, { P_LSHIN, 600, 0, 0 },
};
/* The rear fist driven up, the body rising behind it. */
static const JointSet uppercut_set[] = {
	{ P_CHEST, -200, -150, 0 }, { P_HEAD, -150, 0, 0 },
	{ P_RUARM, -1750, 0, -100 }, { P_RFARM, -700, 0, 0 },
	{ P_LUARM, -400, 0, 300 },
	{ P_RTHIGH, -150, 0, 60 }, { P_RSHIN, 120, 0, 0 },
};
/* A short elbow: the rear arm folded, the body turned into it. */
static const JointSet elbow_set[] = {
	{ P_WAIST, 0, 200, 0 }, { P_CHEST, 120, 300, 0 },
	{ P_RUARM, -1050, 0, -350 }, { P_RFARM, -1800, 0, 0 },
	{ P_RTHIGH, -350, 0, 60 }, { P_RSHIN, 250, 0, 0 },
};
/* Guarding: arms tight, chin down, weight back. */
static const JointSet block_set[] = {
	{ P_CHEST, 200, 0, 0 }, { P_HEAD, 200, 0, 0 },
	{ P_RUARM, -800, 0, -80 }, { P_RFARM, -1700, 0, 0 },
	{ P_LUARM, -900, 0, 80 }, { P_LFARM, -1650, 0, 0 },
	{ P_LTHIGH, 280, 0, -60 }, { P_LSHIN, 400, 0, 0 },
};
/* Hit: knocked back. */
static const JointSet hurt_set[] = {
	{ P_CHEST, -350, 80, 0 }, { P_HEAD, -300, 0, 0 },
	{ P_RUARM, 100, 0, -500 }, { P_RFARM, -300, 0, 0 },
	{ P_LUARM, 150, 0, 500 }, { P_LFARM, -300, 0, 0 },
};
/* A heavy hit: thrown back, arms flung out. */
static const JointSet hitbig_set[] = {
	{ P_HIPS, -250, 0, 0 }, { P_CHEST, -450, 0, 0 }, { P_HEAD, -400, 0, 0 },
	{ P_RUARM, 500, 0, -700 }, { P_RFARM, -200, 0, 0 },
	{ P_LUARM, 500, 0, 700 }, { P_LFARM, -200, 0, 0 },
	{ P_RTHIGH, -200, 0, 60 }, { P_LTHIGH, -100, 0, -60 },
};
/* In the air, falling backwards. */
static const JointSet air_set[] = {
	{ P_HIPS, -650, 0, 0 }, { P_CHEST, -200, 0, 0 }, { P_HEAD, 200, 0, 0 },
	{ P_RUARM, 700, 0, -900 }, { P_RFARM, -300, 0, 0 },
	{ P_LUARM, 600, 0, 900 }, { P_LFARM, -300, 0, 0 },
	{ P_RTHIGH, -600, 0, 80 }, { P_RSHIN, 500, 0, 0 },
	{ P_LTHIGH, -400, 0, -80 }, { P_LSHIN, 400, 0, 0 },
};
/* Flat on the back, on the mat. */
static const JointSet down_set[] = {
	{ P_HIPS, -1024, 0, 0 }, { P_WAIST, 0, 0, 0 }, { P_CHEST, 0, 0, 0 }, { P_HEAD, 80, 200, 0 },
	{ P_RUARM, 100, 0, -1100 }, { P_RFARM, -250, 0, 0 },
	{ P_LUARM, 0, 0, 1000 }, { P_LFARM, -400, 0, 0 },
	{ P_RTHIGH, -250, 0, 120 }, { P_RSHIN, 350, 0, 0 }, { P_RFOOT, -700, 0, 0 },
	{ P_LTHIGH, -100, 0, -150 }, { P_LSHIN, 150, 0, 0 }, { P_LFOOT, -900, 0, 0 },
};
/* Sitting up, hands behind on the mat. */
static const JointSet sit_set[] = {
	{ P_HIPS, -250, 0, 0 }, { P_WAIST, 0, 0, 0 }, { P_CHEST, 350, 0, 0 }, { P_HEAD, 200, 0, 0 },
	{ P_RUARM, 600, 0, -250 }, { P_RFARM, -150, 0, 0 },
	{ P_LUARM, 600, 0, 250 }, { P_LFARM, -150, 0, 0 },
	{ P_RTHIGH, -900, 0, 120 }, { P_RSHIN, 900, 0, 0 }, { P_RFOOT, -1000, 0, 0 },
	{ P_LTHIGH, -1000, 0, -120 }, { P_LSHIN, 200, 0, 0 }, { P_LFOOT, -800, 0, 0 },
};
/* On one knee, about to stand. */
static const JointSet kneel_set[] = {
	{ P_CHEST, 250, 0, 0 },
	{ P_RTHIGH, -1024, 0, 80 }, { P_RSHIN, 1024, 0, 0 }, { P_RFOOT, -1024, 0, 0 },
	{ P_LTHIGH, 100, 0, -80 }, { P_LSHIN, 1100, 0, 0 }, { P_LFOOT, -100, 0, 0 },
	{ P_RUARM, -600, 0, -200 }, { P_RFARM, -1200, 0, 0 },
	{ P_LUARM, -700, 0, 200 }, { P_LFARM, -1100, 0, 0 },
};

#define POSE(dy, s) { dy, sizeof(s) / sizeof(s[0]), s }
enum {
	PO_GUARD, PO_JAB, PO_STRAIGHT, PO_CHAMBER, PO_KICK, PO_HIGHKICK, PO_CROUCH, PO_SWEEP,
	PO_LOWKICK, PO_UPLOAD, PO_UPPERCUT, PO_ELBOW, PO_BLOCK, PO_HURT, PO_HITBIG, PO_AIR,
	PO_DOWN, PO_BOUNCE, PO_SIT, PO_KNEEL
};
static const Pose poses[] = {
	[PO_GUARD]    = { 0, 0, NULL },
	[PO_JAB]      = POSE(0, jab_set),
	[PO_STRAIGHT] = POSE(20, straight_set),
	[PO_CHAMBER]  = POSE(-40, chamber_set),
	[PO_KICK]     = POSE(-30, kick_set),
	[PO_HIGHKICK] = POSE(-60, highkick_set),
	[PO_CROUCH]   = POSE(330, crouch_set),
	[PO_SWEEP]    = POSE(360, sweep_set),
	[PO_LOWKICK]  = POSE(20, lowkick_set),
	[PO_UPLOAD]   = POSE(220, upload_set),
	[PO_UPPERCUT] = POSE(-80, uppercut_set),
	[PO_ELBOW]    = POSE(40, elbow_set),
	[PO_BLOCK]    = POSE(60, block_set),
	[PO_HURT]     = POSE(30, hurt_set),
	[PO_HITBIG]   = POSE(-60, hitbig_set),
	[PO_AIR]      = POSE(-150, air_set),
	[PO_DOWN]     = POSE(900, down_set),    /* the hips about 160 mm off the mat */
	[PO_BOUNCE]   = POSE(760, down_set),
	[PO_SIT]      = POSE(800, sit_set),
	[PO_KNEEL]    = POSE(430, kneel_set),
};

/* A move: poses to reach, each in a number of frames, and a step (mm a frame,
 * towards the opponent, negative away) while it plays. */
typedef struct { uint8_t pose, frames; int8_t step; } Key;

/* An attack lands at the end of key `hit`, if the opponent is within `reach`
 * (between the two fighters' hips); it then reacts with `reaction`. */
enum { R_NONE, R_HURT, R_KNOCKDOWN };
typedef struct {
	uint8_t     n;
	const Key  *keys;
	int8_t      hit;
	int16_t     reach;
	uint8_t     reaction;
} Move;

static const Key k_idle[]      = { { PO_GUARD, 30, 0 } };
static const Key k_forward[]   = { { PO_GUARD, 20, 14 } };
static const Key k_back[]      = { { PO_GUARD, 20, -12 } };
static const Key k_jab[]       = { { PO_JAB, 4, 6 }, { PO_JAB, 3, 0 }, { PO_GUARD, 9, -2 } };
static const Key k_onetwo[]    = { { PO_JAB, 4, 6 }, { PO_GUARD, 5, 0 }, { PO_STRAIGHT, 5, 6 },
                                   { PO_STRAIGHT, 4, 0 }, { PO_GUARD, 12, -3 } };
static const Key k_frontkick[] = { { PO_CHAMBER, 7, 0 }, { PO_KICK, 5, 8 }, { PO_KICK, 5, 0 },
                                   { PO_CHAMBER, 7, 0 }, { PO_GUARD, 10, -4 } };
static const Key k_highkick[]  = { { PO_CHAMBER, 6, 2 }, { PO_HIGHKICK, 6, 6 }, { PO_HIGHKICK, 6, 0 },
                                   { PO_CHAMBER, 7, 0 }, { PO_GUARD, 12, -4 } };
static const Key k_sweep[]     = { { PO_CROUCH, 6, 0 }, { PO_SWEEP, 8, 0 }, { PO_SWEEP, 4, 0 },
                                   { PO_CROUCH, 8, 0 }, { PO_GUARD, 12, 0 } };
static const Key k_lowkick[]   = { { PO_LOWKICK, 5, 6 }, { PO_LOWKICK, 4, 0 }, { PO_GUARD, 10, -2 } };
static const Key k_uppercut[]  = { { PO_UPLOAD, 7, 6 }, { PO_UPPERCUT, 5, 10 }, { PO_UPPERCUT, 7, 0 },
                                   { PO_GUARD, 14, -2 } };
static const Key k_elbow[]     = { { PO_ELBOW, 6, 14 }, { PO_ELBOW, 5, 0 }, { PO_GUARD, 11, -4 } };
static const Key k_block[]     = { { PO_BLOCK, 3, -10 }, { PO_BLOCK, 12, -2 }, { PO_GUARD, 8, 0 } };
static const Key k_hurt[]      = { { PO_HURT, 4, -16 }, { PO_HURT, 8, -4 }, { PO_GUARD, 14, 0 } };
static const Key k_knockdown[] = { { PO_HITBIG, 4, -34 }, { PO_AIR, 10, -26 }, { PO_DOWN, 8, -12 },
                                   { PO_BOUNCE, 4, -2 }, { PO_DOWN, 5, 0 }, { PO_DOWN, 50, 0 } };
static const Key k_getup[]     = { { PO_SIT, 16, 0 }, { PO_SIT, 6, 0 }, { PO_KNEEL, 14, 0 },
                                   { PO_KNEEL, 4, 0 }, { PO_GUARD, 14, 0 } };

#define MOVE(k, hit, reach, reaction) { sizeof(k) / sizeof(k[0]), k, hit, reach, reaction }
enum {
	M_IDLE, M_FORWARD, M_BACK, M_JAB, M_ONETWO, M_FRONTKICK, M_HIGHKICK, M_SWEEP, M_LOWKICK,
	M_UPPERCUT, M_ELBOW, M_BLOCK, M_HURT, M_KNOCKDOWN, M_GETUP, N_MOVES
};
static const Move moves[N_MOVES] = {
	[M_IDLE]      = MOVE(k_idle, -1, 0, R_NONE),
	[M_FORWARD]   = MOVE(k_forward, -1, 0, R_NONE),
	[M_BACK]      = MOVE(k_back, -1, 0, R_NONE),
	[M_JAB]       = MOVE(k_jab, 0, 1450, R_HURT),
	[M_ONETWO]    = MOVE(k_onetwo, 2, 1500, R_HURT),
	[M_FRONTKICK] = MOVE(k_frontkick, 1, 1750, R_HURT),
	[M_HIGHKICK]  = MOVE(k_highkick, 1, 1700, R_KNOCKDOWN),
	[M_SWEEP]     = MOVE(k_sweep, 1, 1750, R_KNOCKDOWN),
	[M_LOWKICK]   = MOVE(k_lowkick, 0, 1500, R_HURT),
	[M_UPPERCUT]  = MOVE(k_uppercut, 1, 1350, R_KNOCKDOWN),
	[M_ELBOW]     = MOVE(k_elbow, 0, 1300, R_HURT),
	[M_BLOCK]     = MOVE(k_block, -1, 0, R_NONE),
	[M_HURT]      = MOVE(k_hurt, -1, 0, R_NONE),
	[M_KNOCKDOWN] = MOVE(k_knockdown, -1, 0, R_NONE),
	[M_GETUP]     = MOVE(k_getup, -1, 0, R_NONE),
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

void fighter_init(Fighter *f, int x, int facing, int r, int g, int b, int seed,
	int vram_x, int clut_y) {
	f->pos      = (VECTOR) { x, STAND_Y, 0 };
	f->facing   = (SVECTOR) { 0, (int16_t) facing, 0, 0 };
	f->move     = M_IDLE;
	f->key      = 0;
	f->key_time = 0;
	f->clock    = seed * 37;
	f->rng      = (uint32_t) seed * 2654435761u + 12345u;
	f->hits     = 0;
	f->dy       = 0;
	pose_joints(PO_GUARD, f->base, &f->dy);

	/* Brightness 0-255 to the GPU's colour word for a flat polygon. */
	for (int l = 0; l < 256; l++) {
		f->ramp[l] = (uint32_t) (r * l >> 8) | (uint32_t) (g * l >> 8) << 8 | (uint32_t) (b * l >> 8) << 16;
		int m = l * 150 >> 8;   /* 128 = the texture's own colours */
		f->tex_ramp[l] = (uint32_t) m | (uint32_t) m << 8 | (uint32_t) m << 16;
	}
	upload_textures(f, r, g, b, vram_x, clut_y);
}

static int rand_below(Fighter *f, int n) {
	f->rng = f->rng * 1103515245u + 12345u;
	return (int) ((f->rng >> 16) % (uint32_t) n);
}

static void start_move(Fighter *f, int move) {
	f->move = move;
	f->key = 0;
	f->key_time = 0;
}

static int is_down(const Fighter *f) {
	return f->move == M_KNOCKDOWN || f->move == M_GETUP;
}

/* A simple opponent: close the distance, then pick an attack (or back off,
 * or wait); get up after a knockdown. */
static int choose_move(Fighter *f, const Fighter *opponent, int gap) {
	if (f->move == M_KNOCKDOWN)
		return M_GETUP;
	if (is_down(opponent))
		return rand_below(f, 3) ? M_IDLE : M_BACK;
	if (gap > 1750)
		return M_FORWARD;
	static const uint8_t choices[] = {
		M_JAB, M_JAB, M_ONETWO, M_ONETWO, M_ELBOW, M_LOWKICK, M_FRONTKICK, M_HIGHKICK,
		M_UPPERCUT, M_SWEEP, M_BACK, M_IDLE, M_IDLE,
	};
	int m = choices[rand_below(f, sizeof(choices))];
	if (gap > 1400 && (m == M_ELBOW || m == M_UPPERCUT))
		m = M_FORWARD;   /* too far for a short move: step in first */
	return m;
}

/* An attack's impact: the opponent guards, takes it, or is knocked down. */
static void land_hit(const Move *m, Fighter *opponent) {
	if (is_down(opponent) || opponent->move == M_KNOCKDOWN)
		return;
	/* Waiting or stepping back, it may guard (not against a sweep). */
	const int guarding = opponent->move == M_IDLE || opponent->move == M_BACK || opponent->move == M_BLOCK;
	if (guarding && m != &moves[M_SWEEP] && rand_below(opponent, 100) < 45) {
		start_move(opponent, M_BLOCK);
		return;
	}
	if (m->reaction == R_KNOCKDOWN) {
		start_move(opponent, M_KNOCKDOWN);
		opponent->hits += 2;
	} else {
		start_move(opponent, M_HURT);
		opponent->hits += 1;
	}
}

/* Plays the current move: eases from the pose the fighter was in when the key
 * started (so an interrupted move flows into the next) to this key's pose,
 * every joint, every frame. */
void fighter_update(Fighter *f, Fighter *opponent) {
	const uint16_t t_in = NOW();
	const Move *m = &moves[f->move];
	const Key  *k = &m->keys[f->key];

	if (f->key_time == 0) {
		for (int i = 0; i < FIGHTER_PARTS; i++)
			f->from[i] = f->base[i];
		f->from_dy = f->dy;
	}
	SVECTOR to[FIGHTER_PARTS];
	int to_dy;
	pose_joints(k->pose, to, &to_dy);

	/* Ease in and out: (1 - cos) / 2, 0..4096. */
	const int t = (4096 - icos(2048 * (f->key_time + 1) / k->frames)) / 2;
	for (int i = 0; i < FIGHTER_PARTS; i++) {
		f->base[i].vx = (int16_t) (f->from[i].vx + (to[i].vx - f->from[i].vx) * t / 4096);
		f->base[i].vy = (int16_t) (f->from[i].vy + (to[i].vy - f->from[i].vy) * t / 4096);
		f->base[i].vz = (int16_t) (f->from[i].vz + (to[i].vz - f->from[i].vz) * t / 4096);
		f->joint[i] = f->base[i];
	}
	f->dy = f->from_dy + (to_dy - f->from_dy) * t / 4096;

	/* Breathing on top, while on its feet. */
	f->clock++;
	int s = isin(f->clock * 40), c = icos(f->clock * 40);
	int breath_y = 0;
	if (!is_down(f)) {
		f->joint[P_CHEST].vx += (int16_t) (c * 40 / 4096);
		f->joint[P_RUARM].vx += (int16_t) (s * 50 / 4096);
		f->joint[P_LUARM].vx += (int16_t) (c * 50 / 4096);
		breath_y = s * 14 / 4096;
	}
	f->pos.vy = STAND_Y + f->dy + breath_y;

	/* Step towards (or away from) the opponent, staying apart and in the ring. */
	const int dir = opponent->pos.vx > f->pos.vx ? 1 : -1;
	int gap = (opponent->pos.vx - f->pos.vx) * dir;
	int step = k->step;
	if (step > 0 && gap < 1100)
		step = 0;
	if (step < 0 && gap > 3600 && f->move != M_KNOCKDOWN)
		step = 0;
	f->pos.vx += step * dir;
	if (f->pos.vx < -FIGHT_AREA) f->pos.vx = -FIGHT_AREA;
	if (f->pos.vx >  FIGHT_AREA) f->pos.vx =  FIGHT_AREA;

	/* The impact, on the last frame of the hitting key. */
	if (m->hit == f->key && f->key_time == k->frames - 1 && gap <= m->reach)
		land_hit(m, opponent);

	if (++f->key_time >= k->frames) {
		f->key_time = 0;
		if (++f->key >= m->n) {
			gap = (opponent->pos.vx - f->pos.vx) * dir;
			start_move(f, choose_move(f, opponent, gap));
		}
	}
	fighter_profile.update += (uint16_t) (NOW() - t_in);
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
 * a face's vertex indices and texture coordinates follow from its column and
 * ring: nothing is read from memory per face but the screen positions (in the
 * scratchpad), the OT slot and the colour word. Light is one term per column
 * plus one per ring; whole columns facing away are skipped, and columns facing
 * the camera skip the per-face test.
 */

static uint32_t *emit_ft4(uint32_t *prim, uint32_t *ot, uint32_t z, uint32_t colour,
	uint32_t a, uint32_t b, uint32_t c, uint32_t d,
	uint32_t uv0, uint32_t uv1, uint32_t uv2, uint32_t uv3) {
	prim[0] = (9u << 24) | (ot[z] & 0x00ffffff);
	prim[1] = 0x2c000000u | colour;
	prim[2] = a; prim[3] = uv0;
	prim[4] = b; prim[5] = uv1;
	prim[6] = c; prim[7] = uv2;
	prim[8] = d; prim[9] = uv3;
	ot[z] = (uint32_t) prim & 0x00ffffff;
	return prim + 10;
}

static inline int back_facing(uint32_t a, uint32_t b, uint32_t c) {
	const int ax = (int16_t) a, ay = (int32_t) a >> 16;
	return ((int16_t) b - ax) * (((int32_t) c >> 16) - ay) - (((int32_t) b >> 16) - ay) * ((int16_t) c - ax) <= 0;
}

void fighter_draw(const Fighter *f, DrawContext *ctx) {
	MATRIX view[FIGHTER_PARTS];
	uint32_t *ot = ctx->ot, *prim = ctx->next_prim, *end = ctx->prim_end - 12;
	const uint32_t ot_max = (uint32_t) ctx->ot_length;
	const uint32_t clut = (uint32_t) f->clut << 16;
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
		const uint16_t t0 = NOW();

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
		const uint16_t t1 = NOW();
		transform_part(p);
		const uint16_t t2 = NOW();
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

		/* Per ring: the light's term and the texture row, into the scratchpad. */
		int *const ring_term = SCRATCH_RING;
		uint32_t *const vrow = SCRATCH_VROW;
		const int cell_u = (p & 1) * 128;
		for (int r = 0; r < rings; r++)
			ring_term[r] = ring_ny[p][r] * ly >> 8;
		for (int r = 0; r <= rings; r++)
			vrow[r] = part_vrow[p][r];
		const uint32_t tpage = (uint32_t) f->tpage[p >> 3] << 16;
		const int flip = d->length < 0;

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
			const uint32_t u0 = (uint32_t) (cell_u + s * 16), u1 = (uint32_t) (s == SIDES - 1 ? cell_u + 127 : cell_u + s * 16 + 16);
			const uint32_t uL = flip ? u1 : u0, uR = flip ? u0 : u1;
			int iL = flip ? s1 : s, iR = flip ? s : s1;   /* corners 0 and 1's columns */

			for (int r = 0; r < rings; r++, iL += SIDES, iR += SIDES) {
				const uint32_t a = sxy[iL], b = sxy[iR], c = sxy[iL + SIDES];
				if (test && back_facing(a, b, c))
					continue;
				if (prim >= end)
					goto full;
				const uint32_t z = (uint32_t) (sz[iL] + sz[iR] + sz[iL + SIDES] + sz[iR + SIDES]) >> 5;
				if (z - 1 >= ot_max - 1)
					continue;
				int light = lum0 + ring_term[r];
				const uint32_t colour = f->tex_ramp[70 + (light > 0 ? light : 0)];
				const uint32_t top = vrow[r], bottom = vrow[r + 1];
				prim = emit_ft4(prim, ot, z, colour, a, b, c, sxy[iR + SIDES],
					uL | top | clut, uR | top | tpage, uL | bottom, uR | bottom);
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
			for (int s = 0; s < SIDES; s++) {
				const int i1 = ring0 + (swap ? s : (s + 1) & (SIDES - 1));
				const int i2 = ring0 + (swap ? (s + 1) & (SIDES - 1) : s);
				const uint32_t a = sxy[centre_i], b = sxy[i1], c = sxy[i2];
				if (test && back_facing(a, b, c))
					continue;
				if (prim >= end)
					goto full;
				const uint32_t z = (uint32_t) ((sz[centre_i] + sz[i1] + sz[i2]) * 21) >> 9;
				if (z - 1 >= ot_max - 1)
					continue;
				prim[0] = (4u << 24) | (ot[z] & 0x00ffffff);
				prim[1] = 0x20000000u | colour;
				prim[2] = a; prim[3] = b; prim[4] = c;
				ot[z] = (uint32_t) prim & 0x00ffffff;
				prim += 5;
				drawn++;
			}
		}
		fighter_profile.faces += (uint16_t) (NOW() - t2);
	}
full:
	ctx->next_prim = prim;
	ctx->drawn += drawn;
}
