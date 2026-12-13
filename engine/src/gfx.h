/*
 * Video: the screen, its two buffers (each with an ordering table and room for
 * primitives) and the context every drawing module draws into.
 *
 * Ordering table: depth / 8 picks a slot (OT_LENGTH slots); slot 0 is drawn
 * last (in front: the HUD), the last slot first (behind: the sky). Within one
 * slot, the last primitive linked is drawn first.
 */

#pragma once

#include <stdint.h>
#include <psxgte.h>

#define SCREEN_W    320
#define SCREEN_H    240
#define OT_LENGTH   2048
#define FRAME_LINES 263      /* scanlines in an NTSC frame */

typedef struct {
	uint32_t *ot;          /* this frame's ordering table */
	int       ot_length;
	uint32_t *next_prim;   /* free room for this frame's primitives */
	uint32_t *prim_end;
	int       buffer;      /* 0 or 1: which of the two frames is being built */
	MATRIX    camera;      /* world to camera space */
	VECTOR    eye;         /* the camera's position in the world */
	int       focal;       /* the projection's focal length (GTE H) */
	SVECTOR   light;       /* the light's direction of travel, world space (4096 = 1.0) */
	int       drawn;       /* polygons sorted into the OT this frame */
} DrawContext;

void gfx_init(void);

/* Starts building the next frame: its OT cleared, its context reset. */
DrawContext *gfx_begin_frame(void);

/* Ends the frame: waits for the GPU to finish the one before (returns the
 * scanline it finished at), for the vertical blank, then shows this frame's
 * buffer and starts drawing it. clear_screen: fill it first (when nothing is
 * sure to cover the whole screen). */
int gfx_end_frame(int clear_screen);

/* Links a primitive of `words` words (after its tag) into an OT slot. Returns
 * the room after it. */
static inline uint32_t *gfx_link(uint32_t *slot, uint32_t *prim, int words) {
	prim[0] = ((uint32_t) words << 24) | (*slot & 0x00ffffff);
	*slot = (uint32_t) prim & 0x00ffffff;
	return prim + words + 1;
}

/* A plain rectangle (TILE), opaque or half see-through. */
uint32_t *gfx_rect(uint32_t *prim, uint32_t *slot, int x, int y, int w, int h,
	int r, int g, int b, int translucent);

/* A full-width band shaded from colour c0 at y0 to c1 at y1 (BGR words). */
uint32_t *gfx_band(uint32_t *prim, uint32_t *slot, int y0, int y1, uint32_t c0, uint32_t c1);
