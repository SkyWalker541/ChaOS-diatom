/* lcd3x on the CPU (ChaOS). See lcd3x.h.
 *
 * Follows handheld/shaders/lcd3x.glsl (libretro glsl-shaders), Gigaherz,
 * public domain: color = texel * yfactor * xfactors, in the game's own
 * (sRGB) values as the GLSL has them, with
 *
 *   angle    = texcoord * InputSize * 2 pi = (screen pixel + 0.5) / screen size * game size * 2 pi
 *   yfactor  = (brighten_scanlines + sin(angle.y)) / (brighten_scanlines + 1)
 *   xfactors = (brighten_lcd + sin(angle.x + offsets)) / (brighten_lcd + 1)
 *   offsets  = pi * (1/2, 1/2 - 2/3, 1/2 - 4/3)
 *
 * The factors are tables, per screen column and per screen row, made when
 * the size changes.
 */
#include "lcd3x.h"
#include "shade_v8.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

const lcd3x_param lcd3x_params[LCD3X_NPARAMS] = {
	[LCD3X_BRIGHTEN_SCANLINES] = { "brighten_scanlines", 16.0f, 1.0f, 32.0f, 0.5f },
	[LCD3X_BRIGHTEN_LCD]       = { "brighten_lcd",        4.0f, 1.0f, 12.0f, 0.1f },
};

int lcd3x_param_index(const char *name)
{
	int i;
	for (i = 0; i < LCD3X_NPARAMS; i++)
		if (!strcmp(lcd3x_params[i].name, name)) return i;
	return -1;
}

struct lcd3x_ctx {
	float p[LCD3X_NPARAMS];
	const uint32_t *src;
	size_t pitch;
	int w, h, ow, oh;
	/* (32767 is 1) per screen column, the three xfactors (every red, then every
	 * green, then blue, xcap apart) and the game column it shows;
	 * per screen row, the yfactor and the game row */
	int16_t *xf, *yf;
	int *xs, *ys;
	size_t xcap, ycap;
	int ready;
};

lcd3x_ctx *lcd3x_create(void)
{
	lcd3x_ctx *c = calloc(1, sizeof *c);
	int i;
	if (!c) return NULL;
	for (i = 0; i < LCD3X_NPARAMS; i++) c->p[i] = lcd3x_params[i].def;
	return c;
}

void lcd3x_destroy(lcd3x_ctx *c)
{
	if (!c) return;
	free(c->xf); free(c->yf); free(c->xs); free(c->ys);
	free(c);
}

void lcd3x_set_params(lcd3x_ctx *c, const float *v)
{
	int i;

	/* a file written by hand can say anything: below its least a factor is
	 * less than none */
	for (i = 0; i < LCD3X_NPARAMS; i++)
		c->p[i] = v[i] >= lcd3x_params[i].min ? v[i] <= lcd3x_params[i].max ? v[i] : lcd3x_params[i].max : lcd3x_params[i].min;
	c->w = c->h = c->ow = c->oh = 0;      /* the tables again at the next frame */
	c->ready = 0;
}

/* The factors as the GLSL has them. Its angle is texcoord times 2 pi times the
 * game's size, hundreds of radians at the right of the screen, where a GPU's
 * interpolated texcoord drifts the stripes' phase (Mesa's llvmpipe by up to a
 * tenth of a radian); here it is worked out in double, so the stripes keep
 * their phase all the way across. */
static int tables(lcd3x_ctx *c, int w, int h, int ow, int oh)
{
	const double pi = 3.141592654;
	const double off[3] = { pi * (1.0 / 2.0), pi * (1.0 / 2.0 - 2.0 / 3.0),
	                        pi * (1.0 / 2.0 - 4.0 / 3.0) };
	double bs = c->p[LCD3X_BRIGHTEN_SCANLINES], bl = c->p[LCD3X_BRIGHTEN_LCD];
	double omx = pi * 2.0 * w, omy = pi * 2.0 * h;
	int X, Y, k;

	if ((size_t)ow > c->xcap) {
		free(c->xf); free(c->xs);
		c->xf = calloc((size_t)ow * 3 + 8, sizeof *c->xf);
		c->xs = malloc((size_t)ow * sizeof *c->xs);
		c->xcap = c->xf && c->xs ? (size_t)ow : 0;
		if (!c->xcap) return -1;
	}
	if ((size_t)oh > c->ycap) {
		free(c->yf); free(c->ys);
		c->yf = malloc((size_t)oh * sizeof *c->yf);
		c->ys = malloc((size_t)oh * sizeof *c->ys);
		c->ycap = c->yf && c->ys ? (size_t)oh : 0;
		if (!c->ycap) return -1;
	}
	/* Nearest, as the GLSL's texture lookup: the game pixel under the
	 * screen pixel's centre. At a whole-number scale, X / scale. */
	for (X = 0; X < ow; X++) {
		double ax = ((X + 0.5) / ow) * omx;
		int sx = (int)(((X + 0.5) * w) / ow);
		c->xs[X] = sx < w ? sx : w - 1;
		for (k = 0; k < 3; k++)
			c->xf[X + k * (int)c->xcap] = (int16_t)lrint(ONE * ((bl + sin(ax + off[k])) / (bl + 1.0)));
	}
	for (Y = 0; Y < oh; Y++) {
		double ay = ((Y + 0.5) / oh) * omy;
		int sy = (int)(((Y + 0.5) * h) / oh);
		c->ys[Y] = sy < h ? sy : h - 1;
		c->yf[Y] = (int16_t)lrint(ONE * ((bs + sin(ay)) / (bs + 1.0)));
	}
	return 0;
}

int lcd3x_begin_frame_size(lcd3x_ctx *c, const uint32_t *src, int w, int h,
                           size_t src_pitch, int ow, int oh)
{
	if (w <= 0 || h <= 0 || ow < 1 || oh < 1) { c->ready = 0; return -1; }
	if (w != c->w || h != c->h || ow != c->ow || oh != c->oh) {
		c->ready = 0;
		if (tables(c, w, h, ow, oh)) { c->w = 0; return -1; }
		c->w = w; c->h = h; c->ow = ow; c->oh = oh;
	}
	c->src = src; c->pitch = src_pitch;
	c->ready = 1;
	return 0;
}

int lcd3x_begin_frame(lcd3x_ctx *c, const uint32_t *src, int w, int h,
                      size_t src_pitch, int s)
{
	if (s < 1) { c->ready = 0; return -1; }
	return lcd3x_begin_frame_size(c, src, w, h, src_pitch, w * s, h * s);
}

/* In whole numbers, eight screen pixels at a time (ChaOS, 2026-12-31: a float
 * a channel took 7 ms of a frame on the Brick): a game row is laid out across
 * the screen once, and each screen row it is on is three multiplications of
 * it. The same picture, but for a level where one was all but halfway. */
int lcd3x_render_rows(const lcd3x_ctx *c, int y0, int y1,
                      uint32_t *rows, size_t pitch, const pt_format *fm)
{
	enum { WIDE = 512 };
	int Y, X, x0;

	if (!c || !c->ready) return -1;
	if (y0 < 0) { rows += (size_t)(-y0) * pitch; y0 = 0; }
	if (y1 > c->oh) y1 = c->oh;
	for (x0 = 0; x0 < c->ow; x0 += WIDE) {
		const int n = c->ow - x0 < WIDE ? c->ow - x0 : WIDE;
		const int16_t *fr = c->xf + x0, *fg = fr + c->xcap, *fb = fg + c->xcap;
		const int *restrict xs = c->xs + x0;
		int16_t r[WIDE], g[WIDE], b[WIDE];
		int at = -1;

		for (Y = y0; Y < y1; Y++) {
			uint32_t *o = rows + (size_t)(Y - y0) * pitch + x0, last[8];
			const v8 yf = ALL(c->yf[Y]), half = ALL(64);

			if (c->ys[Y] != at) {
				const uint32_t *restrict in = c->src + (size_t)c->ys[Y] * c->pitch;

				at = c->ys[Y];
				for (X = 0; X < n; X++) {
					const uint32_t p = in[xs[X]];

					r[X] = (int16_t)(p >> 9 & 0x7F80); g[X] = (int16_t)(p >> 1 & 0x7F80); b[X] = (int16_t)(p << 7 & 0x7F80);
				}
				for (; X & 7; X++) r[X] = g[X] = b[X] = 0;
			}
			for (X = 0; X < n; X += 8) {
				const v8 R = (mul(GET(r + X), mul(GET(fr + X), yf)) + half) >> 7, G = (mul(GET(g + X), mul(GET(fg + X), yf)) + half) >> 7;
				const v8 B = (mul(GET(b + X), mul(GET(fb + X), yf)) + half) >> 7;

				if (X + 8 <= n) put8(o + X, R, G, B, fm);
				else {
					put8(last, R, G, B, fm);
					memcpy(o + X, last, (size_t)(n - X) * sizeof *o);
				}
			}
		}
	}
	return 0;
}
