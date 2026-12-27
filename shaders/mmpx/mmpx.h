/* SPDX-License-Identifier: MIT
 *
 * MMPX, by Morgan McGuire and Mara Gagiu (Copyright 2020 Morgan McGuire and
 * Mara Gagiu), on the CPU (ChaOS, 2026). From libretro's glsl-shaders,
 * scalenx/shaders/mmpx.glsl (hunterk's), kept beside this file.
 * "Style-Preserving Pixel Art Magnification": the picture at twice its size,
 * its corners rounded and its slopes filled in, with no color that wasn't
 * there. cpu_shader.c scales that to the screen. */
#ifndef MMPX_H
#define MMPX_H

#include <stddef.h>
#include <stdint.h>

/* Game line y of src (0x00RRGGBB, w x h, pitch pixels a line) as the two
 * lines it becomes, of 2 w pixels each. Past the picture's edges is the pixel
 * at the edge. */
void mmpx_line(const uint32_t *src, int w, int h, size_t pitch, int y,
               uint32_t *restrict top, uint32_t *restrict bottom);

#endif
