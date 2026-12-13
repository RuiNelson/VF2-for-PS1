#include <psxgte.h>
#include <inline_c.h>
#include "ring.h"
#include "scratch.h"
#include "world.h"

#define RING_VERTS ((RING_CELLS + 1) * (RING_CELLS + 1))

static SVECTOR verts[RING_VERTS];

/* Scratchpad: screen positions and depths. (Whether the GPU can reach each
 * vertex doesn't fit beside them: it stays in main RAM.) */
#define S_SXY     ((uint32_t *) SCRATCHPAD)
#define S_SZ      ((int16_t *) (SCRATCHPAD + 4 * RING_VERTS))
_Static_assert(6 * RING_VERTS <= SCRATCHPAD_SIZE, "the ring's vertices must fit the scratchpad");
static uint8_t visible[RING_VERTS];

void ring_init(void) {
	int n = 0;
	for (int z = 0; z <= RING_CELLS; z++)
		for (int x = 0; x <= RING_CELLS; x++)
			verts[n++] = (SVECTOR) {
				(int16_t) (-RING_HALF + 2 * RING_HALF * x / RING_CELLS), 0,
				(int16_t) (-RING_HALF + 2 * RING_HALF * z / RING_CELLS), 0
			};
}

int ring_draw(DrawContext *ctx) {
	uint32_t *const sxy = S_SXY;
	int16_t  *const sz = S_SZ;
	uint32_t *ot = ctx->ot, *prim = ctx->next_prim;
	const int ot_last = ctx->ot_length - 1;
	int drawn = 0, i = 0;

	gte_SetRotMatrix(&ctx->camera);
	gte_SetTransMatrix(&ctx->camera);
	for (; i + 3 <= RING_VERTS; i += 3) {
		gte_ldv3(&verts[i], &verts[i + 1], &verts[i + 2]);
		gte_rtpt();
		gte_stsxy3(&sxy[i], &sxy[i + 1], &sxy[i + 2]);
		gte_stsz3(&sz[i], &sz[i + 1], &sz[i + 2]);
	}
	for (; i < RING_VERTS; i++) {
		gte_ldv0(&verts[i]);
		gte_rtps();
		gte_stsxy(&sxy[i]);
		gte_stsz(&sz[i]);
	}
	/* Cells using a vertex the GPU can't reach (or behind the camera) are skipped. */
	for (i = 0; i < RING_VERTS; i++) {
		int x = (int16_t) sxy[i], y = (int32_t) sxy[i] >> 16;
		visible[i] = x > -500 && x < 820 && y > -250 && y < 490 && sz[i] > 0;
	}

	for (int z = 0; z < RING_CELLS; z++) {
		for (int x = 0; x < RING_CELLS; x++) {
			int a = z * (RING_CELLS + 1) + x, b = a + 1;
			int c = a + RING_CELLS + 1, d = c + 1;
			if (!(visible[a] & visible[b] & visible[c] & visible[d]))
				continue;

			/* The floor goes behind everything standing on it. */
			int depth = ((sz[a] + sz[b] + sz[c] + sz[d]) >> 5) + 16;
			if (depth > ot_last)
				depth = ot_last;

			uint32_t bgr;
			if (x == 0 || z == 0 || x == RING_CELLS - 1 || z == RING_CELLS - 1)
				bgr = 0x323c5a;   /* the edge */
			else if ((x + z) & 1)
				bgr = 0x788c96;
			else
				bgr = 0x607078;
			prim[1] = 0x28000000u | bgr;   /* POLY_F4 */
			prim[2] = sxy[a]; prim[3] = sxy[b];
			prim[4] = sxy[c]; prim[5] = sxy[d];
			prim = gfx_link(&ot[depth], prim, 5);
			drawn++;
		}
	}
	ctx->next_prim = prim;
	return drawn;
}
