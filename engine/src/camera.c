#include <psxgte.h>
#include <inline_c.h>
#include "camera.h"

#define FIGHT_FOCAL 700   /* about 26 degrees across 320 pixels */
#define ORBIT_FOCAL 400

void camera_init(Camera *c) {
	c->mode        = CAMERA_FIGHT;
	c->orbit_angle = 300;
	c->orbit_dist  = 9000;
	c->x           = 0;
	c->dist        = 12000;
}

void camera_control(Camera *c, const PadState *pad, int paused) {
	if (c->mode != CAMERA_ORBIT)
		return;
	if (pad->held & PAD_LEFT)  c->orbit_angle -= 24;
	if (pad->held & PAD_RIGHT) c->orbit_angle += 24;
	if ((pad->held & PAD_UP)   && c->orbit_dist > 3000)  c->orbit_dist -= 80;
	if ((pad->held & PAD_DOWN) && c->orbit_dist < 16000) c->orbit_dist += 80;
	if (!paused)
		c->orbit_angle += 2;
}

void camera_update(Camera *c, const Fighter fighters[2], DrawContext *ctx) {
	VECTOR  target;
	SVECTOR rot;
	int     dist;

	if (c->mode == CAMERA_ORBIT) {
		target     = (VECTOR) { 0, -900, 0 };
		rot        = (SVECTOR) { 180, (int16_t) c->orbit_angle, 0, 0 };
		dist       = c->orbit_dist;
		ctx->focal = ORBIT_FOCAL;
	} else {
		int mid = (fighters[0].pos.vx + fighters[1].pos.vx) / 2;
		int gap = fighters[1].pos.vx - fighters[0].pos.vx;
		if (gap < 0)
			gap = -gap;
		c->x    += (mid - c->x) / 8;
		c->dist += (9500 + gap - c->dist) / 16;
		target     = (VECTOR) { c->x, -930, 0 };
		rot        = (SVECTOR) { 60, 0, 0, 0 };
		dist       = c->dist;
		ctx->focal = FIGHT_FOCAL;
	}
	gte_SetGeomScreen(ctx->focal);

	/* Looking at the target from `dist` away: T = R * -target + (0, 0, dist). */
	MATRIX *m = &ctx->camera;
	RotMatrix(&rot, m);
	for (int i = 0; i < 3; i++)
		m->t[i] = -((m->m[i][0] * target.vx + m->m[i][1] * target.vy + m->m[i][2] * target.vz) >> 12) +
			(i == 2 ? dist : 0);

	/* The camera's position in the world: -R^T T (for culling what faces away). */
	ctx->eye.vx = -((m->m[0][0] * m->t[0] + m->m[1][0] * m->t[1] + m->m[2][0] * m->t[2]) >> 12);
	ctx->eye.vy = -((m->m[0][1] * m->t[0] + m->m[1][1] * m->t[1] + m->m[2][1] * m->t[2]) >> 12);
	ctx->eye.vz = -((m->m[0][2] * m->t[0] + m->m[1][2] * m->t[1] + m->m[2][2] * m->t[2]) >> 12);
}

int camera_horizon(const DrawContext *ctx) {
	/* A level direction straight ahead (0, 0, 1) projects to the screen's
	 * centre plus focal x its camera-space y / z. */
	return SCREEN_H / 2 + ctx->focal * ctx->camera.m[1][2] / ctx->camera.m[2][2];
}

int camera_yaw(const Camera *c) {
	return c->mode == CAMERA_ORBIT ? c->orbit_angle : 0;
}
