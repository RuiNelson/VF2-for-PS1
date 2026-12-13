/*
 * A match's rules: rounds against a 99-second clock. A round ends when the
 * clock runs out or an energy bar empties; the fighter with more energy left
 * wins it. Two rounds win the match (the lamps then reset).
 */

#pragma once

#include "fighter.h"

#define ENERGY_MAX    200
#define ENERGY_PER_HIT 22
#define ROUND_SECONDS 99

typedef struct {
	int round;            /* 1, 2, ... */
	int round_frames;     /* frames since the round started */
	int clock;            /* frames left */
	int wins[2];
	int energy[2];
	int hits_at_start[2]; /* each fighter's hits when the round started */
} Match;

void match_init(Match *m);
void match_update(Match *m, const Fighter fighters[2], int paused);
