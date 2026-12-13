/* The controllers: what is held, and what was pressed since the last poll. */

#pragma once

#include <stdint.h>
#include <psxpad.h>

typedef struct {
	uint16_t held;      /* PAD_* bits */
	uint16_t pressed;   /* held now, not at the last poll */
} PadState;

void input_init(void);
void input_poll(PadState pads[2]);
