/* SPDX-License-Identifier: GPL-2.0-or-later
 * Where the planner opens (spec 004 FR-030 to FR-032): a day, a week or a month, or an entry. Home's
 * widgets write the place as a small file and the system hands that one file to the planner, as it hands
 * any app a file (shell spec 001 FR-046, FR-047). One line of text:
 *   day 2026-12-05 | week 2026-12-05 | month 2026-12-05   the period holding that day
 *   entry 2026-12-05 <uid>                                an entry by its uid, on its day (where it opens if it is gone)
 * No Wayland, no cairo. */
#ifndef PL_PLACE_H
#define PL_PLACE_H
#include <stdbool.h>
#include <stddef.h>
#include "store.h"

enum place_kind { PLACE_NONE, PLACE_PERIOD, PLACE_ENTRY };
struct place {
	enum place_kind kind;
	struct period per;     /* PLACE_PERIOD; PLACE_ENTRY: its day */
	char uid[PL_UID];      /* PLACE_ENTRY */
};

/* the file the widgets write and the running planner watches: $XDG_RUNTIME_DIR/glassine-planner/place
 * (false: no runtime folder) */
bool place_path(char *out, size_t n);
/* the line of a place (no newline), false when it has no line (PLACE_NONE, an uid with a newline) */
bool place_text(const struct place *pl, char *out, size_t n);
/* a place from a line; PLACE_NONE for anything that is not one (a date that is no date, an unknown word) */
struct place place_parse(const char *line);
/* write pl to path whole (a temporary file and a rename): false when it can't be */
bool place_write(const char *path, const struct place *pl);
/* read the place in the file at path: only a regular file of the person's own, of at most 1 KiB, is read, and
 * never through a link; PLACE_NONE otherwise */
struct place place_read(const char *path);
/* the entry of the place's uid that isn't an occurrence of a series (NULL: none, or an occurrence) */
struct entry *place_entry(struct store *s, const struct place *pl);

/* The planner runs once (shell 001 FR-049). true: this process is the planner that runs, holding the lock for as
 * long as it lives. false: another one runs; the place in path (if it is one) was written for it to read */
bool place_single(const char *path);

#endif
