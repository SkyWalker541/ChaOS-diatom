/* The CPU shaders, one interface (ChaOS). See cpu_shader.h. */
#include "cpu_shader.h"
#include "crts.h"
#include "lcd3x.h"
#include "scanlines.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* ChaOS: PT AWAY FROM A WHOLE-NUMBER SCALE (Aspect, Stretch; the maintainer,
 * 2026-12-19). PT is drawn exactly as at Integer, at the largest whole scale
 * that fits (`pre`: pw x ph), and that picture is scaled the last step to the
 * screen's ow x oh, bilinearly. So its grid lines, LCD Dot and drop shadow
 * are Integer's, the same width everywhere, only softened a little by the
 * last step; drawn straight at a scale like 5.33 they came out uneven, a
 * game pixel 5 screen pixels wide beside one 6 wide. Each band draws the
 * rows of the Integer picture it needs into its own scratch rows, a chunk
 * at a time (a row or two either side shared with the next band, drawn by
 * each under one lock, one after the other), then scales them into its
 * own rows of the screen. The tables are made once a size. */
typedef struct { int i; unsigned f; } cs_tap;   /* first source sample, and the next's weight, 0..256 */

struct cs_ctx {
	int kind;
	pt_ctx    *pt;
	crts_ctx  *crt;
	lcd3x_ctx *lcd;
	scan_ctx  *scan;
	/* PT scaled from Integer: 0 when drawn straight (a whole-number scale) */
	int     pre, pw, ph, ow, oh, w, h;
	cs_tap *tx, *ty;
};

/* Each thread's own state, made for the kind it is first asked to draw */
struct cs_band {
	pt_band   *pt;
	crts_band *crt;
	uint32_t  *scratch;      /* PT's Integer rows this band scales from */
	size_t     scratch_n;
	uint32_t  *line;         /* two of them blended, one screen row's worth */
	size_t     line_n;
};

/* where output pixel i of n takes its two samples from, among m */
static void cs_taps(cs_tap *t, int n, int m)
{
	int i;

	for (i = 0; i < n; i++) {
		float s = ((float)i + 0.5f) * (float)m / (float)n - 0.5f;
		int k = (int)(s < 0.0f ? -1.0f : s);       /* floor, s >= -0.5 */
		float f;

		if (s < 0.0f) { k = 0; f = 0.0f; }
		else f = s - (float)k;
		if (k >= m - 1) { k = m - 1; f = 0.0f; }
		t[i].i = k;
		t[i].f = (unsigned)(f * 256.0f + 0.5f);
		if (t[i].f > 256u) t[i].f = 256u;
	}
}

/* PT's frame begun at the largest whole scale under ow x oh, and the taps
 * from it to ow x oh; 0 if that isn't wanted (a whole-number scale already,
 * or one under 1) */
static int cs_pt_pre(cs_ctx *c, const uint32_t *src, int w, int h, size_t pitch,
                     int ow, int oh, unsigned frame, int *done)
{
	int sx = ow / w, sy = oh / h, s = sx < sy ? sx : sy;

	*done = 0;
	if (s < 1 || (ow == w * s && oh == h * s)) { c->pre = 0; return 0; }
	if (c->pre != s || c->ow != ow || c->oh != oh || c->w != w || c->h != h) {
		free(c->tx); free(c->ty);
		c->tx = malloc(sizeof *c->tx * (size_t)ow);
		c->ty = malloc(sizeof *c->ty * (size_t)oh);
		if (!c->tx || !c->ty) { free(c->tx); free(c->ty); c->tx = c->ty = NULL; c->pre = 0; return 0; }
		c->pre = s; c->pw = w * s; c->ph = h * s; c->ow = ow; c->oh = oh; c->w = w; c->h = h;
		cs_taps(c->tx, ow, c->pw);
		cs_taps(c->ty, oh, c->ph);
	}
	*done = 1;
	return pt_begin_frame(c->pt, src, w, h, pitch, s, frame);
}

/* rows y0..y1 of the screen, scaled from PT's Integer picture */
static int cs_pt_scaled_chunk(const cs_ctx *c, cs_band *b, int y0, int y1,
                              uint32_t *rows, size_t pitch, const pt_format *fmt,
                              bool head, bool tail)
{
	static const pt_format mid = { 16, 8, 0, 0 };
	int r0, r1, n, x, y;
	size_t need;

	if (y0 < 0) y0 = 0;
	if (y1 > c->oh) y1 = c->oh;
	if (y0 >= y1) return 0;
	r0 = c->ty[y0].i;
	r1 = c->ty[y1 - 1].i + 2;
	if (r1 > c->ph) r1 = c->ph;
	n = r1 - r0;
	need = (size_t)n * (size_t)c->pw;
	if (need > b->scratch_n) {
		uint32_t *more = realloc(b->scratch, sizeof *more * need);

		if (!more) return -1;
		b->scratch = more;
		b->scratch_n = need;
	}
	/* A band's first and last two Integer rows may be the next band's too:
	 * drawn under one lock, so no row's tables (the glare's, built per row
	 * as the light moves) are written by two threads at the same time;
	 * the rows between, and those a chunk shares with the next chunk of
	 * the same band, are this thread's alone */
	{
		static pthread_mutex_t edge = PTHREAD_MUTEX_INITIALIZER;
		int a0 = !head ? r0 : r0 + 2 < r1 ? r0 + 2 : r1;
		int a1 = !tail ? r1 : r1 - 2 > a0 ? r1 - 2 : a0;
		const size_t pw = (size_t)c->pw;
		int bad = 0;

		if (a0 > r0) {
			pthread_mutex_lock(&edge);
			bad |= pt_render_rows(c->pt, b->pt, r0, a0, b->scratch, pw, &mid);
			pthread_mutex_unlock(&edge);
		}
		if (a1 > a0) bad |= pt_render_rows(c->pt, b->pt, a0, a1, b->scratch + (size_t)(a0 - r0) * pw, pw, &mid);
		if (r1 > a1) {
			pthread_mutex_lock(&edge);
			bad |= pt_render_rows(c->pt, b->pt, a1, r1, b->scratch + (size_t)(a1 - r0) * pw, pw, &mid);
			pthread_mutex_unlock(&edge);
		}
		if (bad) return -1;
	}
	/* the two Integer rows blended once a row, then across: red and blue
	 * side by side in one word, green in another, each in 8-bit steps */
	need = (size_t)c->pw;
	if (need > b->line_n) {
		uint32_t *more = realloc(b->line, sizeof *more * need);

		if (!more) return -1;
		b->line = more;
		b->line_n = need;
	}
	for (y = y0; y < y1; y++) {
		const uint32_t *a = b->scratch + (size_t)(c->ty[y].i - r0) * c->pw, *l = a;
		unsigned fy = c->ty[y].f, gy = 256u - fy;
		uint32_t *o = rows + (size_t)(y - y0) * pitch;
		const int plain = fmt->r_shift == 16 && fmt->g_shift == 8 && fmt->b_shift == 0;

		if (fy && c->ty[y].i + 1 < r1) {
			const uint32_t *d = a + c->pw;

			for (x = 0; x < c->pw; x++) {
				uint32_t p = a[x], q = d[x];

				b->line[x] = ((((p & 0xFF00FFu) * gy + (q & 0xFF00FFu) * fy + 0x800080u) >> 8) & 0xFF00FFu) |
				             ((((p & 0x00FF00u) * gy + (q & 0x00FF00u) * fy + 0x008000u) >> 8) & 0x00FF00u);
			}
			l = b->line;
		}
		for (x = 0; x < c->ow; x++) {
			const cs_tap *t = &c->tx[x];
			uint32_t p = l[t->i], q = l[t->i + 1 < c->pw ? t->i + 1 : t->i], v;
			unsigned fx = t->f, gx = 256u - fx;

			v = ((((p & 0xFF00FFu) * gx + (q & 0xFF00FFu) * fx + 0x800080u) >> 8) & 0xFF00FFu) |
			    ((((p & 0x00FF00u) * gx + (q & 0x00FF00u) * fx + 0x008000u) >> 8) & 0x00FF00u);
			o[x] = plain ? (v | fmt->opaque)
			             : (((v >> 16) & 255u) << fmt->r_shift | ((v >> 8) & 255u) << fmt->g_shift |
			                (v & 255u) << fmt->b_shift | fmt->opaque);
		}
	}
	return 0;
}

/* rows y0..y1 of the screen, scaled from PT's Integer picture, CS_CHUNK
 * screen rows at a time: the Integer rows a chunk needs stay in the cache
 * (about 120 KB for a GBA at Stretch) rather than a band's whole share,
 * 0.8 MB, going out to memory and back (the separate review). A chunk
 * draws the Integer row or two it shares with the next once more, on the
 * same thread: about 6% more of PT's drawing. */
#define CS_CHUNK 32
static int cs_pt_scaled_rows(const cs_ctx *c, cs_band *b, int y0, int y1,
                             uint32_t *rows, size_t pitch, const pt_format *fmt)
{
	int y;

	if (y0 < 0) y0 = 0;
	if (y1 > c->oh) y1 = c->oh;
	for (y = y0; y < y1; y += CS_CHUNK) {
		int e = y + CS_CHUNK < y1 ? y + CS_CHUNK : y1;

		if (cs_pt_scaled_chunk(c, b, y, e, rows + (size_t)(y - y0) * pitch, pitch, fmt, y == y0, e == y1))
			return -1;
	}
	return 0;
}

const char *cs_name(int kind)
{
	switch (kind) {
	case CS_PT:  return "PT SkyWalker541";
	case CS_CRT: return "crt-lottes-fast";
	case CS_LCD: return "lcd3x";
	case CS_SCAN: return "Scanlines";
	}
	return NULL;
}

int cs_nparams(int kind)
{
	switch (kind) {
	case CS_PT:  return PT_NPARAMS;
	case CS_CRT: return CRTS_NPARAMS;
	case CS_LCD: return LCD3X_NPARAMS;
	case CS_SCAN: return SCAN_NPARAMS;
	}
	return 0;
}

const char *cs_param_name(int kind, int i)
{
	if (i < 0 || i >= cs_nparams(kind)) return NULL;
	switch (kind) {
	case CS_PT:  return pt_param_table[i].name;
	case CS_CRT: return crts_params[i].name;
	case CS_LCD: return lcd3x_params[i].name;
	case CS_SCAN: return scan_params[i].name;
	}
	return NULL;
}

float cs_param_def(int kind, int i)
{
	if (i < 0 || i >= cs_nparams(kind)) return 0.0f;
	switch (kind) {
	case CS_PT:  return pt_param_table[i].def;
	case CS_CRT: return crts_params[i].def;
	case CS_LCD: return lcd3x_params[i].def;
	case CS_SCAN: return scan_params[i].def;
	}
	return 0.0f;
}

int cs_param_index(int kind, const char *name)
{
	switch (kind) {
	case CS_PT:  return pt_param_index(name);
	case CS_CRT: return crts_param_index(name);
	case CS_LCD: return lcd3x_param_index(name);
	case CS_SCAN: return scan_param_index(name);
	}
	return -1;
}

cs_ctx *cs_create(int kind)
{
	cs_ctx *c = calloc(1, sizeof *c);
	if (!c) return NULL;
	c->kind = kind;
	switch (kind) {
	case CS_PT:  c->pt = pt_create();    if (c->pt) return c;  break;
	case CS_CRT: c->crt = crts_create(); if (c->crt) return c; break;
	case CS_LCD: c->lcd = lcd3x_create(); if (c->lcd) return c; break;
	case CS_SCAN: c->scan = scan_create(); if (c->scan) return c; break;
	}
	free(c);
	return NULL;
}

void cs_destroy(cs_ctx *c)
{
	if (!c) return;
	pt_destroy(c->pt);
	free(c->tx);
	free(c->ty);
	crts_destroy(c->crt);
	lcd3x_destroy(c->lcd);
	scan_destroy(c->scan);
	free(c);
}

int cs_kind(const cs_ctx *c) { return c ? c->kind : CS_NONE; }

unsigned cs_light_frame(const cs_ctx *c)
{
	return c && c->kind == CS_PT ? pt_light_frame(c->pt) : 0;
}

void cs_set_params(cs_ctx *c, const float *v)
{
	switch (c->kind) {
	case CS_PT: {
		pt_params p;
		memcpy(p.v, v, sizeof p.v);
		pt_set_params(c->pt, &p);
		break;
	}
	case CS_CRT: crts_set_params(c->crt, v); break;
	case CS_LCD: lcd3x_set_params(c->lcd, v); break;
	case CS_SCAN: scan_set_params(c->scan, v); break;
	}
}

int cs_begin_frame(cs_ctx *c, const uint32_t *src, int w, int h, size_t src_pitch,
                   int scale, unsigned frame)
{
	switch (c->kind) {
	case CS_PT:  c->pre = 0; return pt_begin_frame(c->pt, src, w, h, src_pitch, scale, frame);
	case CS_CRT: return crts_begin_frame(c->crt, src, w, h, src_pitch, scale);
	case CS_LCD: return lcd3x_begin_frame(c->lcd, src, w, h, src_pitch, scale);
	case CS_SCAN: return scan_begin_frame(c->scan, src, w, h, src_pitch, scale);
	}
	return -1;
}

int cs_begin_frame_size(cs_ctx *c, const uint32_t *src, int w, int h,
                        size_t src_pitch, int ow, int oh, unsigned frame)
{
	switch (c->kind) {
	case CS_PT: {
		/* ChaOS: Integer's picture, scaled the last step (cs_pt_pre) */
		int pre, r = cs_pt_pre(c, src, w, h, src_pitch, ow, oh, frame, &pre);

		if (pre) return r;
		return pt_begin_frame_size(c->pt, src, w, h, src_pitch, ow, oh, frame);
	}
	case CS_CRT: return crts_begin_frame_size(c->crt, src, w, h, src_pitch, ow, oh);
	case CS_LCD: return lcd3x_begin_frame_size(c->lcd, src, w, h, src_pitch, ow, oh);
	case CS_SCAN: return scan_begin_frame_size(c->scan, src, w, h, src_pitch, ow, oh);
	}
	return -1;
}

cs_band *cs_band_create(void)
{
	return calloc(1, sizeof(cs_band));
}

void cs_band_destroy(cs_band *b)
{
	if (!b) return;
	pt_band_destroy(b->pt);
	crts_band_destroy(b->crt);
	free(b->scratch);
	free(b->line);
	free(b);
}

int cs_render_rows(const cs_ctx *c, cs_band *b, int y0, int y1,
                   uint32_t *rows, size_t pitch, const pt_format *fmt)
{
	switch (c->kind) {
	case CS_PT:
		if (!b->pt && !(b->pt = pt_band_create())) return -1;
		if (c->pre) return cs_pt_scaled_rows(c, b, y0, y1, rows, pitch, fmt);
		return pt_render_rows(c->pt, b->pt, y0, y1, rows, pitch, fmt);
	case CS_CRT:
		if (!b->crt && !(b->crt = crts_band_create())) return -1;
		return crts_render_rows(c->crt, b->crt, y0, y1, rows, pitch, fmt);
	case CS_LCD:
		return lcd3x_render_rows(c->lcd, y0, y1, rows, pitch, fmt);
	case CS_SCAN:
		return scan_render_rows(c->scan, y0, y1, rows, pitch, fmt);
	}
	return -1;
}
