/* SPDX-License-Identifier: GPL-2.0-or-later
 * A synthetic store of a few thousand entries (events, repeating ones, to-dos, journal entries) for the speed
 * bench and test: every text is made up, the dates are around today. */
#ifndef PL_SYNTH_H
#define PL_SYNTH_H
#include "../src/store.h"

/* about n entries into s (parsed from generated iCalendar text, as another app's would be). Returns how many
 * objects it made */
int synth_fill(struct store *s, int n, unsigned seed);

#endif
