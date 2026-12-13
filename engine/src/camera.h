/*
 * The camera. The fight camera is side-on, a little above, centred between the
 * fighters and backing off as they part, through a long lens (about 26 degrees
 * across) so the perspective stays flat. The orbit camera turns round the ring
 * (benchmark and debug).
 */

#pragma once

#include "gfx.h"
#include "input.h"
#include "fighter.h"

typedef enum { CAMERA_FIGHT, CAMERA_ORBIT } CameraMode;

typedef struct {
	CameraMode mode;
	int orbit_angle, orbit_dist;   /* the orbit: heading (4096 = 360 degrees), distance */
	int x, dist;                   /* the fight camera: its target's x and its distance, eased */
} Camera;

void camera_init(Camera *c);

/* The orbit's controls: d-pad left/right turns, up/down moves in and out. */
void camera_control(Camera *c, const PadState *pad, int paused);

/* Points the camera for this frame: the context's camera matrix, eye and focal
 * length, and the GTE's projection. */
void camera_update(Camera *c, const Fighter fighters[2], DrawContext *ctx);

/* Where the horizon (a level direction, at infinity) crosses the screen. */
int camera_horizon(const DrawContext *ctx);

/* The camera's heading (4096 = 360 degrees): for scrolling a panorama. */
int camera_yaw(const Camera *c);
