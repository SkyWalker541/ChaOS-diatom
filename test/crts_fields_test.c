/* SPDX-License-Identifier: GPL-3.0-or-later */
/* crt-lottes-fast (shaders/crt/crts.c) on an interlaced frame, offline.
 *
 * What broke: a PlayStation game at 640x512 - its interlaced mode, two
 * fields on alternate lines - flashed under crt-lottes-fast on the
 * maintainer's Brick Pro (Colin McRae Rally 2.0, 2026-12-09): each line was
 * drawn as its own scanline, and the fields beat against them. Now a frame
 * taller than 300 lines takes each pair of lines as one scanline, mixed.
 *
 * Checked here: the same picture with its fields the other way round (the
 * next frame of an interlaced game) draws the same; a frame of 240 lines is
 * still drawn line for line, so the change reaches only interlaced frames;
 * and an odd height draws. */
#include "../shaders/crt/crts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, m) do { if (!(c)) { fprintf(stderr, "crts_fields_test: %s\n", m); fails++; } } while (0)

static const pt_format FMT = { 16, 8, 0, 0 };

/* w x h, its lines alternating white and black, white first or black */
static uint32_t *striped(int w, int h, int white_first)
{
	uint32_t *f = malloc((size_t)w * h * sizeof *f);
	int y, x;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			f[(size_t)y * w + x] = ((y & 1) == !white_first) ? 0xffffff : 0x000000;
	return f;
}

static uint32_t *draw(crts_ctx *c, crts_band *b, const uint32_t *src, int w, int h, int ow, int oh)
{
	uint32_t *out = calloc((size_t)ow * oh, sizeof *out);

	if (!out || crts_begin_frame_size(c, src, w, h, (size_t)w, ow, oh) ||
	    crts_render_rows(c, b, 0, oh, out, (size_t)ow, &FMT)) {
		free(out);
		return NULL;
	}
	return out;
}

static int max_diff(const uint32_t *a, const uint32_t *b, size_t n)
{
	int worst = 0;
	size_t i;
	int s;

	for (i = 0; i < n; i++)
		for (s = 0; s < 24; s += 8) {
			int d = (int)((a[i] >> s) & 0xff) - (int)((b[i] >> s) & 0xff);
			if (d < 0) d = -d;
			if (d > worst) worst = d;
		}
	return worst;
}

int main(void)
{
	float p[CRTS_NPARAMS];
	crts_ctx *c = crts_create();
	crts_band *b = crts_band_create();
	const int W = 64, OW = 128, OH = 768;
	int i;

	if (!c || !b) { fprintf(stderr, "crts_fields_test: no memory\n"); return 1; }
	for (i = 0; i < CRTS_NPARAMS; i++) p[i] = crts_params[i].def;
	p[CRTS_CURVATURE] = 0.0f;   /* flat, as ChaOS draws it */
	crts_set_params(c, p);

	/* 512 lines, the two fields swapped between frames */
	{
		uint32_t *a = striped(W, 512, 1), *z = striped(W, 512, 0);
		uint32_t *oa = draw(c, b, a, W, 512, OW, OH), *oz = draw(c, b, z, W, 512, OW, OH);

		CHECK(oa && oz, "an interlaced frame didn't draw");
		if (oa && oz)
			CHECK(max_diff(oa, oz, (size_t)OW * OH) <= 1,
			      "an interlaced frame and the next, its fields swapped, draw differently (it flashes)");
		free(a); free(z); free(oa); free(oz);
	}
	/* the edges too: a height the scanlines don't divide into (720) and the
	 * thinnest setting give the padding above and below a weight, and with
	 * it built from one line of the frame alone the top and bottom rows
	 * still flashed (the separate review, 2026-12-10) */
	{
		uint32_t *a = striped(W, 512, 1), *z = striped(W, 512, 0);
		uint32_t *oa, *oz;
		float q[CRTS_NPARAMS];

		memcpy(q, p, sizeof q);
		q[CRTS_SCANLINE_THINNESS] = 0.0f;
		crts_set_params(c, q);
		oa = draw(c, b, a, W, 512, OW, 720);
		oz = draw(c, b, z, W, 512, OW, 720);
		CHECK(oa && oz, "an interlaced frame didn't draw at 720");
		if (oa && oz)
			CHECK(max_diff(oa, oz, (size_t)OW * 720) <= 1,
			      "at 720 lines, thinnest, the top or bottom rows flash");
		crts_set_params(c, p);
		free(a); free(z); free(oa); free(oz);
	}
	/* 240 lines: still line for line, so swapping its lines changes the picture */
	{
		uint32_t *a = striped(W, 240, 1), *z = striped(W, 240, 0);
		uint32_t *oa = draw(c, b, a, W, 240, OW, OH), *oz = draw(c, b, z, W, 240, OW, OH);

		CHECK(oa && oz, "a 240-line frame didn't draw");
		if (oa && oz)
			CHECK(max_diff(oa, oz, (size_t)OW * OH) > 64,
			      "a 240-line frame isn't drawn line for line any more");
		free(a); free(z); free(oa); free(oz);
	}
	/* an odd height, over the line */
	{
		uint32_t *a = striped(W, 479, 1), *oa = draw(c, b, a, W, 479, OW, OH);

		CHECK(oa != NULL, "a 479-line frame didn't draw");
		free(a); free(oa);
	}
	crts_band_destroy(b);
	crts_destroy(c);
	if (fails) return 1;
	printf("ok: crt-lottes-fast draws an interlaced frame steady, and the rest as before\n");
	return 0;
}
