/* Themaister's dot shader (public domain), on the CPU (ChaOS, 2026). From
 * libretro's glsl-shaders, handheld/shaders/dot.glsl, kept beside this file.
 * Each game pixel a round, soft dot.
 *
 * Drawn at whole-number scales only: at any other, cpu_shader.c draws it at
 * the largest whole scale that fits and scales that picture the last step, as
 * it does PT, so that every dot is the same size. */
#ifndef DOT_H
#define DOT_H

#include "shade_px.h"

enum { DOT_GAMMA, DOT_BLEND, DOT_NPARAMS };
extern const sh_param dot_params[DOT_NPARAMS];

typedef struct dot_ctx dot_ctx;
typedef struct dot_band dot_band;
dot_ctx  *dot_create(void);
void      dot_destroy(dot_ctx *c);
void      dot_set_params(dot_ctx *c, const float *v);
int       dot_begin(dot_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int scale);
dot_band *dot_band_create(void);
void      dot_band_destroy(dot_band *b);
int       dot_rows(const dot_ctx *c, dot_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm);

#endif
