#include <stddef.h>
#include <psxgte.h>
#include "fighter_internal.h"
#include "profile.h"
#include "world.h"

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

void fighter_init(Fighter *f, int x, int facing, int seed, const uint8_t *vfm_file, int slot,
	int vram_x, int vram_y, int clut_y) {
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

	fighter_model_init(f, vfm_file, slot, vram_x, vram_y, clut_y);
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
	const uint16_t t_in = PROFILE_NOW();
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
	fighter_profile.update += (uint16_t) (PROFILE_NOW() - t_in);
}

