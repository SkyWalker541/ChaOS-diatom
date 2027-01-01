/* Reflective LCD (ChaOS, 2026; GPL-3.0-or-later, as ChaOS-diatom): a screen
 * with no light of its own, its pixels ink over a lit panel, with gaps between
 * them and a soft shadow from each dark one on the panel behind, down and to
 * the left.
 *
 * It is ChaOS's own code, made to look as the six screens do that
 * Electrical_Ride7461 made for the TrimUI Brick, whose overlays ChaOS comes
 * with (the maintainer, 2026-12-31: the same look, as they meant it). Those
 * are GLSL after work by Prashant Vaibhav (slot) and Harlequin, GPL, which
 * can't go in Diatom, so no code of theirs is here. They were read to learn
 * how the screens behave, though, and the numbers in reflect.c (panels, inks,
 * the color response) are theirs to two or three places, so that the picture
 * comes out as theirs does (test/shaders_test.c holds it to that): before it
 * goes in a release, the maintainer says whether that is enough, or their
 * authors' word is asked for.
 *
 * Four screens of one color - Galaxy, Pocket, Light and Frost - and two that
 * keep the game's, Lime (a Game Boy Color's) and Rainbow (an Advance's). */
#ifndef REFLECT_H
#define REFLECT_H

#include "shade_px.h"

enum { REFLECT_SCREEN, REFLECT_SHADOW, REFLECT_OFFSET, REFLECT_GRID, REFLECT_CONTRAST, REFLECT_SPARKLE, REFLECT_NPARAMS };
enum { REFLECT_GALAXY, REFLECT_POCKET, REFLECT_LIGHT, REFLECT_FROST, REFLECT_LIME, REFLECT_RAINBOW, REFLECT_SCREENS };
extern const sh_param reflect_params[REFLECT_NPARAMS];

typedef struct reflect_ctx reflect_ctx;
reflect_ctx *reflect_create(void);
void         reflect_destroy(reflect_ctx *c);
void         reflect_set_params(reflect_ctx *c, const float *v);
int          reflect_begin(reflect_ctx *c, const uint32_t *src, int w, int h, size_t pitch, int ow, int oh);
int          reflect_rows(const reflect_ctx *c, int y0, int y1, uint32_t *rows, size_t pitch, const pt_format *fm);

#endif
