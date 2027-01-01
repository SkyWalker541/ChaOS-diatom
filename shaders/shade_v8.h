/* Eight 16-bit whole numbers at a time, for the shaders (ChaOS, 2026).
 * A share, 0 to 1, is 0 to 32767. Every function gives the same number on the
 * Brick, where most are one instruction, as on a computer, where the checks
 * are run. Nothing may be -32768. (The shaders' tables are worked out in
 * floating point: theirs are the same everywhere only with -ffp-contract=off,
 * as the Makefile has it.) */
#ifndef SHADE_V8_H
#define SHADE_V8_H

#include <math.h>
#include <stdint.h>

#include "shade_px.h"

#define ONE 32767

/* Eight shares at a time. a times b, rounded, is one instruction on the
 * Brick's processor (sqrdmulh), which a compiler doesn't find in plain C, so
 * it is asked for; the other is the same number on any computer, and what
 * the checks compare. */
typedef int16_t v8 __attribute__((vector_size(16)));
typedef uint16_t v8w __attribute__((vector_size(16)));
typedef int16_t v8u __attribute__((vector_size(16), aligned(2), may_alias));
#define GET(p) ((v8)*(const v8u *)(p))
#define PUT(p, v) (*(v8u *)(p) = (v8u)(v))
#define ALL(x) ((v8){ 0 } + (int16_t)(x))
#ifdef __ARM_NEON
#include <arm_neon.h>
static inline v8 mul(v8 a, v8 b) { return (v8)vqrdmulhq_s16((int16x8_t)a, (int16x8_t)b); }
static inline v8 least(v8 a, v8 b) { return (v8)vminq_s16((int16x8_t)a, (int16x8_t)b); }
static inline v8 most(v8 a, v8 b) { return (v8)vmaxq_s16((int16x8_t)a, (int16x8_t)b); }
static inline v8 plus(v8 a, v8 b) { return (v8)vqaddq_s16((int16x8_t)a, (int16x8_t)b); }   /* 1 at most */
static inline v8 apart(v8 a, v8 b) { return (v8)vabdq_s16((int16x8_t)a, (int16x8_t)b); }
#else
static inline v8 mul(v8 a, v8 b)
{
	v8 o;
	int i;

	for (i = 0; i < 8; i++) o[i] = (int16_t)(((((int32_t)a[i] * b[i]) >> 14) + 1) >> 1);
	return o;
}
static inline v8 plus(v8 a, v8 b)
{
	v8 o;
	int i;

	for (i = 0; i < 8; i++) { const int v = a[i] + b[i]; o[i] = (int16_t)(v > ONE ? ONE : v < -ONE - 1 ? -ONE - 1 : v); }
	return o;
}
static inline v8 least(v8 a, v8 b) { v8 m = a < b; return (a & m) | (b & ~m); }
static inline v8 most(v8 a, v8 b) { v8 m = a > b; return (a & m) | (b & ~m); }
static inline v8 apart(v8 a, v8 b) { return most(a, b) - least(a, b); }
#endif
/* x x (3 - 2 x): an ease from 0 to 1 */
static inline v8 eased(v8 s)
{
	v8 q = mul(s, s);

	return most(q + 2 * mul(q, ALL(ONE) - s), ALL(0));
}

/* A light, 0 to 1, as the screen's 0 to 255: ToSrgb, c < .0031308 ? 12.92 c :
 * 1.055 c^(1/2.4) - .055. The light is doubled until it is over a half, what
 * is left of the power is a curve three terms follow, and the doublings are
 * looked up. */
#define SRGB_A 11556      /* m^(1/2.4), m from a half to 1, is A + B m + C m m + D m m m */
#define SRGB_B 32767
#define SRGB_C (-15534)
#define SRGB_D 3976
static const int16_t ROOT_TWOS[16] = { 32767, 23170, 16384, 11585, 8192, 5793, 4096, 2896, 2048, 1448, 1024, 724, 512, 362, 256, 181 };
static const int16_t SRGB_TWOS[16] = { 32767, 24548, 18391, 13777, 10321, 7732, 5793, 4340, 3251, 2436, 1825, 1367, 1024, 767, 575, 431 };
#ifdef __ARM_NEON
/* a k / 2048, 1 at most */
static inline v8 raised(v8 a, v8 k)
{
	const int16x8_t x = (int16x8_t)a, y = (int16x8_t)k;

	return (v8)vcombine_s16(vqrshrn_n_s32(vmull_s16(vget_low_s16(x), vget_low_s16(y)), 11), vqrshrn_n_s32(vmull_high_s16(x, y), 11));
}
static inline v8 halvings(v8 a, v8 *m, const int16_t *twos)
{
	const int16x8_t n = vsubq_s16(vclzq_s16((int16x8_t)a), vdupq_n_s16(1));
	const uint8x16x2_t t = vld1q_u8_x2((const uint8_t *)twos);

	*m = (v8)vshlq_s16((int16x8_t)a, n);
	return (v8)vqtbl2q_u8(t, vreinterpretq_u8_s16(vmlaq_n_s16(vdupq_n_s16(0x0100), n, 0x0202)));
}
#else
static inline v8 raised(v8 a, v8 k)
{
	v8 o;
	int i;

	for (i = 0; i < 8; i++) { const int v = (a[i] * k[i] + 1024) >> 11; o[i] = (int16_t)(v > ONE ? ONE : v); }
	return o;
}
static inline v8 halvings(v8 a, v8 *m, const int16_t *twos)
{
	v8 o;
	int i;

	for (i = 0; i < 8; i++) {
		const int n = a[i] ? __builtin_clz((unsigned)a[i]) - 17 : 15;

		(*m)[i] = (int16_t)(a[i] << n);
		o[i] = twos[n];
	}
	return o;
}
#endif
static inline v8 to_srgb(v8 a)
{
	v8 m, two = halvings(a, &m, SRGB_TWOS), dark = a < 103, v;

	v = mul(mul(mul(m, ALL(SRGB_D)) + ALL(SRGB_C), m) + ALL(SRGB_B), m) + ALL(SRGB_A);
	v = (mul(mul(v, two), ALL(17218)) + ALL(32 - 898)) >> 6;       /* 255 * 64 * 1.055, and .055 */
	return (mul(a, ALL(3295)) & dark) | (v & ~dark);
}

/* The same of its square root, 255 sqrt(a): TV colors worked with as squares.
 * m^(1/2) is A + B m + C m m + D m m m */
#define ROOT_A 9445
#define ROOT_B 32767
#define ROOT_C (-11736)
#define ROOT_D 2283
static inline v8 root255(v8 a)
{
	v8 m, two, v;

	two = halvings(a, &m, ROOT_TWOS);
	v = mul(mul(mul(m, ALL(ROOT_D)) + ALL(ROOT_C), m) + ALL(ROOT_B), m) + ALL(ROOT_A);
	return ((mul(mul(v, two), ALL(16320)) + ALL(32)) >> 6) & (a > 0);
}
static inline v8 to255(v8 a) { return (mul(a, ALL(16320)) + ALL(32)) >> 6; }
/* and a color's 0 to 255 as its square */
static inline v8 squared(v8 a)
{
	const v8 q = (v8)(((v8w)a * (v8w)a + 1) >> 1);      /* (255 * 255 is 16 bits, no sign) */

	return q + (q >> 7);
}

/* Eight pixels onto the screen, each channel 0 to 255 */
static inline void put8(uint32_t *o, v8 r, v8 g, v8 b, const pt_format *f)
{
	int i;
#ifdef __ARM_NEON
	if (f->g_shift == 8 && f->r_shift + f->b_shift == 16 && (f->r_shift == 0 || f->b_shift == 0) && !(f->opaque & 0xFFFFFF)) {
		const uint8x8_t x = vmovn_u16((uint16x8_t)r), z = vmovn_u16((uint16x8_t)b);
		uint8x8x4_t v;

		v.val[0] = f->r_shift ? z : x; v.val[1] = vmovn_u16((uint16x8_t)g); v.val[2] = f->r_shift ? x : z;
		v.val[3] = vdup_n_u8((uint8_t)(f->opaque >> 24));
		vst4_u8((uint8_t *)o, v);
		return;
	}
#endif
	for (i = 0; i < 8; i++) o[i] = sh_pack((uint32_t)r[i], (uint32_t)g[i], (uint32_t)b[i], f);
}

#endif
