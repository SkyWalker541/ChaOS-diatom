/* What the CPU shaders added on 2026-12-26 share (ChaOS): a pixel put
 * together from floats, and a parameter's description. */
#ifndef SHADE_PX_H
#define SHADE_PX_H

#include <stddef.h>
#include <stdint.h>

#include "pt_shader.h"     /* pt_format */

typedef struct { const char *name; float def, min, max, step; } sh_param;

/* A game taller than this is interlaced, two of its lines a scanline
 * (crts.c's CRTS_FIELD_MAX, which says why) */
#define SH_FIELD_MAX 300

/* 0..255, rounded; what is past either end stops there */
static inline uint32_t sh_u8(float v)
{
	v = v < 0.0f ? 0.0f : v;
	v = v > 255.0f ? 255.0f : v;
	return (uint32_t)(int32_t)(v + 0.5f);
}

static inline uint32_t sh_pack(uint32_t r, uint32_t g, uint32_t b, const pt_format *f)
{
	return r << f->r_shift | g << f->g_shift | b << f->b_shift | f->opaque;
}

#endif
