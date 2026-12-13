/*
 * The 1 KB scratchpad: fast RAM next to the CPU (main RAM has no data cache,
 * so every load from it costs). It is shared by drawing phases that never
 * overlap within a frame; each may use all of it while it runs and keeps
 * nothing there afterwards:
 *
 *   ring_draw     the ring's vertices (screen positions and depths)
 *   stage_draw    one stage object's vertices at a time
 *   fighter_draw  one body part's vertices and per-ring terms at a time
 *
 * Each user checks its own layout fits with a _Static_assert.
 */

#pragma once

#include <stdint.h>

#define SCRATCHPAD      ((uint8_t *) 0x1f800000)
#define SCRATCHPAD_SIZE 1024
