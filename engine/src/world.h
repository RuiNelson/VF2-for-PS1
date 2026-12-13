/*
 * The world's units and fixed measures, shared by every module.
 *
 * Units are millimetres. Y points down (negative is up), as on the screen. The
 * ring's top is at y = 0, centred on the origin; the fighters face each other
 * along X, and the fight camera looks along +Z.
 */

#pragma once

#define RING_HALF   5000               /* a 10 m ring: about five body lengths across */
#define GROUND_Y    300                /* the arena floor around the raised ring */
#define ARENA_HALF  15000              /* the arena wall */
#define FIGHT_AREA  (RING_HALF - 600)  /* how far from the centre a fighter's hips may go */

/* The light: its direction of travel, 4096 = 1.0 (from above, front left). */
#define LIGHT_X (-2365)
#define LIGHT_Y (-2365)
#define LIGHT_Z (-2365)
