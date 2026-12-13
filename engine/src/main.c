/*
 * VF2-for-PS1: engine entry point.
 *
 * For now it sets up the screen with double buffering and the debug font,
 * reads both controllers (the basis for 1P vs CPU and PvP) and draws a test
 * cube with the GTE. Player 1's d-pad turns the cube.
 */

#include <stdint.h>
#include <psxapi.h>
#include <psxgpu.h>
#include <psxpad.h>
#include <psxgte.h>
#include <inline_c.h>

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
static uint8_t *next_prim;

/* Test cube: 8 corners, 6 faces. */
#define CUBE_HALF 128

static SVECTOR cube_verts[8];

/*
 * Each face lists its corners in the GPU's quad order (top left, top right,
 * bottom left, bottom right) as seen from outside the cube.
 */
static const uint8_t cube_faces[6][4] = {
	{ 0, 1, 2, 3 }, /* front  (-z) */
	{ 5, 4, 7, 6 }, /* back   (+z) */
	{ 4, 0, 6, 2 }, /* left   (-x) */
	{ 1, 5, 3, 7 }, /* right  (+x) */
	{ 4, 5, 0, 1 }, /* top    (-y) */
	{ 2, 3, 6, 7 }, /* bottom (+y) */
};

static const uint8_t cube_colours[6][3] = {
	{ 230,  60,  60 },
	{  60, 200,  80 },
	{  70, 110, 230 },
	{ 240, 200,  50 },
	{ 200,  80, 220 },
	{  60, 210, 220 },
};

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

	/* GTE: projection centre and distance (roughly a 60 degree view). */
	InitGeom();
	gte_SetGeomOffset(SCREEN_W / 2, SCREEN_H / 2);
	gte_SetGeomScreen(SCREEN_W / 2);

	FntLoad(960, 0);
	font = FntOpen(16, 16, SCREEN_W - 32, SCREEN_H - 32, 0, 512);
	SetDispMask(1);
}

static void pads_init(void) {
	InitPAD(pad_buf[0], sizeof(pad_buf[0]), pad_buf[1], sizeof(pad_buf[1]));
	StartPAD();
	ChangeClearPAD(0);
}

static void cube_init(void) {
	for (int i = 0; i < 8; i++) {
		cube_verts[i].vx = (i & 1) ? CUBE_HALF : -CUBE_HALF;
		cube_verts[i].vy = (i & 2) ? CUBE_HALF : -CUBE_HALF;
		cube_verts[i].vz = (i & 4) ? CUBE_HALF : -CUBE_HALF;
	}
}

/* Transforms the cube with the GTE and sorts its visible faces into the OT. */
static int cube_draw(Frame *f, SVECTOR *rot) {
	VECTOR pos = { 0, 0, 512 };
	MATRIX mtx;
	int    drawn = 0;

	RotMatrix(rot, &mtx);
	TransMatrix(&mtx, &pos);
	gte_SetRotMatrix(&mtx);
	gte_SetTransMatrix(&mtx);

	for (int i = 0; i < 6; i++) {
		const uint8_t *face = cube_faces[i];
		POLY_F4       *poly = (POLY_F4 *) next_prim;
		int            z;

		gte_ldv3(&cube_verts[face[0]], &cube_verts[face[1]],
			&cube_verts[face[2]]);
		gte_rtpt();

		/* Back-face culling from the winding of the first three corners. */
		gte_nclip();
		gte_stopz(&z);
		if (z <= 0)
			continue;

		gte_stsxy0(&poly->x0);
		gte_stsxy1(&poly->x1);
		gte_stsxy2(&poly->x2);

		gte_ldv0(&cube_verts[face[3]]);
		gte_rtps();
		gte_stsxy(&poly->x3);

		/* Depth for sorting: average of the four corners. */
		gte_avsz4();
		gte_stotz(&z);
		if (z <= 0 || z >= OT_LENGTH)
			continue;

		setPolyF4(poly);
		setRGB0(poly, cube_colours[i][0], cube_colours[i][1],
			cube_colours[i][2]);
		addPrim(&f->ot[z], poly);

		next_prim += sizeof(POLY_F4);
		drawn++;
	}
	return drawn;
}

static uint16_t pad_buttons(int port) {
	const PADTYPE *pad = (const PADTYPE *) pad_buf[port];

	if (pad->stat != 0)
		return 0;
	return (uint16_t) ~pad->btn;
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
	cube_init();

	SVECTOR rot = { 0 };

	for (uint32_t tick = 0;; tick++) {
		Frame *f = &frames[cur];
		ClearOTagR(f->ot, OT_LENGTH);
		next_prim = f->prims;

		/* Spin on its own; player 1's d-pad adds to it (4096 = 360 degrees). */
		uint16_t btn = pad_buttons(0);
		rot.vy += 16;
		rot.vx += 8;
		if (btn & PAD_LEFT)  rot.vy -= 48;
		if (btn & PAD_RIGHT) rot.vy += 32;
		if (btn & PAD_UP)    rot.vx -= 40;
		if (btn & PAD_DOWN)  rot.vx += 24;

		int faces = cube_draw(f, &rot);

		DrawSync(0);
		VSync(0);
		PutDispEnv(&f->disp);
		PutDrawEnv(&f->draw);
		DrawOTag(&f->ot[OT_LENGTH - 1]);

		/* Debug text is drawn over the scene, in the same buffer. */
		FntPrint(font, "VF2-for-PS1 PoC\n\n");
		print_pad(0);
		print_pad(1);
		FntPrint(font, "\nfaces %d  frame %u\n", faces, (unsigned) tick);
		FntFlush(font);

		cur ^= 1;
	}
	return 0;
}
