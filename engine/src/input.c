#include <psxapi.h>
#include "input.h"

static uint8_t pad_buf[2][34];

void input_init(void) {
	InitPAD(pad_buf[0], sizeof(pad_buf[0]), pad_buf[1], sizeof(pad_buf[1]));
	StartPAD();
	ChangeClearPAD(0);
}

void input_poll(PadState pads[2]) {
	for (int i = 0; i < 2; i++) {
		const PADTYPE *pad = (const PADTYPE *) pad_buf[i];
		/* Buttons are active low; a port with nothing in it reads as none held. */
		const uint16_t held = pad->stat == 0 ? (uint16_t) ~pad->btn : 0;
		pads[i].pressed = held & ~pads[i].held;
		pads[i].held = held;
	}
}
