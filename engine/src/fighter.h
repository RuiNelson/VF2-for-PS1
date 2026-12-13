/*
 * A fighter: its pose and moves (fighter_moves.c) and its model, any "VFM1" mesh drawn by
 * the generic renderer (vfm.h). The demo's are two original mannequins
 * (tools/extract/mannequin_vfm.py); nothing in the engine depends on which model it is.
 */

#pragma once

#include <stdint.h>
#include <psxgte.h>
#include "gfx.h"
#include "vfm.h"

#define FIGHTER_PARTS 16

typedef struct {
	SVECTOR  joint[FIGHTER_PARTS]; /* each part's joint rotation (pose) */
	VECTOR   pos;                  /* root position in the world */
	SVECTOR  facing;               /* root rotation */
	Vfm      model;                /* its mesh, textures and pre-built GPU packets */
	uint8_t  slot;                 /* which of the engine's model slots it uses */

	/* Move playback. */
	int      move, key, key_time;
	SVECTOR  base[FIGHTER_PARTS];  /* the pose as keyed (before breathing) */
	SVECTOR  from[FIGHTER_PARTS];  /* the pose when the current key started */
	int      dy, from_dy;          /* hips' height offset, now and at the key's start */
	int      clock;
	uint32_t rng;                  /* its own random numbers (move choices, guarding) */
	int      hits;                 /* times it has been hit (for the HUD's energy bar) */
} Fighter;


/* Time spent, in system clock / 8 ticks (timer 2), summed since last cleared. */
typedef struct { uint32_t update, matrix, setup, transform, faces, caps, examined; } FighterProfile;
extern FighterProfile fighter_profile;

/* `vfm_file` is the model (see vfm_load for the VRAM it takes: 4 pages from texture page
 * (vram_x, vram_y) and a palette row). */
void fighter_init(Fighter *f, int x, int facing, int seed, const uint8_t *vfm_file, int slot,
	int vram_x, int vram_y, int clut_y);
/* Plays its moves; its attacks can land on the opponent (who then reacts). Its
 * moves and AI are in fighter_moves.c, its model and drawing in fighter_model.c. */
void fighter_update(Fighter *f, Fighter *opponent);
/* Sorts its visible faces into the OT, from its own pre-built packets (it
 * uses none of the frame's primitive room). */
void fighter_draw(const Fighter *f, DrawContext *ctx);
