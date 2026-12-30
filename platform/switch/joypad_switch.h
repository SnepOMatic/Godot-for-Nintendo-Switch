/**************************************************************************/
/*  joypad_switch.h                                                       */
/**************************************************************************/

#pragma once

#include "core/input/input.h"
#include "switch_keymap.h"
#include "switch_pad_history.h"
#include "switch_wrapper.h"

#define JOYPADS_MAX 8

class JoypadSwitch {
	PadState pads[JOYPADS_MAX];
	bool connected[JOYPADS_MAX] = {};
	SwitchPadHistory history[JOYPADS_MAX];
	u64 prev_held[JOYPADS_MAX] = {};
	u64 pending_release[JOYPADS_MAX] = {}; // Taps: released on the next frame.
	SwitchKeymap keymap; // Player 1 buttons -> keyboard keys (switch_keymap.h).
	bool minus_pressed = false;
	bool ignore_requested = false;
	u64 ignored[JOYPADS_MAX] = {};

public:
	void process();

	// While a text field is being edited, '-' opens the system keyboard
	// (DisplayServerSwitch): it is kept from the game (as a joypad button and
	// as its mapped key) and reported here instead, once per press.
	bool text_input_active = false;
	// Buttons held now do nothing until they are released (the system keyboard just closed).
	void ignore_held_buttons() { ignore_requested = true; }
	bool take_minus_press() {
		const bool p = minus_pressed;
		minus_pressed = false;
		return p;
	}

	JoypadSwitch();
	~JoypadSwitch() {}
};
