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

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define STICKS_DEFAULT_REACH 650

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

/* HOW A STICK FEELS, each its own (the maintainer, 2026-12-31: as thorough as
 * MCON's app, and shown as it is). Three numbers, lines of sticks.cfg, only
 * those that aren't the usual:
 *
 *     dl 8     the left's dead zone: that much of a hundred from rest is nothing
 *     fl 100   its full push: from there on it is all the way
 *     cl 0     its response between the two: 1 to 10 Precise, finer near the
 *              middle, -1 to -10 Quick, more of it sooner; 0 straight
 *
 * and dr, fr and cr the right's. Every ChaOS before passes over them, as they
 * aren't five fields long. The same in chaos src/portsticks.h and chaos-diatom
 * port/port_sticks.h: keep them in step. */
typedef struct { int dead, full, curve; } stick_feel;
/* What a stick starts with, for the Hall effect sticks a Brick Pro has (the
 * maintainer, 2026-12-31). They don't wear, so they need none of the quarter
 * XInput allows a worn stick; but a spring doesn't bring one back to the same
 * place each time, so not nothing: 8%, some 60 of the 700 to 830 steps one
 * travels. All the way at 97%: no way round a stick reaches quite as far as the
 * next, and guides say 2 to 5% off the edge; the least of it that does, as
 * these are low sticks with a short way to go. And a little Precise, for the
 * same reason: on a short stick a small push is hard to hold. */
#define STICK_FEEL_USUAL { 8, 97, 2 }
#define STICK_DEAD_MAX  50
#define STICK_FULL_MIN  60
#define STICK_CURVE_MAX 10

/* True for one of those lines. A number out of its range is the usual one. */
static inline int stick_feel_line(const char *line, stick_feel feel[2])
{
	const stick_feel usual = STICK_FEEL_USUAL;
	char what, side, end;
	int v, r;

	if (sscanf(line, "%c%c %d%c", &what, &side, &v, &end) < 3 || (side != 'l' && side != 'r')) return 0;
	r = side == 'r';
	if (what == 'd')      feel[r].dead  = v >= 0 && v <= STICK_DEAD_MAX ? v : usual.dead;
	else if (what == 'f') feel[r].full  = v >= STICK_FULL_MIN && v <= 100 ? v : usual.full;
	else if (what == 'c') feel[r].curve = v >= -STICK_CURVE_MAX && v <= STICK_CURVE_MAX ? v : usual.curve;
	else return 0;
	return 1;
}

/* How far of the way a push `far` of the way (0 to 1) is, by its feel */
static inline double stick_answer(const stick_feel *f, double far)
{
	double d = f->dead / 100.0, e = f->full / 100.0, m;

	if (far <= d || far <= 0) return 0;
	m = (far - d) / (e - d);
	if (m >= 1) return 1;
	return f->curve ? pow(m, pow(2.0, f->curve / 10.0)) : m;
}

/* A stick at x, y, -1 to 1 each. The dead zone is round, by how far the stick
 * is from rest whichever way, and what is past it starts from nothing. It was
 * taken from each direction by itself until 2.9.7-test: a push nearly straight
 * lost its small half, so a walk or an aim caught on the four directions. */
static inline void stick_shape(const stick_feel *f, double x, double y, double out[2])
{
	double far = sqrt(x * x + y * y), k = far > 0 ? stick_answer(f, far) / far : 0;

	/* a corner of a square gate is past the round: both as far as they are */
	if (far > 1) k = 1;
	out[0] = x * k;
	out[1] = y * k;
}

/* A direction from rest, -1 (left, up) to 1 (right, down), nothing taken out */
static inline double stick_axis(const stick_cal *c, const int raw[4])
{
	double v, r = raw[c->idx], mid = c->mid;
	double end = (r >= mid) == (c->pos >= mid) ? c->pos : c->neg;

	if (end == mid) return 0;
	v = (r - mid) / (end - mid);              /* 0 at rest, 1 at that end */
	if (v > 1) v = 1;
	return end == c->pos ? v : -v;
}

static inline int16_t stick_out(double v)
{
	return v >= 1 ? 32767 : v <= -1 ? -32768 : (int16_t)(v < 0 ? v * 32768 : v * 32767);
}

/* A stick's two directions, `cal` left and right then up and down, by its feel */
static inline void stick_pair(const stick_cal cal[2], const int raw[4], const stick_feel *f, int16_t out[2])
{
	double v[2];

	stick_shape(f, stick_axis(&cal[0], raw), stick_axis(&cal[1], raw), v);
	out[0] = stick_out(v[0]);
	out[1] = stick_out(v[1]);
}

#endif
