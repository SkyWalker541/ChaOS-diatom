/* Reflective LCD (ChaOS, 2026). See reflect.h. */
#include "reflect.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* every setting at 1 is the screen as it was made */
const sh_param reflect_params[REFLECT_NPARAMS] = {
	[REFLECT_SCREEN]   = { "reflect_screen",   0.0f, 0.0f, REFLECT_SCREENS - 1, 1.0f },
	[REFLECT_SHADOW]   = { "reflect_shadow",   1.0f, 0.0f, 3.0f, 0.25f },
	[REFLECT_OFFSET]   = { "reflect_offset",   1.0f, 0.0f, 2.0f, 0.25f },
	[REFLECT_GRID]     = { "reflect_grid",     1.0f, 0.0f, 1.5f, 0.05f },
	[REFLECT_CONTRAST] = { "reflect_contrast", 1.0f, 0.5f, 1.0f, 0.05f },
	[REFLECT_SPARKLE]  = { "reflect_sparkle",  1.0f, 0.0f, 2.0f, 0.1f },
};

/* The screens of one color. Ink has a depth, 0 to 1: a dot's is `gain` of how
 * dark the game's pixel is, and `rest` more, as an LCD's is never quite clear;
 * a gap's is `share` of the two dots beside it. At depth n the ink is seen as
 * n - `full` n^3 of its color, and the panel as `lit` less `hide` n of its own */
static const struct mono {
	float panel[3], ink[3];
	float gain, rest, share, full, lit, hide;
	float shadow;          /* how much of the panel's light a dot's shadow takes */
	float seam;            /* the panel's loss in a gap */
	int   cross;           /* where gaps cross there is ink as well */
	int   edge;            /* past the picture's edge it is all ink, as the overlay's border is */
} MONO[4] = {
	[REFLECT_GALAXY] = { { 161, 161, 0 },   { 0, 90, 170 },  1.154f, 0.05f, 0.38f, 0.7f, 0.85f, 0.63f, 0.284f, 0, 0, 1 },
	[REFLECT_POCKET] = { { 166, 172, 132 }, { 18, 25, 34 },  0.857f, 0.03f, 0.38f, 0.8f, 0.90f, 0.76f, 0.324f, 0, 0, 1 },
	[REFLECT_LIGHT]  = { { 0, 203, 144 },   { 0, 101, 80 },  0.857f, 0.03f, 0.38f, 0.8f, 0.90f, 0.76f, 0.324f, 0, 0, 1 },
	[REFLECT_FROST]  = { { 193, 194, 212 }, { 15, 15, 25 },  1.0f, 0, 0.45f, 0, 1, 1, 0.155f, 0.056f, 1, 0 },
};

/* The two in color: each channel's light, 0 to 1, by the other two's; what
 * white is; the light at black; what the gaps take, across and down; the
 * sparkle; and for Rainbow a lift to white and a deeper black at the end */
struct tint {
	float from[3][3], white[3], black[3], gap[2], sparkle;
	float lift[3], mid;
	const float *ramp;
	int deep;
};

#define ONE 1024           /* a depth of ink, and a share */
#define RUN 128            /* screen pixels worked on at a time */
#define WIDE 2048          /* the widest game picture */
#define STARS 64           /* the sparkle's, a tile of it */

/* The light of each of a channel's 32 steps, as the two screens have them */
static const float RAMP_LIME[32] = {
	0, .002f, .007f, .018f, .033f, .054f, .093f, .141f, .178f, .223f, .264f, .316f, .342f, .377f, .405f, .434f,
	.483f, .535f, .578f, .623f, .658f, .687f, .717f, .748f, .779f, .818f, .844f, .877f, .937f, .979f, .993f, 1,
}, RAMP_RAINBOW[32] = {
	0, 0, 0, .001f, .002f, .006f, .013f, .028f, .045f, .060f, .082f, .106f, .133f, .154f, .177f, .205f,
	.231f, .259f, .289f, .320f, .359f, .399f, .442f, .488f, .542f, .599f, .659f, .708f, .789f, .875f, .949f, 1,
};

static const struct tint TINT[2] = {
	{ { { .641f, .109f, -.051f }, { .057f, .463f, .173f }, { .087f, .074f, .505f } },
	  { .704f, .698f, .672f }, { .005f, .005f, .005f }, { .60f, .85f }, .03f,
	  { 1, 1, 1 }, 0, RAMP_LIME, 0 },
	{ { { .198f, .012f, -.026f }, { .0095f, .178f, .0434f }, { .0245f, .0206f, .205f } },
	  { .1906f, .2388f, .2585f }, { .0062f, .0074f, .0088f }, { .45f, .20f }, 0,
	  { 1.566f, 1.406f, 1.334f }, .055f, RAMP_RAINBOW, 1 },
};

/* A color of the game's as the screen has it, kept from frame to frame: the
 * roots and powers in one are too slow to work out at every pixel */
#define SEEN 2048
struct seen { uint32_t px; uint16_t v[6]; float gate; };

struct reflect_ctx {
	float p[REFLECT_NPARAMS];
	int w, h, ow, oh, ready;
	uint16_t *ink;         /* each game pixel's depth of ink, with one all round it for what is past the edge */
	uint16_t *cast;        /* and what casts its shadow: the same, or in color the root of its light,
	                        * which is what is blended between two */
	uint16_t *lin[3];      /* in color: its light over black, of 4096 */
	uint16_t *keep;        /* how much of the shadow on it is kept, of ONE */
	uint16_t *star;        /* its light in a sparkling pixel, of ONE */
	int *xs, *ys;          /* the game pixel a screen column, row is in */
	uint16_t *xg, *yg;     /* how much of it is the gap before one, of 256 */
	int *xc, *yc;          /* the nearer of the two game pixels its shadow comes from */
	uint16_t *xf, *yf;     /* and how much of the other, of 256 */
	struct seen *seen;     /* by color; px past 24 bits for none yet */
	double ax, ay;         /* how much of a game pixel the gaps are */
	uint8_t stars[STARS * STARS];
	int black[3], dull, gain;
	uint8_t shown[4096];   /* light as the screen's value */
	uint16_t up[256], down[256];   /* Rainbow's end: by how light it is, a share and a loss */
};

reflect_ctx *reflect_create(void)
{
	reflect_ctx *c = calloc(1, sizeof *c);
	float v[REFLECT_NPARAMS];
	uint32_t n = 0x2545F491u;
	int i;

	if (!c) return NULL;
	for (i = 0; i < REFLECT_NPARAMS; i++) v[i] = reflect_params[i].def;
	reflect_set_params(c, v);
	/* one screen pixel in ten sparkles */
	for (i = 0; i < STARS * STARS; i++) {
		n ^= n << 13; n ^= n >> 17; n ^= n << 5;
		c->stars[i] = (n >> 16) % 10 == 0;
	}
	for (i = 0; i < 4096; i++) c->shown[i] = (uint8_t)(255 * powf((float)i / 4095, 1 / 2.2f) + 0.5f);
	for (i = 0; i < 256; i++) {
		float y = (float)i / 255, t = (y - 0.19f) / 0.30f;

		t = t < 0 ? 0 : t > 1 ? 1 : t;
		c->up[i] = (uint16_t)(ONE * (0.8f + 0.2f * t * t * (3 - 2 * t)) + 0.5f);
		c->down[i] = (uint16_t)(y < 0.32f ? 255 * ONE / 4 * 0.28f * (0.32f - y) : 0);
	}
	return c;
}

static void drop(reflect_ctx *c)
{
	int i;

	free(c->seen); c->seen = NULL;
	free(c->ink); free(c->cast); free(c->keep); free(c->star);
	for (i = 0; i < 3; i++) { free(c->lin[i]); c->lin[i] = NULL; }
	free(c->xs); free(c->ys); free(c->xg); free(c->yg);
	free(c->xc); free(c->yc); free(c->xf); free(c->yf);
	c->ink = c->cast = c->keep = c->star = NULL;
	c->xs = c->ys = c->xc = c->yc = NULL;
	c->xg = c->yg = c->xf = c->yf = NULL;
	c->w = 0;
}

void reflect_destroy(reflect_ctx *c)
{
	if (!c) return;
	drop(c);
	free(c);
}

void reflect_set_params(reflect_ctx *c, const float *v)
{
	int i;

	for (i = 0; i < REFLECT_NPARAMS; i++) {
		float x = v[i];

		/* (a NaN is the least, too) */
		c->p[i] = x > reflect_params[i].max ? reflect_params[i].max : x >= reflect_params[i].min ? x : reflect_params[i].min;
	}
	c->ready = 0;
	c->ow = 0;             /* the shadow's offset is in the tables */
}

/* One way's tables: n screen pixels over m game ones, the shadow from `off`
 * game pixels along */
static int axis(int **at, uint16_t **gap, int **from, uint16_t **part, double *area, int n, int m, double off)
{
	const double s = (double)n / m, line = s >= 3 ? 1.0 : s / 3;    /* a gap is a screen pixel, or a third */
	int i;

	*at = malloc(sizeof **at * (size_t)n); *gap = malloc(sizeof **gap * (size_t)n);
	*from = malloc(sizeof **from * (size_t)n); *part = malloc(sizeof **part * (size_t)n);
	if (!*at || !*gap || !*from || !*part) return -1;
	*area = line / s;
	for (i = 0; i < n; i++) {
		int k = (int)((i + 0.5) / s), j;
		double over = 0, a, b, e;

		if (k > m - 1) k = m - 1;
		(*at)[i] = k;
		/* how much of this screen pixel is in the line at its game pixel's
		 * start, or the next one's (a screen pixel can be over both) */
		for (j = k; j <= k + 1; j++) {
			a = j * s > i ? j * s : i; b = j * s + line < i + 1 ? j * s + line : i + 1;
			if (b > a) over += b - a;
		}
		(*gap)[i] = (uint16_t)((over < 1 ? over : 1) * 256 + 0.5);
		/* between the two game pixels whose middles are either side of it;
		 * one past the edge is the edge's, as the planes have it (+ 1) */
		e = (i + 0.5) / s + off + 0.5;
		if (e < 0) e = 0;
		if (e > m + 1) e = m + 1;
		j = (int)e; if (j > m) j = m;
		(*from)[i] = j;
		(*part)[i] = (uint16_t)((e - j) * 256 + 0.5);
	}
	return 0;
}

static int lum(int r, int g, int b) { return (r * 54 + g * 183 + b * 19) >> 8; }

static int apart(uint32_t a, uint32_t b)
{
	int r = abs((int)(a >> 16 & 255) - (int)(b >> 16 & 255)), g = abs((int)(a >> 8 & 255) - (int)(b >> 8 & 255));
	int u = abs((int)(a & 255) - (int)(b & 255));

	return r > g ? r > u ? r : u : g > u ? g : u;
}

static float ease(float a, float b, float x)
{
	x = (x - a) / (b - a);
	x = x < 0 ? 0 : x > 1 ? 1 : x;
	return x * x * (3 - 2 * x);
}

/* A detail a pixel or two wide, an eye or a letter's stroke: both its
 * neighbours some way are lighter than it, or both darker, or both another
 * color. A shadow over one would smudge it. 0 to 1 */
static float detail(const uint32_t *src, int w, int h, size_t pitch, int x, int y)
{
	static const int8_t WAY[4][2] = { { 1, 0 }, { 0, 1 }, { 1, 1 }, { 1, -1 } };
#define AT(X, Y) src[(size_t)((Y) < 0 ? 0 : (Y) > h - 1 ? h - 1 : (Y)) * pitch + (size_t)((X) < 0 ? 0 : (X) > w - 1 ? w - 1 : (X))]
#define LUM(C) lum((int)((C) >> 16 & 255), (int)((C) >> 8 & 255), (int)((C) & 255))
	const uint32_t c = AT(x, y);
	const int l = LUM(c);
	float most = 0;
	int i;

	for (i = 0; i < 4; i++) {
		uint32_t a = AT(x - WAY[i][0], y - WAY[i][1]), b = AT(x + WAY[i][0], y + WAY[i][1]);
		int p, q, t;
		float hue;

		if (a == c || b == c) continue;
		p = LUM(a) - l; q = LUM(b) - l;
		t = p > 0 && q > 0 ? p < q ? p : q : p < 0 && q < 0 ? p > q ? -p : -q : 0;
		p = apart(c, a); q = apart(c, b);
		hue = (float)(p < q ? p : q) * (1 - ease(0.10f * 255, 0.32f * 255, (float)apart(a, b)));
		if ((float)t > most) most = (float)t;
		if (hue > most) most = hue;
	}
	return ease(0.12f * 255, 0.32f * 255, most);
#undef AT
#undef LUM
}

/* The ring round a plane, past the picture's edge */
static void ring(uint16_t *p, int w, int h, uint16_t v)
{
	const int W = w + 2;
	int i;

	for (i = 0; i < W; i++) p[i] = p[(h + 1) * W + i] = v;
	for (i = 0; i < h + 2; i++) p[i * W] = p[i * W + w + 1] = v;
}

static void begin_tint(reflect_ctx *c, const struct tint *t, const uint32_t *src, size_t pitch)
{
	const int w = c->w, h = c->h, W = w + 2;
	const float con = c->p[REFLECT_CONTRAST], grid = c->p[REFLECT_GRID], spark = t->sparkle * c->p[REFLECT_SPARKLE];
	const float ax = (float)c->ax, ay = (float)c->ay;
	float gx = t->gap[0] * grid, gy = t->gap[1] * grid, most, loss, dull, lift[3], whole;
	float ramp[256], floor;
	int x, y, i;

	gx = gx < 1 ? gx : 1; gy = gy < 1 ? gy : 1;
	most = gx > gy ? gx : gy;
	/* the dots are lit by what the gaps take, and the picture is no darker for them */
	loss = ax * (1 - ay) * gx + ay * (1 - ax) * gy + ax * ay * (t->deep ? gx + gy - (gx < gy ? gx : gy) : most);
	dull = (1 - spark) / (1 - loss);
	c->dull = (int)((t->sparkle > 0 ? dull : 1 / (1 - loss)) * ONE + 0.5f);
	for (i = 0; i < 3; i++) {
		lift[i] = powf(t->lift[i], 2.2f);
		c->black[i] = (int)(t->black[i] * lift[i] * 4095 + 0.5f);
	}
	for (i = 0; i < 256; i++) {
		float e = (float)(i >> 3);      /* a channel's 32 steps, however it was widened */
		int k;

		/* less contrast is a black that isn't one */
		e = 31 - (31 - e) * con;
		k = (int)e;
		ramp[i] = k >= 31 ? 1 : t->ramp[k] + (t->ramp[k + 1] - t->ramp[k]) * (e - (float)k);
	}
	whole = 0.2126f * (t->white[0] - t->black[0]) + 0.7152f * (t->white[1] - t->black[1]) + 0.0722f * (t->white[2] - t->black[2]);
	floor = 0.2126f * t->black[0] + 0.7152f * t->black[1] + 0.0722f * t->black[2];
	c->gain = (int)(0.857f * (1 + floor / whole) * ONE + 0.5f);
	for (y = 0; y < h; y++) {
		const uint32_t *in = src + (size_t)y * pitch;
		uint16_t *ink = c->ink + (size_t)((y + 1) * W + 1), *cast = c->cast + (size_t)((y + 1) * W + 1);

		for (x = 0; x < w; x++) {
			const uint32_t px = in[x] & 0xFFFFFF;
			const size_t at = (size_t)y * (size_t)w + (size_t)x;
			float d;

			struct seen *e = &c->seen[(px >> 3 ^ px >> 8 ^ px >> 13 ^ px >> 19) % SEEN];

			if (e->px != px) {
				const float in3[3] = { ramp[px >> 16], ramp[px >> 8 & 255], ramp[px & 255] };
				float l[3], tone = 0, peak = 0, least = 1, n, mid;

				for (i = 0; i < 3; i++) {
					const float span = t->white[i] - t->black[i];
					float q = t->from[i][0] * in3[0] + t->from[i][1] * in3[1] + t->from[i][2] * in3[2];

					l[i] = q < 0 ? 0 : q > span ? span : q;
					tone += l[i] * (i == 0 ? 0.2126f : i == 1 ? 0.7152f : 0.0722f);
					if (l[i] + t->black[i] > peak) peak = l[i] + t->black[i];
					if (l[i] / span < least) least = l[i] / span;
				}
				tone /= whole; tone = tone < 1 ? tone : 1;
				n = 0.857f * (1 - tone) + 0.03f;
				mid = powf(1 + t->mid * 4 * tone * (1 - tone), 2.2f);
				for (i = 0; i < 3; i++) e->v[i] = (uint16_t)(l[i] * lift[i] * mid * 4095 + 0.5f);
				e->v[3] = (uint16_t)(n * ONE + 0.5f);
				e->v[5] = (uint16_t)(sqrtf((tone * whole + floor) / (whole + floor)) * ONE + 0.5f);
				d = (1 + 9 * spark) / (1 - loss);
				d += (1.40f * (1 + 9 * spark) / (1 + 9 * t->sparkle) - d) * ease(0.54f, 0.70f, peak);
				e->v[4] = (uint16_t)((t->sparkle > 0 ? d : 1 / (1 - loss)) * ONE + 0.5f);
				e->gate = ease(0.45f, 0.80f, least);
				e->px = px;
			}
			for (i = 0; i < 3; i++) c->lin[i][at] = e->v[i];
			ink[x] = e->v[3]; cast[x] = e->v[5];
			c->star[at] = e->v[4];
			d = detail(src, w, h, pitch, x, y);
			c->keep[at] = (uint16_t)((1 - d * (0.35f + 0.65f * e->gate)) * ONE + 0.5f);
		}
	}
	ring(c->ink, w, h, 0);
	ring(c->cast, w, h, ONE);
}

static void begin_mono(reflect_ctx *c, const struct mono *m, const uint32_t *src, size_t pitch)
{
	const int w = c->w, h = c->h, W = w + 2;
	uint16_t depth[256];
	int x, y, i;

	for (i = 0; i < 256; i++) {
		float n = m->gain * c->p[REFLECT_CONTRAST] * (float)(255 - i) / 255 + m->rest;

		depth[i] = (uint16_t)((n < 1 ? n : 1) * ONE + 0.5f);
	}
	for (y = 0; y < h; y++) {
		const uint32_t *in = src + (size_t)y * pitch;
		uint16_t *ink = c->ink + (size_t)((y + 1) * W + 1), *cast = c->cast + (size_t)((y + 1) * W + 1);

		for (x = 0; x < w; x++) {
			ink[x] = depth[((in[x] >> 16 & 255) + (in[x] >> 8 & 255) + (in[x] & 255)) / 3];
			cast[x] = ink[x];
		}
	}
	ring(c->ink, w, h, m->edge ? depth[0] : depth[255]);
	ring(c->cast, w, h, m->edge ? depth[0] : 0);
}

int reflect_begin(reflect_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh)
{
	const int k = (int)(c->p[REFLECT_SCREEN] + 0.5f);
	const size_t n = (size_t)w * (size_t)h, N = (size_t)(w + 2) * (size_t)(h + 2);
	const double off = c->p[REFLECT_OFFSET];
	int i;

	c->ready = 0;
	if (w <= 0 || h <= 0 || ow < 1 || oh < 1 || w > WIDE) return -1;
	if (w != c->w || h != c->h || ow != c->ow || oh != c->oh) {
		drop(c);
		c->ink = malloc(sizeof *c->ink * N); c->cast = malloc(sizeof *c->cast * N);
		c->keep = malloc(sizeof *c->keep * n); c->star = malloc(sizeof *c->star * n);
		for (i = 0; i < 3; i++) c->lin[i] = malloc(sizeof *c->lin[i] * n);
		c->seen = malloc(sizeof *c->seen * SEEN);
		for (i = 0; c->seen && i < SEEN; i++) c->seen[i].px = 0xFFFFFFFFu;
		if (!c->seen || !c->ink || !c->cast || !c->keep || !c->star || !c->lin[0] || !c->lin[1] || !c->lin[2] ||
		    axis(&c->xs, &c->xg, &c->xc, &c->xf, &c->ax, ow, w, off) ||
		    axis(&c->ys, &c->yg, &c->yc, &c->yf, &c->ay, oh, h, -off)) { drop(c); return -1; }
		c->w = w; c->h = h; c->ow = ow; c->oh = oh;
	}
	if (k < REFLECT_LIME) begin_mono(c, &MONO[k], src, pitch);
	else begin_tint(c, &TINT[k - REFLECT_LIME], src, pitch);
	c->ready = 1;
	return 0;
}

static int part(float v) { return (int)(v * ONE + (v < 0 ? -0.5f : 0.5f)); }

int reflect_rows(const reflect_ctx *c, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm)
{
	const pt_format f = *fm;
	const int k = (int)(c->p[REFLECT_SCREEN] + 0.5f), W = c->w + 2;
	const int grid = (int)(c->p[REFLECT_GRID] * 256 + 0.5f);
	int Y, x, i;

	if (!c->ready) return -1;
	if (y0 < 0) { rows += (size_t)(-y0) * pitch; y0 = 0; }
	if (y1 > c->oh) y1 = c->oh;
	for (Y = y0; Y < y1; Y++) {
		const uint16_t *restrict ink = c->ink + (size_t)((c->ys[Y] + 1) * W), *restrict above = ink - W;
		const uint16_t *restrict c0 = c->cast + (size_t)(c->yc[Y] * W), *restrict c1 = c0 + W;
		const int yf = c->yf[Y], yg = c->yg[Y];
		uint32_t *restrict o = rows + (size_t)(Y - y0) * pitch;
		uint16_t L[WIDE + 2];

		for (i = 0; i < W; i++) L[i] = (uint16_t)((c0[i] * (256 - yf) + c1[i] * yf + 128) >> 8);
		for (x = 0; x < c->ow; x += RUN) {
			const int n = c->ow - x < RUN ? c->ow - x : RUN;
			int32_t D[RUN], A[RUN], B[RUN], S[RUN], G[RUN];

			for (i = 0; i < n; i++) {
				const int at = c->xs[x + i], sh = c->xc[x + i], xf = c->xf[x + i];

				D[i] = ink[at + 1]; A[i] = ink[at]; B[i] = above[at + 1];
				S[i] = (L[sh] * (256 - xf) + L[sh + 1] * xf + 128) >> 8;
				G[i] = c->xg[x + i];
			}
			if (k < REFLECT_LIME) {
				const struct mono *m = &MONO[k];
				const int share = part(m->share), full = part(m->full), lit = part(m->lit), hide = part(m->hide);
				const int seam = part(m->seam), cross = m->cross, shade = part(m->shadow * c->p[REFLECT_SHADOW]);
				const int pr = (int)m->panel[0], pg = (int)m->panel[1], pb = (int)m->panel[2];
				const int ir = (int)m->ink[0], ig = (int)m->ink[1], ib = (int)m->ink[2];

				for (i = 0; i < n; i++) {
					int32_t a = share * (D[i] + A[i]) >> 10, b = share * (D[i] + B[i]) >> 10;   /* the gaps' */
					int32_t both = cross ? (a + b) >> 1 : 0, g = G[i], d = D[i], t, u, s, v, r, e, l;

					/* across, in a dot's rows and in a gap's; then down */
					t = d + ((a - d) * g >> 8); u = b + ((both - b) * g >> 8);
					t = t + ((u - t) * yg >> 8);
					d += (t - d) * grid >> 8;
					d = d < 0 ? 0 : d > ONE ? ONE : d;
					/* the ink over a dot hides most of the shadow behind it */
					s = (S[i] * shade >> 10) * (ONE - (3 * d >> 2)) >> 10;
					s = s < ONE ? s : ONE;
					v = (lit - (hide * d >> 10)) * (ONE - s) >> 10;
					g = 256 - ((256 - g) * (256 - yg) >> 8);
					g = g * grid >> 8;
					v = v * (ONE - (seam * g >> 8)) >> 10;
					t = d * (ONE - (full * (d * d >> 10) >> 10)) >> 10;
					r = (pr * v + ir * t + 512) >> 10; e = (pg * v + ig * t + 512) >> 10; l = (pb * v + ib * t + 512) >> 10;
					r = r > 255 ? 255 : r; e = e > 255 ? 255 : e; l = l > 255 ? 255 : l;
					o[x + i] = sh_pack((uint32_t)r, (uint32_t)e, (uint32_t)l, &f);
				}
			} else {
				const struct tint *t = &TINT[k - REFLECT_LIME];
				const size_t row = (size_t)c->ys[Y] * (size_t)c->w;
				const uint16_t *restrict lr = c->lin[0] + row, *restrict lg = c->lin[1] + row, *restrict lb = c->lin[2] + row;
				const uint16_t *restrict keep = c->keep + row, *restrict star = c->star + row;
				const uint8_t *restrict stars = c->stars + (size_t)(Y % STARS) * STARS;
				const int gx = (int)((t->gap[0] * c->p[REFLECT_GRID] < 1 ? t->gap[0] * c->p[REFLECT_GRID] : 1) * ONE);
				const int gy = (int)((t->gap[1] * c->p[REFLECT_GRID] < 1 ? t->gap[1] * c->p[REFLECT_GRID] : 1) * ONE) * yg >> 8;
				const int shade = part(0.72f * c->p[REFLECT_SHADOW]), k0 = c->black[0], k1 = c->black[1], k2 = c->black[2];
				const int dull = c->dull, sparkles = t->sparkle > 0;

				for (i = 0; i < n; i++) {
					/* a shadow is seen most where something dark is beside
					 * something light, and a little everywhere */
					int32_t q = (c->gain * (ONE - (S[i] * S[i] >> 10)) >> 10) + 31, e = q - D[i], g = gx * G[i] >> 8, s, h = G[i] > yg ? G[i] : yg;

					e = e > 0 ? e : 0;
					s = (26 * q + 230 * e) >> 8;
					s = (s * shade >> 10) * (ONE - (563 * (D[i] * (256 - h) >> 8) >> 10)) >> 10;
					s = s < ONE ? s : ONE;
					g = g > gy ? g : gy;
					S[i] = s; A[i] = g;
				}
				for (i = 0; i < n; i++) {
					const int at = c->xs[x + i];
					int32_t m = sparkles && stars[(x + i) % STARS] ? star[at] : dull, r, g, b;

					m = m * (ONE - A[i]) >> 10;
					m = m * (ONE - (S[i] * keep[at] >> 10)) >> 10;
					r = k0 + (lr[at] * m >> 10); g = k1 + (lg[at] * m >> 10); b = k2 + (lb[at] * m >> 10);
					r = c->shown[r < 4095 ? r : 4095]; g = c->shown[g < 4095 ? g : 4095]; b = c->shown[b < 4095 ? b : 4095];
					if (t->deep) {
						const int y = lum(r, g, b), up = c->up[y], down = c->down[y];

						r = (r * up - down * 4) >> 10; g = (g * up - down * 4) >> 10; b = (b * up - down * 4) >> 10;
						r = r > 0 ? r : 0; g = g > 0 ? g : 0; b = b > 0 ? b : 0;
					}
					o[x + i] = sh_pack((uint32_t)r, (uint32_t)g, (uint32_t)b, &f);
				}
			}
		}
	}
	return 0;
}
