/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The DualShock's ANALOG button, pressed from the game menu (src/analog_press.h),
 * without a device.
 *
 * New with the button (2026-12-10). In Colin McRae Rally 2.0 the d-pad didn't
 * steer: the game had put the DualShock in analog mode, and a player had no
 * ANALOG button to press. What must hold: the combo option is set a frame
 * before the pad reads L3+R3, so the core has it when they are read; L3+R3 are
 * held exactly one frame, so it toggles once; the option is put back the
 * frame after; and only PCSX's own words count as its answer. */
#include "../src/analog_press.h"

#include <stdio.h>

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL: %s\n", what); fails++; } } while (0)

int main(void)
{
	ap_stage s = AP_ASKED;
	ap_action a;
	int held = 0, set_at = -1, restore_at = -1, f;

	/* five frames from the press, one input poll each */
	for (f = 0; f < 5; f++) {
		s = ap_step(s, &a);
		if (a == AP_SET_COMBO) set_at = f;
		if (a == AP_RESTORE)   restore_at = f;
		if (s == AP_HOLD) { held++; CHECK(set_at >= 0 && set_at < f, "L3+R3 held before the combo was set"); }
	}
	CHECK(held == 1, "L3+R3 not held exactly one frame");
	CHECK(set_at == 0, "the combo wasn't set at the first poll");
	CHECK(restore_at == 2, "the option wasn't put back the frame after the press");
	CHECK(s == AP_IDLE, "the press didn't end");

	s = ap_step(AP_IDLE, &a);
	CHECK(s == AP_IDLE && a == AP_NOTHING, "an idle pad did something");

	CHECK(ap_said("ANALOG ON") == 1 && ap_said("ANALOG OFF") == 0, "PCSX's answer misread");
	CHECK(ap_said("ANALOG ONX") < 0 && ap_said("Disc 2") < 0 && ap_said(NULL) < 0,
	      "another message read as the answer");
	CHECK(!strcmp(ANALOG_COMBO_HELD, "l3+r3"), "the combo isn't one PCSX offers as L3+R3");

	if (fails) return 1;
	printf("ok: the ANALOG button toggles once, a frame after its combo is set, and is put back\n");
	return 0;
}
