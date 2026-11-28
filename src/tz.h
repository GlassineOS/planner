/* SPDX-License-Identifier: GPL-2.0-or-later
 * Time zones (spec 002 FR-040 to FR-044): a zone read from an iCalendar VTIMEZONE, from a
 * zoneinfo file (TZif) or from a POSIX TZ string; its UTC offset at a moment, a wall-clock
 * time in it as a moment, and a VTIMEZONE written for it. Times are seconds since
 * 1970-01-01: "utc" a moment, "wall" a clock time read as if it were UTC. No cairo, no
 * Wayland. */
#ifndef PL_TZ_H
#define PL_TZ_H
#include <stdbool.h>

/* a yearly onset: the day in month (the week-th wday: 1..4 from the start, -1..-4 from the
 * end; week 0: mday, or the first wday on or after mday when wday >= 0) at `at` seconds of
 * wall time before the onset */
struct tz_rule {
	int month, week, wday, mday, at;
};
/* an observance: from each of its onsets on, the offset is `to` (seconds east of UTC) */
struct tz_obs {
	int from, to;
	bool dst;
	char name[16];
	long long start;      /* wall time (offset from) of its first onset; LLONG_MIN: always */
	bool yearly;
	struct tz_rule r;
	long long until;      /* UTC; LLONG_MAX: none */
	long long *rdate;     /* more onsets, wall time (offset from) */
	int nrdate;
};
struct tz {
	char id[128];         /* its name: the TZID, the zoneinfo name or the POSIX string */
	long long *tt;        /* zoneinfo: its transitions (UTC) and the offset after each */
	int *toff, ntt;
	int off0;             /* before every transition and onset */
	struct tz_obs *o;     /* after the last transition (zoneinfo: its POSIX rule), or all */
	int no;
};

struct tz *tz_from_vtimezone(const char *lines); /* unfolded lines, '\n' after each */
struct tz *tz_from_posix(const char *s);
struct tz *tz_from_tzif(const char *id, const unsigned char *d, unsigned long len);
/* a zone of the system's zoneinfo ($TZDIR, else /usr/share/zoneinfo) by its name; also
 * names with a vendor prefix ("/freeassociation.sourceforge.net/Europe/Berlin") and the
 * common Windows names. NULL: none */
struct tz *tz_system(const char *name);
void tz_free(struct tz *z);

int tz_offset(const struct tz *z, long long utc);
/* the moment of a wall time: in a repeated hour the first, in a skipped hour the wall time
 * read with the offset before it (RFC 5545 3.3.5), so it shows after the gap */
long long tz_to_utc(const struct tz *z, long long wall);
static inline long long tz_to_wall(const struct tz *z, long long utc)
{
	return utc + tz_offset(z, utc);
}
/* the zone as VTIMEZONE lines ('\n' after each, unfolded): its current rules */
char *tz_vtimezone(const struct tz *z);

/* the device's zone: GLASSINE_PLANNER_TZ (tests), else TZ, else /etc/localtime, else UTC.
 * Owned here, read again when its source changes: *changed says so. Never NULL */
const struct tz *tz_local(bool *changed);

/* "+0200" and the like, seconds */
bool tz_parse_offset(const char *s, int *off);
/* a date-time value (YYYYMMDD[THHMMSS[Z]]): wall seconds; 0 date, 1 local time, 2 UTC, -1 not one */
int tz_parse_value(const char *v, long long *wall);
#endif
