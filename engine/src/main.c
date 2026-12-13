/*
 * VF2-for-PS1: engine entry point.
 *
 * For now it only sets up the screen with double buffering and the debug font,
 * and reads both controllers (the basis for 1P vs CPU and PvP).
 */

#include <stdint.h>
#include <psxapi.h>
#include <psxgpu.h>
#include <psxpad.h>

#define SCREEN_W   320
#define SCREEN_H   240
#define OT_LENGTH  1024
#define PRIM_BYTES 32768

typedef struct {
	DISPENV  disp;
	DRAWENV  draw;
	uint32_t ot[OT_LENGTH];
	uint8_t  prims[PRIM_BYTES];
} Frame;

static Frame    frames[2];
static int      cur;
static uint8_t  pad_buf[2][34];
static int      font;

static void video_init(void) {
	ResetGraph(0);

	for (int i = 0; i < 2; i++) {
		/* Draw into one buffer while the other is shown. */
		SetDefDrawEnv(&frames[i].draw, 0, i ? 0 : SCREEN_H, SCREEN_W, SCREEN_H);
		SetDefDispEnv(&frames[i].disp, 0, i ? SCREEN_H : 0, SCREEN_W, SCREEN_H);
		setRGB0(&frames[i].draw, 16, 16, 40);
		frames[i].draw.isbg = 1;
		frames[i].draw.dtd  = 1;
	}

	FntLoad(960, 0);
	font = FntOpen(16, 16, SCREEN_W - 32, SCREEN_H - 32, 0, 512);
	SetDispMask(1);
}

static void pads_init(void) {
	InitPAD(pad_buf[0], sizeof(pad_buf[0]), pad_buf[1], sizeof(pad_buf[1]));
	StartPAD();
	ChangeClearPAD(0);
}

static void print_pad(int port) {
	const PADTYPE *pad = (const PADTYPE *) pad_buf[port];

	if (pad->stat != 0) {
		FntPrint(font, "P%d: not connected\n", port + 1);
		return;
	}
	/* Buttons are active low. */
	FntPrint(font, "P%d: type %d buttons %04x\n", port + 1, pad->type,
		(uint16_t) ~pad->btn);
}

int main(int argc, const char **argv) {
	(void) argc;
	(void) argv;

	video_init();
	pads_init();

	for (uint32_t tick = 0;; tick++) {
		Frame *f = &frames[cur];
		ClearOTagR(f->ot, OT_LENGTH);

		/* (The 3D scene will be sorted into the OT here.) */

		DrawSync(0);
		VSync(0);
		PutDispEnv(&f->disp);
		PutDrawEnv(&f->draw);
		DrawOTag(&f->ot[OT_LENGTH - 1]);

		/* Debug text is drawn over the scene, in the same buffer. */
		FntPrint(font, "VF2-for-PS1 PoC\n\n");
		print_pad(0);
		print_pad(1);
		FntPrint(font, "\nframe %u\n", (unsigned) tick);
		FntFlush(font);

		cur ^= 1;
	}
	return 0;
}
