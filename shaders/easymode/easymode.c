/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * CRT Shader by EasyMode, "License: GPL". On the CPU for ChaOS, 2026. See
 * easymode.h and crt-easymode.glsl.
 *
 * The GLSL with its settings that most never touch at their defaults: Gamma
 * Input 2.0 and Dilation 1.0 (so each game pixel is squared, once, and the
 * power of Gamma Input after the filter is a power of 1), the beam's width
 * 1.5 and its brightness 0.35 to 0.65, and a mask one pixel wide. Its
 * Scanline Cutoff, no scanlines from 400 lines, is one scanline for two game
 * lines instead on an interlaced game (SH_FIELD_MAX), as crt-lottes-fast has.
 *
 * Each game line is filtered across to the screen's width once, and the
 * screen rows it reaches blend two of them. The last power is a table by the
 * float's own exponent and its top eight bits, so it is as fine in the dark,
 * where the curve is steep, as in the light.
 */
#include "easymode.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

const sh_param em_params[EM_NPARAMS] = {
	[EM_SHARP_H] = { "SHARPNESS_H",       0.5f, 0.0f, 1.0f, 0.05f },
	[EM_SHARP_V] = { "SHARPNESS_V",       1.0f, 0.0f, 1.0f, 0.05f },
	[EM_MASK]    = { "MASK_STRENGTH",     0.3f, 0.0f, 1.0f, 0.01f },
	[EM_SCAN]    = { "SCANLINE_STRENGTH", 1.0f, 0.0f, 1.0f, 0.05f },
	[EM_GAMMA]   = { "GAMMA_OUTPUT",      1.8f, 0.1f, 5.0f, 0.1f },
	[EM_BOOST]   = { "BRIGHT_BOOST",      1.2f, 1.0f, 2.0f, 0.01f },
};

#define PI 3.141592653589
#define LOW_EXP 24                      /* the table starts at 2^-24; that and less is black */
#define POW_N (LOW_EXP * 256 + 1)

typedef struct { int i[4]; float c[4]; } tap4;
typedef struct { int i, j; float f, scan; } row;

struct em_ctx {
	float p[EM_NPARAMS];
	const uint32_t *src;
	size_t pitch;
	int w, h, ow, oh, ready;
	tap4 *tx;
	row *ty;
	float *mask;                    /* red's per screen column, two over: green's is the next but one's */
	uint8_t pow[POW_N];
};

struct em_band { float *line[2]; int at[2]; int ow; uint32_t *ix; };

static double curve_distance(double x, double sharp)
{
	double s = x >= 0.5 ? 1.0 : 0.0, d = 0.25 - (x - s) * (x - s);
	double sg = x < 0.5 ? 1.0 : x > 0.5 ? -1.0 : 0.0;
	double curve = 0.5 - sqrt(d > 0.0 ? d : 0.0) * sg;

	return x + (curve - x) * sharp;
}

/* x in 2^-24..1 to its place in the table */
static inline uint32_t pow_at(float x)
{
	const float lo = 1.0f / (1 << LOW_EXP);
	union { float f; uint32_t u; } v;

	x = x < lo ? lo : x;
	v.f = x > 1.0f ? 1.0f : x;
	return (v.u >> 15) - ((127u - LOW_EXP) << 8);
}

em_ctx *em_create(void)
{
	em_ctx *c = calloc(1, sizeof *c);
	float d[EM_NPARAMS];
	int i;

	if (!c) return NULL;
	for (i = 0; i < EM_NPARAMS; i++) d[i] = em_params[i].def;
	em_set_params(c, d);
	return c;
}

void em_destroy(em_ctx *c)
{
	if (!c) return;
	free(c->tx); free(c->ty); free(c->mask);
	free(c);
}

void em_set_params(em_ctx *c, const float *v)
{
	double g;
	int i;

	memcpy(c->p, v, sizeof c->p);
	g = c->p[EM_GAMMA] < 0.1f ? 0.1 : c->p[EM_GAMMA];
	for (i = 0; i < POW_N; i++) {
		/* the middle of the span of floats that land here; the last is 1 itself */
		double x = ldexp(1.0 + ((i & 255) + (i < POW_N - 1 ? 0.5 : 0.0)) / 256.0, (i >> 8) - LOW_EXP);

		c->pow[i] = (uint8_t)sh_u8((float)(pow(x, 1.0 / g) * c->p[EM_BOOST] * 255.0));
	}
	/* black, and what is darker than the darkest color drawn (1/255 squared,
	 * dimmed): black at any gamma, where the table's first step was 2 at 2.4 */
	c->pow[0] = 0;
	c->w = 0;
	c->ready = 0;
}

static int tables(em_ctx *c, int w, int h, int ow, int oh)
{
	const float *p = c->p;
	int fold = h > SH_FIELD_MAX ? 2 : 1, X, Y, k;

	free(c->tx); free(c->ty); free(c->mask);
	c->tx = malloc(sizeof *c->tx * (size_t)ow);
	c->ty = malloc(sizeof *c->ty * (size_t)oh);
	c->mask = malloc(sizeof *c->mask * ((size_t)ow + 2));
	if (!c->tx || !c->ty || !c->mask) return -1;
	for (X = 0; X < ow; X++) {
		double u = (X + 0.5) * w / ow - 0.5, i = floor(u);
		double x = curve_distance(u - i, (double)p[EM_SHARP_H] * p[EM_SHARP_H]);
		double a[4] = { 1.0 + x, x, 1.0 - x, 2.0 - x }, sum = 0.0;

		for (k = 0; k < 4; k++) {
			a[k] = fabs(a[k] * PI);
			if (a[k] < 1e-5) a[k] = 1e-5;
			a[k] = 2.0 * sin(a[k]) * sin(a[k] * 0.5) / (a[k] * a[k]);
			sum += a[k];
		}
		for (k = 0; k < 4; k++) {
			int s = (int)i - 1 + k;

			c->tx[X].c[k] = (float)(a[k] / sum);
			c->tx[X].i[k] = s < 0 ? 0 : s > w - 1 ? w - 1 : s;
		}
	}
	for (X = 0; X < ow + 2; X++) c->mask[X] = X % 3 == 0 ? 1.0f : 1.0f - p[EM_MASK];
	for (Y = 0; Y < oh; Y++) {
		double v = (Y + 0.5) * h / oh, u = v - 0.5, i = floor(u);
		row *r = &c->ty[Y];
		double wave = cos(v / fold * 2.0 * PI) * 0.5 + 0.5;

		r->f = (float)curve_distance(u - i, p[EM_SHARP_V]);
		r->i = i < 0 ? 0 : (int)i;
		r->j = (int)i + 1 > h - 1 ? h - 1 : (int)i + 1;
		r->scan = (float)(1.0 - pow(wave > 0.0 ? wave : 0.0, 1.5) * p[EM_SCAN]);
	}
	return 0;
}

int em_begin(em_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh)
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

em_band *em_band_create(void) { return calloc(1, sizeof(em_band)); }

void em_band_destroy(em_band *b)
{
	if (!b) return;
	free(b->line[0]); free(b->line[1]); free(b->ix);
	free(b);
}

static inline float lanczos(const tap4 *t, const uint32_t *in, int sh)
{
	const float k = 1.0f / 255.0f;
	float v[4], o, lo, hi;
	int i;

	for (i = 0; i < 4; i++) { v[i] = (float)(in[t->i[i]] >> sh & 255) * k; v[i] *= v[i]; }
	o = v[0] * t->c[0] + v[1] * t->c[1] + v[2] * t->c[2] + v[3] * t->c[3];
	lo = v[1] < v[2] ? v[1] : v[2];
	hi = v[1] < v[2] ? v[2] : v[1];
	return o < lo ? lo : o > hi ? hi : o;
}

/* Game line y, filtered to three rows of ow floats, 0 to 1 */
static const float *filtered(const em_ctx *c, em_band *b, int y)
{
	const uint32_t *in = c->src + (size_t)y * c->pitch;
	const int n = c->ow, k = y & 1;
	float *o = b->line[k];
	int x;

	if (b->at[k] == y) return o;
	b->at[k] = y;
	for (x = 0; x < n; x++) {
		const tap4 *t = &c->tx[x];
		uint32_t p = in[t->i[1]];

		/* flat ground, most of most pictures: the filter gives it back */
		if (p == in[t->i[0]] && p == in[t->i[2]] && p == in[t->i[3]]) {
			const float s = 1.0f / (255.0f * 255.0f);
			float r = (float)(p >> 16 & 255), g = (float)(p >> 8 & 255), l = (float)(p & 255);

			o[x] = r * r * s; o[x + n] = g * g * s; o[x + 2 * n] = l * l * s;
			continue;
		}
		o[x]         = lanczos(t, in, 16);
		o[x + n]     = lanczos(t, in, 8);
		o[x + 2 * n] = lanczos(t, in, 0);
	}
	return o;
}

int em_rows(const em_ctx *c, em_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm)
{
	const int n = c->ow;
	const pt_format f = *fm;
	/* red lit on columns 0, 3, 6; green on 1, 4; blue on 2, 5 */
	const float *restrict mr = c->mask, *restrict mg = c->mask + 2, *restrict mb = c->mask + 1;
	int Y, x;

	if (!c->ready) return -1;
	if (y0 < 0) { rows += (size_t)(-y0) * pitch; y0 = 0; }
	if (y1 > c->oh) y1 = c->oh;
	if (b->ow != n) {
		for (x = 0; x < 2; x++) {
			free(b->line[x]);
			b->line[x] = malloc(sizeof(float) * 3 * (size_t)n);
		}
		free(b->ix);
		b->ix = malloc(sizeof *b->ix * 3 * (size_t)n);
		b->ow = b->line[0] && b->line[1] && b->ix ? n : 0;
		if (!b->ow) return -1;
	}
	b->at[0] = b->at[1] = -1;       /* another frame's */
	for (Y = y0; Y < y1; Y++) {
		const row *r = &c->ty[Y];
		const float *restrict p = filtered(c, b, r->i), *restrict q = filtered(c, b, r->j);
		const float fy = r->f, scan = r->scan;
		uint32_t *restrict o = rows + (size_t)(Y - y0) * pitch, *restrict ix = b->ix;

		for (x = 0; x < n; x++) {
			float cr = p[x] + (q[x] - p[x]) * fy;
			float cg = p[x + n] + (q[x + n] - p[x + n]) * fy;
			float cb = p[x + 2 * n] + (q[x + 2 * n] - p[x + 2 * n]) * fy;
			float m = cr > cg ? cr : cg, s;

			m = m > cb ? m : cb;
			s = (m + 0.2126f * cr + 0.7152f * cg + 0.0722f * cb) * 0.5f;
			s = s < 0.35f ? 0.35f : s;
			s = s > 0.65f ? 0.65f : s;
			s = scan + (1.0f - scan) * s;
			ix[x]         = pow_at(cr * s * mr[x]);
			ix[x + n]     = pow_at(cg * s * mg[x]);
			ix[x + 2 * n] = pow_at(cb * s * mb[x]);
		}
		for (x = 0; x < n; x++)
			o[x] = sh_pack(c->pow[ix[x]], c->pow[ix[x + n]], c->pow[ix[x + 2 * n]], &f);
	}
	return 0;
}
