/* ChaOS's own televisions, on the CPU (2026): Soft CRT and Bright CRT. No
 * other shader's code or numbers are in them; the ideas - a beam brightest in
 * its line's middle, bright colors closing the gap between lines, a mask of
 * dimmed columns - are what every CRT did.
 *
 *   Soft CRT    the picture blended side to side, scanlines, every other
 *               column a little darker; light on speed
 *   Bright CRT  sharper, worked out in light rather than in the picture's own
 *               numbers, with a grille of red, green and blue columns
 */
#ifndef TV_H
#define TV_H

#include "shade_px.h"

enum { TV_BRIGHT, TV_LINES, TV_GLOW, TV_MASK, TV_BLUR, TV_NPARAMS };
extern const sh_param tv_soft_params[TV_NPARAMS], tv_bright_params[TV_NPARAMS];

typedef struct tv_ctx tv_ctx;
typedef struct tv_band tv_band;
tv_ctx  *tv_create(int light);                      /* 0 Soft CRT, 1 Bright CRT */
void     tv_destroy(tv_ctx *c);
void     tv_set_params(tv_ctx *c, const float *v);
int      tv_begin(tv_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh);
tv_band *tv_band_create(void);
void     tv_band_destroy(tv_band *b);
int      tv_rows(const tv_ctx *c, tv_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm);

#endif
