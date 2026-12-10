/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ChaOS: the Brick Pro's sticks in games, before and after Calibrate Sticks.
 *
 * brick-pad reports each stick axis raw, 0 to 4095 (port/brick.c). ChaOS's
 * Calibrate Sticks learns each direction's raw axis, its ends and its rest
 * into sticks.cfg; without it, sticks_default: each raw axis its own, at
 * rest where it reads as the game begins, and - as a Brick Pro wires them -
 * its value FALLING toward the right and toward down, STICKS_DEFAULT_REACH
 * each way.
 *
 * What broke: the defaults had the value rising, 1700 each way, so in games
 * every direction was backwards until the sticks were calibrated, and a
 * stick pushed to its end reached only about half way (the maintainer's
 * Brick Pro, 2026-12-09; its calibration: left X 2834 at the left, 2005 at
 * rest, 1272 at the right, and the other three the same way). The
 * shortest way any of its four went from rest was 696 (left Y, down); 650,
 * a little under it, leaves room for another Pro's stick going less far.
 *
 * The launcher has the same two (chaos src/portsticks.h,
 * PORTSTICKS_DEFAULT_REACH and portsticks_default), for its menus and for
 * ports: keep them in step.
 *
 * No SDL or kernel headers, so test/sticks_test.c can test it. */
#ifndef DIATOM_PORT_STICKS_H
#define DIATOM_PORT_STICKS_H

#include <stdbool.h>
#include <stdint.h>

#define STICKS_DEFAULT_REACH 650
#define STICK_DEAD           0.125

/* A direction: its raw axis (index), and the raw values at its left or up
 * end, at rest, and at its right or down end, as a line of sticks.cfg */
typedef struct { int idx, neg, mid, pos; } stick_cal;

static inline void sticks_default(stick_cal *c, int axis, int rest)
{
	c->idx = axis;
	c->mid = rest;
	c->neg = rest + STICKS_DEFAULT_REACH;   /* the left or up end */
	c->pos = rest - STICKS_DEFAULT_REACH;   /* the right or down end */
}

/* One direction, -32768 (left, up) to 32767 (right, down), the dead zone out */
static inline int16_t stick_value(const stick_cal *c, const int raw[4])
{
	double v, r = raw[c->idx], mid = c->mid;
	double end = (r >= mid) == (c->pos >= mid) ? c->pos : c->neg;
	bool plus = end == c->pos;

	if (end == mid) return 0;
	v = (r - mid) / (end - mid);              /* 0 at rest, 1 at that end */
	if (v > 1) v = 1;
	if (v < STICK_DEAD) return 0;
	v = (v - STICK_DEAD) / (1 - STICK_DEAD);
	return (int16_t)(plus ? v * 32767 : -v * 32768);
}

/* Which pad a game is given: the core's pad with sticks (the PlayStation's
 * DualShock) on a device with sticks, unless Left Stick as D-Pad is off (0),
 * which hands the game back to the d-pad: a plain pad, the stick doing
 * nothing. 1 is on, -1 not said; 0 for "the core's ordinary pad". Before
 * this, off still gave the DualShock, so in Colin McRae Rally 2.0 the stick
 * steered and the d-pad didn't (the maintainer's Brick Pro, 2026-12-10). */
static inline unsigned stick_pad(unsigned with_sticks, int stick_dpad, bool has_sticks)
{
	return has_sticks && stick_dpad != 0 ? with_sticks : 0;
}

#endif
