#include <psxgpu.h>
#include <psxgte.h>
#include <inline_c.h>
#include "gfx.h"
#include "vram.h"
#include "world.h"

#define PRIM_BYTES (96 * 1024)

typedef struct {
	DISPENV  disp;
	DRAWENV  draw;
	uint32_t ot[OT_LENGTH];
	uint8_t  prims[PRIM_BYTES] __attribute__((aligned(4)));
} Frame;

static Frame       frames[2];
static int         cur;
static DrawContext ctx;

void gfx_init(void) {
	ResetGraph(0);
	for (int i = 0; i < 2; i++) {
		/* Draw into one buffer while the other is shown. */
		SetDefDrawEnv(&frames[i].draw, 0, i ? 0 : SCREEN_H, SCREEN_W, SCREEN_H);
		SetDefDispEnv(&frames[i].disp, 0, i ? SCREEN_H : 0, SCREEN_W, SCREEN_H);
		setRGB0(&frames[i].draw, 44, 60, 88);
		frames[i].draw.dtd = 1;
	}
	InitGeom();
	gte_SetGeomOffset(SCREEN_W / 2, SCREEN_H / 2);
	gte_SetGeomScreen(300);
	FntLoad(VRAM_FONT_X, 0);
	SetDispMask(1);
}

DrawContext *gfx_begin_frame(void) {
	Frame *f = &frames[cur];
	ClearOTagR(f->ot, OT_LENGTH);
	ctx.ot        = f->ot;
	ctx.ot_length = OT_LENGTH;
	ctx.next_prim = (uint32_t *) f->prims;
	ctx.prim_end  = (uint32_t *) (f->prims + PRIM_BYTES);
	ctx.buffer    = cur;
	ctx.light     = (SVECTOR) { LIGHT_X, LIGHT_Y, LIGHT_Z, 0 };
	ctx.drawn     = 0;
	return &ctx;
}

int gfx_end_frame(int clear_screen) {
	Frame *f = &frames[cur];
	DrawSync(0);
	const int gpu_done = VSync(1);
	VSync(0);
	PutDispEnv(&f->disp);
	f->draw.isbg = clear_screen ? 1 : 0;
	PutDrawEnv(&f->draw);
	DrawOTag(&f->ot[OT_LENGTH - 1]);
	cur ^= 1;
	return gpu_done;
}

uint32_t *gfx_rect(uint32_t *prim, uint32_t *slot, int x, int y, int w, int h,
	int r, int g, int b, int translucent) {
	prim[1] = (translucent ? 0x62000000u : 0x60000000u) | (uint32_t) r | (uint32_t) g << 8 | (uint32_t) b << 16;
	prim[2] = (uint32_t) (y & 0xffff) << 16 | (uint32_t) (x & 0xffff);
	prim[3] = (uint32_t) h << 16 | (uint32_t) w;
	return gfx_link(slot, prim, 3);
}

uint32_t *gfx_band(uint32_t *prim, uint32_t *slot, int y0, int y1, uint32_t c0, uint32_t c1) {
	/* POLY_G4: four corners, top two in c0, bottom two in c1. */
	prim[1] = 0x38000000u | c0;
	prim[2] = (uint32_t) y0 << 16;
	prim[3] = c0;
	prim[4] = (uint32_t) y0 << 16 | SCREEN_W;
	prim[5] = c1;
	prim[6] = (uint32_t) y1 << 16;
	prim[7] = c1;
	prim[8] = (uint32_t) y1 << 16 | SCREEN_W;
	return gfx_link(slot, prim, 8);
}
