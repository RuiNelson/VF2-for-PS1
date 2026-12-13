#include "match.h"

void match_init(Match *m) {
	*m = (Match) { .round = 1, .clock = ROUND_SECONDS * 60, .energy = { ENERGY_MAX, ENERGY_MAX } };
}

void match_update(Match *m, const Fighter fighters[2], int paused) {
	for (int i = 0; i < 2; i++) {
		m->energy[i] = ENERGY_MAX - (fighters[i].hits - m->hits_at_start[i]) * ENERGY_PER_HIT;
		if (m->energy[i] < 0)
			m->energy[i] = 0;
	}
	if (paused)
		return;

	m->round_frames++;
	if (m->clock > 0)
		m->clock--;
	if (m->clock == 0 || m->energy[0] == 0 || m->energy[1] == 0) {
		const int winner = m->energy[0] >= m->energy[1] ? 0 : 1;
		if (++m->wins[winner] > 2)
			m->wins[0] = m->wins[1] = 0;
		m->round++;
		m->round_frames = 0;
		m->clock = ROUND_SECONDS * 60;
		for (int i = 0; i < 2; i++)
			m->hits_at_start[i] = fighters[i].hits;
	}
}
