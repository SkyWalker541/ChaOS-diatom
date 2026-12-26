/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ChaOS: which page of the framebuffer a frame is drawn into, kept apart from
 * the port so it can be checked without a panel (test/pages_test.c).
 *
 * Why (2026-12-26): a game going on after its menu, or after the drawer,
 * flashed. The first frame after a handover wipes its page before drawing, and
 * the page was chosen by g_front, the last page THIS process put on the panel:
 * the park page. The launcher had been showing pages 0 and 1 since, and the
 * choice was always page 0. When that was the one on the panel, the player
 * watched it go black and the game be drawn into it. */
#ifndef DIATOM_PORT_PAGES_H
#define DIATOM_PORT_PAGES_H

#include <stddef.h>
#include <stdint.h>

/* The page the panel is showing, from the display engine's layer: `addr` its
 * picture's address and `crop_y` (32.32 fixed point) its first row; a flip,
 * the GPU's too, moves the crop and leaves the address. `start` and `len` are
 * fb0's memory. -1 when that is no whole page of the first `pages`. */
static inline int page_on_glass(uint64_t addr, int64_t crop_y, uint64_t start,
                                uint64_t len, size_t line, unsigned h, int pages)
{
	uint64_t off, size = (uint64_t)line * h;

	if (!size || addr < start || addr - start >= len || crop_y < 0) return -1;
	off = addr - start + (uint64_t)(crop_y >> 32) * line;
	if (off % size || off / size >= (uint64_t)pages) return -1;
	return (int)(off / size);
}

/* A page holding no role, `pages` when every one does. The first frame after a
 * handover looks from the last page down: the launcher draws in the low two,
 * so with nothing known of the panel (front -1) that is the one to take. */
static inline int page_pick(int pages, int front, int inflight, int pending, int first)
{
	int i;

	for (i = 0; i < pages; i++) {
		int p = first ? pages - 1 - i : i;

		if (p != front && p != inflight && p != pending) return p;
	}
	return pages;
}

#endif
