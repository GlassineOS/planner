/* SPDX-License-Identifier: GPL-2.0-or-later
 * Repeat rules (RFC 5545 3.3.10, spec 002 FR-030): an RRULE read, and the starts of its
 * occurrences from a DTSTART on, as wall-clock seconds in the series' own zone (tz.h), so a
 * weekly 9:00 stays at 9:00 there across a daylight saving change (FR-043). No cairo, no
 * Wayland. */
#ifndef PL_RRULE_H
#define PL_RRULE_H
#include <stdbool.h>

enum { RR_SECONDLY, RR_MINUTELY, RR_HOURLY, RR_DAILY, RR_WEEKLY, RR_MONTHLY, RR_YEARLY };

struct rrule {
	int freq, interval;
	int count;            /* 0: none */
	int until_kind;       /* -1: none; tz_parse_value's kinds: 0 date, 1 local time, 2 UTC */
	long long until;      /* wall seconds (UTC for kind 2) */
	int wkst;             /* 0 Monday .. 6 Sunday */
	int nbyday;
	struct {
		int n, wd;    /* n: 0 every, else the nth (negative: from the end); wd 0 Monday */
	} byday[64];
	int nbymonthday, bymonthday[62];
	int nbyyearday, byyearday[64];
	int nbyweekno, byweekno[64];
	int nbymonth, bymonth[12];
	int nbyhour, byhour[24];
	int nbyminute, byminute[60];
	int nbysecond, bysecond[61];
	int nbysetpos, bysetpos[64];
};

/* false: not a rule this reads (no FREQ, a value it doesn't know) */
bool rrule_parse(const char *v, struct rrule *r);

/* the occurrence starts from dtstart on (dtstart itself first, as RFC 5545 counts it), in
 * order, each handed to f until it returns false or the rule ends. to_utc turns a wall time
 * into the moment UNTIL is compared with (NULL: wall times are compared). Occurrences before
 * `from` are skipped (counted for COUNT), and the walk stops past `to` */
typedef bool (*rrule_fn)(void *ud, long long wall);
void rrule_each(const struct rrule *r, long long dtstart, long long (*to_utc)(const void *z, long long wall), const void *z,
		long long from, long long to, rrule_fn f, void *ud);

/* a rule's value with one part set (value NULL: taken out), the other parts as they were */
char *rrule_with(const char *v, const char *part, const char *value);
#endif
