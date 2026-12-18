/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The sound device while no game plays (port/port_audio_idle.h), without a
 * device.
 *
 * New 2026-12-10. The Brick Pro squelched with nothing playing, on the
 * speaker and in headphones: Diatom opened the codec when the launcher had
 * drawn and never let it go, so SDL's silence kept the codec's output stages
 * and the speaker's amplifier powered from boot to power-off. What must hold:
 * on the Pro the default device is let go when no game plays, and not opened
 * again until a game; a headset is never closed for it (a stalled one can hang
 * the close); every other device keeps its device ready exactly as before. */
#include "../port/port_audio_idle.h"

#include <stdio.h>

static int fails;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL: %s\n", what); fails++; } } while (0)

int main(void)
{
	/* Which devices let go (2026-12-18): every one. Until then only the Pro
	 * did, and the plain Brick kept the codec powered on SDL's silence from
	 * the shelves' first frame to power-off, a drain on its battery. */
	CHECK(aidle_releases("TrimUI Brick"), "the plain Brick lets go");
	CHECK(aidle_releases("TrimUI Brick Pro"), "the Brick Pro lets go");
	CHECK(aidle_releases(""), "no model read: lets go");

	/* The Brick Pro: lets the default go */
	CHECK(aidle_on_idle(true, true, "") == AIDLE_CLOSE,
	      "Pro, the codec open after a game: let go");
	CHECK(aidle_on_idle(true, false, "") == AIDLE_KEEP,
	      "Pro, nothing open at PREMAP: nothing opened");
	CHECK(aidle_on_idle(true, true, "bluealsa:DEV=00:00:00:00:00:00") == AIDLE_KEEP,
	      "Pro, a headset open: kept");
	CHECK(aidle_set_defers(true, true, ""),
	      "Pro, the default asked for while idle: noted, not opened");
	CHECK(!aidle_set_defers(true, true, "bluealsa:DEV=00:00:00:00:00:00"),
	      "Pro, a headset asked for while idle: opened at once");
	CHECK(!aidle_set_defers(true, false, ""),
	      "Pro, the default asked for in a game: opened at once");

	CHECK(!aidle_fallback_opens(true, true),
	      "Pro, a headset that won't open while idle: the codec stays let go");
	CHECK(aidle_fallback_opens(true, false),
	      "Pro, a headset that won't open in a game: the default at once");

	/* The plain Brick and every other device: as before */
	CHECK(aidle_on_idle(false, true, "") == AIDLE_KEEP,
	      "Brick, the codec open: kept, as before");
	CHECK(aidle_on_idle(false, false, "") == AIDLE_OPEN,
	      "Brick, nothing open at PREMAP: the default opened, as before");
	CHECK(aidle_on_idle(false, true, "bluealsa:DEV=00:00:00:00:00:00") == AIDLE_KEEP,
	      "Brick, a headset open: kept");
	CHECK(aidle_fallback_opens(false, true),
	      "Brick, a headset that won't open: the default at once, as before");
	CHECK(!aidle_set_defers(false, true, ""),
	      "Brick, the default asked for while idle: opened at once, as before");

	if (fails) return 1;
	printf("audio idle: ok\n");
	return 0;
}
