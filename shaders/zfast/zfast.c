/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * zfast_crt_standard - A simple, fast CRT shader.
 * Copyright (C) 2017 Greg Hogan (SoltanGris42)
 * On the CPU for ChaOS, 2026. See zfast.h and zfast_crt.glsl.
 *
 *   p      = the texture coordinate, pulled toward the pixel's middle
 *            (i + 4 f^3), across by all but BLURSCALEX of the way
 *   colour = the game there, bilinear
 *   out    = colour * mix(scanLineWeight * mask, scanLineWeightB, colour . maskFade)
 *
 * Across and down come apart: each game line is stretched to the screen's
 * width once, as three rows of floats, and the screen rows it reaches (four
 * or so) blend two of them. An interlaced game (SH_FIELD_MAX) has one
 * scanline for two of its lines. The GLSL's 1.0001 on the coordinate, which
 * keeps a GPU's rounding off the pixels' edges, isn't needed here.
 */
#include "zfast.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

const sh_param zf_params[ZF_NPARAMS] = {
	[ZF_BLUR]      = { "BLURSCALEX",  0.30f, 0.0f, 1.0f,  0.05f },
	[ZF_LOWLUM]    = { "LOWLUMSCAN",  6.0f,  0.0f, 10.0f, 0.5f },
	[ZF_HILUM]     = { "HILUMSCAN",   8.0f,  0.0f, 50.0f, 1.0f },
	[ZF_BOOST]     = { "BRIGHTBOOST", 1.25f, 0.5f, 1.5f,  0.05f },
	[ZF_MASK_DARK] = { "MASK_DARK",   0.25f, 0.0f, 1.0f,  0.05f },
	[ZF_MASK_FADE] = { "MASK_FADE",   0.8f,  0.0f, 1.0f,  0.05f },
};

typedef struct { int i, j; float f; } tap;      /* two game pixels, and the second's share */
typedef struct { tap t; float dim, lit; } row;  /* a screen row's lines and two weights */

struct zf_ctx {
	float p[ZF_NPARAMS];
	const uint32_t *src;
	size_t pitch;
	int w, h, ow, oh, ready;
	tap *tx;
	row *ty;
	float *mask;        /* per screen column */
};

struct zf_band { float *line[2]; int at[2]; int ow; };   /* game lines at[], stretched */

zf_ctx *zf_create(void)
{
	zf_ctx *c = calloc(1, sizeof *c);
	int i;
	if (c) for (i = 0; i < ZF_NPARAMS; i++) c->p[i] = zf_params[i].def;
	return c;
}

void zf_destroy(zf_ctx *c)
{
	if (!c) return;
	free(c->tx); free(c->ty); free(c->mask);
	free(c);
}

void zf_set_params(zf_ctx *c, const float *v)
{
	memcpy(c->p, v, sizeof c->p);
	c->w = 0;
	c->ready = 0;
}

static tap tap_at(double u, int n)
{
	tap t;
	double k = floor(u - 0.5);

	t.f = (float)(u - 0.5 - k);
	t.i = (int)k; t.j = t.i + 1;
	if (t.i < 0) t.i = 0;
	if (t.j < 0) t.j = 0;
	if (t.i > n - 1) t.i = n - 1;
	if (t.j > n - 1) t.j = n - 1;
	return t;
}

static int tables(zf_ctx *c, int w, int h, int ow, int oh)
{
	const float *p = c->p;
	int fold = h > SH_FIELD_MAX ? 2 : 1, X, Y;

	free(c->tx); free(c->ty); free(c->mask);
	c->tx = malloc(sizeof *c->tx * (size_t)ow);
	c->ty = malloc(sizeof *c->ty * (size_t)oh);
	c->mask = malloc(sizeof *c->mask * (size_t)ow);
	if (!c->tx || !c->ty || !c->mask) return -1;
	for (X = 0; X < ow; X++) {
		double u = (X + 0.5) * w / ow, i = floor(u) + 0.5, f = u - i, q = i + 4.0 * f * f * f;

		c->tx[X] = tap_at(q + (u - q) * p[ZF_BLUR], w);
		c->mask[X] = X & 1 ? 1.0f : 1.0f - p[ZF_MASK_DARK];     /* FINEMASK, as it is shipped */
	}
	for (Y = 0; Y < oh; Y++) {
		double v = (Y + 0.5) * h / oh, i = floor(v) + 0.5, f = v - i, s = v / fold, yy;
		row *r = &c->ty[Y];

		r->t = tap_at(i + 4.0 * f * f * f, h);
		s -= floor(s) + 0.5;
		s *= s; yy = s * s;
		r->dim = (float)(p[ZF_BOOST] - p[ZF_LOWLUM] * (s - 2.05 * yy));
		r->lit = (float)(1.0 - p[ZF_HILUM] * (yy - 2.8 * yy * s));
	}
	return 0;
}

int zf_begin(zf_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh)
{
	c->ready = 0;
	if (w <= 0 || h <= 0 || ow < 1 || oh < 1) return -1;
	if (w != c->w || h != c->h || ow != c->ow || oh != c->oh) {
		c->w = 0;
		if (tables(c, w, h, ow, oh)) return -1;
		c->w = w; c->h = h; c->ow = ow; c->oh = oh;
	}
	c->src = src; c->pitch = pitch;
	c->ready = 1;
	return 0;
}

zf_band *zf_band_create(void) { return calloc(1, sizeof(zf_band)); }

void zf_band_destroy(zf_band *b)
{
	if (!b) return;
	free(b->line[0]); free(b->line[1]);
	free(b);
}

/* Game line y as three rows of ow floats, 0 to 255 */
static const float *stretched(const zf_ctx *c, zf_band *b, int y)
{
	const uint32_t *in = c->src + (size_t)y * c->pitch;
	const tap *t = c->tx;
	const int n = c->ow, k = y & 1;
	float *o = b->line[k];
	int x;

	if (b->at[k] == y) return o;
	b->at[k] = y;
	for (x = 0; x < n; x++) {
		uint32_t p = in[t[x].i], q = in[t[x].j];
		float f = t[x].f, r = (float)(p >> 16 & 255), g = (float)(p >> 8 & 255), l = (float)(p & 255);

		o[x]         = r + ((float)(q >> 16 & 255) - r) * f;
		o[x + n]     = g + ((float)(q >> 8 & 255) - g) * f;
		o[x + 2 * n] = l + ((float)(q & 255) - l) * f;
	}
	return o;
}

int zf_rows(const zf_ctx *c, zf_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm)
{
	const int n = c->ow;
	const pt_format f = *fm;
	const float fade = 0.3333f * c->p[ZF_MASK_FADE] / 255.0f, *restrict mask = c->mask;
	int Y, x;

	if (!c->ready) return -1;
	if (y0 < 0) { rows += (size_t)(-y0) * pitch; y0 = 0; }
	if (y1 > c->oh) y1 = c->oh;
	if (b->ow != n) {
		for (x = 0; x < 2; x++) {
			free(b->line[x]);
			b->line[x] = malloc(sizeof(float) * 3 * (size_t)n);
		}
		b->ow = b->line[0] && b->line[1] ? n : 0;
		if (!b->ow) return -1;
	}
	b->at[0] = b->at[1] = -1;       /* another frame's */
	for (Y = y0; Y < y1; Y++) {
		const row *r = &c->ty[Y];
		const float *restrict p = stretched(c, b, r->t.i), *restrict q = stretched(c, b, r->t.j);
		const float fy = r->t.f, dim = r->dim, lit = r->lit;
		uint32_t *restrict o = rows + (size_t)(Y - y0) * pitch;

		for (x = 0; x < n; x++) {
			float cr = p[x] + (q[x] - p[x]) * fy;
			float cg = p[x + n] + (q[x + n] - p[x + n]) * fy;
			float cb = p[x + 2 * n] + (q[x + 2 * n] - p[x + 2 * n]) * fy;
			float d = dim * mask[x], k = d + (lit - d) * ((cr + cg + cb) * fade);

			o[x] = sh_pack(sh_u8(cr * k), sh_u8(cg * k), sh_u8(cb * k), &f);
		}
	}
	return 0;
}
