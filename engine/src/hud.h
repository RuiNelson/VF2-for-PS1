/* The fight's HUD, an original design: energy bars, the clock, round lamps,
 * the players' tags and the round's number as it starts. In front of
 * everything (OT slot 0). */

#pragma once

#include "gfx.h"
#include "match.h"

void hud_draw(DrawContext *ctx, const Match *m);
