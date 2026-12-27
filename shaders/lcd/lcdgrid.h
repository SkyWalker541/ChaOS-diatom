/* LCD Grid (ChaOS, 2026): Gigaherz's lcd3x (public domain, lcd3x.h) without
 * its color stripes: one dark line between the game's rows and one between its
 * columns, the same for red, green and blue. */
#ifndef LCDGRID_H
#define LCDGRID_H

#include "shade_px.h"

enum { LCDGRID_ROWS, LCDGRID_COLS, LCDGRID_NPARAMS };
extern const sh_param lcdgrid_params[LCDGRID_NPARAMS];

typedef struct lcdgrid_ctx lcdgrid_ctx;
lcdgrid_ctx *lcdgrid_create(void);
void         lcdgrid_destroy(lcdgrid_ctx *c);
void         lcdgrid_set_params(lcdgrid_ctx *c, const float *v);
int          lcdgrid_begin(lcdgrid_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh);
int          lcdgrid_rows(const lcdgrid_ctx *c, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm);

#endif
