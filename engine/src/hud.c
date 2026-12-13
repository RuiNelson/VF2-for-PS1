#include <psxgpu.h>
#include "hud.h"
#include "text.h"

#define BAR_W 124
#define BAR_Y 14

/* A seven-segment digit, 14 x 24 pixels. */
static uint32_t *digit(uint32_t *prim, uint32_t *slot, int x, int y, int d) {
	static const uint8_t seg[10] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
	const int w = 14, h = 24, t = 3, m = h / 2;
	const int r = 255, g = 240, b = 200;
	const uint8_t s = seg[d % 10];
	if (s & 0x01) prim = gfx_rect(prim, slot, x, y, w, t, r, g, b, 0);               /* top */
	if (s & 0x02) prim = gfx_rect(prim, slot, x + w - t, y, t, m, r, g, b, 0);       /* upper right */
	if (s & 0x04) prim = gfx_rect(prim, slot, x + w - t, y + m, t, h - m, r, g, b, 0); /* lower right */
	if (s & 0x08) prim = gfx_rect(prim, slot, x, y + h - t, w, t, r, g, b, 0);       /* bottom */
	if (s & 0x10) prim = gfx_rect(prim, slot, x, y + m, t, h - m, r, g, b, 0);       /* lower left */
	if (s & 0x20) prim = gfx_rect(prim, slot, x, y, t, m, r, g, b, 0);               /* upper left */
	if (s & 0x40) prim = gfx_rect(prim, slot, x, y + m - 1, w, t, r, g, b, 0);       /* middle */
	return prim;
}

/* One side's energy bar; it drains from the centre outwards. Primitives in
 * one OT slot are drawn last-linked first: the fill is linked before its frame. */
static uint32_t *energy_bar(uint32_t *prim, uint32_t *slot, int left, int energy) {
	const int x = left ? 12 : SCREEN_W - 12 - BAR_W;
	const int fill = BAR_W * energy / ENERGY_MAX;
	const int fx = left ? x + BAR_W - fill : x;
	if (fill > 0) {
		const int low = energy < ENERGY_MAX / 4;
		prim = gfx_rect(prim, slot, fx, BAR_Y + 2, fill, 3, 255, low ? 120 : 236, low ? 90 : 150, 0);
		prim = gfx_rect(prim, slot, fx, BAR_Y, fill, 10, low ? 220 : 240, low ? 40 : 170, low ? 30 : 20, 0);
	}
	prim = gfx_rect(prim, slot, x - 2, BAR_Y - 2, BAR_W + 4, 14, 230, 230, 230, 0);
	prim = gfx_rect(prim, slot, x - 1, BAR_Y - 1, BAR_W + 2, 12, 20, 20, 28, 0);
	return prim;
}

void hud_draw(DrawContext *ctx, const Match *m) {
	uint32_t *slot = &ctx->ot[0], *prim = ctx->next_prim;

	prim = energy_bar(prim, slot, 1, m->energy[0]);
	prim = energy_bar(prim, slot, 0, m->energy[1]);

	const int secs = (m->clock + 59) / 60;
	prim = digit(prim, slot, SCREEN_W / 2 - 16, 8, secs / 10);
	prim = digit(prim, slot, SCREEN_W / 2 + 2, 8, secs % 10);
	prim = gfx_rect(prim, slot, SCREEN_W / 2 - 21, 5, 42, 30, 10, 10, 20, 1);

	for (int i = 0; i < 2; i++)   /* rounds won: two lamps a side */
		for (int k = 0; k < 2; k++) {
			const int x = i == 0 ? 12 + BAR_W - 12 - k * 12 : SCREEN_W - 12 - BAR_W + 4 + k * 12;
			const int lit = m->wins[i] > k;
			prim = gfx_rect(prim, slot, x, BAR_Y + 15, 8, 6, lit ? 255 : 60, lit ? 210 : 60, lit ? 60 : 70, 0);
		}

	prim = (uint32_t *) FntSort(slot, prim, 12, BAR_Y + 15, "P1");
	prim = (uint32_t *) FntSort(slot, prim, SCREEN_W - 28, BAR_Y + 15, "P2");
	if (m->round_frames < 90) {
		char text[24];   /* "ROUND " and any int */
		*put_int(put_str(text, "ROUND "), m->round) = 0;
		prim = (uint32_t *) FntSort(slot, prim, SCREEN_W / 2 - 28, 96, text);
	}
	ctx->next_prim = prim;
}
