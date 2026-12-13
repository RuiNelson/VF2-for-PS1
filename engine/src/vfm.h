/*
 * The generic mesh renderer: draws any model in the "VFM1" format (docs/formats/vfm.md), which
 * tools/extract writes: up to 16 parts, each in its own space, cut into batches of at most
 * VFM_MAX_BATCH vertices, with textured and flat faces (triangles and quads), 4 bpp texture
 * pages and 16-colour palettes.
 *
 * A model is drawn with one matrix per part (part space to camera space). Each face has a
 * packet of its own, pre-built when the model is loaded (one set per frame buffer): what never
 * changes (texture points, palette, page) is written once, and each frame only writes the OT
 * link, the colour and the corners' screen positions.
 */

#pragma once

#include <stdint.h>
#include <psxgte.h>
#include "gfx.h"

#define VFM_PARTS     16
#define VFM_MAX_BATCH 120    /* vertices a batch may have: its screen positions fit the scratchpad */
#define VFM_MAX_FACES 1500   /* faces a model may have */
#define VFM_MODELS    2      /* models loaded at once (each keeps its own packets) */

typedef struct {
	const uint8_t *file;   /* the embedded file */
	int            slot;   /* which set of packets it draws from */
	int            faces;  /* its face count */
} Vfm;

/* Loads a model: uploads its pages (4 per model, from texture page x vram_x, row vram_y, 64
 * VRAM units apart) and its palettes (row clut_y, from x = 0), and builds its packets. `slot`
 * (0 to VFM_MODELS - 1) must differ between the models loaded at once. Returns 0 on success. */
int vfm_load(Vfm *m, const uint8_t *file, int slot, int vram_x, int vram_y, int clut_y);

/* Sorts the model's visible faces into the context's OT, with one matrix per part. */
void vfm_draw(const Vfm *m, const MATRIX view[VFM_PARTS], DrawContext *ctx);

/* Time spent, in timer 2 ticks (system clock / 8), summed until cleared. */
typedef struct { uint32_t transform, faces; } VfmProfile;
extern VfmProfile vfm_profile;
