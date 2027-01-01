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
#include <stdlib.h>

static int fails;
/* one direction, the stick's other at rest */
static int16_t stick_value(const stick_cal *c, const int raw[4])
{
	stick_cal pair[2] = { *c, { c->idx ^ 1, 1, 0, -1 } };
	int r[4] = { raw[0], raw[1], raw[2], raw[3] };
	int16_t out[2];

	r[c->idx ^ 1] = 0;
	stick_pair(pair, r, &(stick_feel)STICK_FEEL_USUAL, out);
	return out[0];
}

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
		r[0] = 2005 - 50;   /* under 8% of 650 toward the right */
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
	{	/* how it feels: the lines, the numbers out of range, and the shape */
		stick_feel f[2] = { STICK_FEEL_USUAL, STICK_FEEL_USUAL };
		double a[2], b[2], c[2];
		int i, last = -1;

		CHECK(stick_feel_line("dl 30\n", f) && f[0].dead == 30 && f[1].dead == 8, "dl isn't the left's alone");
		CHECK(stick_feel_line("fr 80", f) && f[1].full == 80 && f[0].full == 97, "fr isn't the right's alone");
		CHECK(stick_feel_line("cr -4\n", f) && f[1].curve == -4 && f[0].curve == 2, "cr isn't the right's alone");
		CHECK(!stick_feel_line("lx 0 2834 2005 1272\n", f) && !stick_feel_line("# dl 20\n", f) && !stick_feel_line("", f) &&
		      f[0].dead == 30, "another line was taken for how it feels");
		CHECK(stick_feel_line("dl 90", f) && f[0].dead == 8 && stick_feel_line("fl 5", f) && f[0].full == 97 &&
		      stick_feel_line("cl 99", f) && f[0].curve == 2, "a number out of range was kept");
		f[0] = (stick_feel){ 12, 100, 0 };
		for (i = 0; i < 360; i += 5) {
			double w = i * 3.14159265 / 180;

			stick_shape(&f[0], 0.119 * cos(w), 0.119 * sin(w), a);
			stick_shape(&f[0], 0.13 * cos(w), 0.13 * sin(w), b);
			CHECK(!a[0] && !a[1], "inside the round dead zone moved");
			CHECK(hypot(b[0], b[1]) > 0 && hypot(b[0], b[1]) < 0.02, "past its edge doesn't start from nothing");
		}
		stick_shape(&f[0], 0.9, 0.09, a);
		CHECK(a[1] > 0.06, "a nearly straight push lost its small half");
		f[1] = (stick_feel){ 0, 80, 0 };
		stick_shape(&f[1], 0.81, 0, a); CHECK(a[0] == 0.81 / 0.81, "a full push point isn't all the way");
		stick_shape(&f[1], 0.01, 0, a); CHECK(a[0] > 0, "with no dead zone, a little is nothing");
		for (i = 0; i <= 100; i++) {
			f[1] = (stick_feel){ 8, 97, 0 };  stick_shape(&f[1], i / 100.0, 0, a);
			f[1].curve = 5;                    stick_shape(&f[1], i / 100.0, 0, b);
			f[1].curve = -5;                   stick_shape(&f[1], i / 100.0, 0, c);
			CHECK(b[0] <= a[0] && a[0] <= c[0], "Precise isn't under, or Quick isn't over");
			CHECK((int)(c[0] * 1000) >= last, "further isn't more");
			last = (int)(c[0] * 1000);
		}
		CHECK(a[0] == 1 && b[0] == 1 && c[0] == 1, "the end isn't the end with a curve");
		stick_shape(&f[1], 1, 1, a); CHECK(a[0] == 1 && a[1] == 1, "a corner isn't both ends");
		stick_shape(&f[1], -0.5, 0.25, a); CHECK(a[0] < 0 && fabs(a[1] / a[0] + 0.5) < 1e-9, "a curve turned the push");
	}
	if (fails) return 1;
	printf("ok: the Brick Pro's sticks run the right way in games, calibrated or not\n");
	return 0;
}
