/* The CPU shaders, one interface (ChaOS).
 *
 * ChaOS-diatom draws eleven shaders with the CPU, each for the consoles it
 * suits (the launcher shows each console only its own):
 *
 *   CS_PT    PT SkyWalker541 (shaders/pt)        Game Boy, Color, Advance
 *   CS_CRT   crt-lottes-fast (shaders/crt)       NES, SNES, Genesis, Master
 *                                                System, PC Engine
 *   CS_LCD   lcd3x (shaders/lcd)                 Game Gear, Neo Geo Pocket
 *   CS_SCAN  res-independent-scanlines           the CRT consoles, a lighter
 *            (shaders/scan)                      choice than crt-lottes-fast
 *   CS_SOFT  Soft CRT (shaders/tv), ChaOS's     the CRT consoles
 *   CS_BRIGHT Bright CRT (shaders/tv), ChaOS's  the CRT consoles
 *   CS_GRID  LCD Grid (shaders/lcd), lcd3x's    the handhelds, PT's and lcd3x's
 *            lines without its stripes
 *   CS_SMOOTH MMPX (shaders/mmpx), scaled        the CRT consoles
 *   CS_DOT   Themaister's dot (shaders/dot)      the handhelds
 *   CS_REFLECT Reflective LCD (shaders/reflect),  the handhelds: ink on a lit
 *            ChaOS's                           panel, in six screens
 *   CS_SHARP sharp-bilinear (shaders/sharp)      all of them: even pixels, no effect
 *
 * Each is drawn the same way - a frame begun once, then its screen rows in
 * bands from any number of threads, each with its own cs_band - so the
 * drawing code (port/shade.c) and the pause's preview (src/main.c) need not
 * know which is which. The values are diatom_shader's (diatom_port.h).
 */
#ifndef CPU_SHADER_H
#define CPU_SHADER_H

#include <stddef.h>
#include <stdint.h>

#include "pt_shader.h"     /* pt_format */

enum { CS_NONE, CS_PT, CS_CRT, CS_LCD, CS_SCAN,
       CS_SOFT, CS_BRIGHT, CS_SMOOTH, CS_GRID, CS_DOT, CS_SHARP, CS_REFLECT, CS_KINDS };

typedef struct cs_ctx cs_ctx;
typedef struct cs_band cs_band;

/* A kind's name ("PT SkyWalker541"), its parameters' count, and each one's
 * GLSL name and default. NULL / 0 for CS_NONE or an unknown kind; a kind may
 * also have no parameters (CS_SMOOTH, CS_SHARP), so whether there is one is
 * cs_name's to say. */
const char *cs_name(int kind);
int         cs_nparams(int kind);
const char *cs_param_name(int kind, int i);
float       cs_param_def(int kind, int i);
int         cs_param_index(int kind, const char *name);

cs_ctx  *cs_create(int kind);
void     cs_destroy(cs_ctx *c);
int      cs_kind(const cs_ctx *c);
/* ChaOS: the frame the light now drawn is for (PT's drifting light), so a
 * still picture of the paused game can be drawn with the same light; 0 when
 * nothing drawn moves with time. */
unsigned cs_light_frame(const cs_ctx *c);
/* cs_nparams(kind) values */
void     cs_set_params(cs_ctx *c, const float *v);
/* src is 0x00RRGGBB, kept until the frame is drawn. 0 on success. */
int      cs_begin_frame(cs_ctx *c, const uint32_t *src, int w, int h, size_t src_pitch,
                        int scale, unsigned frame);
/* The same, drawn to any ow x oh, not only a whole-number scale. */
int      cs_begin_frame_size(cs_ctx *c, const uint32_t *src, int w, int h,
                             size_t src_pitch, int ow, int oh, unsigned frame);
cs_band *cs_band_create(void);
void     cs_band_destroy(cs_band *b);
/* Screen rows [y0, y1) into `rows`, which is where row y0 goes. */
int      cs_render_rows(const cs_ctx *c, cs_band *b, int y0, int y1,
                        uint32_t *rows, size_t pitch, const pt_format *fmt);

#endif
