/* SPDX-License-Identifier: MIT
 *
 * Copyright 2020 Morgan McGuire & Mara Gagiu.
 * https://casual-effects.com/research/McGuire2021PixelArt/
 * On the CPU for ChaOS, 2026. See mmpx.h and mmpx.glsl, whose comments draw
 * each rule; the licence's text is in LICENSE beside this file.
 *
 * The rules are the GLSL's, in its order. Colors are compared whole; its
 * luminance is worked out in whole numbers, so a tie is a tie. Most of most
 * pictures is flat, and a pixel whose eight neighbours are its own color is
 * copied at once.
 */
#include "mmpx.h"

static inline uint32_t luma(uint32_t c)
{
	return (c >> 16 & 255) * 2126u + (c >> 8 & 255) * 7152u + (c & 255) * 722u;
}

#define EQ2(b, x, y)       ((b) == (x) && (b) == (y))
#define EQ3(b, x, y, z)    (EQ2(b, x, y) && (b) == (z))
#define EQ4(b, x, y, z, w) (EQ3(b, x, y, z) && (b) == (w))
#define ANY3(b, x, y, z)   ((b) == (x) || (b) == (y) || (b) == (z))
#define NONE2(b, x, y)     ((b) != (x) && (b) != (y))
#define NONE4(b, x, y, z, w) (NONE2(b, x, y) && NONE2(b, z, w))

void mmpx_line(const uint32_t *src, int w, int h, size_t pitch, int y,
               uint32_t *restrict top, uint32_t *restrict bottom)
{
	const uint32_t *ln[7];
	int x, i;

	for (i = 0; i < 7; i++) {
		int k = y + i - 3;

		ln[i] = src + (size_t)(k < 0 ? 0 : k > h - 1 ? h - 1 : k) * pitch;
	}
#define AT(dx, dy) ln[(dy) + 3][x + (dx) < 0 ? 0 : x + (dx) > w - 1 ? w - 1 : x + (dx)]
	for (x = 0; x < w; x++) {
		const uint32_t A = AT(-1, -1), B = ln[2][x], C = AT(1, -1);
		const uint32_t D = AT(-1, 0),  E = ln[3][x], F = AT(1, 0);
		const uint32_t G = AT(-1, 1),  H = ln[4][x], I = AT(1, 1);
		uint32_t J = E, K = E, L = E, M = E;

		/* flat: all eight round it are its own color */
		if (((A ^ E) | (B ^ E) | (C ^ E) | (D ^ E) | (F ^ E) | (G ^ E) | (H ^ E) | (I ^ E)) != 0) {
			const uint32_t P = ln[1][x], S = ln[5][x], Q = AT(-2, 0), R = AT(2, 0);
			const uint32_t Bl = luma(B), Dl = luma(D), El = luma(E), Fl = luma(F), Hl = luma(H);

			/* round corners, and fill slopes of one to one */
			if (D == B && D != H && D != F && (El >= Dl || E == A) && ANY3(E, A, C, G) &&
			    (El < Dl || A != D || E != P || E != Q)) J = D;
			if (B == F && B != D && B != H && (El >= Bl || E == C) && ANY3(E, A, C, I) &&
			    (El < Bl || C != B || E != P || E != R)) K = B;
			if (H == D && H != F && H != B && (El >= Hl || E == G) && ANY3(E, A, G, I) &&
			    (El < Hl || G != H || E != S || E != Q)) L = H;
			if (F == H && F != B && F != D && (El >= Fl || E == I) && ANY3(E, C, G, I) &&
			    (El < Fl || I != H || E != R || E != S)) M = F;

			/* join lines that cross */
			if (E != F && EQ4(E, C, I, D, Q) && EQ2(F, B, H) && F != AT(3, 0)) K = M = F;
			if (E != D && EQ4(E, A, G, F, R) && EQ2(D, B, H) && D != AT(-3, 0)) J = L = D;
			if (E != H && EQ4(E, G, I, B, P) && EQ2(H, D, F) && H != ln[6][x]) L = M = H;
			if (E != B && EQ4(E, A, C, H, S) && EQ2(B, D, F) && B != ln[0][x]) J = K = B;

			/* the tips of bright triangles on dark */
			if (Bl < El && EQ4(E, G, H, I, S) && NONE4(E, A, D, C, F)) J = K = B;
			if (Hl < El && EQ4(E, A, B, C, P) && NONE4(E, D, G, I, F)) L = M = H;
			if (Fl < El && EQ4(E, A, D, G, Q) && NONE4(E, B, C, I, H)) K = M = F;
			if (Dl < El && EQ4(E, C, F, I, R) && NONE4(E, B, A, G, H)) J = L = D;

			/* slopes of two to one */
			if (H != B) {
				if (H != A && H != E && H != C) {
					if (EQ3(H, G, F, R) && NONE2(H, D, AT(2, -1))) L = M;
					if (EQ3(H, I, D, Q) && NONE2(H, F, AT(-2, -1))) M = L;
				}
				if (B != I && B != G && B != E) {
					if (EQ3(B, A, F, R) && NONE2(B, D, AT(2, 1))) J = K;
					if (EQ3(B, C, D, Q) && NONE2(B, F, AT(-2, 1))) K = J;
				}
			}
			if (F != D) {
				if (D != I && D != E && D != C) {
					if (EQ3(D, A, H, S) && NONE2(D, B, AT(1, 2))) J = L;
					if (EQ3(D, G, B, P) && NONE2(D, H, AT(1, -2))) L = J;
				}
				if (F != E && F != A && F != G) {
					if (EQ3(F, C, H, S) && NONE2(F, B, AT(-1, 2))) K = M;
					if (EQ3(F, I, B, P) && NONE2(F, H, AT(-1, -2))) M = K;
				}
			}
		}
		top[2 * x] = J;    top[2 * x + 1] = K;
		bottom[2 * x] = L; bottom[2 * x + 1] = M;
	}
#undef AT
}
