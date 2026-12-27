/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * zfast_crt_standard, Copyright (C) 2017 Greg Hogan (SoltanGris42), on the CPU
 * (ChaOS, 2026). From libretro's glsl-shaders, crt/shaders/zfast_crt.glsl,
 * kept beside this file. A light CRT: the picture softened across, scanlines
 * that thin out where it is bright, and a fine mask. */
#ifndef ZFAST_H
#define ZFAST_H

#include "shade_px.h"

enum { ZF_BLUR, ZF_LOWLUM, ZF_HILUM, ZF_BOOST, ZF_MASK_DARK, ZF_MASK_FADE, ZF_NPARAMS };
extern const sh_param zf_params[ZF_NPARAMS];

typedef struct zf_ctx zf_ctx;
typedef struct zf_band zf_band;
zf_ctx  *zf_create(void);
void     zf_destroy(zf_ctx *c);
void     zf_set_params(zf_ctx *c, const float *v);
int      zf_begin(zf_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh);
zf_band *zf_band_create(void);
void     zf_band_destroy(zf_band *b);
int      zf_rows(const zf_ctx *c, zf_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm);

#endif
