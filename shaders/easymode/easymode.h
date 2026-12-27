/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * CRT Shader by EasyMode ("License: GPL"), on the CPU (ChaOS, 2026). From
 * libretro's glsl-shaders, crt/shaders/crt-easymode.glsl, kept beside this
 * file. A flat, sharp, bright CRT: a Lanczos filter across, scanlines, and
 * an aperture grille. */
#ifndef EASYMODE_H
#define EASYMODE_H

#include "shade_px.h"

enum { EM_SHARP_H, EM_SHARP_V, EM_MASK, EM_SCAN, EM_GAMMA, EM_BOOST, EM_NPARAMS };
extern const sh_param em_params[EM_NPARAMS];

typedef struct em_ctx em_ctx;
typedef struct em_band em_band;
em_ctx  *em_create(void);
void     em_destroy(em_ctx *c);
void     em_set_params(em_ctx *c, const float *v);
int      em_begin(em_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh);
em_band *em_band_create(void);
void     em_band_destroy(em_band *b);
int      em_rows(const em_ctx *c, em_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm);

#endif
