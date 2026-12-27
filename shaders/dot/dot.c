/* Themaister's dot shader, public domain, on the CPU (ChaOS, 2026). See dot.h
 * and dot.glsl.
 *
 *   a game pixel's color times the light of nine dots: its own and, as far
 *   off as its neighbours', eight more, each
 *       exp(-gamma * distance * bloom),  bloom = mix(1 + shine, 1 - shine, brightness)
 *   out = mix(1.2 * its own dot, all nine, blend)
 *
 * Dot Soft, which would take the eight's colors from the neighbours, is 0 as
 * the shader is shipped: all nine are the pixel's own color. So a screen pixel
 * is its game pixel times one number, which only its place in the pixel and
 * the color's brightness move: worked out once a place at a whole-number
 * scale, with bloom, within a twentieth of 1 (Dot Shine at its 0.05), as two
 * terms of its series.
 */
#include "dot.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

const sh_param dot_params[DOT_NPARAMS] = {
	[DOT_GAMMA] = { "gamma", 2.4f,  0.0f, 5.0f, 0.05f },
	[DOT_BLEND] = { "blend", 0.65f, 0.0f, 1.0f, 0.01f },
};
#define SHINE 0.05f

typedef struct { float k, k1, k2; } place;     /* the number: k + k1 e + k2 e^2 */

struct dot_ctx {
	float p[DOT_NPARAMS];
	const uint32_t *src;
	size_t pitch;
	int w, h, s, ready;
	int ts;                 /* the scale tab is for, 0 for none */
	place *tab;             /* s x s places */
};

/* A game line as red, green, blue and e, floats */
struct dot_band { float *line; int w; };

dot_ctx *dot_create(void)
{
	dot_ctx *c = calloc(1, sizeof *c);
	int i;
	if (c) for (i = 0; i < DOT_NPARAMS; i++) c->p[i] = dot_params[i].def;
	return c;
}

void dot_destroy(dot_ctx *c)
{
	if (!c) return;
	free(c->tab);
	free(c);
}

void dot_set_params(dot_ctx *c, const float *v)
{
	memcpy(c->p, v, sizeof c->p);
	c->ts = 0;
	c->ready = 0;
}

int dot_begin(dot_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int s)
{
	int x, y, n;

	c->ready = 0;
	if (w <= 0 || h <= 0 || s < 1) return -1;
	if (c->ts != s) {
		c->ts = 0;
		free(c->tab);
		if (!(c->tab = malloc(sizeof *c->tab * (size_t)s * (size_t)s))) return -1;
		for (y = 0; y < s; y++)
			for (x = 0; x < s; x++) {
				double k = 0.0, k1 = 0.0, k2 = 0.0;
				place *q = &c->tab[y * s + x];

				for (n = 0; n < 9; n++) {
					double dx = (x + 0.5) / s - (n % 3 - 0.5), dy = (y + 0.5) / s - (n / 3 - 0.5);
					double t = c->p[DOT_GAMMA] * sqrt(dx * dx + dy * dy);
					double e = exp(-t) * (c->p[DOT_BLEND] + (n == 4 ? 1.2 * (1.0 - c->p[DOT_BLEND]) : 0.0));

					k += e; k1 -= t * e; k2 += t * t * 0.5 * e;
				}
				q->k = (float)k; q->k1 = (float)k1; q->k2 = (float)k2;
			}
		c->ts = s;
	}
	c->src = src; c->pitch = pitch; c->w = w; c->h = h; c->s = s;
	c->ready = 1;
	return 0;
}

dot_band *dot_band_create(void) { return calloc(1, sizeof(dot_band)); }

void dot_band_destroy(dot_band *b)
{
	if (!b) return;
	free(b->line);
	free(b);
}

int dot_rows(const dot_ctx *c, dot_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm)
{
	const int w = c->w, s = c->s;
	const pt_format f = *fm;
	int Y, x, kx, at = -1;

	if (!c->ready) return -1;
	if (y0 < 0) { rows += (size_t)(-y0) * pitch; y0 = 0; }
	if (y1 > c->h * s) y1 = c->h * s;
	if (b->w != w) {
		free(b->line);
		b->line = malloc(sizeof(float) * 4 * (size_t)w);
		b->w = b->line ? w : 0;
		if (!b->line) return -1;
	}
	for (Y = y0; Y < y1; Y++) {
		uint32_t *restrict o = rows + (size_t)(Y - y0) * pitch;
		float *restrict r = b->line, *restrict g = r + w, *restrict l = g + w, *restrict e = l + w;

		if (at != Y / s) {
			const uint32_t *restrict in = c->src + (size_t)(Y / s) * c->pitch;

			at = Y / s;
			for (x = 0; x < w; x++) {
				r[x] = (float)(in[x] >> 16 & 255); g[x] = (float)(in[x] >> 8 & 255); l[x] = (float)(in[x] & 255);
				e[x] = SHINE * (1.0f - (0.30f * r[x] + 0.59f * g[x] + 0.11f * l[x]) * (2.0f / 255.0f));
			}
		}
		for (kx = 0; kx < s; kx++) {
			const place q = c->tab[(Y % s) * s + kx];

			for (x = 0; x < w; x++) {
				float k = q.k + e[x] * (q.k1 + e[x] * q.k2);

				o[x * s + kx] = sh_pack(sh_u8(r[x] * k), sh_u8(g[x] * k), sh_u8(l[x] * k), &f);
			}
		}
	}
	return 0;
}
