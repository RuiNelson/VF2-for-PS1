/* The ring's floor: a flat, checkered grid of flat-shaded quads. */

#pragma once

#include "gfx.h"

#define RING_CELLS 12
#define RING_POLYGONS (RING_CELLS * RING_CELLS)

void ring_init(void);

/* Sorts its visible cells into the OT. Returns how many. */
int ring_draw(DrawContext *ctx);
