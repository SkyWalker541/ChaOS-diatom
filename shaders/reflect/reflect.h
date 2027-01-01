/* Reflective LCD (ChaOS, 2026; MPL-2.0, as Diatom is): a screen
 * with no light of its own, its pixels ink over a lit panel, with gaps between
 * them and a soft shadow from each dark one on the panel behind, down and to
 * the left unless it is asked to fall another way.
 *
 * It is ChaOS's own code, made to look as the six screens do that
 * Electrical_Ride7461 made for the TrimUI Brick, whose overlays ChaOS comes
 * with (the maintainer, 2026-12-31: the same look, as they meant it). Those
 * are GLSL after "Authentic" in slot by Prashant Vaibhav, itself after the Game
 * Boy shader by Harlequin and hi-ban: GPL, so no code of theirs is here. They
 * were read to learn how the screens behave, though, and the numbers in
 * reflect.c (panels, inks, the color response) are theirs to two or three
 * places, so that the picture comes out as theirs does (test/shaders_test.c).
 * Prashant Vaibhav gave permission (2027-01-01). The color response goes back
 * to Pokefan531's measurements. THIRD-PARTY.md names everyone.
 *
 * Four screens of one color - Galaxy, Pocket, Light and Frost - and two that
 * keep the game's, Lime (a Game Boy Color's) and Rainbow (an Advance's). */
#ifndef REFLECT_H
#define REFLECT_H

#include "shade_px.h"

enum { REFLECT_SCREEN, REFLECT_SHADOW, REFLECT_OFFSET, REFLECT_GRID, REFLECT_CONTRAST, REFLECT_SPARKLE, REFLECT_DIRECTION, REFLECT_NPARAMS };
enum { REFLECT_GALAXY, REFLECT_POCKET, REFLECT_LIGHT, REFLECT_FROST, REFLECT_LIME, REFLECT_RAINBOW, REFLECT_SCREENS };
extern const sh_param reflect_params[REFLECT_NPARAMS];

typedef struct reflect_ctx reflect_ctx;
typedef struct reflect_band reflect_band;
reflect_ctx *reflect_create(void);
void         reflect_destroy(reflect_ctx *c);
void         reflect_set_params(reflect_ctx *c, const float *v);
int          reflect_begin(reflect_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh);
/* The frame is read until its rows are drawn. A thread drawing rows has a band
 * of its own. */
reflect_band *reflect_band_create(void);
void         reflect_band_destroy(reflect_band *b);
int          reflect_rows(const reflect_ctx *c, reflect_band *b, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm);

#endif
