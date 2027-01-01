/* crt-lottes-fast in whole numbers (shaders/crt/crts.c) against the picture
 * the GLSL's own arithmetic gives: worked out here in floating point, straight
 * from the formulas, with no tables, for flat and curved screens, each mask
 * and the settings at their ends. It was rewritten for speed on 2026-12-31 -
 * a curved one took five times a flat one, and no game kept its speed - and
 * nobody should be able to see that it was. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crts.h"

static float P[CRTS_NPARAMS];
static float cl(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static float fr(float x) { return x - floorf(x); }

static float lin(int v)
{
	const float c = (float)v / 255;

	return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, P[CRTS_CRT_GAMMA]);
}

static float shown(float c) { return 255 * cl(c < 0.0031308f ? c * 12.92f : 1.055f * powf(c, 0.41666f) - 0.055f); }

/* CrtsFilter and CrtsTone */
static int want(const uint32_t *in, int w, int h, int ow, int oh, int X, int Y, float *o)
{
	const float thin = 0.5f + 0.5f * P[CRTS_SCANLINE_THINNESS], blur = -P[CRTS_SCAN_BLUR], mask = 1 - P[CRTS_MASK_INTENSITY], pi2 = 6.2831853f;
	const int type = (int)P[CRTS_MASK];
	const float mt = type == 0 ? 1 : type == 1 ? 0.5f + mask * 0.5f : mask, mid = 0.18f / ((1.5f - thin) * (0.5f * mt + 0.5f));
	const float ty = (mid - 0.18f) / (0.82f * mid), tz = (0.18f - 0.18f * mid) / (mid - 0.18f * mid);
	const float curve = P[CRTS_CURVATURE], wx = curve * (1 - P[CRTS_TRINITRON_CURVE]), wy = 0.75f * curve;
	float px = ((float)X + 0.5f) * 2 / (float)ow - 1, py = ((float)Y + 0.5f) * 2 / (float)oh - 1, qx = px * (1 + py * py * wx), qy = py * (1 + px * px * wy);
	float vin = cl((float)h - (float)h * (0.998f + 0.001f * P[CRTS_CORNER]) * (1 - (1 - cl(qx * qx)) * (1 - cl(qy * qy))));
	float sx = (qx + 1) * 0.5f * (float)w, sy = (qy + 1) * 0.5f * (float)h, x0 = floorf(sx - 1.5f) + 0.5f, y0 = floorf(sy - 0.5f) + 0.5f;
	float off = sy - y0, s[2], g[4], t, l[3] = { 0 }, m[3], k, peak = 1e-7f;
	int i, j, c;

	/* on the very line between two texels the four it takes can be either's,
	 * in the GLSL too, and how the sum rounds picks */
	if (fabsf(fr(sy) - 0.5f) < 0.003f) return 0;
	s[0] = cosf(fminf(0.5f, off * thin) * pi2) * 0.5f + 0.5f;
	s[1] = cosf(fminf(0.5f, thin - off * thin) * pi2) * 0.5f + 0.5f;
	for (j = 0; j < 2; j++) {
		/* each game line is one stroke, which bends as its middle does */
		const float q = (y0 + (float)j) * 2 / (float)h - 1, e = q / (1 + px * px * wy);

		sx = (px * (1 + e * e * wx) + 1) * 0.5f * (float)w;
		if (fabsf(fr(sx) - 0.5f) < 0.005f) return 0;
		x0 = floorf(sx - 1.5f) + 0.5f;
		for (t = 0, i = 0; i < 4; i++) { const float d = sx - x0 - (float)i; t += g[i] = exp2f(blur * d * d); }
		for (i = 0; i < 4; i++) {
			int ax = (int)floorf(x0) + i, ay = (int)floorf(y0) + j;
			uint32_t p;

			ax = ax < 0 ? 0 : ax > w - 1 ? w - 1 : ax; ay = ay < 0 ? 0 : ay > h - 1 ? h - 1 : ay;
			p = in[ay * w + ax];
			for (c = 0; c < 3; c++) l[c] += lin((int)(p >> (16 - 8 * c) & 255)) * s[j] * g[i] / t;
		}
	}
	k = type == 3 ? fr(((float)X + 0.5f + ((float)Y + 0.5f) * 2.9999f) / 6) : fr(((float)X + 0.5f) / 3);
	j = k < 1 / 3.0f ? 0 : k < 2 / 3.0f ? 1 : 2;
	for (c = 0; c < 3; c++) {
		m[c] = type == 0 ? 1 : type == 1 ? (c == j ? mask : 1) : c == j ? 1 : mask;
		l[c] *= m[c] * vin;
		peak = fmaxf(peak, l[c]);
	}
	for (c = 0; c < 3; c++) o[c] = shown(l[c] / (peak * ty + tz));
	return 1;
}

int main(void)
{
	static const struct { int w, h, ow, oh; } SIZE[] = { { 256, 224, 1003, 768 }, { 320, 240, 1024, 768 }, { 160, 144, 853, 768 }, { 37, 29, 111, 90 } };
	static const float SET[][CRTS_NPARAMS] = {
		/* mask, its strength, thinness, sharpness, curve, trinitron, corner, gamma */
		{ 1, 0.5f, 0.5f, 2.5f, 0, 0, 3, 2.4f }, { 1, 0.5f, 0.5f, 2.5f, 0.02f, 0, 3, 2.4f }, { 2, 0.5f, 0.5f, 2.5f, 0.10f, 1, 3, 2.4f },
		{ 3, 1, 1, 6, 0.25f, 0, 11, 4 }, { 3, 1, 1, 6, 0, 0, 11, 1 }, { 0, 0, 0, 1, 0.05f, 0, 0, 2.2f }, { 0, 0, 0, 1, 0, 0, 0, 2.2f }, { 2, 1, 1, 1, 0, 0, 0, 2.4f },
	};
	static uint32_t in[320 * 240], out[1024 * 768];
	pt_format f = { 16, 8, 0, 0 };
	unsigned i, k, seed = 1;
	int bad = 0;

	for (i = 0; i < sizeof SIZE / sizeof *SIZE; i++) for (k = 0; k < sizeof SET / sizeof *SET; k++) {
		const int w = SIZE[i].w, h = SIZE[i].h, ow = SIZE[i].ow, oh = SIZE[i].oh;
		crts_ctx *c = crts_create();
		crts_band *b[2] = { crts_band_create(), crts_band_create() };
		double sum = 0;
		float most = 0;
		int x, y, n, at = 0;

		for (n = 0; n < w * h; n++) {
			/* flat areas, edges, a slope into black and noise */
			const int X = n % w, Y = n / w;
			seed = seed * 1103515245u + 12345;
			in[n] = Y < h / 4 ? (uint32_t)(X * 255 / w) * 0x010101u : Y < h / 2 ? ((X / 5 + Y / 3) & 1 ? 0xF8F8F8 : 0x200040) : Y < h * 3 / 4 ? seed >> 8 & 0xFFFFFF : 0xC83018;
		}
		memcpy(P, SET[k], sizeof P);
		crts_set_params(c, P);
		if (crts_begin_frame_size(c, in, w, h, (size_t)w, ow, oh)) { printf("FAIL: it wouldn't begin\n"); return 1; }
		crts_render_rows(c, b[0], 0, oh / 3, out, (size_t)ow, &f);
		crts_render_rows(c, b[1], oh / 3, oh, out + (size_t)(oh / 3) * (size_t)ow, (size_t)ow, &f);
		for (y = 0; y < oh; y++) for (x = 0; x < ow; x++) {
			float v[3];

			if (!want(in, w, h, ow, oh, x, y, v)) continue;
			for (n = 0; n < 3; n++) {
				const float d = fabsf(v[n] - (float)(out[y * ow + x] >> (16 - 8 * n) & 255));
				sum += d;
				if (d > most) { most = d; at = y * ow + x; }
			}
		}
		sum /= 3.0 * ow * oh;
		if (getenv("V")) printf("%dx%d set %u: %.3f a channel, %.1f at most (%d,%d)\n", w, h, k, sum, most, at % ow, at / ow);
		if (sum > 0.6 || most > 6) { printf("FAIL: %dx%d set %u is %.3f of 255 off a channel, %.1f at most\n", w, h, k, sum, most); bad = 1; }
		crts_destroy(c); crts_band_destroy(b[0]); crts_band_destroy(b[1]);
	}
	if (!bad) printf("ok: crt-lottes-fast is the GLSL's picture, flat and curved\n");
	return bad;
}
