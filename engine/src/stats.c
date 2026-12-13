#include <psxgpu.h>
#include "stats.h"
#include "fighter.h"
#include "profile.h"
#include "text.h"

void stats_init(Stats *s) {
	*s = (Stats) { .last_second = VSync(-1) };
}

void stats_mark(Stats *s, int mark) {
	s->mark[mark] = VSync(1);
}

void stats_draw(Stats *s, DrawContext *ctx, const StatsScene *scene) {
	if (++s->since_text >= 30) {
		const uint32_t n = (uint32_t) s->since_text * PROFILE_TICKS_PER_LINE;   /* ticks per line, per frame */
		const int *m = s->mark;
		char *p = s->text;
		p = put_str(p, "2X"); p = put_int(p, scene->fighter_polygons);
		p = put_str(p, " + "); p = put_str(p, scene->scenery);
		p = put_str(p, " "); p = put_int(p, scene->scenery_drawn);
		p = put_str(p, "/"); p = put_int(p, scene->scenery_polygons);
		p = put_str(p, " "); p = put_str(p, scene->camera);
		p = put_str(p, " FPS "); p = put_int(p, s->fps);
		p = put_str(p, "\nCPU "); p = put_int(p, m[MARK_FIGHTER2]);
		p = put_str(p, " (RING "); p = put_int(p, m[MARK_RING] - m[MARK_START]);
		p = put_str(p, " STG "); p = put_int(p, m[MARK_STAGE] - m[MARK_RING]);
		p = put_str(p, " F1 "); p = put_int(p, m[MARK_FIGHTER1] - m[MARK_STAGE]);
		p = put_str(p, " F2 "); p = put_int(p, m[MARK_FIGHTER2] - m[MARK_FIGHTER1]);
		p = put_str(p, ")\nFRAME CPU "); p = put_int(p, m[MARK_FRAME]);
		p = put_str(p, "  GPU DONE "); p = put_int(p, s->gpu_done);
		p = put_str(p, " / "); p = put_int(p, FRAME_LINES);
		p = put_str(p, "\nANIM "); p = put_int(p, (int) (fighter_profile.update / n));
		p = put_str(p, " MTX "); p = put_int(p, (int) (fighter_profile.matrix / n));
		p = put_str(p, " SET "); p = put_int(p, (int) (fighter_profile.setup / n));
		p = put_str(p, " XF "); p = put_int(p, (int) (fighter_profile.transform / n));
		p = put_str(p, " COL "); p = put_int(p, (int) (fighter_profile.faces / n));
		p = put_str(p, " CAP "); p = put_int(p, (int) (fighter_profile.caps / n));
		p = put_str(p, "\nQUADS SEEN "); p = put_int(p, (int) (fighter_profile.examined / (uint32_t) s->since_text));
		p = put_str(p, " DRAWN "); p = put_int(p, s->drawn);
		*p = 0;
		fighter_profile = (FighterProfile) { 0 };
		s->since_text = 0;
	}
	ctx->next_prim = (uint32_t *) FntSort(&ctx->ot[0], ctx->next_prim, 8, SCREEN_H - 46, s->text);
}

void stats_frame_done(Stats *s, int gpu_done) {
	s->gpu_done = gpu_done;
	s->frames++;
	const int now = VSync(-1);
	if (now - s->last_second >= 60) {
		s->fps = s->frames * 60 / (now - s->last_second);
		s->frames = 0;
		s->last_second = now;
	}
}
