/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ChaOS: no device's address in a log on the card. A headset's was, in its
 * ALSA name (bt_AA_BB_CC_DD_EE_FF) and the kernel's lines, masked only when
 * the logs were packed to send. The same mask as logpack's: the last pair
 * kept, so two headsets can be told apart. Every process that writes to the
 * log uses it: the launcher, Muse, and Diatom (whose copy is the same). */
#ifndef CHAOS_LOGADDR_H
#define CHAOS_LOGADDR_H

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>

/* Masks each address in the n bytes at s, in place; whether there was one */
static inline bool logaddr_mask(char *s, size_t n)
{
	bool any = false;
	size_t i, k;

	for (i = 0; i + 17 <= n; i++) {
		char sep = s[i + 2];

		if (sep != ':' && sep != '_') continue;
		if (i && isxdigit((unsigned char)s[i - 1])) continue;
		for (k = 0; k < 17; k++)
			if (k % 3 == 2 ? s[i + k] != sep : !isxdigit((unsigned char)s[i + k])) break;
		if (k < 17 || (i + 17 < n && isxdigit((unsigned char)s[i + 17]))) continue;
		for (k = 0; k < 14; k++) if (k % 3 != 2) s[i + k] = 'X';
		i += 16;
		any = true;
	}
	return any;
}

#endif
