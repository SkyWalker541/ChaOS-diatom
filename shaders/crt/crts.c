/* crt-lottes-fast on the CPU (ChaOS). See crts.h.
 *
 * Follows crt/shaders/crt-lottes-fast.glsl (libretro glsl-shaders), Timothy
 * Lottes' CRTS, public domain (Unlicense), step for step, in single-precision
 * float as a GPU would, with these differences of means, not of picture:
 *
 *   - the game's pixels are taken to linear light once per frame (FromSrgb at
 *     CRT_GAMMA), not per fetch;
 *   - the output's ToSrgb is a table of 4096 steps;
 *   - without curvature, the separable work is done per column and per row,
 *     not per pixel (see crts.h); the corner vignette, which the GLSL's
 *     always-on warp applies even then, is still per pixel;
 *   - with curvature, the scanline weights (a cosine of the distance between
 *     rows) and the horizontal Gaussian's four weights (over their sum) are
 *     tables over that distance, read with linear interpolation;
 *   - the tone curve's ratio * peak is the colour over (peak * y + z), one
 *     division, as it is algebraically.
 *
 * libretro's GLSL declares its sizes mediump, and a GPU that keeps mediump at
 * half precision (Mesa's llvmpipe does) works out InputSize / OutputSize to
 * three decimal places or so, which slides the scanlines a little further
 * down the screen at every row. That is a GPU's rounding, not the shader's
 * design, and is not copied: test/pt/othc.c compares with the GLSL at highp.
 *
 * Texels outside the frame are its edge's, as a GLES texture clamped to edge
 * gives them.
 *
 * ChaOS: an interlaced frame - taller than CRTS_FIELD_MAX lines, a
 * PlayStation's 480 or 512, a SNES's or a Genesis's 448 - is taken as half as
 * many lines, each the two lines of a pair mixed in linear light, as a TV's
 * phosphor held one field under the next. Drawn line for line, its two fields
 * beat against the scanlines and the picture flashed (the maintainer's Brick
 * Pro, Colin McRae Rally 2.0 at 640x512, 2026-12-09); and it was the costliest
 * frame there is, 19 to 24 ms of a 20 ms frame. A frame of up to
 * CRTS_FIELD_MAX lines is drawn exactly as before. Every core ChaOS runs
 * that goes taller is interlaced (PCSX's 480 and 512 and its doubled
 * enhanced lines, snes9x's 448 and 478, Genesis Plus GX's 448); a core with
 * tall frames that are not - a DS's 256x384, a vertical arcade game - would
 * lose half its lines here, and needs its own say. The vignette and
 * corners go by the scanlines drawn, so a 512-line game's are a 256-line
 * game's.
 *
 * ChaOS: light is worked with in 16-bit whole numbers, 32767 being 1, eight of
 * them an instruction on the Brick (2026-12-31). In floating point a flat
 * picture took 11 ms of a 16.7 ms frame, and a curved one five times that,
 * which no game could be played with. A curved picture's game line is filtered
 * across as the one stroke a beam draws it in, where the GLSL moves with each
 * screen row inside it: at the most curvature, a third of a game pixel at the
 * corners; at the usual, a fortieth. test/crts_same_test.c holds it to the
 * picture floating point drew.
 */
#include "crts.h"
#include "shade_v8.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

const crts_param crts_params[CRTS_NPARAMS] = {
	[CRTS_MASK]              = { "MASK",              1.0f,  0.0f,  3.0f,  1.0f  },
	[CRTS_MASK_INTENSITY]    = { "MASK_INTENSITY",    0.5f,  0.0f,  1.0f,  0.05f },
	[CRTS_SCANLINE_THINNESS] = { "SCANLINE_THINNESS", 0.5f,  0.0f,  1.0f,  0.1f  },
	[CRTS_SCAN_BLUR]         = { "SCAN_BLUR",         2.5f,  1.0f,  6.0f,  0.5f  },
	[CRTS_CURVATURE]         = { "CURVATURE",         0.02f, 0.0f,  0.25f, 0.01f },
	[CRTS_TRINITRON_CURVE]   = { "TRINITRON_CURVE",   0.0f,  0.0f,  1.0f,  1.0f  },
	[CRTS_CORNER]            = { "CORNER",            3.0f,  0.0f,  11.0f, 1.0f  },
	[CRTS_CRT_GAMMA]         = { "CRT_GAMMA",         2.4f,  0.0f,  51.0f, 0.1f  },
};

int crts_param_index(const char *name)
{
	int i;
	for (i = 0; i < CRTS_NPARAMS; i++)
		if (!strcmp(crts_params[i].name, name)) return i;
	return -1;
}

#define TONE_N 1024               /* the tone curve's steps over its peak */
#define RUN    24                 /* the mask's pattern, in eights */
#define HW_N   256    /* (places() takes its low 8 bits) */                /* the Gaussian table's steps over a texel */
#define PADX   3                  /* edge texels repeated left and right */
#define PADY   1                  /* and above and below */
#define CRTS_FIELD_MAX 300        /* ChaOS: taller is interlaced, two lines a scanline */

struct crts_ctx {
	float p[CRTS_NPARAMS];
	int16_t lin[256];                 /* FromSrgb at CRT_GAMMA, per 8-bit level */
	int16_t tone[TONE_N + 1];       /* CrtsTone by its peak: 1 / (peak ret.y + ret.z), 1 is 2048 */
	float thin, blur, mask;         /* INPUT_THIN, INPUT_BLUR, INPUT_MASK */
	int   mtype;                    /* MASK, 0..3 */
	float warp_x, warp_y, corner;
	int16_t hw[HW_N][4];        /* the four weights over their sum */
	/* the frame, linear, with its edges repeated PADX and PADY deep: red,
	 * green, blue and nothing */
	int16_t *img;
	size_t img_cap;
	int w, h, ow, oh, stride;    /* stride: texels a padded row */
	/* per screen column: where in the game's line it is (base, and bend for
	 * how far up or down the line is), how far the curve drops it (rise) */
	float *cx, *base, *bend, *rise;
	int   *col_at;                  /* flat: its texels */
	uint8_t *col_hi;                /* and its place in hw */
	/* per screen row */
	float *ry;
	size_t col_cap, row_cap;
	int ready;
};

struct crts_band {
	int16_t *line;                  /* game lines filtered across: red, green, blue, `wide` each */
	int     *which;                 /* and which each is */
	int      lines;
	size_t   wide;
	int     *at;                    /* a curved line's texels */
	uint8_t *hi;
	int16_t *y, *off;               /* a screen row's game lines, and how far past each it is */
	int16_t *sa, *sb;               /* and the two lines' weights */
};

static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }

static int16_t q15(float v) { return (int16_t)(v >= 1.0f ? ONE : v <= 0.0f ? 0 : lrintf(v * ONE)); }

static float from_srgb1(float c, float gamma)
{
	return c <= 0.04045f ? c * (1.0f / 12.92f)
	                     : powf(c * (1.0f / 1.055f) + (0.055f / 1.055f), gamma);
}

/* The four horizontal weights over their sum; off0 is the distance from
 * the first texel, 1 to 2 */
static void gauss_w(float blur, float off0, int16_t *o4)
{
	float t = 0.0f, w[4];
	int k;
	for (k = 0; k < 4; k++) {
		float o = off0 - (float)k;
		w[k] = exp2f(blur * o * o);
		t += w[k];
	}
	t = 1.0f / t;
	for (k = 0; k < 4; k++) o4[k] = q15(w[k] * t);
}

crts_ctx *crts_create(void)
{
	crts_ctx *c = calloc(1, sizeof *c);
	int i;

	if (!c) return NULL;
	for (i = 0; i < CRTS_NPARAMS; i++) c->p[i] = crts_params[i].def;
	crts_set_params(c, c->p);
	return c;
}

static void drop(crts_ctx *c)
{
	free(c->cx); free(c->base); free(c->bend); free(c->rise); free(c->col_at); free(c->col_hi);
	c->cx = c->base = c->bend = c->rise = NULL; c->col_at = NULL; c->col_hi = NULL;
	c->col_cap = 0;
}

void crts_destroy(crts_ctx *c)
{
	if (!c) return;
	free(c->img);
	drop(c);
	free(c->ry);
	free(c);
}

void crts_set_params(crts_ctx *c, const float *v)
{
	float mask_t, mid_out, pmid = 0.18f, tone_y, tone_z;
	int i;

	/* a file written by hand can say anything (a NaN is the least, too): a
	 * curvature below 0 had the emulator divide by it (2026-12-31) */
	for (i = 0; i < CRTS_NPARAMS; i++)
		c->p[i] = v[i] >= crts_params[i].min ? v[i] <= crts_params[i].max ? v[i] : crts_params[i].max : crts_params[i].min;
	for (i = 0; i < 256; i++) c->lin[i] = q15(from_srgb1((float)i / 255.0f, c->p[CRTS_CRT_GAMMA]));
	c->mtype = (int)floorf(c->p[CRTS_MASK] + 0.5f);
	c->thin  = 0.5f + 0.5f * c->p[CRTS_SCANLINE_THINNESS];
	c->blur  = -1.0f * c->p[CRTS_SCAN_BLUR];
	c->mask  = 1.0f - c->p[CRTS_MASK_INTENSITY];
	c->corner = 0.998f + 0.001f * c->p[CRTS_CORNER];

	/* CrtsTone(1.0, 0.0, thin, mask): contrast 1 and saturation 0 leave
	 * peak and ratio as they are, so only y and z are used */
	mask_t = c->mask;
	if (c->mtype == 0) mask_t = 1.0f;
	if (c->mtype == 1) mask_t = 0.5f + mask_t * 0.5f;
	mid_out = 0.18f / ((1.5f - c->thin) * (0.5f * mask_t + 0.5f));
	tone_y = ((-pmid) + mid_out) / ((1.0f - pmid) * mid_out);
	tone_z = ((-pmid) * mid_out + pmid) / (mid_out * (-pmid) + mid_out);

	for (i = 0; i <= TONE_N; i++) {
		float k = 2048.0f / (fmaxf(((float)i + 0.5f) / TONE_N, 1.0f / (256.0f * 65536.0f)) * tone_y + tone_z);
		c->tone[i] = (int16_t)clampf(k + 0.5f, 0.0f, ONE);
	}

	c->warp_x = c->p[CRTS_CURVATURE];
	c->warp_y = (3.0f / 4.0f) * c->warp_x;
	c->warp_x *= (1.0f - c->p[CRTS_TRINITRON_CURVE]);

	for (i = 0; i < HW_N; i++)
		gauss_w(c->blur, 1.0f + (float)i / HW_N, c->hw[i]);
	c->w = c->h = 0;       /* the column and row tables again */
	c->ready = 0;
}

crts_band *crts_band_create(void)
{
	return calloc(1, sizeof(crts_band));
}

void crts_band_destroy(crts_band *b)
{
	if (!b) return;
	free(b->line); free(b->which); free(b->at); free(b->hi);
	free(b->y); free(b->off); free(b->sa); free(b->sb);
	free(b);
}

static int cols(crts_ctx *c, size_t n)
{
	if (n <= c->col_cap) return 0;
	drop(c);
	c->cx = malloc(n * sizeof(float));
	c->base = malloc(n * sizeof(float));
	c->bend = malloc(n * sizeof(float));
	c->rise = malloc(n * sizeof(float));
	c->col_at = malloc(n * sizeof(int));
	c->col_hi = malloc(n);
	c->col_cap = c->cx && c->base && c->bend && c->rise && c->col_at && c->col_hi ? n : 0;
	return c->col_cap ? 0 : -1;
}

static int rows(crts_ctx *c, size_t n)
{
	if (n <= c->row_cap) return 0;
	free(c->ry);
	c->ry = malloc(n * sizeof(float));
	c->row_cap = c->ry ? n : 0;
	return c->ry ? 0 : -1;
}

static int clampi(int x, int a, int b) { return x < a ? a : x > b ? b : x; }

/* Where the columns are along a game line `q2` (squared) from the middle: the
 * first of each one's four texels, and how far past it in HW_N */
static void places(const crts_ctx *c, float q2, int *restrict at, uint8_t *restrict hi)
{
	const float *restrict base = c->base, *restrict bend = c->bend;
	const int most = c->w - 1;
	int X;

	for (X = 0; X < c->ow; X++) {
		const int v = (int)((base[X] + bend[X] * q2 + 1024.0f) * HW_N + 0.5f);
		int x = (v >> 8) - 1024;

		x = x < -PADX ? -PADX : x; x = x > most ? most : x;
		at[X] = (x + PADX) * 4;
		hi[X] = (uint8_t)v;
	}
}

int crts_begin_frame(crts_ctx *c, const uint32_t *src, int w, int h,
                     size_t src_pitch, int s)
{
	if (s < 1) { c->ready = 0; return -1; }
	return crts_begin_frame_size(c, src, w, h, src_pitch, w * s, h * s);
}

int crts_begin_frame_size(crts_ctx *c, const uint32_t *src, int w, int h,
                          size_t src_pitch, int ow, int oh)
{
	int x, y, X, Y, stride = w + 2 * PADX;
	int fold = h > CRTS_FIELD_MAX ? 2 : 1;   /* ChaOS: game lines a scanline */
	int sh = h;                              /* the frame's own lines */
	size_t n;

	c->ready = 0;
	if (w <= 0 || h <= 0 || ow < 1 || oh < 1) return -1;
	h = (sh + fold - 1) / fold;              /* the scanlines drawn */
	n = (size_t)stride * (h + 2 * PADY) * 4;
	if (n > c->img_cap) {
		free(c->img);
		c->img = malloc(n * sizeof *c->img);
		c->img_cap = c->img ? n : 0;
		if (!c->img) return -1;
	}
	for (y = -PADY; y < h + PADY; y++) {
		/* the padding rows are the edge scanline's, folded or not, as a
		 * texture clamped to its edge gives them */
		const int r = clampi(y, 0, h - 1) * fold;
		const uint32_t *in = src + (size_t)clampi(r, 0, sh - 1) * src_pitch;
		int16_t *o = c->img + (size_t)(y + PADY) * stride * 4;
		if (fold == 1) {
			for (x = -PADX; x < w + PADX; x++) {
				uint32_t p = in[clampi(x, 0, w - 1)];
				int16_t *t = o + (x + PADX) * 4;
				t[0] = c->lin[(p >> 16) & 0xff];
				t[1] = c->lin[(p >> 8) & 0xff];
				t[2] = c->lin[p & 0xff];
				t[3] = 0;
			}
		} else {
			/* ChaOS: the pair's second line; the last line of an odd
			 * height is its own pair */
			const uint32_t *in2 = src + (size_t)clampi(r + 1, 0, sh - 1) * src_pitch;
			for (x = -PADX; x < w + PADX; x++) {
				uint32_t p = in[clampi(x, 0, w - 1)], q = in2[clampi(x, 0, w - 1)];
				int16_t *t = o + (x + PADX) * 4;
				t[0] = (int16_t)((c->lin[(p >> 16) & 0xff] + c->lin[(q >> 16) & 0xff] + 1) >> 1);
				t[1] = (int16_t)((c->lin[(p >> 8) & 0xff] + c->lin[(q >> 8) & 0xff] + 1) >> 1);
				t[2] = (int16_t)((c->lin[p & 0xff] + c->lin[q & 0xff] + 1) >> 1);
				t[3] = 0;
			}
		}
	}
	if (w != c->w || h != c->h || ow != c->ow || oh != c->oh) {
		if (cols(c, (size_t)ow) || rows(c, (size_t)oh)) return -1;
		c->w = w; c->h = h;
		c->ow = ow; c->oh = oh; c->stride = stride;
		for (Y = 0; Y < oh; Y++) c->ry[Y] = ((float)Y + 0.5f) * (2.0f / (float)oh) - 1.0f;
		for (X = 0; X < ow; X++) {
			const float px = ((float)X + 0.5f) * (2.0f / (float)ow) - 1.0f, hx = 0.5f * (float)w;
			const float cfy = 1.0f + px * px * c->warp_y;

			/* the first of the four texels' centre is a whole number */
			c->cx[X] = px;
			c->base[X] = ((float)X + 0.5f) * ((float)w / (float)ow) - 1.5f;
			c->bend[X] = px * hx * c->warp_x / (cfy * cfy);
			c->rise[X] = px * px * c->warp_y;
		}
		places(c, 0.0f, c->col_at, c->col_hi);
	}
	c->ready = 1;
	return 0;
}

/* CrtsMask for one screen row: its pattern repeats every 6 columns (3 for
 * the grilles), so six masks, as the GLSL works each out, at the pixel's
 * centre (X + 0.5, Y + 0.5) */
static void row_masks(const crts_ctx *c, int Y, int16_t to[3][RUN])
{
	float dark = c->mask, x;
	int X;
	for (X = 0; X < RUN; X++) {
		float o[3];
		switch (c->mtype) {
		case 2:
			o[0] = o[1] = o[2] = dark;
			x = ((float)X + 0.5f) * (1.0f / 3.0f);
			x -= floorf(x);
			if (x < 1.0f / 3.0f) o[0] = 1.0f; else if (x < 2.0f / 3.0f) o[1] = 1.0f; else o[2] = 1.0f;
			break;
		case 1:
			o[0] = o[1] = o[2] = 1.0f;
			x = ((float)X + 0.5f) * (1.0f / 3.0f);
			x -= floorf(x);
			if (x < 1.0f / 3.0f) o[0] = dark; else if (x < 2.0f / 3.0f) o[1] = dark; else o[2] = dark;
			break;
		case 3:
			o[0] = o[1] = o[2] = dark;
			x = (((float)X + 0.5f) + ((float)Y + 0.5f) * 2.9999f) * (1.0f / 6.0f);
			x -= floorf(x);
			if (x < 1.0f / 3.0f) o[0] = 1.0f; else if (x < 2.0f / 3.0f) o[1] = 1.0f; else o[2] = 1.0f;
			break;
		default:
			o[0] = o[1] = o[2] = 1.0f;
		}
		to[0][X] = q15(o[0]); to[1][X] = q15(o[1]); to[2][X] = q15(o[2]);
	}
}

/* Four texels across, by their weights */
static inline void across(const int16_t *t, const int16_t *w, int16_t *o)
{
#ifdef __ARM_NEON
	const int16x8_t a = vld1q_s16(t), b = vld1q_s16(t + 8);
	const int16x4_t v = vld1_s16(w);
	int32x4_t s = vmull_lane_s16(vget_low_s16(a), v, 0);

	s = vmlal_lane_s16(s, vget_high_s16(a), v, 1);
	s = vmlal_lane_s16(s, vget_low_s16(b), v, 2);
	s = vmlal_lane_s16(s, vget_high_s16(b), v, 3);
	vst1_s16(o, vqrshrn_n_s32(s, 15));
#else
	int k;

	for (k = 0; k < 4; k++) {
		const int s = (t[k] * w[0] + t[4 + k] * w[1] + t[8 + k] * w[2] + t[12 + k] * w[3] + 16384) >> 15;
		o[k] = (int16_t)(s > ONE ? ONE : s);
	}
#endif
}

/* A game line (from -PADY to h) across the screen: kept while the screen rows
 * that want it are drawn */
static const int16_t *line(const crts_ctx *c, crts_band *b, int gy)
{
	const int slot = (gy + PADY) % b->lines;
	int16_t *o = b->line + (size_t)slot * 3 * b->wide, *g = o + b->wide, *u = g + b->wide, t[32];
	const int16_t *row = c->img + (size_t)(gy + PADY) * (size_t)c->stride * 4;
	const int *at = c->col_at;
	const uint8_t *hi = c->col_hi;
	int X, k;

	if (b->which[slot] == gy) return o;
	if (c->warp_x > 0.0f) {
		const float q = ((float)gy + 0.5f) * (2.0f / (float)c->h) - 1.0f;

		places(c, q * q, b->at, b->hi);
		at = b->at; hi = b->hi;
	}
	for (X = 0; X < c->ow; X += 8) {
		const int e = c->ow - X < 8 ? c->ow - X : 8;

		for (k = 0; k < e; k++) across(row + at[X + k], c->hw[hi[X + k]], t + k * 4);
		for (; k < 8; k++) memset(t + k * 4, 0, 4 * sizeof *t);
#ifdef __ARM_NEON
		{
			const int16x8x4_t v = vld4q_s16(t);

			vst1q_s16(o + X, v.val[0]); vst1q_s16(g + X, v.val[1]); vst1q_s16(u + X, v.val[2]);
		}
#else
		for (k = 0; k < 8; k++) { o[X + k] = t[k * 4]; g[X + k] = t[k * 4 + 1]; u[X + k] = t[k * 4 + 2]; }
#endif
	}
	b->which[slot] = gy;
	return o;
}

/* A line's light `off` lines from its middle, as the GLSL has it:
 * cos(min(.5, off thin) 2 pi) / 2 + .5 */
static inline v8 beam(v8 off, v8 thin)
{
	v8 z = mul(off, thin), y, q;

	z = plus(z, z);                                    /* 0 to 1, a half turn */
	y = ALL(ONE) - z; y = y - z;                       /* so 1 to -1, and a sine */
	q = mul(y, y);
	q = mul(mul(q, ALL(1191)) - ALL(10539), q) + ALL(25733);
	return most(plus(mul(q, y), ALL(16384)), ALL(0));
}

/* The corner's vignette: the GLSL's warp is always on, and at no curvature it
 * still darkens the outermost pixels */
static inline float vignette(const crts_ctx *c, int X, float py)
{
	const float qx = c->cx[X] * (1.0f + py * py * c->warp_x), qy = py * (1.0f + c->rise[X]), ih = (float)c->h;

	return clampf(ih - ih * c->corner * (1.0f - (1.0f - clampf(qx * qx, 0.0f, 1.0f)) * (1.0f - clampf(qy * qy, 0.0f, 1.0f))), 0.0f, 1.0f);
}

static inline void dim(crts_band *b, int X, float v)
{
	const int16_t q = q15(v);

	b->sa[X] = (int16_t)(b->sa[X] * q >> 15);
	b->sb[X] = (int16_t)(b->sb[X] * q >> 15);
}

/* Which two game lines each pixel of a screen row is between, and how much of
 * each it has */
static void between(const crts_ctx *c, crts_band *b, int Y)
{
	/* a flat screen's row is the same all along */
	const int flat = c->warp_y <= 0.0f, ow = c->ow, n = flat ? 1 : ow, most = c->h - 1;
	const float py = c->ry[Y], k = py * 0.5f * (float)c->h, sy = k + 0.5f * (float)c->h - 0.5f;
	const float *restrict rise = c->rise;
	int16_t *restrict y = b->y, *restrict off = b->off;
	const v8 thin = ALL(q15(c->thin));
	int X;

	for (X = 0; X < n; X++) {
		const int v = (int)((sy + k * rise[X] + 64.0f) * 32768.0f);
		int at = (v >> 15) - 64;

		at = at < -PADY ? -PADY : at; at = at > most ? most : at;
		y[X] = (int16_t)at;
		off[X] = (int16_t)(v & ONE);
	}
	for (; X & 7; X++) { y[X] = y[n - 1]; off[X] = off[n - 1]; }
	for (X = 0; X < n; X += 8) {
		const v8 o = GET(off + X);

		PUT(b->sa + X, beam(o, thin));
		PUT(b->sb + X, beam(ALL(ONE) - o, thin));
	}
	if (flat) {
		const v8 at = GET(y), sa = GET(b->sa), sb = GET(b->sb);

		for (X = 8; X < ow; X += 8) { PUT(y + X, at); PUT(b->sa + X, sa); PUT(b->sb + X, sb); }
	}
	/* (it is 1 but for the corners and the last few pixels of an edge, and
	 * never less nearer the middle) */
	for (X = 0; X < ow; X++) { const float v = vignette(c, X, py); if (v >= 1.0f) break; dim(b, X, v); }
	if (X < ow) for (X = ow - 1; ; X--) { const float v = vignette(c, X, py); if (v >= 1.0f) break; dim(b, X, v); }
}

static void draw_rows(const crts_ctx *c, crts_band *b, int y0, int y1, uint32_t *out, size_t pitch, const pt_format *fm)
{
	const pt_format f = *fm;
	const int ow = c->ow;
	const size_t wide = b->wide;
	int16_t m[3][RUN];
	int Y, X, k;

	for (Y = y0; Y < y1; Y++) {
		uint32_t *o = out + (size_t)(Y - y0) * pitch, last[8];
		const int16_t *A = NULL, *B = NULL;
		int now = -99, i = 0;

		if (Y == y0 || c->mtype == 3) row_masks(c, Y, m);
		between(c, b, Y);
		for (X = 0; X < ow; X += 8, i = i == RUN - 8 ? 0 : i + 8) {
			const int16_t *y = b->y + X, *pa, *pb;
			const v8 sa = GET(b->sa + X), sb = GET(b->sb + X);
			int16_t mix[6][8], tone[8];
			size_t step = wide;
			uint64_t ends[2];
			v8 r, g, u, t;

			/* nearly always all eight are on one line */
			memcpy(ends, y, sizeof ends);
			if (ends[0] == ends[1] && ends[0] == (uint16_t)y[0] * UINT64_C(0x0001000100010001)) {
				if (y[0] != now) { now = y[0]; A = line(c, b, now); B = line(c, b, now + 1); }
				pa = A + X; pb = B + X;
			} else {
				for (k = 0; k < 8; k++) {
					const int16_t *p = line(c, b, y[k]) + X + k, *q = line(c, b, y[k] + 1) + X + k;

					mix[0][k] = p[0]; mix[1][k] = p[wide]; mix[2][k] = p[2 * wide];
					mix[3][k] = q[0]; mix[4][k] = q[wide]; mix[5][k] = q[2 * wide];
				}
				pa = mix[0]; pb = mix[3]; step = 8;
			}
			r = mul(plus(mul(GET(pa), sa), mul(GET(pb), sb)), GET(m[0] + i));
			g = mul(plus(mul(GET(pa + step), sa), mul(GET(pb + step), sb)), GET(m[1] + i));
			u = mul(plus(mul(GET(pa + 2 * step), sa), mul(GET(pb + 2 * step), sb)), GET(m[2] + i));
			/* CrtsTone */
			PUT(tone, (most(r, most(g, u)) >> 5));
#pragma GCC unroll 8
			for (k = 0; k < 8; k++) tone[k] = c->tone[tone[k]];
			t = GET(tone);
			r = to_srgb(raised(r, t)); g = to_srgb(raised(g, t)); u = to_srgb(raised(u, t));
			if (X + 8 <= ow) put8(o + X, r, g, u, &f);
			else {
				put8(last, r, g, u, &f);
				memcpy(o + X, last, (size_t)(ow - X) * sizeof *o);
			}
		}
	}
}

/* The band's memory: as many game lines as a screen row crosses, and some */
static int room(const crts_ctx *c, crts_band *b)
{
	const size_t wide = ((size_t)c->ow + 7) & ~(size_t)7;
	const int lines = (int)(0.5f * (float)c->h * c->warp_y) + 4;
	int i;

	if (b->wide != wide || b->lines < lines) {
		free(b->line); free(b->which); free(b->at); free(b->hi); free(b->y); free(b->off); free(b->sa); free(b->sb);
		b->line = malloc(wide * 3 * (size_t)lines * sizeof *b->line);
		b->which = malloc((size_t)lines * sizeof *b->which);
		b->at = malloc(wide * sizeof *b->at);
		b->hi = malloc(wide);
		b->y = malloc(wide * sizeof *b->y); b->off = malloc(wide * sizeof *b->off);
		b->sa = malloc(wide * sizeof *b->sa); b->sb = malloc(wide * sizeof *b->sb);
		b->wide = wide; b->lines = lines;
		if (!b->line || !b->which || !b->at || !b->hi || !b->y || !b->off || !b->sa || !b->sb) { b->wide = 0; return -1; }
	}
	for (i = 0; i < b->lines; i++) b->which[i] = -99;      /* a new frame's */
	return 0;
}

int crts_render_rows(const crts_ctx *c, crts_band *b, int y0, int y1,
                     uint32_t *out, size_t pitch, const pt_format *fmt)
{
	if (!c || !c->ready || !b) return -1;
	if (y0 < 0) { out += (size_t)(-y0) * pitch; y0 = 0; }
	if (y1 > c->oh) y1 = c->oh;
	if (y0 >= y1) return 0;
	if (room(c, b)) return -1;
	draw_rows(c, b, y0, y1, out, pitch, fmt);
	return 0;
}
