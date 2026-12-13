#include <psxgpu.h>
#include <psxgte.h>
#include "panorama.h"
#include "texgen.h"

/*
 * An original 512 x 128 panorama, 4 bpp, in two texture pages: far mountains,
 * nearer hills, a town's blocks with lit windows, and haze at its foot. Texel 0
 * is see-through, so the sky gradient shows above the skyline. It repeats
 * eight times round the full circle, so with the fight camera's long lens a
 * texel is about a pixel.
 */
#define PANO_W     512
#define PANO_H     128
#define PANO_TURN  (8 * PANO_W)   /* texels for 360 degrees */
#define PANO_TOP   40              /* rows above this are all see-through: not drawn */

static uint32_t pano_clut, pano_tpage[2];

/* A height profile that wraps round the panorama: sums of whole sine waves. */
static int ridge(int x, int base, const int *amp, int n) {
	int h = base;
	for (int k = 0; k < n; k++)
		h += amp[k] * isin(x * 4096 * (k * 2 + 1) / PANO_W + k * 700) / 4096;
	return h;
}

static int pano_texel(int x, int y) {
	static const int far_amp[]  = { 14, 9, 5, 3 };
	static const int near_amp[] = { 6, 5, 3 };
	const int from_bottom = PANO_H - 1 - y;

	if (from_bottom < 8)
		return 12 + (from_bottom > 4) + (from_bottom > 6);   /* haze at the foot */

	/* A town in two stretches of the panorama. */
	int in_town = (x > 60 && x < 190) || (x > 330 && x < 440);
	if (in_town) {
		int block = x / 11, bh = 14 + noise(block, 9) * 2;
		if (from_bottom < bh) {
			int wx = x % 11, wy = from_bottom % 5;
			if (wx > 2 && wx < 9 && wy == 2 && noise(x / 3, from_bottom) > 10)
				return 10 + (noise(x, y) > 12);
			return 7 + (wx == 0) + (from_bottom == bh - 1);
		}
	}
	int near_h = ridge(x, 22, near_amp, 3);
	if (from_bottom < near_h)
		return 4 + (from_bottom > near_h - 3) + (noise(x, y) > 13);
	int far_h = ridge(x, 52, far_amp, 4);
	if (from_bottom < far_h)
		return from_bottom > far_h - 4 ? 3 : 1 + (from_bottom > far_h * 2 / 3);
	return 0;
}

void panorama_init(int vram_x, int clut_y) {
	static uint32_t page[256 * PANO_H / 8];
	uint16_t clut[16];

	clut[0]  = 0x0000;                  /* see-through */
	clut[1]  = bgr15(96, 72, 120);  clut[2]  = bgr15(118, 88, 136); clut[3]  = bgr15(196, 140, 150);
	clut[4]  = bgr15(52, 40, 64);   clut[5]  = bgr15(70, 54, 80);   clut[6]  = bgr15(44, 34, 56);
	clut[7]  = bgr15(36, 30, 46);   clut[8]  = bgr15(26, 22, 34);   clut[9]  = bgr15(60, 50, 70);
	clut[10] = bgr15(250, 200, 110); clut[11] = bgr15(220, 160, 90);
	clut[12] = bgr15(150, 110, 120); clut[13] = bgr15(176, 128, 126); clut[14] = bgr15(200, 146, 128);
	clut[15] = bgr15(255, 255, 255);

	RECT cr = { 0, (int16_t) clut_y, 16, 1 };
	LoadImage(&cr, (const uint32_t *) clut);
	DrawSync(0);

	for (int pg = 0; pg < 2; pg++) {
		for (int y = 0; y < PANO_H; y++)
			for (int x = 0; x < 256; x += 8) {
				uint32_t w = 0;
				for (int k = 0; k < 8; k++)
					w |= (uint32_t) pano_texel(pg * 256 + x + k, y) << (4 * k);
				page[(y * 256 + x) / 8] = w;
			}
		RECT pr = { (int16_t) (vram_x + 64 * pg), 0, 64, PANO_H };
		LoadImage(&pr, page);
		DrawSync(0);
		pano_tpage[pg] = (uint32_t) getTPage(0, 0, vram_x + 64 * pg, 0) << 16;
	}
	pano_clut = (uint32_t) getClut(0, clut_y) << 16;
}

/*
 * Draws the panorama behind everything, its foot on the horizon, scrolled by
 * the camera's heading (yaw, 4096 = 360 degrees) and, a little, by its sideways
 * position (parallax). Its scale follows the lens, so it turns at the same rate
 * as the 3D world: texels per radian = PANO_TURN / 2 pi.
 */
int panorama_draw(DrawContext *ctx, int yaw, int cam_x, int horizon) {
	const int focal = ctx->focal, width = SCREEN_W;
	uint32_t *ot = &ctx->ot[ctx->ot_length - 1], *prim = ctx->next_prim;
	/* Screen pixels per texel, in 1/256: focal / (PANO_TURN / 2 pi). */
	const int scale = focal * 256 * 6283 / (PANO_TURN * 1000);
	const int col_w = 32 * scale >> 8;                     /* a 32-texel column, on screen */
	const int scroll = (yaw * PANO_TURN / 4096 + cam_x / 64) % PANO_W;
	const int left = (scroll - (width / 2) * 256 / scale + 4 * PANO_W) % PANO_W;   /* texel at x = 0 */
	const int top = horizon + 4 * scale / 256 - ((PANO_H - PANO_TOP) * scale >> 8);
	const int bottom = horizon + 4 * scale / 256;
	int drawn = 0;

	/* Columns aligned to 32 texels, so each lies in one texture page. */
	int first = left & ~31;
	int x = -((left - first) * scale >> 8);
	for (int u = first; x < width; u += 32, x += col_w) {
		int uu = u % PANO_W, pg = uu >> 8, u0 = uu & 255, u1 = u0 + 31;
		prim[0] = (9u << 24) | (*ot & 0x00ffffff);
		prim[1] = 0x2c808080u;   /* textured, the texture's own colours */
		prim[2] = (uint32_t) (top & 0xffff) << 16 | (uint32_t) (x & 0xffff);
		prim[3] = pano_clut | (uint32_t) (u0 | PANO_TOP << 8);
		prim[4] = (uint32_t) (top & 0xffff) << 16 | (uint32_t) ((x + col_w) & 0xffff);
		prim[5] = pano_tpage[pg] | (uint32_t) (u1 | PANO_TOP << 8);
		prim[6] = (uint32_t) (bottom & 0xffff) << 16 | (uint32_t) (x & 0xffff);
		prim[7] = (uint32_t) (u0 | (PANO_H - 1) << 8);
		prim[8] = (uint32_t) (bottom & 0xffff) << 16 | (uint32_t) ((x + col_w) & 0xffff);
		prim[9] = (uint32_t) (u1 | (PANO_H - 1) << 8);
		*ot = (uint32_t) prim & 0x00ffffff;
		prim += 10;
		drawn++;
	}
	ctx->next_prim = prim;
	return drawn;
}
