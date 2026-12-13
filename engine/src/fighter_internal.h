/* What the fighter's two halves share: the model (fighter_model.c: mesh,
 * textures, drawing) and the moves (fighter_moves.c: poses, moves, hits, AI). */

#pragma once

#include "fighter.h"

/* The body's parts, in hierarchy order (a parent before its children). */
enum {
	P_HIPS, P_WAIST, P_CHEST, P_HEAD,
	P_RUARM, P_RFARM, P_RHAND, P_LUARM, P_LFARM, P_LHAND,
	P_RTHIGH, P_RSHIN, P_RFOOT, P_LTHIGH, P_LSHIN, P_LFOOT
};

/* Root (hips) height when standing: the legs' length plus the feet. */
#define STAND_Y (-1060)

/* Sets up a fighter's look: colour ramps, textures (two 4 bpp pages from
 * vram_x, a palette on row clut_y) and its pre-built GPU packets. */
void fighter_model_init(Fighter *f, int r, int g, int b, int vram_x, int clut_y);
