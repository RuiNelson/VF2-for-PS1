#include <psxgpu.h>
#include <psxgte.h>
#include "backdrop.h"
#include "texgen.h"

#define BACK_W 512
#define BACK_H SCREEN_H
#define HORIZON 112   /* the floor's far edge, in the picture's rows */

static uint32_t tpage_word[2], clut_word;

/* 4 x 4 ordered dither: 0..15 */
static const uint8_t bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

/* A height that wraps round the picture's width: sums of whole sine waves. */
static int ridge(int x, int base, int a1, int a2, int a3) {
	return base + a1 * isin(x * 4096 / BACK_W + 300) / 4096 + a2 * isin(x * 4096 * 3 / BACK_W + 1100) / 4096 +
		a3 * isin(x * 4096 * 7 / BACK_W + 2500) / 4096;
}

/* Palette: 1-6 sky (violet to orange), 7-8 mountains, 9-10 wall, 11-13 floor, 14 seams, 15 lamp light. */
static int texel(int x, int y) {
	/* The floor: stone slabs in perspective towards a point on the horizon. */
	if (y >= HORIZON + 22) {
		const int d = y - HORIZON;                      /* rows below the horizon */
		const int row = (4096 * 20) / d;                /* depth: far rows are close together */
		const int col = ((x - BACK_W / 2) * 64) / d;    /* across, scaled by depth */
		if ((row & 31) < 2 || ((col + 4096) & 63) < 2)
			return 14;
		const int shade = 11 + (((row >> 5) + ((col + 4096) >> 6)) & 1) + (d > 90);
		return shade > 13 ? 13 : shade;
	}
	/* The wall: a low parapet with posts, and lamps on the posts. */
	if (y >= HORIZON - 6) {
		const int post = (x & 63) < 10;
		if (post && y < HORIZON + 4 && (x & 63) > 2 && (x & 63) < 8 && y < HORIZON - 2)
			return 15;
		if (y >= HORIZON + 18 || post)
			return 10;
		return (y - HORIZON) & 3 ? 9 : 10;
	}
	/* Mountains, two ranges. */
	const int near = HORIZON - ridge(x, 18, 10, 6, 3);
	const int far = HORIZON - ridge(x, 40, 16, 8, 4);
	if (y >= near)
		return 8;
	if (y >= far)
		return 7;
	/* The sky: a dithered gradient over six colours. */
	const int level = y * 6 * 16 / (HORIZON - 6) + bayer[y & 3][x & 3];
	const int t = level / 16;
	return 1 + (t > 5 ? 5 : t);
}

void backdrop_init(int vram_x, int clut_y) {
	static uint32_t page[256 * BACK_H / 8];
	uint16_t clut[16];

	clut[0]  = bgr15(0, 0, 0);
	clut[1]  = bgr15(40, 26, 70);   clut[2]  = bgr15(70, 40, 96);   clut[3] = bgr15(120, 60, 110);
	clut[4]  = bgr15(178, 86, 104); clut[5]  = bgr15(222, 124, 88); clut[6] = bgr15(246, 176, 104);
	clut[7]  = bgr15(84, 56, 96);   clut[8]  = bgr15(52, 36, 64);
	clut[9]  = bgr15(120, 96, 84);  clut[10] = bgr15(74, 58, 54);
	clut[11] = bgr15(132, 110, 92); clut[12] = bgr15(112, 92, 78);  clut[13] = bgr15(150, 128, 106);
	clut[14] = bgr15(60, 48, 44);   clut[15] = bgr15(255, 220, 140);

	RECT cr = { 0, (int16_t) clut_y, 16, 1 };
	LoadImage(&cr, (const uint32_t *) clut);
	DrawSync(0);

	for (int pg = 0; pg < 2; pg++) {
		for (int y = 0; y < BACK_H; y++)
			for (int x = 0; x < 256; x += 8) {
				uint32_t w = 0;
				for (int k = 0; k < 8; k++)
					w |= (uint32_t) texel(pg * 256 + x + k, y) << (4 * k);
				page[(y * 256 + x) / 8] = w;
			}
		RECT pr = { (int16_t) (vram_x + 64 * pg), 0, 64, BACK_H };
		LoadImage(&pr, page);
		DrawSync(0);
		/* DR_TPAGE: this page, 4 bpp, dithering and drawing to the display area on (as the draw environment). */
		tpage_word[pg] = 0xe1000000u | (uint32_t) getTPage(0, 0, vram_x + 64 * pg, 0) | 1u << 9 | 1u << 10;
	}
	clut_word = (uint32_t) getClut(0, clut_y) << 16;
}

/* A sprite of the page's texels [u, u + w) at screen x, the full height, linked
 * after its page's DR_TPAGE (same OT slot: the last linked is drawn first). */
static uint32_t *strip(uint32_t *prim, uint32_t *slot, int page, int u, int x, int w) {
	prim[1] = 0x65808080u;   /* SPRT, free size, the texture's own colours */
	prim[2] = (uint32_t) x;  /* y = 0 */
	prim[3] = clut_word | (uint32_t) u;
	prim[4] = (uint32_t) BACK_H << 16 | (uint32_t) w;
	prim = gfx_link(slot, prim, 4);
	prim[1] = tpage_word[page];
	return gfx_link(slot, prim, 1);
}

int backdrop_draw(DrawContext *ctx, int cam_x) {
	uint32_t *slot = &ctx->ot[ctx->ot_length - 1], *prim = ctx->next_prim;
	/* The window's left edge in the picture: centred, moving a texel per 24 mm
	 * the camera moves, kept inside the picture. */
	int u0 = (BACK_W - SCREEN_W) / 2 + cam_x / 24;
	if (u0 < 0) u0 = 0;
	if (u0 > BACK_W - SCREEN_W) u0 = BACK_W - SCREEN_W;

	/* Up to two sprites: the part of the window in each page. */
	const int left_w = u0 < 256 ? 256 - u0 : 0;
	int n = 0;
	if (left_w > 0) {
		prim = strip(prim, slot, 0, u0, 0, left_w);
		n++;
	}
	if (left_w < SCREEN_W) {
		const int u = u0 + left_w - 256;
		prim = strip(prim, slot, 1, u, left_w, SCREEN_W - left_w);
		n++;
	}
	ctx->next_prim = prim;
	return n;
}
