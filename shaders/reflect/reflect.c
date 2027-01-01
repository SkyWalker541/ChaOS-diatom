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
	/* where the shadow lands: up right, up left, down right, down left */
	[REFLECT_DIRECTION] = { "reflect_direction", 3.0f, 0.0f, 3.0f, 1.0f },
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

#define WIDE  2048         /* the widest picture, the game's or the screen's */
#define ONE   32767        /* a depth of ink, a share: 1, in 16 bits */
#define ROOM  (WIDE + 16)  /* and eight at a time can go past it */
#define STARS 64           /* the sparkle's, a tile of it */

/* Eight shares at a time. a times b, rounded, is one instruction on the
 * Brick's processor (sqrdmulh), which a compiler doesn't find in plain C, so
 * it is asked for; the other is the same number on any computer, and what
 * the checks compare. */
typedef int16_t v8 __attribute__((vector_size(16)));
typedef int16_t v8u __attribute__((vector_size(16), aligned(2), may_alias));
#define GET(p) ((v8)*(const v8u *)(p))
#define PUT(p, v) (*(v8u *)(p) = (v8u)(v))
#define ALL(x) ((v8){ 0 } + (int16_t)(x))
#ifdef __ARM_NEON
#include <arm_neon.h>
static inline v8 mul(v8 a, v8 b) { return (v8)vqrdmulhq_s16((int16x8_t)a, (int16x8_t)b); }
static inline v8 least(v8 a, v8 b) { return (v8)vminq_s16((int16x8_t)a, (int16x8_t)b); }
static inline v8 most(v8 a, v8 b) { return (v8)vmaxq_s16((int16x8_t)a, (int16x8_t)b); }
static inline v8 plus(v8 a, v8 b) { return (v8)vqaddq_s16((int16x8_t)a, (int16x8_t)b); }   /* 1 at most */
static inline v8 apart(v8 a, v8 b) { return (v8)vabdq_s16((int16x8_t)a, (int16x8_t)b); }
#else
static inline v8 mul(v8 a, v8 b)
{
	v8 o;
	int i;

	for (i = 0; i < 8; i++) o[i] = (int16_t)(((((int32_t)a[i] * b[i]) >> 14) + 1) >> 1);
	return o;
}
static inline v8 plus(v8 a, v8 b)
{
	v8 o;
	int i;

	for (i = 0; i < 8; i++) { const int v = a[i] + b[i]; o[i] = (int16_t)(v > ONE ? ONE : v < -ONE - 1 ? -ONE - 1 : v); }
	return o;
}
static inline v8 least(v8 a, v8 b) { v8 m = a < b; return (a & m) | (b & ~m); }
static inline v8 most(v8 a, v8 b) { v8 m = a > b; return (a & m) | (b & ~m); }
static inline v8 apart(v8 a, v8 b) { return most(a, b) - least(a, b); }
#endif
/* x x (3 - 2 x), the same way: an ease from 0 to 1 */
static inline v8 eased(v8 s)
{
	v8 q = mul(s, s);

	return most(q + 2 * mul(q, ALL(ONE) - s), ALL(0));
}
/* and one of each */
#define MUL(a, b) ((int16_t)(((((int32_t)(a) * (b)) >> 14) + 1) >> 1))
#define LESS(a, b) ((a) < (b) ? (a) : (b))
#define MORE(a, b) ((a) > (b) ? (a) : (b))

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

/* A color of the game's as the screen has it, worked out once each and kept:
 * there are 32768 of them, and a picture has a few hundred */
typedef struct {
	int16_t p[3], q[3];    /* by how lit it is (t, 1 is 16384): p + q t, in 32nds of the screen's 255 */
	int16_t ink, cast;     /* its depth of ink; the root of its light, which is what casts a shadow */
	int16_t gate;          /* how near white */
	int16_t star;          /* t of a sparkling pixel */
	int16_t known;
} hue;

struct reflect_ctx {
	float p[REFLECT_NPARAMS];
	int w, h, ow, oh, ready;
	int16_t *ink;          /* each game pixel's depth of ink, with one all round it for what is past the edge */
	int16_t *cast;         /* and what casts its shadow: the same, or in color the root of its light */
	uint16_t *id;          /* in color: which color it is */
	hue *hues;             /* and those, by that */
	const uint32_t *src;
	size_t src_pitch;
	int *xs, *ys;          /* the game pixel a screen column, row is in */
	int16_t *xg, *yg;      /* how much of it is the gap before one */
	int *xc, *yc;          /* the nearer of the two game pixels its shadow comes from */
	int16_t *xf, *yf;      /* and how much of the other */
	double ax, ay;         /* how much of a game pixel the gaps are */
	int16_t stars[STARS * STARS];  /* all ones, or none */
	int16_t lit, gain;     /* t of a plain pixel; ink's by light */
	int16_t gap[257];      /* the light a gap leaves, the 2.2nd root of it, by 256ths of it */
	int16_t gx, gy;        /* how much a gap of each way takes */
};

/* What a band works in: a game row, and a screen row of it */
struct reflect_band {
	int16_t pad[3][4][ROOM + 2];   /* three game rows: red, green, blue, light */
	int16_t keep[ROOM];
	int16_t s0[ROOM], s1[ROOM];    /* the two rows a shadow comes from, across the screen */
	int16_t a[12][ROOM];           /* what is the same for each screen row of a game row */
	int16_t t[ROOM], r[ROOM], g[ROOM], b[ROOM];
};

reflect_band *reflect_band_create(void) { return calloc(1, sizeof(reflect_band)); }
void reflect_band_destroy(reflect_band *b) { free(b); }

static int16_t q15(double v) { return (int16_t)(v >= 1 ? ONE : v <= -1 ? -ONE : lrint(v * ONE)); }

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
		c->stars[i] = (n >> 16) % 10 ? 0 : -1;
	}
	return c;
}

static void drop(reflect_ctx *c)
{
	free(c->ink); free(c->cast); free(c->id); free(c->hues);
	free(c->xs); free(c->ys); free(c->xg); free(c->yg);
	free(c->xc); free(c->yc); free(c->xf); free(c->yf);
	c->ink = c->cast = NULL; c->id = NULL; c->hues = NULL;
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
	c->ow = 0;             /* the shadow's offset is in the tables, and the rest in the colors */
}

/* One way's tables: n screen pixels over m game ones, the shadow from `off`
 * game pixels along */
static int axis(int **at, int16_t **gap, int **from, int16_t **part, double *area, int n, int m, double off)
{
	const double s = (double)n / m, line = s >= 3 ? 1.0 : s / 3;    /* a gap is a screen pixel, or a third */
	int i;

	*at = malloc(sizeof **at * (size_t)n); *gap = calloc((size_t)n + 8, sizeof **gap);
	*from = malloc(sizeof **from * (size_t)n); *part = calloc((size_t)n + 8, sizeof **part);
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
		(*gap)[i] = over > 1e-6 ? q15(over) : 0;
		/* between the two game pixels whose middles are either side of it;
		 * one past the edge is the edge's, as the planes have it (+ 1) */
		e = (i + 0.5) / s + off + 0.5;
		if (e < 0) e = 0;
		if (e > m + 1) e = m + 1;
		j = (int)e; if (j > m) j = m;
		(*from)[i] = j;
		(*part)[i] = q15(e - j);
	}
	return 0;
}

static float ease(float a, float b, float x)
{
	x = (x - a) / (b - a);
	x = x < 0 ? 0 : x > 1 ? 1 : x;
	return x * x * (3 - 2 * x);
}

/* The ring round a plane, past the picture's edge */
static void ring(int16_t *p, int w, int h, int16_t v)
{
	const int W = w + 2;
	int i;

	for (i = 0; i < W; i++) p[i] = p[(h + 1) * W + i] = v;
	for (i = 0; i < h + 2; i++) p[i * W] = p[i * W + w + 1] = v;
}

/* How much light the gaps of a screen take, which its dots give back */
static float dull(const reflect_ctx *c, const struct tint *t, float *gx, float *gy)
{
	const float ax = (float)c->ax, ay = (float)c->ay, grid = c->p[REFLECT_GRID];
	float loss;

	*gx = LESS(t->gap[0] * grid, 1); *gy = LESS(t->gap[1] * grid, 1);
	loss = ax * (1 - ay) * *gx + ay * (1 - ax) * *gy + ax * ay * (t->deep ? *gx + *gy - LESS(*gx, *gy) : MORE(*gx, *gy));
	return 1 / (1 - loss);
}

/* The screen's 255 for a light, as it ends: Rainbow's whites and its deeper black */
static void shown(const struct tint *t, const float *l, float mid, float m, float *out)
{
	float y = 0;
	int i;

	for (i = 0; i < 3; i++) {
		float v = powf(LESS(t->black[i] + l[i] * m, 1), 1 / 2.2f) * t->lift[i] * mid;

		out[i] = LESS(v, 1);
		y += out[i] * (i == 0 ? 0.2126f : i == 1 ? 0.7152f : 0.0722f);
	}
	for (i = 0; i < 3; i++) {
		if (t->deep) out[i] = out[i] * (0.8f + 0.2f * ease(0.19f, 0.49f, y)) - (y < 0.32f ? 0.28f * (0.32f - y) : 0);
		out[i] = out[i] > 0 ? out[i] * 255 : 0;
	}
}

/* A color: its light by the screen's own, and a line through what it shows
 * in full light and in a shadow. Between the two the line is within a level
 * or so of the curve, and is three multiplications where that was a table */
static void learn(const reflect_ctx *c, const struct tint *t, hue *u, int id, float lit)
{
	const float con = c->p[REFLECT_CONTRAST], spark = t->sparkle * c->p[REFLECT_SPARKLE];
	const float floor = 0.2126f * t->black[0] + 0.7152f * t->black[1] + 0.0722f * t->black[2];
	const float whole = 0.2126f * t->white[0] + 0.7152f * t->white[1] + 0.0722f * t->white[2] - floor;
	const float m1 = lit * (1 - spark), m0 = m1 * 0.45f, t1 = powf(m1, 1 / 2.2f), t0 = powf(m0, 1 / 2.2f);
	float in[3], l[3], hi[3], lo[3], tone = 0, peak = 0, least = 1, mid, star;
	int i;

	for (i = 0; i < 3; i++) {
		/* less contrast is a black that isn't one */
		const float e = 31 - (31 - (float)(id >> (10 - 5 * i) & 31)) * con;
		const int k = (int)e;

		in[i] = k >= 31 ? 1 : t->ramp[k] + (t->ramp[k + 1] - t->ramp[k]) * (e - (float)k);
	}
	for (i = 0; i < 3; i++) {
		const float span = t->white[i] - t->black[i];
		const float v = t->from[i][0] * in[0] + t->from[i][1] * in[1] + t->from[i][2] * in[2];

		l[i] = v < 0 ? 0 : LESS(v, span);
		tone += l[i] * (i == 0 ? 0.2126f : i == 1 ? 0.7152f : 0.0722f);
		peak = MORE(peak, l[i] + t->black[i]);
		least = LESS(least, l[i] / span);
	}
	tone = LESS(tone / whole, 1);
	mid = 1 + t->mid * 4 * tone * (1 - tone);
	shown(t, l, mid, m1, hi); shown(t, l, mid, m0, lo);
	for (i = 0; i < 3; i++) {
		const float q = (hi[i] - lo[i]) / (t1 - t0);

		u->q[i] = (int16_t)lrintf(LESS(q, 500) * 64);      /* (with t's 16384 and MUL, 32nds) */
		u->p[i] = (int16_t)lrintf((hi[i] - q * t1) * 32);
	}
	u->ink = q15(0.857 * (1 - tone) + 0.03);
	u->cast = q15(sqrt((tone * whole + floor) / (whole + floor)));
	u->gate = q15(ease(0.45f, 0.80f, least));
	/* a sparkle, and more of one on white */
	star = lit * (1 + 9 * spark);
	if (t->sparkle > 0) star += (1.40f * (1 + 9 * spark) / (1 + 9 * t->sparkle) - star) * ease(0.54f, 0.70f, peak);
	u->star = (int16_t)LESS(lrintf(powf(MORE(star, 0), 1 / 2.2f) * 16384), ONE);
	u->known = 1;
}

int reflect_begin(reflect_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh)
{
	const int k = (int)(c->p[REFLECT_SCREEN] + 0.5f), W = w + 2;
	const size_t n = (size_t)w * (size_t)h, N = (size_t)(w + 2) * (size_t)(h + 2);
	const int way = (int)(c->p[REFLECT_DIRECTION] + 0.5f);
	const double off = c->p[REFLECT_OFFSET];
	int x, y, i;

	c->ready = 0;
	if (w <= 0 || h <= 0 || ow < 1 || oh < 1 || w > WIDE || ow > WIDE) return -1;
	if (w != c->w || h != c->h || ow != c->ow || oh != c->oh) {
		drop(c);
		c->ink = malloc(sizeof *c->ink * N); c->cast = malloc(sizeof *c->cast * N);
		c->id = malloc(sizeof *c->id * n);
		if (k >= REFLECT_LIME) c->hues = calloc(32768, sizeof *c->hues);
		if (!c->ink || !c->cast || !c->id || (k >= REFLECT_LIME && !c->hues) ||
		    axis(&c->xs, &c->xg, &c->xc, &c->xf, &c->ax, ow, w, way & 1 ? off : -off) ||
		    axis(&c->ys, &c->yg, &c->yc, &c->yf, &c->ay, oh, h, way & 2 ? -off : off)) { drop(c); return -1; }
		c->w = w; c->h = h; c->ow = ow; c->oh = oh;
	}
	c->src = src; c->src_pitch = pitch;
	if (k < REFLECT_LIME) {
		const struct mono *m = &MONO[k];
		int16_t depth[256];

		for (i = 0; i < 256; i++) depth[i] = q15(m->gain * c->p[REFLECT_CONTRAST] * (255 - i) / 255 + m->rest);
		for (y = 0; y < h; y++) {
			const uint32_t *in = src + (size_t)y * pitch;
			int16_t *ink = c->ink + (size_t)((y + 1) * W + 1);

			for (x = 0; x < w; x++) ink[x] = depth[((in[x] >> 16 & 255) + (in[x] >> 8 & 255) + (in[x] & 255)) * 21846u >> 16];
		}
		memcpy(c->cast, c->ink, sizeof *c->cast * N);
		ring(c->ink, w, h, m->edge ? depth[0] : depth[255]);
		ring(c->cast, w, h, m->edge ? depth[0] : 0);
	} else {
		const struct tint *t = &TINT[k - REFLECT_LIME];
		const float floor = 0.2126f * t->black[0] + 0.7152f * t->black[1] + 0.0722f * t->black[2];
		const float whole = 0.2126f * t->white[0] + 0.7152f * t->white[1] + 0.0722f * t->white[2] - floor;
		float gx, gy, lit = dull(c, t, &gx, &gy);

		c->lit = (int16_t)LESS(lrintf(powf(lit * (1 - t->sparkle * c->p[REFLECT_SPARKLE]), 1 / 2.2f) * 16384), ONE);
		for (i = 0; i <= 256; i++) c->gap[i] = q15(powf(1 - (float)i / 256, 1 / 2.2f));
		c->gx = q15(gx); c->gy = q15(gy);
		c->gain = q15(0.857 * (1 + floor / whole));
		for (y = 0; y < h; y++) {
			const uint32_t *in = src + (size_t)y * pitch;
			uint16_t *id = c->id + (size_t)y * (size_t)w;
			int16_t *ink = c->ink + (size_t)((y + 1) * W + 1), *cast = c->cast + (size_t)((y + 1) * W + 1);

			for (x = 0; x < w; x++) id[x] = (uint16_t)((in[x] >> 9 & 0x7C00) | (in[x] >> 6 & 0x3E0) | (in[x] >> 3 & 31));
			for (x = 0; x < w; x++) {
				hue *u = &c->hues[id[x]];

				if (!u->known) learn(c, t, u, id[x], lit);
				ink[x] = u->ink; cast[x] = u->cast;
			}
		}
		ring(c->cast, w, h, ONE);
	}
	c->ready = 1;
	return 0;
}

/* A game row's values across the screen */
static void spread(int16_t *restrict to, const int16_t *restrict from, const int *restrict xs, int n)
{
	int i;

	for (i = 0; i < n; i++) to[i] = from[xs[i]];
}

/* A row of the plane that casts, across the screen, between its pixels */
static void across(int16_t *restrict to, const int16_t *restrict from, const int *restrict xc, const int16_t *restrict xf, int n)
{
	int16_t o[8], q[8];
	int i, j;

	for (i = 0; i < n; i += 8) {
		const int m = LESS(n - i, 8);

		for (j = 0; j < m; j++) { const int x = xc[i + j]; o[j] = from[x]; q[j] = from[x + 1]; }
		for (; j < 8; j++) o[j] = q[j] = 0;
		PUT(to + i, GET(o) + mul(GET(q) - GET(o), GET(xf + i)));
	}
}

/* DETAIL: a pixel or two wide, an eye or a letter's stroke: both its
 * neighbours some way are lighter than it, or both darker, or both another
 * color. A shadow over one would smudge it. What of a shadow each pixel of a
 * game row keeps. */
static void details(const reflect_ctx *c, reflect_band *b, int y)
{
	static const int8_t WAY[4][2] = { { 1, 0 }, { 0, 1 }, { 1, 1 }, { 1, -1 } };
	const int w = c->w;
	const uint16_t *restrict id = c->id + (size_t)y * (size_t)w;
	const int16_t *restrict r = b->pad[1][0] + 1, *restrict g = b->pad[1][1] + 1, *restrict u = b->pad[1][2] + 1, *restrict l = b->pad[1][3] + 1;
	int16_t *restrict keep = b->keep;
	int i, x;

	for (i = 0; i < 3; i++) {
		const int at = MORE(LESS(y + i - 1, c->h - 1), 0);
		const uint32_t *restrict in = c->src + (size_t)at * c->src_pitch;
		int16_t *restrict R = b->pad[i][0], *restrict G = b->pad[i][1], *restrict B = b->pad[i][2], *restrict L = b->pad[i][3];

		for (x = 0; x < w; x++) {
			R[x + 1] = (int16_t)(in[x] >> 16 & 255); G[x + 1] = (int16_t)(in[x] >> 8 & 255); B[x + 1] = (int16_t)(in[x] & 255);
		}
		R[0] = R[1]; G[0] = G[1]; B[0] = B[1]; R[w + 1] = R[w]; G[w + 1] = G[w]; B[w + 1] = B[w];
		for (x = 0; x < w + 2; x++) L[x] = (int16_t)((uint16_t)(R[x] * 54 + G[x] * 183 + B[x] * 19) >> 8);
	}
	memset(keep, 0, sizeof *keep * (size_t)w);
	for (i = 0; i < 4; i++) {
		const int dx = WAY[i][0], dy = WAY[i][1];
		const int16_t (*pa)[ROOM + 2] = (const int16_t (*)[ROOM + 2])b->pad[1 - dy], (*pb)[ROOM + 2] = (const int16_t (*)[ROOM + 2])b->pad[1 + dy];
		const int16_t *restrict ar = pa[0] + 1 - dx, *restrict ag = pa[1] + 1 - dx, *restrict ab = pa[2] + 1 - dx, *restrict al = pa[3] + 1 - dx;
		const int16_t *restrict br = pb[0] + 1 + dx, *restrict bg = pb[1] + 1 + dx, *restrict bb = pb[2] + 1 + dx, *restrict bl = pb[3] + 1 + dx;

		for (x = 0; x < w; x += 8) {
			v8 p = GET(al + x) - GET(l + x), q = GET(bl + x) - GET(l + x), t = most(least(p, q), -most(p, q));
			v8 d = most(most(apart(GET(ar + x), GET(r + x)), apart(GET(ag + x), GET(g + x))), apart(GET(ab + x), GET(u + x)));
			v8 e = most(most(apart(GET(br + x), GET(r + x)), apart(GET(bg + x), GET(g + x))), apart(GET(bb + x), GET(u + x)));
			v8 f = most(most(apart(GET(ar + x), GET(br + x)), apart(GET(ag + x), GET(bg + x))), apart(GET(ab + x), GET(bb + x)));

			/* how unlike each other the two are, from a tenth to a third */
			f = eased(least(most(f - ALL(25), ALL(0)), ALL(56)) * 585);
			d = mul(least(d, e) * 128, ALL(ONE) - f) >> 7;
			PUT(keep + x, most(GET(keep + x), most(t, d)));
		}
	}
	for (x = 0; x < w; x++) b->t[x] = c->hues[id[x]].gate;
	for (x = 0; x < w; x += 8) {
		v8 f = eased(least(most(GET(keep + x) - ALL(30), ALL(0)), ALL(52)) * 630);

		PUT(keep + x, ALL(ONE) - mul(f, ALL(11468) + mul(GET(b->t + x), ALL(21299))));
	}
}

/* The band's two rows that cast, moved on to screen row Y's */
static void casters(const reflect_ctx *c, reflect_band *b, int Y, int *have)
{
	const int yc = c->yc[Y], W = c->w + 2;

	if (*have == yc) return;
	if (*have >= 0 && *have + 1 == yc) memcpy(b->s0, b->s1, sizeof *b->s0 * (size_t)c->ow);
	else across(b->s0, c->cast + (size_t)(yc * W), c->xc, c->xf, c->ow);
	across(b->s1, c->cast + (size_t)((yc + 1) * W), c->xc, c->xf, c->ow);
	*have = yc;
}

static void put(const reflect_band *b, uint32_t *restrict o, int n, const pt_format f)
{
	const int16_t *restrict r = b->r, *restrict g = b->g, *restrict u = b->b;
	int i;

	for (i = 0; i < n; i++) o[i] = sh_pack((uint32_t)r[i], (uint32_t)g[i], (uint32_t)u[i], &f);
}

/* 32nds to a value of the screen's */
static inline v8 level(v8 v) { return least(most((v + ALL(16)) >> 5, ALL(0)), ALL(255)); }

static void mono_rows(const reflect_ctx *c, reflect_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format f)
{
	const struct mono *m = &MONO[(int)(c->p[REFLECT_SCREEN] + 0.5f)];
	const int16_t share = q15(m->share * 2), full = q15(m->full), lit = q15(m->lit), hide = q15(m->hide), seam = q15(m->seam);
	const int16_t grid = q15(c->p[REFLECT_GRID] / 2), shade = q15(m->shadow * c->p[REFLECT_SHADOW] / 4);
	const int cross = m->cross, W = c->w + 2, n = c->ow;
	int16_t pan[3], ink[3];
	int Y, i, have = -1, ys = -1, was = -1;

	for (i = 0; i < 3; i++) { pan[i] = (int16_t)(m->panel[i] * 32); ink[i] = (int16_t)(m->ink[i] * 32); }
	for (Y = y0; Y < y1; Y++) {
		const int16_t yf = c->yf[Y], yg = c->yg[Y];

		casters(c, b, Y, &have);
		if (c->ys[Y] != ys) {
			const int16_t *row = c->ink + (size_t)((c->ys[Y] + 1) * W);

			spread(b->a[0], row + 1, c->xs, n); spread(b->a[1], row, c->xs, n); spread(b->a[2], row - W + 1, c->xs, n);
			ys = c->ys[Y];
			was = -1;
		}
		if (was != yg) {
			const int16_t *restrict D = b->a[0], *restrict A = b->a[1], *restrict B = b->a[2], *restrict G = c->xg;
			int16_t *restrict H = b->a[3], *restrict V = b->a[4], *restrict R = b->a[5], *restrict E = b->a[6], *restrict U = b->a[7];

			for (i = 0; i < n; i += 8) {
				/* the two gaps' ink; across, in a dot's rows and in a gap's; then down */
				v8 d = GET(D + i), h = GET(G + i), a = mul((d >> 1) + (GET(A + i) >> 1), ALL(share)), g = mul((d >> 1) + (GET(B + i) >> 1), ALL(share));
				v8 t = d + mul(a - d, h), v;

				t += mul(g + mul((cross ? (a >> 1) + (g >> 1) : ALL(0)) - g, h) - t, ALL(yg));
				t = mul(t - d, ALL(grid));
				d = most(plus(d + t, t), ALL(0));
				/* the ink over a dot hides most of the shadow behind it */
				PUT(H + i, ALL(ONE) - mul(d, ALL(24575)));
				v = ALL(lit) - mul(d, ALL(hide));
				PUT(V + i, v - 2 * mul(v, mul(mul(most(h, ALL(yg)), ALL(seam)), ALL(grid))));
				t = mul(d, ALL(ONE) - mul(mul(d, d), ALL(full)));
				PUT(R + i, mul(t, ALL(ink[0]))); PUT(E + i, mul(t, ALL(ink[1]))); PUT(U + i, mul(t, ALL(ink[2])));
			}
			was = yg;
		}
		{
			const int16_t *restrict s0 = b->s0, *restrict s1 = b->s1, *restrict H = b->a[3], *restrict V = b->a[4];
			const int16_t *restrict R = b->a[5], *restrict E = b->a[6], *restrict U = b->a[7];
			int16_t *restrict r = b->r, *restrict g = b->g, *restrict u = b->b;

			for (i = 0; i < n; i += 8) {
				v8 s = GET(s0 + i) + mul(GET(s1 + i) - GET(s0 + i), ALL(yf)), v;

				s = least(mul(mul(s, ALL(shade)), GET(H + i)), ALL(8191)) * 4;
				v = mul(GET(V + i), ALL(ONE) - s);
				PUT(r + i, level(GET(R + i) + mul(v, ALL(pan[0]))));
				PUT(g + i, level(GET(E + i) + mul(v, ALL(pan[1]))));
				PUT(u + i, level(GET(U + i) + mul(v, ALL(pan[2]))));
			}
		}
		put(b, rows + (size_t)(Y - y0) * pitch, n, f);
	}
}

static void tint_rows(const reflect_ctx *c, reflect_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format f)
{
	const struct tint *t = &TINT[(int)(c->p[REFLECT_SCREEN] + 0.5f) - REFLECT_LIME];
	const int16_t shade = q15(0.72 * c->p[REFLECT_SHADOW] / 4), gain = c->gain, lit = c->lit;
	const int n = c->ow, sparkles = t->sparkle > 0;
	int Y, i, j, have = -1, ys = -1, was = -1, lights[2] = { -1, -1 };
	int16_t *T = b->a[11];

	for (Y = y0; Y < y1; Y++) {
		const int16_t yf = c->yf[Y], yg = c->yg[Y];

		casters(c, b, Y, &have);
		if (c->ys[Y] != ys) {
			const uint16_t *restrict id;
			int16_t v[8] = { 0 };
			int last = -1;

			ys = c->ys[Y];
			details(c, b, ys);
			id = c->id + (size_t)ys * (size_t)c->w;
			for (i = 0; i < n; i++) {
				const int x = c->xs[i];

				if (x != last) {
					const hue *u = &c->hues[id[x]];

					for (j = 0; j < 3; j++) { v[j] = u->p[j]; v[j + 3] = u->q[j]; }
					v[6] = u->ink; v[7] = u->star;
					last = x;
				}
				b->a[0][i] = v[0]; b->a[1][i] = v[1]; b->a[2][i] = v[2];
				b->a[3][i] = v[3]; b->a[4][i] = v[4]; b->a[5][i] = v[5];
				b->a[6][i] = v[6]; b->a[7][i] = v[7]; b->a[8][i] = b->keep[x];
			}
			was = -1;
		}
		if (was != yg) {
			const int16_t *restrict D = b->a[6], *restrict K = b->a[8], *restrict G = c->xg;
			int16_t *restrict F = b->a[9];

			/* a gap's light, which is the same on every row as far into one;
			 * most are not in one at all, and those are kept apart */
			T = b->a[yg ? 10 : 11];
			if (lights[yg != 0] != yg) {
				const int down = MUL(c->gy, yg);

				for (i = 0; i < n; i++) T[i] = c->gap[(MORE(MUL(c->gx, G[i]), down) + 64) >> 7];
				lights[yg != 0] = yg;
			}
			/* and what the dot in front hides of a shadow, with what is kept of it */
			for (i = 0; i < n; i += 8)
				PUT(F + i, mul(ALL(ONE) - mul(mul(GET(D + i), ALL(ONE) - most(GET(G + i), ALL(yg))), ALL(18022)), GET(K + i)));
			was = yg;
		}
		{
			const int16_t *restrict s0 = b->s0, *restrict s1 = b->s1, *restrict D = b->a[6], *restrict F = b->a[9];
			int16_t *restrict o = b->t;

			for (i = 0; i < n; i += 8) {
				/* a shadow is seen most where something dark is beside
				 * something light, and a little everywhere */
				v8 s = GET(s0 + i) + mul(GET(s1 + i) - GET(s0 + i), ALL(yf)), e;

				s = mul(ALL(ONE) - mul(s, s), ALL(gain)) + ALL(983);
				e = most(s - GET(D + i), ALL(0));
				s = mul(s, ALL(3277)) + mul(e, ALL(29490));
				s = least(mul(mul(s, ALL(shade)), GET(F + i)), ALL(7946)) * 4;
				/* its light's 2.2nd root, near enough (0.7%) */
				e = mul(mul(s, ALL(15624)) - ALL(6663), s) + ALL(16927);
				PUT(o + i, mul(GET(T + i), ALL(ONE) - mul(e, s)));
			}
			if (sparkles) {
				const int16_t *restrict on = c->stars + (size_t)(Y % STARS) * STARS;
				const int16_t *restrict star = b->a[7];

				for (i = 0; i < n; i += STARS) {
					const int m = LESS(n - i, STARS);

					for (j = 0; j < m; j += 8) {
						const v8 w = GET(on + j);

						PUT(o + i + j, mul(GET(o + i + j), (GET(star + i + j) & w) | (ALL(lit) & ~w)));
					}
				}
			} else {
				for (i = 0; i < n; i += 8) PUT(o + i, mul(GET(o + i), ALL(lit)));
			}
		}
		for (j = 0; j < 3; j++) {
			const int16_t *restrict p = b->a[j], *restrict q = b->a[j + 3], *restrict o = b->t;
			int16_t *restrict v = j == 0 ? b->r : j == 1 ? b->g : b->b;

			for (i = 0; i < n; i += 8) PUT(v + i, level(GET(p + i) + mul(GET(q + i), GET(o + i))));
		}
		put(b, rows + (size_t)(Y - y0) * pitch, n, f);
	}
}

int reflect_rows(const reflect_ctx *c, reflect_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm)
{
	if (!c->ready) return -1;
	if (y0 < 0) { rows += (size_t)(-y0) * pitch; y0 = 0; }
	if (y1 > c->oh) y1 = c->oh;
	if ((int)(c->p[REFLECT_SCREEN] + 0.5f) < REFLECT_LIME) mono_rows(c, b, y0, y1, rows, pitch, *fm);
	else tint_rows(c, b, y0, y1, rows, pitch, *fm);
	return 0;
}
