/* ChaOS: check-shaders. The CPU shaders but PT, through the interface the
 * game is drawn by (shaders/cpu_shader.h), and which a console may have
 * (src/shading.c). test/pt/othsweep.sh compares their pictures with the GLSL;
 * this needs no GL, and holds what a comparison of whole pictures can't:
 *
 *   - any split into bands, drawn by any band used before for anything, is
 *     the picture one band draws, and a row is never written past its end;
 *   - the next frame, in the same memory, isn't the last one's lines kept;
 *   - black is black, at every setting;
 *   - Sharp Pixels at a whole-number scale is the game's own pixels, and
 *     Smooth there has no color the game's picture hasn't;
 *   - an interlaced game has a scanline for two of its lines, not for each;
 *   - each console takes the styles for its screen, and no others.
 *
 * "threads" draws in three at once, for the thread checker; "hashes" prints
 * each picture's, for the ARM builds to be compared. */
#include "reflect.h"
#include "cpu_shader.h"
#include "shading.h"
#include "diatom_port.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;
#define CK(ok, ...) do { if (!(ok)) { printf("FAIL: " __VA_ARGS__); puts(""); fails++; } } while (0)

/* what shading.c asks of the rest */
static int got_kind;
static int got_n;
void diatom_port_shader(diatom_shader kind, const float *params, int nparams)
{
	(void)params;
	got_kind = (int)kind; got_n = nparams;
}
static char got_blend[32];
void diatom_options_set(const char *k, const char *v)
{
	if (!strcmp(k, "mgba_interframe_blending")) snprintf(got_blend, sizeof got_blend, "%s", v);
}

static void frame(uint32_t *p, int w, int h, unsigned seed)
{
	int x, y;
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			/* blocks, slopes and noise, so MMPX's rules are met */
			unsigned r = (unsigned)(x / 3 * 7 + y / 3 * 13 + (x + y) / 4 * 5) * 2654435761u + seed;
			r ^= r >> 13;
			if ((x / 16 + y / 16) & 1) { seed = seed * 1103515245u + 12345u; r = seed >> 8; }
			p[y * w + x] = r % 5 == 0 ? 0 : r % 5 == 1 ? 0xFFFFFFu : (r >> 3 & 0xFFFFFFu);
		}
}

static const pt_format FMT[] = { { 16, 8, 0, 0 }, { 0, 8, 16, 0xFF000000u } };

static cs_ctx *make(int kind)
{
	cs_ctx *c = cs_create(kind);
	float v[64];
	int i;
	for (i = 0; i < cs_nparams(kind); i++) v[i] = cs_param_def(kind, i);
	cs_set_params(c, v);
	return c;
}

typedef struct { cs_ctx *c; cs_band *b; int y0, y1; uint32_t *out; int ow; } job;
static void *run(void *a)
{
	job *j = a;
	cs_render_rows(j->c, j->b, j->y0, j->y1, j->out + (size_t)j->y0 * j->ow, (size_t)j->ow, &FMT[0]);
	return NULL;
}

static bool dot_ok(int kind, int w, int h, int ow, int oh) { return kind != CS_DOT || (ow >= w && oh >= h); }

int main(int argc, char **argv)
{
	static const int size[][4] = {
		{ 160, 144, 853, 768 }, { 160, 144, 800, 720 }, { 240, 160, 1024, 683 }, { 240, 160, 1024, 768 },
		{ 160, 152, 1024, 768 }, { 256, 224, 1024, 768 }, { 256, 240, 878, 768 }, { 320, 224, 960, 672 },
		{ 256, 224, 768, 672 }, { 512, 448, 1024, 768 }, { 640, 480, 1024, 768 }, { 640, 512, 1024, 768 },
		{ 1024, 512, 1024, 768 }, { 1280, 1024, 1024, 768 }, { 368, 480, 1021, 767 }, { 1, 1, 5, 3 }, { 2, 3, 7, 5 },
		{ 5, 4, 11, 9 }, { 3, 2, 2, 1 },
	};
	const char *mode = argc > 1 ? argv[1] : "";
	cs_band *used[3] = { cs_band_create(), cs_band_create(), cs_band_create() };
	unsigned k, f;
	int kind, i, y;

	for (kind = CS_CRT; kind < CS_KINDS; kind++)
		for (k = 0; k < sizeof size / sizeof size[0]; k++) {
			const int w = size[k][0], h = size[k][1], ow = size[k][2], oh = size[k][3];
			const size_t n = (size_t)ow * oh, pitch = (size_t)ow + 3;
			uint32_t *src, *one, *two;
			cs_ctx *c;

			if (kind == CS_LCD || kind == CS_SCAN || !dot_ok(kind, w, h, ow, oh)) continue;
			if (!strcmp(mode, "hashes") && kind != CS_SHARP && kind != CS_SMOOTH && kind != CS_DOT) continue;
			if (*mode && n > 600000) { if (!strcmp(mode, "threads")) continue; }
			src = malloc((size_t)w * h * 4); one = malloc(n * 4); two = malloc(pitch * (size_t)oh * 4);
			c = make(kind);
			frame(src, w, h, k + 1);
			if (!strcmp(mode, "threads")) {
				pthread_t t[3];
				job j[3];
				cs_begin_frame_size(c, src, w, h, (size_t)w, ow, oh, 0);
				for (i = 0; i < 3; i++) {
					j[i] = (job){ c, used[i], oh * i / 3, oh * (i + 1) / 3, one, ow };
					pthread_create(&t[i], NULL, run, &j[i]);
				}
				for (i = 0; i < 3; i++) pthread_join(t[i], NULL);
				goto next;
			}
			for (f = 0; f < 2; f++) {
				cs_band *b = cs_band_create();
				/* the second time another picture, in the same place */
				if (f) frame(src, w, h, k + 99);
				CK(!cs_begin_frame_size(c, src, w, h, (size_t)w, ow, oh, 0) &&
				   !cs_render_rows(c, b, 0, oh, one, (size_t)ow, &FMT[f]),
				   "%s doesn't draw %dx%d at %dx%d", cs_name(kind), w, h, ow, oh);
				cs_band_destroy(b);
				if (*mode) {
					uint64_t x = 1469598103934665603ull;
					for (i = 0; i < (int)n; i++) x = (x ^ one[i]) * 1099511628211ull;
					printf("%s %dx%d to %dx%d %u: %016llx\n", cs_name(kind), w, h, ow, oh, f, (unsigned long long)x);
					continue;
				}
				memset(two, 0x5A, pitch * (size_t)oh * 4);
				{
					int cut[4] = { 0, oh / 3 + 1 < oh ? oh / 3 + 1 : oh, oh * 2 / 3, oh };
					if (cut[2] < cut[1]) cut[2] = cut[1];
					for (i = 2; i >= 0; i--)
						if (cut[i + 1] > cut[i])
							cs_render_rows(c, used[(i + kind) % 3], cut[i], cut[i + 1], two + (size_t)cut[i] * pitch, pitch, &FMT[f]);
				}
				for (y = 0; y < oh; y++) {
					if (memcmp(two + (size_t)y * pitch, one + (size_t)y * ow, (size_t)ow * 4)) {
						CK(0, "%s, %dx%d at %dx%d: row %d isn't the same in three bands", cs_name(kind), w, h, ow, oh, y);
						break;
					}
					if (two[(size_t)y * pitch + ow] != 0x5A5A5A5Au) { CK(0, "%s wrote past a row", cs_name(kind)); break; }
				}
			}
next:
			cs_destroy(c);
			free(src); free(one); free(two);
		}
	if (!strcmp(mode, "hashes")) return 0;
	if (!strcmp(mode, "threads")) { puts("ok: no race between a shader's bands"); return 0; }

	/* black, at every setting's least and most, and white never past the end */
	for (kind = CS_SOFT; kind < CS_KINDS; kind++) {
		static uint32_t in[24 * 24], out[96 * 96];
		int p, s;

		if (kind == CS_REFLECT) continue;      /* ink isn't black: its own check is below */
		for (p = -1; p < cs_nparams(kind); p++)
			for (s = 0; s < 2; s++) {
				cs_ctx *c = cs_create(kind);
				float v[64];
				for (i = 0; i < cs_nparams(kind); i++) v[i] = cs_param_def(kind, i);
				if (p >= 0) v[p] = s ? 5.0f : 0.0f;
				cs_set_params(c, v);
				cs_begin_frame_size(c, in, 24, 24, 24, 96, 96, 0);
				memset(out, 1, sizeof out);
				cs_render_rows(c, used[0], 0, 96, out, 96, &FMT[0]);
				for (i = 0; i < 96 * 96; i++)
					if (out[i]) { CK(0, "%s draws black as %06x with %s %d", cs_name(kind), out[i], p < 0 ? "nothing" : cs_param_name(kind, p), s * 5); break; }
				cs_destroy(c);
			}
	}

	/* the game's own pixels, and only its colors */
	{
		static uint32_t in[40 * 30], out[160 * 120];
		cs_ctx *a = make(CS_SHARP), *m = make(CS_SMOOTH);
		int bad = 0, moved = 0;

		frame(in, 40, 30, 7);
		cs_begin_frame_size(a, in, 40, 30, 40, 160, 120, 0);
		cs_render_rows(a, used[0], 0, 120, out, 160, &FMT[0]);
		for (y = 0; y < 120; y++) for (i = 0; i < 160; i++) bad += out[y * 160 + i] != in[y / 4 * 40 + i / 4];
		CK(!bad, "Sharp Pixels at 4x isn't the game's pixels (%d)", bad);
		/* a ball, whose edge is all corners and slopes */
		for (y = 0; y < 30; y++) for (i = 0; i < 40; i++) in[y * 40 + i] = (i - 20) * (i - 20) + (y - 15) * (y - 15) < 150 ? 0xE04030 : 0x102040;
		cs_begin_frame_size(m, in, 40, 30, 40, 160, 120, 0);
		cs_render_rows(m, used[0], 0, 120, out, 160, &FMT[0]);
		for (bad = 0, y = 0; y < 120; y++)
			for (i = 0; i < 160; i++) {
				uint32_t q = out[y * 160 + i];
				int dx, dy, near = 0, X = i / 4, Y = y / 4;
				for (dy = -1; dy <= 1; dy++)
					for (dx = -1; dx <= 1; dx++)
						if (X + dx >= 0 && X + dx < 40 && Y + dy >= 0 && Y + dy < 30) near |= in[(Y + dy) * 40 + X + dx] == q;
				bad += !near;
				moved += q != in[Y * 40 + X];
			}
		CK(!bad, "Smooth drew %d pixels no neighbour has", bad);
		CK(moved > 40, "Smooth smoothed nothing (%d)", moved);
		cs_destroy(a); cs_destroy(m);
	}

	/* dark bands down a grey screen: one a line at 224, one for two at 448 */
	for (kind = CS_SOFT; kind <= CS_BRIGHT; kind++)
		for (i = 224; i <= 448; i += 224) {
			static uint32_t in[8 * 448], out[8 * 1344];
			cs_ctx *c = make(kind);
			int dips = 0;

			for (y = 0; y < 8 * 448; y++) in[y] = 0x606060;
			cs_begin_frame_size(c, in, 8, i, 8, 8, 1344, 0);
			cs_render_rows(c, used[0], 0, 1344, out, 8, &FMT[0]);
			for (y = 1; y < 1343; y++) {
				int up = y - 1, dn = y + 1;
				while (dn < 1343 && out[dn * 8] == out[y * 8]) dn++;
				dips += out[y * 8] < out[up * 8] && out[y * 8] < out[dn * 8];
			}
			CK(dips >= 222 && dips <= 225, "%s has %d scanlines for %d lines", cs_name(kind), dips, i);
			cs_destroy(c);
		}

	/* Reflective LCD is Electrical_Ride7461's six screens as they meant them (the
	 * maintainer, 2026-12-31): each color below, plain and with a black block's
	 * shadow on it (the game pixel left of the block), is as their own shaders
	 * draw it, measured from pictures they drew at the size they are made for */
	{
		static const uint32_t COL[6] = { 0xFFFFFF, 0xA8A8A8, 0x505050, 0x000000, 0xE02828, 0x80C8F8 };
		static const uint32_t SEEN[REFLECT_SCREENS][6][2] = {
			{ {0x838608,0x626608}, {0x58783B,0x4E6D3B}, {0x365C47,0x355A47}, {0x2A4839,0x2A4839} },
			{ {0x919674,0x6E7258}, {0x6D725C,0x5E6451}, {0x4D5345,0x4A4F43}, {0x32362E,0x32362E} },
			{ {0x00B37F,0x008961}, {0x009A70,0x008963}, {0x007E5D,0x007A5A}, {0x005942,0x005942} },
			{ {0xBDBED0,0xA3A4B3}, {0x7F808E,0x767784}, {0x474753,0x454551}, {0x14151F,0x14151F} },
			{ {0xCDCCC9,0x8B8A88}, {0xAEAEAB,0x8F8F8C}, {0x71716E,0x6B6B69}, {0x171717,0x171717}, {0xBF525B,0xB44D56}, {0x96BDC1,0x779598} },
			{ {0xBABAB7,0x80807E}, {0x82827F,0x767674}, {0x363536,0x353434}, {0x141314,0x141314}, {0x9D313D,0x952F3B}, {0x59A2B6,0x4E8A9A} },
		};
		static uint32_t in[240 * 160], a[960 * 720];
		int j, n, x, ch;

		for (i = 0; i < REFLECT_SCREENS; i++) for (j = 0; j < (i < REFLECT_LIME ? 4 : 6); j++) {
			const int w = i == REFLECT_RAINBOW ? 240 : 160, h = i == REFLECT_RAINBOW ? 160 : 144, s = i == REFLECT_RAINBOW ? 4 : 5;
			float v[REFLECT_NPARAMS];
			cs_ctx *c = make(CS_REFLECT);

			for (n = 0; n < REFLECT_NPARAMS; n++) v[n] = reflect_params[n].def;
			v[REFLECT_SCREEN] = (float)i;
			cs_set_params(c, v);
			for (y = 0; y < h; y++) for (x = 0; x < w; x++) in[y * w + x] = y >= 60 && x >= 80 ? 0 : COL[j];
			CK(!cs_begin_frame_size(c, in, w, h, (size_t)w, w * s, h * s, 0), "Reflective LCD wouldn't begin");
			cs_render_rows(c, used[0], 0, h * s, a, (size_t)(w * s), &FMT[0]);
			for (n = 0; n < 2; n++) for (ch = 0; ch < 3; ch++) {
				const int x0 = (n ? 79 : 24) * s, x1 = (n ? 80 : 40) * s, t = (n ? 100 : 24) * s, u = (n ? 116 : 40) * s;
				const int want = (int)(SEEN[i][j][n] >> (16 - 8 * ch) & 255);
				long sum = 0;
				int got;

				for (y = t; y < u; y++) for (x = x0; x < x1; x++) sum += a[y * w * s + x] >> (16 - 8 * ch) & 255;
				got = (int)((sum + (long)(u - t) * (x1 - x0) / 2) / ((long)(u - t) * (x1 - x0)));
				CK(abs(got - want) <= 3, "screen %d, %06X%s: channel %d is %d, theirs %d", i, COL[j], n ? " in shadow" : "", ch, got, want);
			}
			cs_destroy(c);
		}
		/* and its shadow lands the way Shadow Direction says: one black
		 * pixel on white, and the darkest of the four beside its corners */
		for (i = 0; i < REFLECT_SCREENS; i++) for (j = 0; j < 4; j++) {
			float v[REFLECT_NPARAMS];
			cs_ctx *c = make(CS_REFLECT);
			long sum[4] = { 0 };

			for (n = 0; n < REFLECT_NPARAMS; n++) v[n] = reflect_params[n].def;
			CK(v[REFLECT_DIRECTION] == 3, "the shadow doesn't start down and to the left");
			v[REFLECT_SCREEN] = (float)i; v[REFLECT_DIRECTION] = (float)j; v[REFLECT_SPARKLE] = 0;
			cs_set_params(c, v);
			for (y = 0; y < 64; y++) for (x = 0; x < 64; x++) in[y * 64 + x] = (x / 3 == 10 && y / 3 == 10) ? 0 : 0xFFFFFF;
			CK(!cs_begin_frame_size(c, in, 64, 64, 64, 320, 320, 0), "Reflective LCD wouldn't begin");
			cs_render_rows(c, used[0], 0, 320, a, 320, &FMT[0]);
			/* up right, up left, down right, down left, as the launcher names them */
			for (n = 0; n < 4; n++) {
				const int x0 = (n & 1 ? 29 : 33) * 5, y0 = (n & 2 ? 33 : 29) * 5;

				for (y = y0; y < y0 + 5; y++) for (x = x0; x < x0 + 5; x++) sum[n] += a[y * 320 + x] >> 8 & 255;
			}
			for (n = 0; n < 4; n++) CK(n == j || sum[n] > sum[j], "screen %d: a shadow set to fall way %d fell way %d", i, j, n);
			cs_destroy(c);
		}
	}

	/* settings no launcher writes, by hand or cut short: every kind still
	 * draws, in bands, and the same as with the nearest it allows */
	{
		static const float WILD[] = { -1e9f, -3, -0.05f, -0.04f, 0, 0.5f, 1e9f };
		static uint32_t in[67 * 41], a[203 * 131], b2[203 * 131];
		const float nan = 0.0f / (float)strtod("0", NULL);
		int k, p, w;

		for (i = 0; i < 67 * 41; i++) in[i] = (uint32_t)i * 2654435761u >> 8;
		for (k = CS_NONE + 1; k < CS_KINDS; k++) for (p = 0; p < cs_nparams(k); p++) for (w = 0; w <= (int)(sizeof WILD / sizeof *WILD); w++) {
			cs_ctx *c = make(k);
			float v[64];

			for (i = 0; i < cs_nparams(k); i++) v[i] = cs_param_def(k, i);
			v[p] = w < (int)(sizeof WILD / sizeof *WILD) ? WILD[w] : nan;
			if (k == CS_PT) { cs_destroy(c); break; }   /* (its ranges are the launcher's alone, and nothing in it divides by one) */
			cs_set_params(c, v);
			CK(!cs_begin_frame_size(c, in, 67, 41, 67, 203, 131, 0), "%s with its setting %d at %g wouldn't begin", cs_name(k), p, v[p]);
			CK(!cs_render_rows(c, used[0], 0, 131, a, 203, &FMT[0]), "%s with its setting %d at %g wouldn't draw", cs_name(k), p, v[p]);
			CK(!cs_render_rows(c, used[0], 0, 50, b2, 203, &FMT[0]) && !cs_render_rows(c, used[1], 50, 131, b2 + 50 * 203, 203, &FMT[0]) &&
			   !memcmp(a, b2, sizeof a), "%s with its setting %d at %g isn't the same in bands", cs_name(k), p, v[p]);
			for (i = 0; i < 203 * 131; i++) CK(!(a[i] >> 24), "%s with its setting %d at %g spilled out of its channels", cs_name(k), p, v[p]);
			cs_destroy(c);
		}
	}

	/* each console's styles */
	{
		static const char *const TVS[] = { "nes", "sms", "md", "pce", "sfc", "ps" };
		static const char *const PTS[] = { "gb", "gbc", "gba" }, *const LCDS[] = { "gg", "ngp", "ngpc" };
		static const struct { const char *style; int kind, tv, lcd; } ST[] = {
			{ "scanlines", CS_SCAN, 1, 0 }, 			{ "smooth", CS_SMOOTH, 1, 0 }, { "lcd3x", CS_LCD, 0, 1 }, { "lcdgrid", CS_GRID, 0, 1 }, { "softcrt", CS_SOFT, 1, 0 }, { "brightcrt", CS_BRIGHT, 1, 0 },
			
			{ "dot", CS_DOT, 0, 1 }, { "reflective", CS_REFLECT, 0, 1 }, { "sharp", CS_SHARP, 1, 1 }, { "crt", 0, 0, 0 }, { "pt", 0, 0, 0 },
			{ "nonsense", 0, 0, 0 },
		};
		char path[] = "/tmp/shaders_testXXXXXX";
		int fd = mkstemp(path);
		unsigned s, t;

		/* shading.c says what it does on stdout: not here */
		int keep = dup(1);
		FILE *null = fopen("/dev/null", "w");

		fflush(stdout);
		for (t = 0; t < 12; t++) {
			const char *con = t < 6 ? TVS[t] : t < 9 ? PTS[t - 6] : LCDS[t - 9];
			int own = t < 6 ? CS_CRT : t < 9 ? CS_PT : CS_LCD;
			for (s = 0; s < sizeof ST / sizeof ST[0]; s++) {
				int want = (t < 6 ? ST[s].tv : ST[s].lcd) ? ST[s].kind : own;
				FILE *o = fopen(path, "w");
				fprintf(o, "console = %s\nenabled = 1\nstyle = %s\n", con, ST[s].style);
				fclose(o);
				got_kind = -1;
				dup2(fileno(null), 1);
				diatom_shading_set_file(path);
				diatom_shading_start("x_libretro.so", "game.bin", 256);
				/* a row pressed in a game: the launcher sends the console's own
				 * blending, then the file; Reflective LCD's ghosting stays */
				if (want == CS_REFLECT && t < 9) {
					snprintf(got_blend, sizeof got_blend, "OFF");
					diatom_shading_set_file(path);
				}
				fflush(stdout);
				dup2(keep, 1);
				if (want == CS_REFLECT && t < 9 && strcmp(got_blend, "lcd_ghosting")) {
					printf("FAIL: %s: a setting changed in a game leaves the blending %s\n", con, got_blend);
					fails++;
				}
				if (got_kind != want || got_n != cs_nparams(want)) {
					printf("FAIL: %s with style %s draws %d, not %d\n", con, ST[s].style, got_kind, want);
					fails++;
				}
			}
		}
		fclose(null);
		close(keep);
		if (fd >= 0) { close(fd); remove(path); }
	}
	for (i = 0; i < 3; i++) cs_band_destroy(used[i]);
	if (!fails) puts("ok: every shader, in bands, at 19 sizes; black is black; each console's styles");
	return fails != 0;
}
