/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * lcd1x, a simplified version of lcd3x by Gigaherz; written by jdgleaver. On
 * the CPU for ChaOS, 2026. See lcd1x.h and lcd1x.glsl, whose header is its
 * licence.
 *
 *   angle  = 2 pi * (game pixels - 0.25)
 *   out    = texel * (B + sin(angle)) / (B + 1), across and down
 *
 * One factor a column and one a row, in 16 bits.
 */
#include "lcd1x.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

const sh_param lcd1x_params[LCD1X_NPARAMS] = {
	[LCD1X_SCANLINES] = { "BRIGHTEN_SCANLINES", 16.0f, 1.0f, 32.0f, 0.5f },
	[LCD1X_LCD]       = { "BRIGHTEN_LCD",        4.0f, 1.0f, 12.0f, 0.1f },
};

struct lcd1x_ctx {
	float p[LCD1X_NPARAMS];
	const uint32_t *src;
	size_t pitch;
	int w, h, ow, oh, ready;
	uint32_t *xf, *yf;      /* 65536 is all of it */
	int *xs, *ys;
};

lcd1x_ctx *lcd1x_create(void)
{
	lcd1x_ctx *c = calloc(1, sizeof *c);
	int i;
	if (c) for (i = 0; i < LCD1X_NPARAMS; i++) c->p[i] = lcd1x_params[i].def;
	return c;
}

void lcd1x_destroy(lcd1x_ctx *c)
{
	if (!c) return;
	free(c->xf); free(c->yf); free(c->xs); free(c->ys);
	free(c);
}

void lcd1x_set_params(lcd1x_ctx *c, const float *v)
{
	memcpy(c->p, v, sizeof c->p);
	c->w = 0;
	c->ready = 0;
}

static int axis(uint32_t **f, int **at, int n, int m, double b)
{
	int i;

	free(*f); free(*at);
	*f = malloc(sizeof **f * (size_t)n);
	*at = malloc(sizeof **at * (size_t)n);
	if (!*f || !*at) return -1;
	if (b < 1.0) b = 1.0;           /* below 1 the grid would go negative */
	for (i = 0; i < n; i++) {
		double u = (i + 0.5) * m / n;
		int k = (int)u;

		(*at)[i] = k < m ? k : m - 1;
		(*f)[i] = (uint32_t)((b + sin(2.0 * 3.141592654 * (u - 0.25))) / (b + 1.0) * 65536.0 + 0.5);
	}
	return 0;
}

int lcd1x_begin(lcd1x_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh)
{
	c->ready = 0;
	if (w <= 0 || h <= 0 || ow < 1 || oh < 1) return -1;
	if (w != c->w || h != c->h || ow != c->ow || oh != c->oh) {
		c->w = 0;
		if (axis(&c->xf, &c->xs, ow, w, c->p[LCD1X_LCD]) ||
		    axis(&c->yf, &c->ys, oh, h, c->p[LCD1X_SCANLINES])) return -1;
		c->w = w; c->h = h; c->ow = ow; c->oh = oh;
	}
	c->src = src; c->pitch = pitch;
	c->ready = 1;
	return 0;
}

int lcd1x_rows(const lcd1x_ctx *c, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm)
{
	const pt_format f = *fm;
	const uint32_t *restrict xf = c->xf;
	const int *restrict xs = c->xs;
	int Y, x;

	if (!c->ready) return -1;
	if (y0 < 0) { rows += (size_t)(-y0) * pitch; y0 = 0; }
	if (y1 > c->oh) y1 = c->oh;
	for (Y = y0; Y < y1; Y++) {
		const uint32_t *restrict in = c->src + (size_t)c->ys[Y] * c->pitch;
		const uint32_t yf = c->yf[Y] >> 1;             /* so the product fits 32 bits */
		uint32_t *restrict o = rows + (size_t)(Y - y0) * pitch;

		for (x = 0; x < c->ow; x++) {
			uint32_t p = in[xs[x]], k = (xf[x] * yf) >> 15;

			o[x] = sh_pack(((p >> 16 & 255) * k + 32768u) >> 16, ((p >> 8 & 255) * k + 32768u) >> 16,
			               ((p & 255) * k + 32768u) >> 16, &f);
		}
	}
	return 0;
}
