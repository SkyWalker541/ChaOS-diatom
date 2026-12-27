/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * lcd1x, by jdgleaver, after Gigaherz's lcd3x, on the CPU (ChaOS, 2026). From
 * libretro's glsl-shaders, handheld/shaders/lcd1x.glsl, kept beside this file.
 * lcd3x's grid without its three color stripes: a dark line between the
 * game's rows and between its columns. */
#ifndef LCD1X_H
#define LCD1X_H

#include "shade_px.h"

enum { LCD1X_SCANLINES, LCD1X_LCD, LCD1X_NPARAMS };
extern const sh_param lcd1x_params[LCD1X_NPARAMS];

typedef struct lcd1x_ctx lcd1x_ctx;
lcd1x_ctx *lcd1x_create(void);
void       lcd1x_destroy(lcd1x_ctx *c);
void       lcd1x_set_params(lcd1x_ctx *c, const float *v);
int        lcd1x_begin(lcd1x_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh);
int        lcd1x_rows(const lcd1x_ctx *c, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm);

#endif
