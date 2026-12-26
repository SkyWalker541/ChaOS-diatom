/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The page each frame after a handover is drawn into (port/port_pages.h).
 *
 * New 2026-12-26. Closing the drawer or the in-game menu flashed: the first
 * frame wiped page 0 to black while the launcher's picture on page 0 was what
 * the panel showed. What must hold: whichever page the launcher left on the
 * panel, known or not, no frame is ever drawn into the page being shown. */
#include "../port/port_pages.h"

#include <stdio.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

#define H 768u
#define LINE 4096u
#define PAGE ((uint64_t)H * LINE)
#define ROW(y) ((int64_t)(y) << 32)

/* The launcher left `glass` up; the game goes on for eight frames, a flip
 * landing `late` frames after it is asked for. As diatom_port_present. */
static void resume(int glass, int known, int late)
{
	int front = known ? glass : -1, inflight = -1, pending = -1, age = 0, i;

	for (i = 0; i < 8; i++) {
		int page = page_pick(3, front, inflight, pending, i == 0);

		if (page == 3) { page = pending; pending = -1; }
		CHECK(page >= 0 && page < 3 && page != glass,
		      "launcher's page %d (%s), flips %d late: frame %d drawn into the page on the panel",
		      glass, known ? "known" : "not known", late, i);
		pending = page;
		if (inflight < 0) { inflight = pending; pending = -1; age = 0; }
		/* not known: the port waits for the first flip to land */
		if (inflight >= 0 && (++age > late || (i == 0 && !known))) {
			glass = front = inflight;
			inflight = -1;
		}
	}
}

int main(void)
{
	const uint64_t start = 0x70000000u, len = 3 * PAGE;
	int g, late;

	for (late = 0; late < 4; late++) {
		for (g = 0; g < 3; g++) resume(g, 1, late);
		/* not known: the launcher is in the low two, as the park page assumes */
		for (g = 0; g < 2; g++) resume(g, 0, late);
	}

	for (g = 0; g < 3; g++) {
		CHECK(page_on_glass(start, ROW(g * (int)H), start, len, LINE, H, 3) == g,
		      "page %d by its crop, as a flip leaves it", g);
		CHECK(page_on_glass(start + (uint64_t)g * PAGE, 0, start, len, LINE, H, 3) == g,
		      "page %d by its address", g);
	}
	CHECK(page_on_glass(start, ROW(100), start, len, LINE, H, 3) == -1, "between two pages: not known");
	CHECK(page_on_glass(start, ROW(3 * (int)H), start, 4 * PAGE, LINE, H, 3) == -1, "past the pages used: not known");
	CHECK(page_on_glass(start - 4096, 0, start, len, LINE, H, 3) == -1, "another's memory below: not known");
	CHECK(page_on_glass(start + len, 0, start, len, LINE, H, 3) == -1, "another's memory above: not known");
	CHECK(page_on_glass(start, -1, start, len, LINE, H, 3) == -1, "a negative crop: not known");
	CHECK(page_on_glass(start, 0, start, len, 0, H, 3) == -1, "no line length: not known");

	if (fails) return 1;
	printf("pages: ok, the page on the panel is never drawn into after a handover\n");
	return 0;
}
