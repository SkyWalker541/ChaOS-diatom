/* lcd3x, Soft CRT, Bright CRT and Smooth were rewritten for speed on
 * 2026-12-31 (shaders/shade_v8.h). They draw what they drew: the first three
 * against their formulas in floating point, Smooth's pixels against MMPX with
 * nothing ruled out, which must be the same to the byte. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lcd3x.h"
#include "mmpx.h"
#include "tv.h"

void mmpx_line_all(const uint32_t *src, int w, int h, size_t pitch, int y, uint32_t *restrict top, uint32_t *restrict bottom);

static uint32_t in[640 * 480], out[1280 * 960];
static unsigned seed = 1;
static unsigned rnd(void) { seed = seed * 1103515245u + 12345; return seed >> 12; }
static float cl(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static int chan(uint32_t p, int k) { return (int)(p >> (16 - 8 * k) & 255); }

static void picture(int w, int h)
{
	int n;

	for (n = 0; n < w * h; n++) {
		const int X = n % w, Y = n / w;

		in[n] = Y < h / 4 ? (uint32_t)(X * 255 / w) * 0x010101u : Y < h / 2 ? ((X / 5 + Y / 3) & 1 ? 0xF8F8F8 : 0x200040) : Y < h * 3 / 4 ? rnd() & 0xFFFFFF : 0xC83018;
	}
}

static int bad;
static void judge(const char *what, int ow, int oh, const float *want, double mean, double top, double dark)
{
	double sum = 0, most = 0;
	int n, k, at = 0;

	for (n = 0; n < ow * oh; n++) for (k = 0; k < 3; k++) {
		const double d = fabs(want[n * 3 + k] - chan(out[n], k));

		sum += d;
		if (want[n * 3 + k] < 12 && d <= dark) continue;      /* near enough to black */
		if (d > most) { most = d; at = n; }
	}
	sum /= 3.0 * ow * oh;
	if (getenv("V")) printf("%s %dx%d: %.3f a channel, %.2f at most (%d,%d)\n", what, ow, oh, sum, most, at % ow, at / ow);
	if (sum > mean || most > top) { printf("FAIL: %s at %dx%d is %.3f of 255 off a channel, %.2f at most\n", what, ow, oh, sum, most); bad = 1; }
}

static float tap(double u, int n, double blur, int *i, int *j)
{
	double k = floor(u - 0.5), s = u - 0.5 - k;

	s = (s - 0.5) / (blur < 0.01 ? 0.01 : blur) + 0.5;
	*i = (int)k < 0 ? 0 : (int)k > n - 1 ? n - 1 : (int)k;
	*j = (int)k + 1 < 0 ? 0 : (int)k + 1 > n - 1 ? n - 1 : (int)k + 1;
	return (float)(s < 0 ? 0 : s > 1 ? 1 : s);
}

int main(void)
{
	static const int SIZE[][4] = { { 240, 160, 960, 640 }, { 160, 144, 853, 768 }, { 256, 224, 1003, 768 }, { 640, 480, 1024, 768 }, { 31, 17, 77, 41 } };
	static float want[1280 * 960 * 3];
	const pt_format f = { 16, 8, 0, 0xFF000000u };
	unsigned i, k, s;
	int x, y, n;

	for (i = 0; i < sizeof SIZE / sizeof *SIZE; i++) {
		const int w = SIZE[i][0], h = SIZE[i][1], ow = SIZE[i][2], oh = SIZE[i][3];

		picture(w, h);
		for (s = 0; s < 3; s++) {
			const float p[3][2] = { { 16, 4 }, { 1, 1 }, { 32, 12 } };
			lcd3x_ctx *c = lcd3x_create();

			lcd3x_set_params(c, p[s]);
			lcd3x_begin_frame_size(c, in, w, h, (size_t)w, ow, oh);
			lcd3x_render_rows(c, 0, oh, out, (size_t)ow, &f);
			for (y = 0; y < oh; y++) for (x = 0; x < ow; x++) for (k = 0; k < 3; k++) {
				const double ax = (x + 0.5) / ow * 2 * M_PI * w, ay = (y + 0.5) / oh * 2 * M_PI * h;
				const int v = chan(in[(int)((y + 0.5) * h / oh) * w + (int)((x + 0.5) * w / ow)], (int)k);

				want[(y * ow + x) * 3 + (int)k] = (float)(v * (p[s][0] + sin(ay)) / (p[s][0] + 1) * (p[s][1] + sin(ax + M_PI * (0.5 - 2.0 / 3 * k))) / (p[s][1] + 1));
			}
			judge("lcd3x", ow, oh, want, 0.27, 0.6, 0);
			lcd3x_destroy(c);
		}
		for (s = 0; s < 6; s++) {
			/* as they start, and each end of each setting */
			const int light = (int)s & 1;
			const sh_param *d = light ? tv_bright_params : tv_soft_params;
			float p[TV_NPARAMS];
			tv_ctx *c = tv_create(light);
			tv_band *b = tv_band_create();

			for (k = 0; k < TV_NPARAMS; k++) p[k] = s < 2 ? d[k].def : s < 4 ? d[k].min : d[k].max;
			tv_set_params(c, p);
			tv_begin(c, in, w, h, (size_t)w, ow, oh);
			tv_rows(c, b, 0, oh, out, (size_t)ow, &f);
			for (y = 0; y < oh; y++) {
				const double v = (y + 0.5) * h / oh, z = h > SH_FIELD_MAX ? v / 2 : v, e = fabs((z - floor(z)) * 2 - 1);
				const float dark = (float)(e * e * (3 - 2 * e)) * p[TV_LINES] * p[TV_BRIGHT], dim = 1 - p[TV_MASK];
				int y1, y2, x1, x2;
				const float fy = tap(v, h, 0.5, &y1, &y2);

				for (x = 0; x < ow; x++) {
					const float fx = tap((x + 0.5) * w / ow, w, p[TV_BLUR], &x1, &x2);
					float l[3], top = 0, g;

					for (k = 0; k < 3; k++) {
						float q[4] = { (float)chan(in[y1 * w + x1], (int)k) / 255, (float)chan(in[y1 * w + x2], (int)k) / 255, (float)chan(in[y2 * w + x1], (int)k) / 255, (float)chan(in[y2 * w + x2], (int)k) / 255 };

						if (light) for (n = 0; n < 4; n++) q[n] *= q[n];
						q[0] += (q[1] - q[0]) * fx; q[2] += (q[3] - q[2]) * fx;
						l[k] = q[0] + (q[2] - q[0]) * fy;
						top = fmaxf(top, l[k]);
					}
					g = p[TV_BRIGHT] - dark * (1 - p[TV_GLOW] * top);
					for (k = 0; k < 3; k++) {
						const float m = light ? (x % 3 == (int)k ? 1 : dim) : x & 1 ? dim : 1, o = cl(l[k] * g * m);

						want[(y * ow + x) * 3 + (int)k] = 255 * (light ? sqrtf(o) : o);
					}
				}
			}
			/* (a square in 16 bits is coarse next to black, where a step
			 * of it is a level or two no screen shows apart) */
			judge(light ? "Bright CRT" : "Soft CRT", ow, oh, want, 0.3, light ? 0.8 : 0.7, light ? 3.1 : 0);
			tv_destroy(c); tv_band_destroy(b);
		}
		/* few colors, so that patterns are everywhere, then many */
		for (s = 0; s < 12; s++) {
			static uint32_t a[4][1280];

			for (n = 0; n < w * h; n++) in[n] = s % 4 == 3 ? rnd() & 0xFFFFFF : (rnd() % (s % 4 + 2)) * 0x305070u;
			for (y = 0; y < h; y++) {
				mmpx_line(in, w, h, (size_t)w, y, a[0], a[1]);
				mmpx_line_all(in, w, h, (size_t)w, y, a[2], a[3]);
				if (memcmp(a[0], a[2], sizeof(uint32_t) * 2 * (size_t)w) || memcmp(a[1], a[3], sizeof(uint32_t) * 2 * (size_t)w)) {
					printf("FAIL: Smooth isn't MMPX's picture, %dx%d line %d\n", w, h, y); return 1;
				}
			}
		}
	}
	if (!bad) printf("ok: lcd3x, Soft CRT, Bright CRT and Smooth draw what they drew\n");
	return bad;
}
