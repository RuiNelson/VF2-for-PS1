/*
 * Stand-in fighter for the polygon-budget benchmark: an original, generic
 * jointed mannequin of 16 parts, flat shaded, built at start-up, with its own
 * keyframed moves. Its polygon count matches the arcade fighters' near level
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
	uint32_t ramp[256];            /* GPU colour word by brightness */

	/* Move playback. */
	int      script_pos;           /* position in the fighter's move script */
	int      move, key, key_time;
	int      clock;
} Fighter;

typedef struct {
	uint32_t *ot;
	int       ot_length;
	uint32_t *next_prim;
	uint32_t *prim_end;
	MATRIX    camera;
	SVECTOR   light;   /* unit light direction in world space (4096 = 1.0) */
	int       drawn;   /* polygons sorted into the OT */
} DrawContext;

/* Builds the shared mesh. Returns its polygon count (quads + triangles). */
int  fighter_mesh_init(int *quads, int *triangles);
void fighter_init(Fighter *f, int x, int facing, int r, int g, int b, int script_offset);
void fighter_update(Fighter *f, const Fighter *opponent);
void fighter_draw(const Fighter *f, DrawContext *ctx);
