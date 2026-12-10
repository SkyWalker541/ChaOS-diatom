/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ChaOS: the DualShock's ANALOG button, pressed for the player from the
 * launcher's game menu (PRESSANALOG, proto=13).
 *
 * PCSX-ReARMed has no call for it. It toggles the pad's analog mode when the
 * buttons held equal its pcsx_rearmed_analog_combo option, which is off by
 * default, so no combo the player presses can flip the mode by accident. A
 * press is three frames, one step at each input poll, which PCSX makes before
 * reading the pad and, later in the same frame, its options:
 *
 *   ASKED -> ARMED   the combo option set to L3+R3; the core takes it after
 *                    this frame's input, so this frame's buttons can't trip it
 *   ARMED -> HOLD    this frame the pad reads L3 and R3 and nothing else: the
 *                    toggle, once (PCSX waits for a release to toggle again)
 *   HOLD  -> IDLE    the pad as it is; the option put back as it was
 *
 * PCSX says "ANALOG ON" or "ANALOG OFF" as it toggles, during the HOLD
 * frame; Diatom passes it on as ANALOG on=1|0. */
#ifndef DIATOM_ANALOG_PRESS_H
#define DIATOM_ANALOG_PRESS_H

#include <string.h>

#define ANALOG_COMBO_KEY  "pcsx_rearmed_analog_combo"
#define ANALOG_COMBO_HELD "l3+r3"

typedef enum { AP_IDLE, AP_ASKED, AP_ARMED, AP_HOLD } ap_stage;
typedef enum { AP_NOTHING, AP_SET_COMBO, AP_RESTORE } ap_action;

/* One input poll: the next stage, and what to do to the option now */
static inline ap_stage ap_step(ap_stage s, ap_action *act)
{
	*act = AP_NOTHING;
	switch (s) {
	case AP_ASKED: *act = AP_SET_COMBO; return AP_ARMED;
	case AP_ARMED: return AP_HOLD;
	case AP_HOLD:  *act = AP_RESTORE;   return AP_IDLE;
	default:       return AP_IDLE;
	}
}

/* The core's message as it toggles, read only in the HOLD frame: 1 analog,
 * 0 digital, -1 not that message */
static inline int ap_said(const char *msg)
{
	if (!msg) return -1;
	if (!strcmp(msg, "ANALOG ON"))  return 1;
	if (!strcmp(msg, "ANALOG OFF")) return 0;
	return -1;
}

#endif
