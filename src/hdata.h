/* SPDX-License-Identifier: GPL-2.0-or-later
 * What the planner's widgets on Home show (spec 004): a read-only snapshot of the planner's data, read in
 * the process that draws it (no thread, no bus, nothing written), and the rows, days and dots the four
 * widgets are made of: which entries, in which order, and which of them give way when the card is short.
 * No cairo, no Wayland, no Home. */
#ifndef PL_HDATA_H
#define PL_HDATA_H
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include "store.h"

/* ---- the snapshot ---- */

struct hd_snap {
	struct store s;
	char dir[PATH_MAX];
	unsigned long long sig; /* what the files were when this was read (0: nothing yet) */
	bool full;              /* read from the person's store's cache (else the planner's own file) */
};

/* the planner's data folder as the planner has it (GLASSINE_PLANNER_DATA, XDG_DATA_HOME, ~/.local/share) */
void hd_data_dir(char *out, size_t n);
/* an empty snapshot of the data in dir; hd_read brings it in */
void hd_open(struct hd_snap *h, const char *dir);
/* what the data files are now (modification, size), 0 when there are none */
unsigned long long hd_sig(const char *dir);
/* read again when the files changed since the last read (or never read): true when it did */
bool hd_read(struct hd_snap *h);
void hd_close(struct hd_snap *h);
/* the files whose change means the data changed: absolute paths, at most max (planner.ics, the cache, the settings
 * and the journals there are); the count */
size_t hd_files(const char *dir, char (*out)[PATH_MAX], size_t max);

/* ---- what a widget is made of ---- */

enum { HK_ALLDAY, HK_EVENT, HK_TODO, HK_KINDS };
struct hd_row {
	int kind;
	int at;               /* minutes into the day an event starts */
	bool done;            /* a to-do */
	long long age;        /* a to-do's: when it was made (oldest gives way first) */
	const struct entry *e;
};
#define HD_MAX 128

/* today's rows (FR-006): all-day entries, timed events by their start, then the day's to-dos; todos 0: no to-dos */
int hd_day_rows(struct store *s, int day, bool todos, struct hd_row *out, int max);
/* the to-dos on the list of period p (FR-017) in the planner's order */
int hd_todo_rows(struct store *s, struct period p, struct hd_row *out, int max);
/* the rows that stay when avail px hold them: h[kind] is a row's height, more_h the "+n more" line's. keep[i] says whether
 * row i stays (FR-008); returns how many gave way. Done to-dos go first (the oldest first), then open ones (the oldest
 * first), then events from the end of the day */
int hd_fit(const struct hd_row *r, int n, const double h[HK_KINDS], double avail, double more_h, bool *keep);

/* a week's day (FR-013): the entries it lists in order, up to HD_DAY of them (n counts all) */
#define HD_DAY 8
struct hd_wday {
	int day;
	int n;
	struct hd_row row[HD_DAY];
};
/* the seven days of the week that holds day, from Monday */
void hd_week(struct store *s, int day, struct hd_wday out[7]);
/* the days of the month that holds day with something entered for them (FR-024): dots[d] for d = 1..31 */
void hd_month_dots(struct store *s, int day, bool dots[32]);

#endif
