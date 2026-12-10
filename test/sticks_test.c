/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The Brick Pro's sticks in games (port/port_sticks.h), without a device.
 *
 * What broke: uncalibrated, the defaults had each raw value rising toward
 * right and down, 1700 each way, so on the maintainer's Brick Pro every
 * direction was backwards until Calibrate Sticks was run, and a full push
 * reached about half way (2026-12-09). Its calibration is the reference: the
 * defaults must agree with it on which way is which, and a stick pushed to
 * its end must read as the end. */
#include "../port/port_sticks.h"

#include <stdio.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { fprintf(stderr, "sticks_test: %s\n", m); fails++; } } while (0)

int main(void)
{
	/* lx, ly, rx, ry as that Pro's sticks.cfg has them */
	static const stick_cal pro[4] = {
		{ 0, 2834, 2005, 1272 }, { 1, 2961, 2027, 1331 },
		{ 2, 3118, 2070, 1010 }, { 3, 3153, 2054, 1101 },
	};
	int d;

	for (d = 0; d < 4; d++) {
		stick_cal c;
		int rest[4] = { pro[0].mid, pro[1].mid, pro[2].mid, pro[3].mid };
		int toward_neg[4], toward_pos[4], k;

		sticks_default(&c, d, pro[d].mid);
		for (k = 0; k < 4; k++) { toward_neg[k] = rest[k]; toward_pos[k] = rest[k]; }
		toward_neg[d] = pro[d].neg;   /* pushed fully left (or up) */
		toward_pos[d] = pro[d].pos;   /* pushed fully right (or down) */

		CHECK(stick_value(&c, rest) == 0, "uncalibrated, a stick at rest is not centred");
		CHECK(stick_value(&c, toward_neg) == -32768, "uncalibrated, full left or up isn't the end that way");
		CHECK(stick_value(&c, toward_pos) == 32767, "uncalibrated, full right or down isn't the end that way");
		/* and calibrated, the same */
		CHECK(stick_value(&pro[d], toward_neg) == -32768 && stick_value(&pro[d], toward_pos) == 32767,
		      "calibrated, the ends are wrong");
	}
	/* Within the dead zone: still centre; just past it: a little that way */
	{
		stick_cal c;
		int r[4] = { 2005, 2027, 2070, 2054 };

		sticks_default(&c, 0, 2005);
		r[0] = 2005 - 70;   /* under an eighth of 650 toward the right */
		CHECK(stick_value(&c, r) == 0, "a stick inside the dead zone moved");
		r[0] = 2005 - 200;
		CHECK(stick_value(&c, r) > 0, "a little to the right read as left or nothing");
	}
	/* A calibration with an end at its rest (damaged) reads as centre, not a crash */
	{
		stick_cal c = { 0, 2000, 2000, 1200 };
		int r[4] = { 2500, 0, 0, 0 };

		CHECK(stick_value(&c, r) == 0, "an end at rest gave a direction");
	}
	/* Left Stick as D-Pad off gives the plain pad, on or unsaid the DualShock
	 * (off gave the DualShock, and the d-pad didn't steer: 2026-12-10) */
	CHECK(stick_pad(517, 0, true) == 0, "off still gave the DualShock");
	CHECK(stick_pad(517, 1, true) == 517, "on lost the DualShock");
	CHECK(stick_pad(517, -1, true) == 517, "unsaid lost the DualShock");
	CHECK(stick_pad(517, 1, false) == 0, "a Brick without sticks got a DualShock");
	CHECK(stick_pad(0, 1, true) == 0, "a core with no DualShock got one");
	if (fails) return 1;
	printf("ok: the Brick Pro's sticks run the right way in games, calibrated or not\n");
	return 0;
}
