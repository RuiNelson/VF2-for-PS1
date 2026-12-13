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

/* Loads a fighter's model into its slot (fighter_model.c). */
void fighter_model_init(Fighter *f, const uint8_t *vfm_file, int slot, int vram_x, int vram_y, int clut_y);
