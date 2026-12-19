/* ChaOS: check-ptpre. PT at Aspect and Stretch (shaders/cpu_shader.c,
 * cs_pt_pre): drawn as at Integer, at the largest whole scale under the
 * screen's size, then scaled bilinearly the last step, so its grid lines,
 * LCD Dot and drop shadow keep Integer's look (the maintainer, 2026-12-19:
 * drawn straight at 5.33x the lines were uneven). Checks, for several
 * sizes and looks:
 *   - the picture is Integer's own, scaled: against the Integer render and
 *     a scaling worked out here, independently, in floats;
 *   - drawn in bands, from four threads at once, it is the same picture as
 *     drawn whole (the bands share edge rows: none may differ, and none may
 *     race; build with -fsanitize=thread to see the second);
 *   - a whole-number scale is drawn as before, not scaled. */
#include "../shaders/cpu_shader.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CK(c, ...) do { if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static const pt_format FMT = { 16, 8, 0, 0xFF000000u };

static void frame(uint32_t *p, int w, int h, unsigned seed)
{
	int i;
	for (i = 0; i < w * h; i++) {
		seed = seed * 1103515245u + 12345u;
		/* blocks of colour, some white, some black: what PT reads */
		int x = i % w, y = i / w, b = ((x / 7) + (y / 5) * 3 + (int)(seed >> 28)) % 5;
		p[i] = b == 0 ? 0xFFFFFFu : b == 1 ? 0 : (seed >> 8) & 0xFFFFFFu;
	}
}

static void setp(cs_ctx *c, const char *const *kv, int n)
{
	float v[64];
	int i, k = cs_nparams(CS_PT);

	for (i = 0; i < k; i++) v[i] = cs_param_def(CS_PT, i);
	for (i = 0; i < n; i += 2) {
		int at = cs_param_index(CS_PT, kv[i]);
		if (at >= 0) v[at] = (float)atof(kv[i + 1]);
	}
	cs_set_params(c, v);
}

typedef struct { cs_ctx *c; cs_band *b; int y0, y1; uint32_t *out; int ow; } job;

static void *run(void *arg)
{
	job *j = arg;
	cs_render_rows(j->c, j->b, j->y0, j->y1, j->out + (size_t)j->y0 * j->ow, (size_t)j->ow, &FMT);
	return NULL;
}

static int ch(uint32_t p, int k) { return (int)((p >> (16 - 8 * k)) & 255u); }

static void one(int w, int h, int ow, int oh, const char *const *kv, int nkv, const char *what)
{
	cs_ctx *c = cs_create(CS_PT);
	uint32_t *src = malloc(sizeof *src * (size_t)w * h);
	int s = ow / w < oh / h ? ow / w : oh / h, pw = w * s, ph = h * s, x, y, k, worst = 0, n = 0, t;
	uint32_t *integer = malloc(sizeof *integer * (size_t)pw * ph);
	uint32_t *whole = malloc(sizeof *whole * (size_t)ow * oh);
	uint32_t *banded = malloc(sizeof *banded * (size_t)ow * oh);
	cs_band *b0 = cs_band_create(), *bs[4];
	pthread_t th[4];
	job jb[4];

	frame(src, w, h, 7);
	setp(c, kv, nkv);
	/* Integer's own picture */
	CK(!cs_begin_frame_size(c, src, w, h, (size_t)w, pw, ph, 5) &&
	   !cs_render_rows(c, b0, 0, ph, integer, (size_t)pw, &FMT), "%s: Integer drawn", what);
	/* the same frame at the screen's size, whole */
	CK(!cs_begin_frame_size(c, src, w, h, (size_t)w, ow, oh, 5) &&
	   !cs_render_rows(c, b0, 0, oh, whole, (size_t)ow, &FMT), "%s: drawn whole", what);
	/* and in four bands from four threads */
	CK(!cs_begin_frame_size(c, src, w, h, (size_t)w, ow, oh, 5), "%s: begun again", what);
	for (t = 0; t < 4; t++) {
		bs[t] = cs_band_create();
		jb[t] = (job){ c, bs[t], oh * t / 4, oh * (t + 1) / 4, banded, ow };
		pthread_create(&th[t], NULL, run, &jb[t]);
	}
	for (t = 0; t < 4; t++) pthread_join(th[t], NULL);
	CK(!memcmp(whole, banded, sizeof *whole * (size_t)ow * oh), "%s: four bands draw what one does", what);

	/* against Integer's picture scaled here, in floats */
	for (y = 0; y < oh; y++)
		for (x = 0; x < ow; x++) {
			float sx = ((float)x + 0.5f) * pw / ow - 0.5f, sy = ((float)y + 0.5f) * ph / oh - 0.5f;
			int x0, y0;
			float fx, fy;

			if (sx < 0) sx = 0;
			if (sy < 0) sy = 0;
			x0 = (int)sx; y0 = (int)sy;
			fx = sx - x0; fy = sy - y0;
			if (x0 >= pw - 1) { x0 = pw - 1; fx = 0; }
			if (y0 >= ph - 1) { y0 = ph - 1; fy = 0; }
			for (k = 0; k < 3; k++) {
				int x1 = x0 + 1 < pw ? x0 + 1 : x0, y1 = y0 + 1 < ph ? y0 + 1 : y0;
				float v = (ch(integer[y0 * pw + x0], k) * (1 - fx) + ch(integer[y0 * pw + x1], k) * fx) * (1 - fy) +
				          (ch(integer[y1 * pw + x0], k) * (1 - fx) + ch(integer[y1 * pw + x1], k) * fx) * fy;
				int d = abs((int)lroundf(v) - ch(whole[y * ow + x], k));
				if (d > worst) worst = d;
				if (d > 1) n++;
			}
		}
	CK(worst <= 1, "%s: %dx%d from Integer %dx, worst %d levels (%d channels over 1)", what, ow, oh, s, worst, n);
	printf("  ok?  %-34s %4dx%-4d from %dx: worst %d\n", what, ow, oh, s, worst);
	for (t = 0; t < 4; t++) cs_band_destroy(bs[t]);
	cs_band_destroy(b0);
	cs_destroy(c);
	free(src); free(integer); free(whole); free(banded);
}

int main(void)
{
	static const char *grid[] = { "PT_PIXEL_EFFECT", "1" };
	static const char *dot[] = { "PT_PIXEL_EFFECT", "2" };
	static const char *all[] = { "PT_PIXEL_EFFECT", "1", "PT_GLARE_AND_SHEEN", "1", "PT_SHADOW_DISTANCE", "2",
	                             "PT_DROP_SHADOW_OPACITY", "0.8", "PT_BEZEL_EDGE_SHADOW", "0.8" };
	static const char *dotall[] = { "PT_PIXEL_EFFECT", "2", "PT_GLARE_AND_SHEEN", "1", "PT_SHADOW_DISTANCE", "-3" };

	printf("check-ptpre\n");
	one(160, 144, 853, 768, grid, 2, "GBC at Aspect, grid");
	one(160, 144, 1024, 768, grid, 2, "GBC at Stretch, grid");
	one(160, 144, 853, 768, dot, 2, "GBC at Aspect, LCD Dot");
	one(240, 160, 1024, 683, all, 10, "GBA at Aspect, grid, glare, shadow");
	one(160, 144, 1024, 768, dotall, 6, "GB at Stretch, dot, glare, shadow");
	one(240, 160, 1024, 768, grid, 2, "GBA at Stretch, grid");
	/* drawn in bands from many threads, each frame on a fresh context
	 * beside one drawn whole, the light drifting and the sheen rippling,
	 * so the per-row tables the bands share are built during the banded
	 * draw itself (the separate review: the first check drew whole first,
	 * so every row was built already) */
	{
		static const char *drift[] = { "PT_PIXEL_EFFECT", "2", "PT_GLARE_AND_SHEEN", "1", "PT_LIGHT_DRIFT_SPEED", "4",
		                               "PT_SHEEN_RIPPLE", "1", "PT_SHADOW_DISTANCE", "2" };
		static const int sizes[][4] = { { 160, 144, 853, 768 }, { 240, 160, 1024, 768 }, { 240, 160, 1024, 683 },
		                                { 160, 144, 1024, 768 }, { 161, 145, 319, 300 } };
		unsigned seed = 12345;
		int k, f, t, nt, bad = 0;

		for (k = 0; k < 5; k++) {
			int w = sizes[k][0], h = sizes[k][1], ow = sizes[k][2], oh = sizes[k][3];
			cs_ctx *one = cs_create(CS_PT), *many = cs_create(CS_PT);
			uint32_t *src = malloc(sizeof *src * (size_t)w * h);
			uint32_t *a = malloc(sizeof *a * (size_t)ow * oh), *b = malloc(sizeof *b * (size_t)ow * oh);
			cs_band *b1 = cs_band_create(), *bs[16];
			pthread_t th[16];
			job jb[16];

			setp(one, drift, 10);
			setp(many, drift, 10);
			for (t = 0; t < 16; t++) bs[t] = cs_band_create();
			for (f = 0; f < 6; f++) {
				int cut[17];

				frame(src, w, h, (unsigned)f * 31u + 1u);
				cs_begin_frame_size(one, src, w, h, (size_t)w, ow, oh, (unsigned)f);
				cs_render_rows(one, b1, 0, oh, a, (size_t)ow, &FMT);
				cs_begin_frame_size(many, src, w, h, (size_t)w, ow, oh, (unsigned)f);
				seed = seed * 1103515245u + 12345u;
				nt = 2 + (int)((seed >> 16) % 15u);
				/* random cuts, some bands empty */
				cut[0] = 0;
				cut[nt] = oh;
				for (t = 1; t < nt; t++) {
					seed = seed * 1103515245u + 12345u;
					cut[t] = (int)((seed >> 8) % (unsigned)(oh + 1));
				}
				for (t = 1; t < nt; t++) {        /* sorted */
					int u, v = cut[t];
					for (u = t; u > 1 && cut[u - 1] > v; u--) cut[u] = cut[u - 1];
					cut[u] = v;
				}
				for (t = 0; t < nt; t++) {
					jb[t] = (job){ many, bs[t], cut[t], cut[t + 1], b, ow };
					pthread_create(&th[t], NULL, run, &jb[t]);
				}
				for (t = 0; t < nt; t++) pthread_join(th[t], NULL);
				if (memcmp(a, b, sizeof *a * (size_t)ow * oh)) bad++;
			}
			CK(!bad, "%dx%d to %dx%d: drifting light, %d of 6 frames differ banded", w, h, ow, oh, bad);
			for (t = 0; t < 16; t++) cs_band_destroy(bs[t]);
			cs_band_destroy(b1);
			cs_destroy(one); cs_destroy(many);
			free(src); free(a); free(b);
		}
		printf("  ok?  drifting light, ripple, random bands from up to 16 threads, fresh contexts\n");
	}
	/* a whole-number scale: as before, straight */
	{
		cs_ctx *c = cs_create(CS_PT);
		uint32_t *src = malloc(sizeof *src * 160 * 144), *a = malloc(sizeof *a * 800 * 720), *b = malloc(sizeof *b * 800 * 720);
		cs_band *bb = cs_band_create();

		frame(src, 160, 144, 3);
		setp(c, grid, 2);
		cs_begin_frame(c, src, 160, 144, 160, 5, 1);
		cs_render_rows(c, bb, 0, 720, a, 800, &FMT);
		cs_begin_frame_size(c, src, 160, 144, 160, 800, 720, 1);
		cs_render_rows(c, bb, 0, 720, b, 800, &FMT);
		CK(!memcmp(a, b, sizeof *a * 800 * 720), "5x by size is 5x by scale, not scaled");
		cs_band_destroy(bb); cs_destroy(c); free(src); free(a); free(b);
	}
	printf(fails ? "check-ptpre: %d FAILED\n" : "ok: PT away from Integer is Integer's picture, scaled\n", fails);
	return fails != 0;
}
