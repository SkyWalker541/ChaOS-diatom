/* Soft CRT and Bright CRT (ChaOS, 2026). See tv.h.
 *
 *   colour = the game between its nearest pixels, stepping from one to the
 *            next over `blur` of a pixel, across and down
 *   gap    = 0 in the middle of a line, 1 halfway to the next, smooth between
 *   out    = colour * mask * (gain - gap * lines * (1 - glow * brightest))
 *
 * Bright CRT squares the colour first and takes the root after, which is near
 * enough a tube's own curve and cheap. The gain makes up what the lines and
 * the mask take away. An interlaced game (SH_FIELD_MAX) has one line for two
 * of its own.
 *
 * Each game line is stretched to the screen's width once, as three rows of
 * floats, and the screen rows it reaches blend two of them. */
#include "tv.h"
#include "shade_v8.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* the launcher's names and defaults are the same (chaos src/look.c) */
const sh_param tv_soft_params[TV_NPARAMS] = {
	[TV_BRIGHT] = { "soft_brightness", 1.10f, 0.5f, 2.0f, 0.05f },
	[TV_LINES]  = { "soft_lines",      0.45f, 0.0f, 1.0f, 0.05f },
	[TV_GLOW]   = { "soft_glow",       0.60f, 0.0f, 1.0f, 0.05f },
	[TV_MASK]   = { "soft_mask",       0.20f, 0.0f, 1.0f, 0.05f },
	[TV_BLUR]   = { "soft_blur",       1.00f, 0.0f, 1.0f, 0.05f },
};
const sh_param tv_bright_params[TV_NPARAMS] = {
	[TV_BRIGHT] = { "bright_brightness", 1.80f, 0.5f, 2.0f, 0.05f },
	[TV_LINES]  = { "bright_lines",      0.95f, 0.0f, 1.0f, 0.05f },
	[TV_GLOW]   = { "bright_glow",       0.70f, 0.0f, 1.0f, 0.05f },
	[TV_MASK]   = { "bright_mask",       0.30f, 0.0f, 1.0f, 0.05f },
	[TV_BLUR]   = { "bright_blur",       0.20f, 0.0f, 1.0f, 0.05f },
};

typedef struct { int i, j; int16_t f; } tap;      /* two game pixels, and the second's share */
typedef struct { tap t; float gap; } row;

struct tv_ctx {
	float p[TV_NPARAMS];
	int light;
	const uint32_t *src;
	size_t pitch;
	int w, h, ow, oh, ready;
	int *xi, *xj;           /* a screen column's two game pixels, */
	int16_t *xf;            /* and the second's share */
	row *ty;
	int16_t *mask;          /* three rows, ow in eights: red's, green's, blue's */
};

struct tv_band { int16_t *line[2]; int at[2]; int ow; };

tv_ctx *tv_create(int light)
{
	const sh_param *d = light ? tv_bright_params : tv_soft_params;
	tv_ctx *c = calloc(1, sizeof *c);
	int i;

	if (!c) return NULL;
	c->light = light;
	for (i = 0; i < TV_NPARAMS; i++) c->p[i] = d[i].def;
	return c;
}

void tv_destroy(tv_ctx *c)
{
	if (!c) return;
	free(c->xi); free(c->xj); free(c->xf); free(c->ty); free(c->mask);
	free(c);
}

void tv_set_params(tv_ctx *c, const float *v)
{
	const sh_param *d = c->light ? tv_bright_params : tv_soft_params;
	int i;

	/* a file written by hand can say anything */
	for (i = 0; i < TV_NPARAMS; i++) c->p[i] = v[i] >= d[i].min ? v[i] <= d[i].max ? v[i] : d[i].max : d[i].min;
	c->w = 0;
	c->ready = 0;
}

/* The pixels either side of `u` (in game pixels), among n, stepping from one to
 * the next over `blur` of the way between their middles */
static int16_t share(double v) { return (int16_t)lrint((v < 0 ? 0 : v > 1 ? 1 : v) * ONE); }

static tap tap_at(double u, int n, double blur)
{
	double k = floor(u - 0.5), s = u - 0.5 - k;
	tap t = { (int)k, (int)k + 1, 0 };

	if (blur < 0.01) blur = 0.01;
	s = (s - 0.5) / blur + 0.5;
	t.f = share(s);
	t.i = t.i < 0 ? 0 : t.i > n - 1 ? n - 1 : t.i;
	t.j = t.j < 0 ? 0 : t.j > n - 1 ? n - 1 : t.j;
	return t;
}

static int tables(tv_ctx *c, int w, int h, int ow, int oh)
{
	const float dim = 1.0f - c->p[TV_MASK];
	int fold = h > SH_FIELD_MAX ? 2 : 1, wide = (ow + 7) & ~7, X, Y, k;

	free(c->xi); free(c->xj); free(c->xf); free(c->ty); free(c->mask);
	c->xi = malloc(sizeof *c->xi * (size_t)ow);
	c->xj = malloc(sizeof *c->xj * (size_t)ow);
	c->xf = calloc((size_t)wide, sizeof *c->xf);
	c->ty = malloc(sizeof *c->ty * (size_t)oh);
	c->mask = calloc(3 * (size_t)wide, sizeof *c->mask);
	if (!c->xi || !c->xj || !c->xf || !c->ty || !c->mask) return -1;
	for (X = 0; X < ow; X++) {
		const tap t = tap_at((X + 0.5) * w / ow, w, c->p[TV_BLUR]);

		c->xi[X] = t.i; c->xj[X] = t.j; c->xf[X] = t.f;
		for (k = 0; k < 3; k++)
			c->mask[X + k * wide] = share(c->light ? (X % 3 == k ? 1.0f : dim) : X & 1 ? dim : 1.0f);
	}
	for (Y = 0; Y < oh; Y++) {
		double v = (Y + 0.5) * h / oh, g = v / fold;

		c->ty[Y].t = tap_at(v, h, 0.5);
		g = fabs((g - floor(g)) * 2.0 - 1.0);
		c->ty[Y].gap = (float)(g * g * (3.0 - 2.0 * g));
	}
	return 0;
}

int tv_begin(tv_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh)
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

tv_band *tv_band_create(void) { return calloc(1, sizeof(tv_band)); }

void tv_band_destroy(tv_band *b)
{
	if (!b) return;
	free(b->line[0]); free(b->line[1]);
	free(b);
}

/* Game line y as three rows across the screen */
static const int16_t *stretched(const tv_ctx *c, tv_band *b, int y)
{
	const uint32_t *in = c->src + (size_t)y * c->pitch;
	const int *restrict ti = c->xi, *restrict tj = c->xj;
	const int n = c->ow, k = y & 1, wide = (n + 7) & ~7;
	int16_t *o = b->line[k];
	int x, i;

	if (b->at[k] == y) return o;
	b->at[k] = y;
	for (x = 0; x < n; x += 8) {
		const int e = n - x < 8 ? n - x : 8;
		const v8 f = GET(c->xf + x), low = ALL(255);
		v8 a[3], z[3];
		uint32_t p[8] = { 0 }, q[8] = { 0 };

		for (i = 0; i < e; i++) { p[i] = in[ti[x + i]]; q[i] = in[tj[x + i]]; }
		{
			int16_t t[6][8];

			for (i = 0; i < 8; i++) {
				t[0][i] = (int16_t)(p[i] >> 16 & 255); t[1][i] = (int16_t)(p[i] >> 8 & 255); t[2][i] = (int16_t)(p[i] & 255);
				t[3][i] = (int16_t)(q[i] >> 16 & 255); t[4][i] = (int16_t)(q[i] >> 8 & 255); t[5][i] = (int16_t)(q[i] & 255);
			}
			for (i = 0; i < 3; i++) { a[i] = GET(t[i]) & low; z[i] = GET(t[i + 3]) & low; }
		}
		for (i = 0; i < 3; i++) {
			a[i] = c->light ? squared(a[i]) : a[i] * 128 + (a[i] >> 1); z[i] = c->light ? squared(z[i]) : z[i] * 128 + (z[i] >> 1);
			PUT(o + x + i * wide, a[i] + mul(z[i] - a[i], f));
		}
	}
	return o;
}

int tv_rows(const tv_ctx *c, tv_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm)
{
	const int n = c->ow, wide = (n + 7) & ~7, light = c->light;
	const pt_format f = *fm;
	const float gain = c->p[TV_BRIGHT];
	const v8 half = ALL(share(gain / 2)), glow = ALL(share(c->p[TV_GLOW]));
	const int16_t *mr = c->mask, *mg = mr + wide, *mb = mg + wide;
	int Y, x;

	if (!c->ready) return -1;
	if (y0 < 0) { rows += (size_t)(-y0) * pitch; y0 = 0; }
	if (y1 > c->oh) y1 = c->oh;
	if (b->ow != n) {
		for (x = 0; x < 2; x++) {
			free(b->line[x]);
			b->line[x] = malloc(sizeof(int16_t) * 3 * (size_t)wide);
		}
		b->ow = b->line[0] && b->line[1] ? n : 0;
		if (!b->ow) return -1;
	}
	b->at[0] = b->at[1] = -1;       /* another frame's */
	for (Y = y0; Y < y1; Y++) {
		const row *r = &c->ty[Y];
		const int16_t *p = stretched(c, b, r->t.i), *q = stretched(c, b, r->t.j);
		const v8 fy = ALL(r->t.f), dark = ALL(share(r->gap * c->p[TV_LINES] * gain / 2)), all = ALL(ONE);
		uint32_t *o = rows + (size_t)(Y - y0) * pitch, last[8];

		for (x = 0; x < n; x += 8) {
			v8 cr = GET(p + x), cg = GET(p + x + wide), cb = GET(p + x + 2 * wide), top, k;

			cr += mul(GET(q + x) - cr, fy); cg += mul(GET(q + x + wide) - cg, fy); cb += mul(GET(q + x + 2 * wide) - cb, fy);
			top = most(cr, most(cg, cb));
			k = half - mul(dark, all - mul(glow, top));
			/* (k is half what it should be, and `raised` has 1 as 2048) */
			cr = raised(cr, plus(mul(GET(mr + x), k), ALL(4)) >> 3);
			cg = raised(cg, plus(mul(GET(mg + x), k), ALL(4)) >> 3);
			cb = raised(cb, plus(mul(GET(mb + x), k), ALL(4)) >> 3);
			if (light) { cr = root255(cr); cg = root255(cg); cb = root255(cb); }
			else { cr = to255(cr); cg = to255(cg); cb = to255(cb); }
			if (x + 8 <= n) put8(o + x, cr, cg, cb, &f);
			else {
				put8(last, cr, cg, cb, &f);
				memcpy(o + x, last, (size_t)(n - x) * sizeof *o);
			}
		}
	}
	return 0;
}
