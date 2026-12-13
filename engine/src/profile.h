/*
 * Timing. Two clocks:
 *   - scanlines since the last VSync() (VSync(1)): coarse, for a frame's
 *     stages; an NTSC frame is FRAME_LINES (263) of them;
 *   - timer 2 at the system clock / 8 (PROFILE_NOW): fine, for summing small
 *     pieces of work. A scanline is PROFILE_TICKS_PER_LINE of its ticks.
 */

#pragma once

#include <stdint.h>
#include <hwregs_c.h>

#define PROFILE_TICKS_PER_LINE (2146 / 8)   /* 33.87 MHz / 15734 Hz, / 8 */
#define PROFILE_NOW() ((uint16_t) TIMER_VALUE(2))

/* Timer 2: free-running at the system clock / 8. */
static inline void profile_init(void) {
	TIMER_CTRL(2) = 0x0200;
}
