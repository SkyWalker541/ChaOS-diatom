/* ChaOS: check-ptneon. PT's last step at Aspect and Stretch, by hand for the
 * Brick (shaders/cpu_shader.c, cs_blend_rows and cs_stretch_row under
 * CS_NEON), against the C it stands for. What broke: 0.9.32 drew that step a
 * pixel at a time in C, twice the cost of drawing PT itself, and PT at Aspect
 * and Stretch became slower than lcd3x (the maintainer, 2026-12-23).
 *
 * Prints one line a picture, its hash (and on stderr whether the by-hand
 * loops ran, which the Makefile holds each build to); built with and without CS_NO_NEON the
 * two must print the same (the Makefile compares them). Every malloc and
 * realloc ends against a page that can't be touched, so a read or a write
 * past a row's end stops the test: the by-hand step reads ahead. */
#include "../shaders/cpu_shader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* cpu_shader.c's own word (CS_COUNT) on what drew, not a guess from here */
extern unsigned long cs_count_blend, cs_count_stretch;

#define SLOTS 256
static struct { char *p, *map; size_t n, len; } slot[SLOTS];

void *__real_malloc(size_t);
void *__real_realloc(void *, size_t);
void __real_free(void *);
void *__wrap_malloc(size_t n);
void *__wrap_realloc(void *p, size_t n);
void __wrap_free(void *p);

void *__wrap_malloc(size_t n)
{
	const size_t pg = (size_t)sysconf(_SC_PAGESIZE);
	size_t len = ((n + pg - 1) / pg + 1) * pg;
	char *m;
	int i;

	for (i = 0; i < SLOTS && slot[i].p; i++) ;
	if (i == SLOTS) { puts("FAIL: test's slots"); exit(1); }
	m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED || mprotect(m + len - pg, pg, PROT_NONE)) { puts("FAIL: mmap"); exit(1); }
	/* not zero, so what nobody wrote shows; the end 4-byte exact */
	memset(m, 0xA5, len - pg);
	slot[i].map = m; slot[i].len = len; slot[i].n = n;
	slot[i].p = m + len - pg - ((n + 3) & ~(size_t)3);
	return slot[i].p;
}

void __wrap_free(void *p)
{
	int i;

	if (!p) return;
	for (i = 0; i < SLOTS; i++)
		if (slot[i].p == p) { munmap(slot[i].map, slot[i].len); slot[i].p = NULL; return; }
	__real_free(p);                     /* calloc's, or posix_memalign's */
}

void *__wrap_realloc(void *p, size_t n)
{
	void *q;
	int i;

	if (!p) return __wrap_malloc(n);
	for (i = 0; i < SLOTS; i++) if (slot[i].p == p) break;
	if (i == SLOTS) return __real_realloc(p, n);
	q = __wrap_malloc(n);
	memcpy(q, p, slot[i].n < n ? slot[i].n : n);
	__wrap_free(p);
	return q;
}

static void frame(uint32_t *p, int n, unsigned seed)
{
	int i;
	for (i = 0; i < n; i++) {
		seed = seed * 1103515245u + 12345u;
		p[i] = seed >> 29 == 0 ? 0xFFFFFFu : seed >> 29 == 1 ? 0 : (seed >> 7) & 0xFFFFFFu;
	}
}

int main(void)
{
	/* what the Brick draws (Aspect, Stretch), sizes whose last columns
	 * aren't a whole four, ones only just past a whole scale, one drawn
	 * much wider than tall, one straight (a whole scale), and tiny ones */
	static const int size[][4] = {
		{ 160, 144, 853, 768 }, { 160, 144, 1024, 768 }, { 240, 160, 1024, 682 }, { 240, 160, 1024, 683 },
		{ 240, 160, 1024, 768 }, { 160, 144, 801, 721 }, { 160, 144, 799, 719 }, { 161, 145, 319, 300 },
		{ 160, 144, 1023, 150 }, { 160, 144, 163, 767 }, { 160, 144, 800, 720 }, { 1, 1, 3, 2 }, { 3, 2, 10, 5 },
		{ 256, 224, 1024, 768 },
	};
	static const pt_format fmt[] = { { 16, 8, 0, 0 }, { 16, 8, 0, 0xFF000000u }, { 0, 8, 16, 0xFF000000u } };
	static const float fx[][3] = { { 1, 0, 0.4f }, { 2, 0, 0 }, { 0, 1, 1 } };   /* effect, glare, bezel */
	unsigned k, m, f, i;

	for (k = 0; k < sizeof size / sizeof size[0]; k++) {
		const int w = size[k][0], h = size[k][1], ow = size[k][2], oh = size[k][3];
		uint32_t *src = malloc(sizeof *src * (size_t)w * h), *out = malloc(sizeof *out * (size_t)ow * oh);

		for (m = 0; m < 3; m++)
			for (f = 0; f < 3; f++) {
				cs_ctx *c = cs_create(CS_PT);
				cs_band *b = cs_band_create();
				float v[64];
				uint64_t hash = 1469598103934665603ull;
				int cut = oh / 3 + (int)m;

				if (cut > oh) cut = oh;
				for (i = 0; i < (unsigned)cs_nparams(CS_PT); i++) v[i] = cs_param_def(CS_PT, (int)i);
				v[cs_param_index(CS_PT, "PT_PIXEL_EFFECT")] = fx[m][0];
				v[cs_param_index(CS_PT, "PT_GLARE_AND_SHEEN")] = fx[m][1];
				v[cs_param_index(CS_PT, "PT_BEZEL_EDGE_SHADOW")] = fx[m][2];
				cs_set_params(c, v);
				frame(src, w * h, k * 7 + f + 1);
				/* two bands, so a row buffer is made for one and used for the other */
				if (cs_begin_frame_size(c, src, w, h, (size_t)w, ow, oh, 3) ||
				    cs_render_rows(c, b, 0, cut, out, (size_t)ow, &fmt[f]) ||
				    cs_render_rows(c, b, cut, oh, out + (size_t)cut * ow, (size_t)ow, &fmt[f])) {
					puts("FAIL: not drawn");
					return 1;
				}
				for (i = 0; i < (unsigned)(ow * oh); i++) hash = (hash ^ out[i]) * 1099511628211ull;
				printf("%dx%d to %dx%d look %u format %u: %016llx\n", w, h, ow, oh, m, f, (unsigned long long)hash);
				cs_band_destroy(b);
				cs_destroy(c);
			}
		free(src);
		free(out);
	}
	fprintf(stderr, "by hand: %s\n", cs_count_blend && cs_count_stretch ? "both" :
	        cs_count_blend || cs_count_stretch ? "one of the two" : "none");
	return 0;
}
