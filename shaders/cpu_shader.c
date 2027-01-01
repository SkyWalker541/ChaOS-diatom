/* The CPU shaders, one interface (ChaOS). See cpu_shader.h. */
#include "cpu_shader.h"
#include "crts.h"
#include "lcd3x.h"
#include "scanlines.h"
#include "lcdgrid.h"
#include "tv.h"
#include "dot.h"
#include "reflect.h"
#include "mmpx.h"

#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* ChaOS: the last step by hand for the Brick (NEON). CS_NO_NEON leaves it
 * out, for the check that holds the two to the same bytes (check-ptneon). */
#if defined(__aarch64__) && !defined(CS_NO_NEON)
#define CS_NEON 1
#include <arm_neon.h>
#endif
/* For check-ptneon alone: how many times each by-hand loop went round, so the
 * check knows it was the by-hand step that drew */
#ifdef CS_COUNT
unsigned long cs_count_blend, cs_count_stretch;
#define CS_COUNTED(n) ((n)++)
#else
#define CS_COUNTED(n) ((void)0)
#endif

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
typedef struct { int i; unsigned f; } cs_tap;   /* first source sample, and the next's weight, 0..255 of 256 */

struct cs_ctx {
	int kind;
	pt_ctx    *pt;
	crts_ctx  *crt;
	lcd3x_ctx *lcd;
	scan_ctx  *scan;
	tv_ctx    *tv;
	lcdgrid_ctx *grid;
	dot_ctx   *dot;
	reflect_ctx *reflect;
	/* CS_SHARP and CS_SMOOTH: the game's frame; pw x ph is it, or twice it */
	const uint32_t *src;
	size_t     src_pitch;
	/* PT (and Dot) scaled from Integer: 0 when drawn straight (a whole-number scale) */
	int     pre, pw, ph, ow, oh, w, h;
	cs_tap *tx, *ty;
#ifdef CS_NEON
	struct cs_quad *tq;      /* tx four screen pixels at a time */
	int     nq;
#endif
};

/* Past the end of a row of PT's Integer picture that may still be read (never
 * used): the by-hand step reads eight samples from a quad's first */
#define CS_PAD 8

/* Each thread's own state, made for the kind it is first asked to draw */
struct cs_band {
	pt_band   *pt;
	crts_band *crt;
	tv_band   *tv;
	reflect_band *reflect;
	dot_band  *dot;
	uint32_t  *lines[2];     /* CS_SHARP, CS_SMOOTH: two game lines, made ready to scale */
	int        at[2];        /* which, or -1 */
	size_t     lines_n;
	uint32_t  *shown;        /* and one screen row, drawn again while it is the same */
	size_t     shown_n;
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
		/* all of the next one is that one, so a weight fits a byte */
		if (t[i].f > 255u) { t[i].i = k + 1; t[i].f = 0u; }
	}
}

/* THE LAST STEP. Two rows blended, n samples: (p * (256 - f) + q * f + 128)
 * >> 8 in each channel, f 1..255. And one row stretched to ow pixels by its
 * taps, the same sum. Each by hand where there is NEON and in C elsewhere
 * and for what is left over, to the same bytes: the C, a pixel at a time,
 * cost twice what drawing PT does and made PT at Aspect and Stretch dearer
 * than lcd3x (the maintainer, 2026-12-23). */
static void cs_blend_rows(uint32_t *restrict o, const uint32_t *restrict a,
                          const uint32_t *restrict d, int n, unsigned f)
{
	const unsigned g = 256u - f;
	int x = 0;

#ifdef CS_NEON
	{
		const uint8x16_t vf = vdupq_n_u8((uint8_t)f), vg = vdupq_n_u8((uint8_t)g);

		for (; x + 4 <= n; x += 4) {
			uint8x16_t p = vreinterpretq_u8_u32(vld1q_u32(a + x)), q = vreinterpretq_u8_u32(vld1q_u32(d + x));
			uint16x8_t l = vmlal_u8(vmull_u8(vget_low_u8(p), vget_low_u8(vg)), vget_low_u8(q), vget_low_u8(vf));
			uint16x8_t h = vmlal_high_u8(vmull_high_u8(p, vg), q, vf);

			vst1q_u32(o + x, vreinterpretq_u32_u8(vrshrn_high_n_u16(vrshrn_n_u16(l, 8), h, 8)));
			CS_COUNTED(cs_count_blend);
		}
	}
#endif
	for (; x < n; x++) {
		uint32_t p = a[x], q = d[x];

		o[x] = ((((p & 0xFF00FFu) * g + (q & 0xFF00FFu) * f + 0x800080u) >> 8) & 0xFF00FFu) |
		       ((((p & 0x00FF00u) * g + (q & 0x00FF00u) * f + 0x008000u) >> 8) & 0x00FF00u);
	}
}

#ifdef CS_NEON
/* Four screen pixels: the first sample they read, and the bytes of the eight
 * from it that are each one's first and next. Scaled
 * up, four pixels in a row read at most five samples; scaled down (CS_SHARP and
 * CS_SMOOTH can be) they may read more, and the C does it all. */
struct cs_quad { uint8x16_t p, q, f; int base; };

static struct cs_quad *cs_quads(const cs_tap *t, int n, int m, int *nq)
{
	struct cs_quad *k;
	void *mem = NULL;
	int i, j, b;

	*nq = n / 4;
	if (!*nq || posix_memalign(&mem, 16, sizeof *k * (size_t)*nq)) { *nq = 0; return NULL; }
	k = mem;
	for (i = 0; i < *nq; i++) {
		uint8_t p[16], q[16], f[16];

		k[i].base = t[i * 4].i;
		for (j = 0; j < 4; j++) {
			const cs_tap *a = &t[i * 4 + j];
			int at = a->i - k[i].base, nx = a->i + 1 < m ? at + 1 : at;

			if (nx > 7) { free(k); *nq = 0; return NULL; }   /* not scaled up: the C does it */
			for (b = 0; b < 4; b++) {
				p[j * 4 + b] = (uint8_t)(at * 4 + b);
				q[j * 4 + b] = (uint8_t)(nx * 4 + b);
				f[j * 4 + b] = (uint8_t)a->f;
			}
		}
		k[i].p = vld1q_u8(p); k[i].q = vld1q_u8(q); k[i].f = vld1q_u8(f);
	}
	return k;
}
#endif

static void cs_stretch_row(const cs_ctx *c, uint32_t *restrict o, const uint32_t *restrict l,
                           const pt_format *fmt)
{
	const int plain = fmt->r_shift == 16 && fmt->g_shift == 8 && fmt->b_shift == 0;
	int x = 0;

#ifdef CS_NEON
	if (plain && c->tq) {
		const uint32x4_t opq = vdupq_n_u32(fmt->opaque);
		int i;

		for (i = 0; i < c->nq; i++, x += 4) {
			const struct cs_quad *k = &c->tq[i];
			const uint8x16x2_t s = vld1q_u8_x2((const uint8_t *)(l + k->base));
			const uint8x16_t p = vqtbl2q_u8(s, k->p), q = vqtbl2q_u8(s, k->q);
			/* p * 256 + (q - p) * f, in 16 bits: never past 255 * 256 */
			uint16x8_t a = vshll_n_u8(vget_low_u8(p), 8), b = vshll_high_n_u8(p, 8);

			a = vmlsl_u8(vmlal_u8(a, vget_low_u8(q), vget_low_u8(k->f)), vget_low_u8(p), vget_low_u8(k->f));
			b = vmlsl_high_u8(vmlal_high_u8(b, q, k->f), p, k->f);
			vst1q_u32(o + x, vorrq_u32(vreinterpretq_u32_u8(vrshrn_high_n_u16(vrshrn_n_u16(a, 8), b, 8)), opq));
			CS_COUNTED(cs_count_stretch);
		}
	}
#endif
	for (; x < c->ow; x++) {
		const cs_tap *t = &c->tx[x];
		uint32_t p = l[t->i], q = l[t->i + 1 < c->pw ? t->i + 1 : t->i], v;
		unsigned f = t->f, g = 256u - f;

		v = ((((p & 0xFF00FFu) * g + (q & 0xFF00FFu) * f + 0x800080u) >> 8) & 0xFF00FFu) |
		    ((((p & 0x00FF00u) * g + (q & 0x00FF00u) * f + 0x008000u) >> 8) & 0x00FF00u);
		o[x] = plain ? (v | fmt->opaque)
		             : (((v >> 16) & 255u) << fmt->r_shift | ((v >> 8) & 255u) << fmt->g_shift |
		                (v & 255u) << fmt->b_shift | fmt->opaque);
	}
}

/* PT's or Dot's frame begun, and its rows, at a whole-number scale */
static int cs_whole_begin(cs_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int s, unsigned frame)
{
	return c->kind == CS_DOT ? dot_begin(c->dot, src, w, h, pitch, s)
	                         : pt_begin_frame(c->pt, src, w, h, pitch, s, frame);
}

static int cs_whole_rows(const cs_ctx *c, cs_band *b, int y0, int y1, uint32_t *rows, size_t pitch,
                         const pt_format *fmt)
{
	return c->kind == CS_DOT ? dot_rows(c->dot, b->dot, y0, y1, rows, pitch, fmt)
	                         : pt_render_rows(c->pt, b->pt, y0, y1, rows, pitch, fmt);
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
#ifdef CS_NEON
		free(c->tq); c->tq = NULL; c->nq = 0;
#endif
		if (!c->tx || !c->ty) { free(c->tx); free(c->ty); c->tx = c->ty = NULL; c->pre = 0; return 0; }
		c->pre = s; c->pw = w * s; c->ph = h * s; c->ow = ow; c->oh = oh; c->w = w; c->h = h;
		cs_taps(c->tx, ow, c->pw);
		cs_taps(c->ty, oh, c->ph);
#ifdef CS_NEON
		c->tq = cs_quads(c->tx, ow, c->pw, &c->nq);
#endif
	}
	*done = 1;
	return cs_whole_begin(c, src, w, h, pitch, s, frame);
}

/* rows y0..y1 of the screen, scaled from PT's Integer picture */
static int cs_pt_scaled_chunk(const cs_ctx *c, cs_band *b, int y0, int y1,
                              uint32_t *rows, size_t pitch, const pt_format *fmt,
                              bool head, bool tail)
{
	static const pt_format mid = { 16, 8, 0, 0 };
	int r0, r1, n, y;
	size_t need;

	if (y0 < 0) y0 = 0;
	if (y1 > c->oh) y1 = c->oh;
	if (y0 >= y1) return 0;
	r0 = c->ty[y0].i;
	r1 = c->ty[y1 - 1].i + 2;
	if (r1 > c->ph) r1 = c->ph;
	n = r1 - r0;
	need = (size_t)n * (size_t)c->pw + CS_PAD;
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
			bad |= cs_whole_rows(c, b, r0, a0, b->scratch, pw, &mid);
			pthread_mutex_unlock(&edge);
		}
		if (a1 > a0) bad |= cs_whole_rows(c, b, a0, a1, b->scratch + (size_t)(a0 - r0) * pw, pw, &mid);
		if (r1 > a1) {
			pthread_mutex_lock(&edge);
			bad |= cs_whole_rows(c, b, a1, r1, b->scratch + (size_t)(a1 - r0) * pw, pw, &mid);
			pthread_mutex_unlock(&edge);
		}
		if (bad) return -1;
	}
	/* the two Integer rows blended once a row, then across */
	need = (size_t)c->pw + CS_PAD;
	if (need > b->line_n) {
		uint32_t *more = realloc(b->line, sizeof *more * need);

		if (!more) return -1;
		b->line = more;
		b->line_n = need;
	}
	for (y = y0; y < y1; y++) {
		const uint32_t *a = b->scratch + (size_t)(c->ty[y].i - r0) * c->pw, *l = a;
		unsigned fy = c->ty[y].f;

		if (fy && c->ty[y].i + 1 < r1) {
			cs_blend_rows(b->line, a, a + c->pw, c->pw, fy);
			l = b->line;
		}
		cs_stretch_row(c, rows + (size_t)(y - y0) * pitch, l, fmt);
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

/* CS_SHARP and CS_SMOOTH: a picture scaled as sharp-bilinear-simple.glsl does
 * (shaders/sharp; rsn8887, after Themaister, public domain): each pixel a
 * whole number of the screen's wide and high, and the last step bilinear, so
 * at any size the pixels are even, with only a thin soft edge between them.
 * CS_SHARP's picture is the game's own frame, CS_SMOOTH's is MMPX's, twice
 * its size. At a whole-number scale both come out exact. */
static void cs_sharp_taps(cs_tap *t, int n, int m)
{
	const double s = n / m > 1 ? n / m : 1, range = 0.5 - 0.5 / s;
	int i;

	for (i = 0; i < n; i++) {
		double u = ((double)i + 0.5) * m / n, k = floor(u), d = u - k - 0.5, at, f;

		at = k + (d - (d < -range ? -range : d > range ? range : d)) * s;
		k = floor(at);
		f = floor((at - k) * 256.0 + 0.5);
		if (f > 255.0) { k += 1.0; f = 0.0; }
		if (k < 0.0) { k = 0.0; f = 0.0; }
		if (k >= m - 1) { k = m - 1; f = 0.0; }
		t[i].i = (int)k;
		t[i].f = (unsigned)f;
	}
}

static int cs_sharp_begin(cs_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh)
{
	const int k = c->kind == CS_SMOOTH ? 2 : 1;

	if (w <= 0 || h <= 0 || ow < 1 || oh < 1) { c->src = NULL; return -1; }
	if (c->w != w || c->h != h || c->ow != ow || c->oh != oh) {
		c->src = NULL;
		c->w = 0;
		free(c->tx); free(c->ty);
		c->tx = malloc(sizeof *c->tx * (size_t)ow);
		c->ty = malloc(sizeof *c->ty * (size_t)oh);
#ifdef CS_NEON
		free(c->tq); c->tq = NULL; c->nq = 0;
#endif
		if (!c->tx || !c->ty) return -1;
		c->w = w; c->h = h; c->pw = w * k; c->ph = h * k; c->ow = ow; c->oh = oh;
		cs_sharp_taps(c->tx, ow, c->pw);
		cs_sharp_taps(c->ty, oh, c->ph);
#ifdef CS_NEON
		c->tq = cs_quads(c->tx, ow, c->pw, &c->nq);
#endif
	}
	c->src = src;
	c->src_pitch = pitch;
	return 0;
}

static int cs_room(uint32_t **p, size_t *have, size_t need)
{
	uint32_t *more;

	if (need <= *have) return 0;
	if (!(more = realloc(*p, sizeof *more * need))) return -1;
	*p = more;
	*have = need;
	return 0;
}

/* Row i of the picture that is scaled */
static const uint32_t *cs_sharp_line(const cs_ctx *c, cs_band *b, int i)
{
	const int two = c->kind == CS_SMOOTH, y = two ? i >> 1 : i, k = y & 1;
	const size_t row = (size_t)c->pw + CS_PAD;

	if (b->at[k] != y) {
		b->at[k] = y;
		if (two) mmpx_line(c->src, c->w, c->h, c->src_pitch, y, b->lines[k], b->lines[k] + row);
		else     memcpy(b->lines[k], c->src + (size_t)y * c->src_pitch, sizeof *b->lines[k] * (size_t)c->w);
	}
	return b->lines[k] + (two && (i & 1) ? row : 0);
}

static int cs_sharp_rows(const cs_ctx *c, cs_band *b, int y0, int y1,
                         uint32_t *rows, size_t pitch, const pt_format *fmt)
{
	const size_t row = (size_t)c->pw + CS_PAD, two = c->kind == CS_SMOOTH ? 2 : 1;
	cs_tap was = { -1, 0 };
	int y;

	if (!c->src) return -1;
	if (y0 < 0) { rows += (size_t)(-y0) * pitch; y0 = 0; }
	if (y1 > c->oh) y1 = c->oh;
	if (row * two > b->lines_n) {
		size_t a = b->lines_n, d = b->lines_n;

		if (cs_room(&b->lines[0], &a, row * two) || cs_room(&b->lines[1], &d, row * two)) return -1;
		b->lines_n = row * two;
	}
	if (cs_room(&b->line, &b->line_n, row) || cs_room(&b->shown, &b->shown_n, (size_t)c->ow)) return -1;
	b->at[0] = b->at[1] = -1;       /* another frame's */
	for (y = y0; y < y1; y++) {
		const cs_tap t = c->ty[y];

		if (t.i != was.i || t.f != was.f) {
			const uint32_t *l = cs_sharp_line(c, b, t.i);

			if (t.f) {
				cs_blend_rows(b->line, l, cs_sharp_line(c, b, t.i + 1), c->pw, t.f);
				l = b->line;
			}
			cs_stretch_row(c, b->shown, l, fmt);
			was = t;
		}
		memcpy(rows + (size_t)(y - y0) * pitch, b->shown, sizeof *rows * (size_t)c->ow);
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
	case CS_SOFT: return "Soft CRT";
	case CS_BRIGHT: return "Bright CRT";
	case CS_GRID: return "LCD Grid";
	case CS_DOT: return "Dot";
	case CS_REFLECT: return "Reflective LCD";
	case CS_SMOOTH: return "Smooth (MMPX)";
	case CS_SHARP: return "Sharp Pixels";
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
	case CS_SOFT: case CS_BRIGHT: return TV_NPARAMS;
	case CS_GRID: return LCDGRID_NPARAMS;
	case CS_DOT: return DOT_NPARAMS;
	case CS_REFLECT: return REFLECT_NPARAMS;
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
	case CS_SOFT: return tv_soft_params[i].name;
	case CS_BRIGHT: return tv_bright_params[i].name;
	case CS_GRID: return lcdgrid_params[i].name;
	case CS_DOT: return dot_params[i].name;
	case CS_REFLECT: return reflect_params[i].name;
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
	case CS_SOFT: return tv_soft_params[i].def;
	case CS_BRIGHT: return tv_bright_params[i].def;
	case CS_GRID: return lcdgrid_params[i].def;
	case CS_DOT: return dot_params[i].def;
	case CS_REFLECT: return reflect_params[i].def;
	}
	return 0.0f;
}

int cs_param_index(int kind, const char *name)
{
	int i;

	switch (kind) {
	case CS_PT:  return pt_param_index(name);
	case CS_CRT: return crts_param_index(name);
	case CS_LCD: return lcd3x_param_index(name);
	case CS_SCAN: return scan_param_index(name);
	}
	for (i = 0; i < cs_nparams(kind); i++)
		if (!strcmp(cs_param_name(kind, i), name)) return i;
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
	case CS_SOFT: case CS_BRIGHT: c->tv = tv_create(kind == CS_BRIGHT); if (c->tv) return c; break;
	case CS_GRID: c->grid = lcdgrid_create(); if (c->grid) return c; break;
	case CS_DOT: c->dot = dot_create(); if (c->dot) return c; break;
	case CS_REFLECT: c->reflect = reflect_create(); if (c->reflect) return c; break;
	case CS_SMOOTH: case CS_SHARP: return c;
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
#ifdef CS_NEON
	free(c->tq);
#endif
	crts_destroy(c->crt);
	lcd3x_destroy(c->lcd);
	scan_destroy(c->scan);
	tv_destroy(c->tv);
	lcdgrid_destroy(c->grid);
	dot_destroy(c->dot);
	reflect_destroy(c->reflect);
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
	case CS_SOFT: case CS_BRIGHT: tv_set_params(c->tv, v); break;
	case CS_GRID: lcdgrid_set_params(c->grid, v); break;
	case CS_DOT: dot_set_params(c->dot, v); break;
	case CS_REFLECT: reflect_set_params(c->reflect, v); break;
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
	if (w < 1 || h < 1 || scale < 1) return -1;
	return cs_begin_frame_size(c, src, w, h, src_pitch, w * scale, h * scale, frame);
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
	case CS_SOFT: case CS_BRIGHT: return tv_begin(c->tv, src, w, h, src_pitch, ow, oh);
	case CS_REFLECT: return reflect_begin(c->reflect, src, w, h, src_pitch, ow, oh);
	case CS_GRID: return lcdgrid_begin(c->grid, src, w, h, src_pitch, ow, oh);
	case CS_DOT: {
		int pre, r;

		/* smaller than the game: no dot fits, and no handheld is */
		if (w <= 0 || h <= 0 || ow < w || oh < h) return -1;
		r = cs_pt_pre(c, src, w, h, src_pitch, ow, oh, frame, &pre);
		return pre ? r : dot_begin(c->dot, src, w, h, src_pitch, ow / w);
	}
	case CS_SMOOTH: case CS_SHARP: return cs_sharp_begin(c, src, w, h, src_pitch, ow, oh);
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
	tv_band_destroy(b->tv);
	reflect_band_destroy(b->reflect);
	dot_band_destroy(b->dot);
	free(b->lines[0]);
	free(b->lines[1]);
	free(b->shown);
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
	case CS_SOFT: case CS_BRIGHT:
		if (!b->tv && !(b->tv = tv_band_create())) return -1;
		return tv_rows(c->tv, b->tv, y0, y1, rows, pitch, fmt);
	case CS_REFLECT:
		if (!b->reflect && !(b->reflect = reflect_band_create())) return -1;
		return reflect_rows(c->reflect, b->reflect, y0, y1, rows, pitch, fmt);
	case CS_GRID:
		return lcdgrid_rows(c->grid, y0, y1, rows, pitch, fmt);
	case CS_DOT:
		if (!b->dot && !(b->dot = dot_band_create())) return -1;
		if (c->pre) return cs_pt_scaled_rows(c, b, y0, y1, rows, pitch, fmt);
		return dot_rows(c->dot, b->dot, y0, y1, rows, pitch, fmt);
	case CS_SMOOTH: case CS_SHARP:
		return cs_sharp_rows(c, b, y0, y1, rows, pitch, fmt);
	}
	return -1;
}
