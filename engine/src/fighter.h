/*
 * Stand-in fighter for the polygon-budget benchmark: an original, generic
 * jointed mannequin of 16 parts, built at start-up, with its own keyframed
 * moves and procedurally generated textures (cloth, skin, belt, boots). Its
 * quads are textured and the end caps flat: 79% textured, as the arcade's
 * fighters are about 80%. Its polygon count matches the arcade fighters' near level
 * of detail (mean 1209, about 78% quads; see tools/analysis/fighter_budget.py).
 * Nothing in it comes from the arcade game.
 */

#pragma once

#include <stdint.h>
#include <psxgte.h>

#define FIGHTER_PARTS 16

typedef struct {
	SVECTOR  joint[FIGHTER_PARTS]; /* each part's joint rotation (pose) */
	VECTOR   pos;                  /* root position in the world */
	SVECTOR  facing;               /* root rotation */
	uint32_t ramp[256];            /* GPU colour word by brightness (flat polygons) */
	uint32_t tex_ramp[256];        /* texture modulation by brightness (128 = as is) */
	uint16_t tpage[2], clut;       /* its two 4 bpp texture pages and its palette */

	/* Move playback. */
	int      move, key, key_time;
	SVECTOR  base[FIGHTER_PARTS];  /* the pose as keyed (before breathing) */
	SVECTOR  from[FIGHTER_PARTS];  /* the pose when the current key started */
	int      dy, from_dy;          /* hips' height offset, now and at the key's start */
	int      clock;
	uint32_t rng;                  /* its own random numbers (move choices, guarding) */
	int      hits;                 /* times it has been hit (for the HUD's energy bar) */
} Fighter;

typedef struct {
	uint32_t *ot;
	int       ot_length;
	uint32_t *next_prim;
	uint32_t *prim_end;
	MATRIX    camera;
	SVECTOR   light;   /* unit light direction in world space (4096 = 1.0) */
	VECTOR    eye;     /* the camera's position in world space */
	int       drawn;   /* polygons sorted into the OT */
} DrawContext;

/* Time spent, in system clock / 8 ticks (timer 2), summed since last cleared. */
typedef struct { uint32_t update, matrix, transform, faces; } FighterProfile;
extern FighterProfile fighter_profile;

/* Builds the shared mesh. Returns its polygon count (quads + triangles). */
int  fighter_mesh_init(int *quads, int *triangles);
/* vram_x: the first of its two texture pages (multiple of 64; the second is at
 * +64); clut_y: the VRAM row of its 16-colour palette. Uploads its textures. */
void fighter_init(Fighter *f, int x, int facing, int r, int g, int b, int seed,
	int vram_x, int clut_y);
/* Plays its moves; its attacks can land on the opponent (who then reacts). */
void fighter_update(Fighter *f, Fighter *opponent);
void fighter_draw(const Fighter *f, DrawContext *ctx);
