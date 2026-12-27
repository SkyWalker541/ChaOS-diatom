/* LCD Grid (ChaOS, 2026). See lcdgrid.h.
 *
 * lcd3x's factor, (B + wave) / (B + 1), with the wave lowest on the line
 * between two game pixels both ways, and the one factor for all three colors.
 * One a column and one a row, in 16 bits. */
#include "lcdgrid.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* lcd3x's defaults and ranges: more is a fainter line */
const sh_param lcdgrid_params[LCDGRID_NPARAMS] = {
	[LCDGRID_ROWS] = { "grid_rows",    10.0f, 1.0f, 32.0f, 0.5f },
	[LCDGRID_COLS] = { "grid_columns",  5.0f, 1.0f, 32.0f, 0.5f },
};

struct lcdgrid_ctx {
	float p[LCDGRID_NPARAMS];
	const uint32_t *src;
	size_t pitch;
	int w, h, ow, oh, ready;
	uint32_t *xf, *yf;      /* 65536 is all of it */
	int *xs, *ys;
};

lcdgrid_ctx *lcdgrid_create(void)
{
	lcdgrid_ctx *c = calloc(1, sizeof *c);
	int i;
	if (c) for (i = 0; i < LCDGRID_NPARAMS; i++) c->p[i] = lcdgrid_params[i].def;
	return c;
}

void lcdgrid_destroy(lcdgrid_ctx *c)
{
	if (!c) return;
	free(c->xf); free(c->yf); free(c->xs); free(c->ys);
	free(c);
}

void lcdgrid_set_params(lcdgrid_ctx *c, const float *v)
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
	if (b < 1.0) b = 1.0;           /* below 1 a line would be darker than black */
	for (i = 0; i < n; i++) {
		double u = (i + 0.5) * m / n;
		int k = (int)u;

		(*at)[i] = k < m ? k : m - 1;
		(*f)[i] = (uint32_t)((b - cos(2.0 * 3.14159265358979 * u)) / (b + 1.0) * 65536.0 + 0.5);
	}
	return 0;
}

int lcdgrid_begin(lcdgrid_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh)
{
	c->ready = 0;
	if (w <= 0 || h <= 0 || ow < 1 || oh < 1) return -1;
	if (w != c->w || h != c->h || ow != c->ow || oh != c->oh) {
		c->w = 0;
		if (axis(&c->xf, &c->xs, ow, w, c->p[LCDGRID_COLS]) ||
		    axis(&c->yf, &c->ys, oh, h, c->p[LCDGRID_ROWS])) return -1;
		c->w = w; c->h = h; c->ow = ow; c->oh = oh;
	}
	c->src = src; c->pitch = pitch;
	c->ready = 1;
	return 0;
}

int lcdgrid_rows(const lcdgrid_ctx *c, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm)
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
