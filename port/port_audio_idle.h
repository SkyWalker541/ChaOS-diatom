/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ChaOS: whether the sound device is let go while no game plays
 * (diatom_port_audio_idle in diatom_port.h), kept apart from the port so it
 * can be checked without a device (test/audio_idle_test.c).
 *
 * Why (2026-12-10): the Brick Pro squelched, faint static from the speaker
 * and in headphones, from a few seconds after boot while the card was busy,
 * and at a power-button press, with nothing playing. Diatom opened the
 * codec when the launcher had drawn and kept it open for good, and SDL
 * plays silence into a device with nothing queued, so the codec's output
 * stages and the speaker's amplifier stayed powered from boot to power-off
 * and carried the board's noise. The plain Brick does the same and is
 * quiet; the Pro is not. The kernel powers the paths down, and turns the
 * amplifier off first, when no stream is left open.
 *
 * A device that releases lets the DEFAULT device (the codec) go when no game
 * plays, and opens it again at the next game. "No game plays" includes a
 * game paused in its menu (2026-12-11, the maintainer: the squelch in the
 * pause menu, and seconds after a restart into a paused game): the device
 * goes as the menu opens and comes back as the game resumes (src/main.c,
 * menu_pause). A named sink, a Bluetooth
 * headset, stays open as before: closing one can hang on a stalled sink
 * (port/brick.c, at g_audio_dev), and a headset gains nothing from it. A
 * device that doesn't release keeps its device ready, as it always has.
 *
 * Every device releases (2026-12-18, the maintainer: battery drain). Until
 * then only the Pro did, and a plain Brick played SDL's silence from the
 * launcher's first frame to power-off: the codec's output stages and the
 * speaker's amplifier powered, and SDL's audio thread waking every period,
 * on the shelves, in Muse and with the screen locked. */
#ifndef PORT_AUDIO_IDLE_H
#define PORT_AUDIO_IDLE_H

#include <stdbool.h>

/* Whether this device lets the default device go while no game plays, from
 * its device tree's model ("" when there is none). Every one does: the
 * model is kept as the argument so a device that must not can be named
 * here, and the check asks with the Brick's, the Pro's and none. */
static inline bool aidle_releases(const char *model)
{
	(void)model;
	return true;
}

typedef enum {
	AIDLE_KEEP,   /* leave the device as it is */
	AIDLE_OPEN,   /* open the default device (it isn't open) */
	AIDLE_CLOSE,  /* let the default device go */
} aidle_action;

/* No game plays now: the launcher has drawn, or a game has ended. `dev` is
 * what is open or asked for ("" the default). */
static inline aidle_action aidle_on_idle(bool releases, bool open, const char *dev)
{
	if (!releases) return open ? AIDLE_KEEP : AIDLE_OPEN;
	if (open && dev[0]) return AIDLE_KEEP;
	return open ? AIDLE_CLOSE : AIDLE_KEEP;
}

/* The host asks for `want` ("" the default) while no game plays. True when
 * the port only notes it, and opens nothing until the next game: the
 * default, on a device that releases. A named sink opens at once, as before. */
static inline bool aidle_set_defers(bool releases, bool idle, const char *want)
{
	return releases && idle && !want[0];
}

/* A named sink failed to open. True when the port falls back to the default
 * at once, as always; false on a device that releases, while no game plays:
 * the codec stays let go, and the next game opens it (a headset not ready
 * yet at the shelf, or still Muse's, must not hold the codec open there). */
static inline bool aidle_fallback_opens(bool releases, bool idle)
{
	return !(releases && idle);
}

#endif
