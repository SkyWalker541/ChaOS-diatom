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

typedef struct { int i, j; float f; } tap;      /* two game pixels, and the second's share */
typedef struct { tap t; float gap; } row;

struct tv_ctx {
	float p[TV_NPARAMS];
	int light;
	const uint32_t *src;
	size_t pitch;
	int w, h, ow, oh, ready;
	tap *tx;
	row *ty;
	float *mask;            /* three rows of ow: red's, green's, blue's */
	float level[256];       /* a channel as the shader works in it, 0 to 1 */
};

struct tv_band { float *line[2]; int at[2]; int ow; };

tv_ctx *tv_create(int light)
{
	const sh_param *d = light ? tv_bright_params : tv_soft_params;
	tv_ctx *c = calloc(1, sizeof *c);
	int i;

	if (!c) return NULL;
	c->light = light;
	for (i = 0; i < TV_NPARAMS; i++) c->p[i] = d[i].def;
	for (i = 0; i < 256; i++) c->level[i] = light ? (float)(i * i) / (255.0f * 255.0f) : (float)i / 255.0f;
	return c;
}

void tv_destroy(tv_ctx *c)
{
	if (!c) return;
	free(c->tx); free(c->ty); free(c->mask);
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
static tap tap_at(double u, int n, double blur)
{
	double k = floor(u - 0.5), s = u - 0.5 - k;
	tap t = { (int)k, (int)k + 1, 0.0f };

	if (blur < 0.01) blur = 0.01;
	s = (s - 0.5) / blur + 0.5;
	t.f = (float)(s < 0.0 ? 0.0 : s > 1.0 ? 1.0 : s);
	t.i = t.i < 0 ? 0 : t.i > n - 1 ? n - 1 : t.i;
	t.j = t.j < 0 ? 0 : t.j > n - 1 ? n - 1 : t.j;
	return t;
}

static int tables(tv_ctx *c, int w, int h, int ow, int oh)
{
	const float dim = 1.0f - c->p[TV_MASK];
	int fold = h > SH_FIELD_MAX ? 2 : 1, X, Y, k;

	free(c->tx); free(c->ty); free(c->mask);
	c->tx = malloc(sizeof *c->tx * (size_t)ow);
	c->ty = malloc(sizeof *c->ty * (size_t)oh);
	c->mask = malloc(sizeof *c->mask * 3 * (size_t)ow);
	if (!c->tx || !c->ty || !c->mask) return -1;
	for (X = 0; X < ow; X++) {
		c->tx[X] = tap_at((X + 0.5) * w / ow, w, c->p[TV_BLUR]);
		for (k = 0; k < 3; k++)
			c->mask[X + k * ow] = c->light ? (X % 3 == k ? 1.0f : dim) : X & 1 ? dim : 1.0f;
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

/* Game line y as three rows of ow floats, 0 to 1 */
static const float *stretched(const tv_ctx *c, tv_band *b, int y)
{
	const uint32_t *in = c->src + (size_t)y * c->pitch;
	const float *lv = c->level;
	const tap *t = c->tx;
	const int n = c->ow, k = y & 1;
	float *o = b->line[k];
	int x;

	if (b->at[k] == y) return o;
	b->at[k] = y;
	for (x = 0; x < n; x++) {
		const uint32_t p = in[t[x].i], q = in[t[x].j];
		const float f = t[x].f, r = lv[p >> 16 & 255], g = lv[p >> 8 & 255], l = lv[p & 255];

		o[x]         = r + (lv[q >> 16 & 255] - r) * f;
		o[x + n]     = g + (lv[q >> 8 & 255] - g) * f;
		o[x + 2 * n] = l + (lv[q & 255] - l) * f;
	}
	return o;
}

int tv_rows(const tv_ctx *c, tv_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm)
{
	const int n = c->ow, light = c->light;
	const pt_format f = *fm;
	const float gain = c->p[TV_BRIGHT], glow = c->p[TV_GLOW];
	const float *restrict mr = c->mask, *restrict mg = c->mask + n, *restrict mb = c->mask + 2 * n;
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
		const float fy = r->t.f, dark = r->gap * c->p[TV_LINES] * gain;
		uint32_t *restrict o = rows + (size_t)(Y - y0) * pitch;

#define BEAM \
		float cr = p[x] + (q[x] - p[x]) * fy; \
		float cg = p[x + n] + (q[x + n] - p[x + n]) * fy; \
		float cb = p[x + 2 * n] + (q[x + 2 * n] - p[x + 2 * n]) * fy; \
		float top = cr > cg ? cr : cg, k; \
		top = top > cb ? top : cb; \
		k = gain - dark * (1.0f - glow * top); \
		cr *= k * mr[x]; cg *= k * mg[x]; cb *= k * mb[x];

		if (light)
			for (x = 0; x < n; x++) {
				BEAM
				o[x] = sh_pack(sh_u8(sqrtf(cr) * 255.0f), sh_u8(sqrtf(cg) * 255.0f), sh_u8(sqrtf(cb) * 255.0f), &f);
			}
		else
			for (x = 0; x < n; x++) {
				BEAM
				o[x] = sh_pack(sh_u8(cr * 255.0f), sh_u8(cg * 255.0f), sh_u8(cb * 255.0f), &f);
			}
#undef BEAM
	}
	return 0;
}
