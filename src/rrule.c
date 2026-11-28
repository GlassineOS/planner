// SPDX-License-Identifier: GPL-2.0-or-later
/* Repeat rules (rrule.h). */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rrule.h"
#include "store.h"
#include "tz.h"

static const char *WD2[] = { "MO", "TU", "WE", "TH", "FR", "SA", "SU" };

static int wd_of(const char *s)
{
	for (int i = 0; i < 7; i++)
		if (!strncmp(s, WD2[i], 2))
			return i;
	return -1;
}

/* a list of numbers in [lo, hi] (and their negatives when neg), at most max */
static bool nums(const char *v, int *out, int *n, int max, int lo, int hi, bool neg)
{
	*n = 0;
	while (*v && *v != ';') {
		char *e;
		long x = strtol(v, &e, 10);
		if (e == v)
			return false;
		bool ok = (x >= lo && x <= hi) || (neg && x <= -lo && x >= -hi && x != 0);
		if (!ok)
			return false;
		if (*n < max)
			out[(*n)++] = (int)x;
		v = e;
		if (*v == ',')
			v++;
	}
	return true;
}

bool rrule_parse(const char *v, struct rrule *r)
{
	memset(r, 0, sizeof *r);
	r->freq = -1;
	r->interval = 1;
	r->until_kind = -1;
	if (!v)
		return false;
	for (const char *p = v; *p;) {
		const char *eq = strchr(p, '='), *end = p + strcspn(p, ";");
		if (!eq || eq > end)
			return false;
		size_t kl = eq - p;
		const char *val = eq + 1;
#define K(s) (kl == sizeof s - 1 && !strncasecmp(p, s, kl))
		if (K("FREQ")) {
			static const char *F[] = { "SECONDLY", "MINUTELY", "HOURLY", "DAILY", "WEEKLY", "MONTHLY", "YEARLY" };
			for (int i = 0; i < 7; i++)
				if (!strncmp(val, F[i], strlen(F[i])) && val + strlen(F[i]) == end)
					r->freq = i;
		} else if (K("INTERVAL")) {
			r->interval = atoi(val);
			if (r->interval < 1)
				return false;
		} else if (K("COUNT")) {
			r->count = atoi(val);
			if (r->count < 1)
				return false;
		} else if (K("UNTIL")) {
			char t[32];
			snprintf(t, sizeof t, "%.*s", (int)(end - val), val);
			r->until_kind = tz_parse_value(t, &r->until);
			if (r->until_kind < 0)
				return false;
		} else if (K("WKST")) {
			r->wkst = wd_of(val);
			if (r->wkst < 0)
				return false;
		} else if (K("BYDAY")) {
			for (const char *q = val; q < end;) {
				int n = 0;
				if (*q == '+' || *q == '-' || isdigit((unsigned char)*q)) {
					char *e;
					n = (int)strtol(q, &e, 10);
					q = e;
					if (!n || n > 53 || n < -53)
						return false;
				}
				int wd = wd_of(q);
				if (wd < 0)
					return false;
				if (r->nbyday < 64)
					r->byday[r->nbyday].n = n, r->byday[r->nbyday++].wd = wd;
				q += 2;
				if (*q == ',')
					q++;
				else if (q < end)
					return false;
			}
		} else if (K("BYMONTHDAY")) {
			if (!nums(val, r->bymonthday, &r->nbymonthday, 62, 1, 31, true))
				return false;
		} else if (K("BYYEARDAY")) {
			if (!nums(val, r->byyearday, &r->nbyyearday, 64, 1, 366, true))
				return false;
		} else if (K("BYWEEKNO")) {
			if (!nums(val, r->byweekno, &r->nbyweekno, 64, 1, 53, true))
				return false;
		} else if (K("BYMONTH")) {
			if (!nums(val, r->bymonth, &r->nbymonth, 12, 1, 12, false))
				return false;
		} else if (K("BYHOUR")) {
			if (!nums(val, r->byhour, &r->nbyhour, 24, 0, 23, false))
				return false;
		} else if (K("BYMINUTE")) {
			if (!nums(val, r->byminute, &r->nbyminute, 60, 0, 59, false))
				return false;
		} else if (K("BYSECOND")) {
			if (!nums(val, r->bysecond, &r->nbysecond, 61, 0, 60, false))
				return false;
		} else if (K("BYSETPOS")) {
			if (!nums(val, r->bysetpos, &r->nbysetpos, 64, 1, 366, true))
				return false;
		} else if (K("RSCALE") || K("SKIP"))
			return false; /* another calendar system (RFC 7529): not shown as Gregorian */
		/* any other part (an X- name) changes nothing */
#undef K
		p = *end ? end + 1 : end;
	}
	return r->freq >= 0;
}

/* ---- the walk ---- */

struct walk {
	const struct rrule *r;
	long long dtstart, from, to;
	long long (*to_utc)(const void *, long long);
	const void *z;
	rrule_fn f;
	void *ud;
	int emitted;
	bool done;
};

static void emit(struct walk *w, long long t)
{
	if (w->done || t < w->dtstart)
		return;
	const struct rrule *r = w->r;
	if (r->until_kind >= 0) {
		long long c = r->until_kind == 2 && w->to_utc ? w->to_utc(w->z, t) : t;
		long long lim = r->until_kind == 0 ? r->until + 86399 : r->until;
		if (c > lim) {
			w->done = true;
			return;
		}
	}
	if (r->count && w->emitted >= r->count) {
		w->done = true;
		return;
	}
	w->emitted++;
	if (t > w->to) {
		w->done = true;
		return;
	}
	if (t >= w->from && !w->f(w->ud, t))
		w->done = true;
}

static int ndays_year(int y)
{
	return day_from_ymd(y + 1, 1, 1) - day_from_ymd(y, 1, 1);
}

static int week1(int y, int wkst)
{
	int j1 = day_from_ymd(y, 1, 1), s = j1 - (day_weekday(j1) - wkst + 7) % 7;
	return j1 - s >= 4 ? s + 7 : s;
}

/* the rule with RFC 5545's defaults from DTSTART filled in */
static void with_defaults(struct rrule *r, int m, int md, int wd)
{
	if (r->nbyweekno || r->nbyyearday || r->nbymonthday || r->nbyday)
		return;
	if (r->freq == RR_YEARLY) {
		if (!r->nbymonth)
			r->bymonth[r->nbymonth++] = m;
		r->bymonthday[r->nbymonthday++] = md;
	} else if (r->freq == RR_MONTHLY)
		r->bymonthday[r->nbymonthday++] = md;
	else if (r->freq == RR_WEEKLY)
		r->byday[r->nbyday].n = 0, r->byday[r->nbyday++].wd = wd;
}

static bool in(const int *l, int n, int v)
{
	for (int i = 0; i < n; i++)
		if (l[i] == v)
			return true;
	return false;
}

/* day d passes the rule's BY parts (ord: BYDAY ordinals counted in the month (1), the
 * year (2), or not at all (0)) */
static bool day_ok(const struct rrule *r, int d, int ord)
{
	int y, m, md;
	day_to_ymd(d, &y, &m, &md);
	if (r->nbymonth && !in(r->bymonth, r->nbymonth, m))
		return false;
	int ny = ndays_year(y), yd = d - day_from_ymd(y, 1, 1) + 1, dim = days_in_month(y, m);
	if (r->nbyweekno) {
		/* the week-numbering year the day is in: its last days can be the next one's week 1,
		 * its first days the year before's last week */
		int wy = d >= week1(y + 1, r->wkst) ? y + 1 : d < week1(y, r->wkst) ? y - 1 : y;
		int w1 = week1(wy, r->wkst), wn = week1(wy + 1, r->wkst);
		if (d < w1 || d >= wn)
			return false; /* a week of the year before or after */
		int k = (d - w1) / 7 + 1, nw = (wn - w1) / 7;
		bool ok = false;
		for (int i = 0; i < r->nbyweekno && !ok; i++)
			ok = r->byweekno[i] == k || r->byweekno[i] == k - nw - 1;
		if (!ok)
			return false;
	}
	if (r->nbyyearday && !in(r->byyearday, r->nbyyearday, yd) && !in(r->byyearday, r->nbyyearday, yd - ny - 1))
		return false;
	if (r->nbymonthday && !in(r->bymonthday, r->nbymonthday, md) && !in(r->bymonthday, r->nbymonthday, md - dim - 1))
		return false;
	if (r->nbyday) {
		int wd = day_weekday(d);
		bool ok = false;
		for (int i = 0; i < r->nbyday && !ok; i++) {
			if (r->byday[i].wd != wd)
				continue;
			int n = r->byday[i].n;
			if (!n || !ord)
				ok = true;
			else if (ord == 1)
				ok = n > 0 ? (md - 1) / 7 + 1 == n : -((dim - md) / 7 + 1) == n;
			else
				ok = n > 0 ? (yd - 1) / 7 + 1 == n : -((ny - yd) / 7 + 1) == n;
		}
		if (!ok)
			return false;
	}
	return true;
}

static int cmp_ll(const void *a, const void *b)
{
	long long x = *(const long long *)a, y = *(const long long *)b;
	return x < y ? -1 : x > y;
}

void rrule_each(const struct rrule *r0, long long dtstart, long long (*to_utc)(const void *z, long long wall), const void *z,
		long long from, long long to, rrule_fn f, void *ud)
{
	struct rrule R = *r0;
	struct walk w = { &R, dtstart, from, to, to_utc, z, f, ud, 0, false };
	int sday = (int)(dtstart >= 0 ? dtstart / 86400 : -((-dtstart + 86399) / 86400));
	long long sod = dtstart - sday * 86400LL;
	int sy, sm, smd;
	day_to_ymd(sday, &sy, &sm, &smd);
	emit(&w, dtstart); /* DTSTART is the first occurrence (RFC 5545 3.8.5.3) */
	if (w.done)
		return;
	if (R.freq < RR_DAILY) {
		/* every n seconds, minutes or hours: the BY parts limit */
		long long step = R.interval * (R.freq == RR_HOURLY ? 3600LL : R.freq == RR_MINUTELY ? 60LL : 1LL);
		long long t = dtstart + step;
		if (!R.count && from - 86400 > t)
			t += (from - 86400 - t) / step * step;
		for (long long guard = 0; !w.done && guard < 2000000; guard++, t += step) {
			int d = (int)(t / 86400);
			long long s = t - d * 86400LL;
			if (t > to + 86400 * 2 && !R.count)
				break;
			if (!day_ok(&R, d, 0) || (R.nbyhour && !in(R.byhour, R.nbyhour, (int)(s / 3600))) ||
			    (R.nbyminute && !in(R.byminute, R.nbyminute, (int)(s / 60 % 60))) ||
			    (R.nbysecond && !in(R.bysecond, R.nbysecond, (int)(s % 60))))
				continue;
			emit(&w, t);
		}
		return;
	}
	with_defaults(&R, sm, smd, day_weekday(sday));
	int hs[24], ms[60], ss[61], nh = 0, nmi = 0, nse = 0;
	if (R.nbyhour)
		memcpy(hs, R.byhour, (nh = R.nbyhour) * sizeof *hs);
	else
		hs[nh++] = (int)(sod / 3600);
	if (R.nbyminute)
		memcpy(ms, R.byminute, (nmi = R.nbyminute) * sizeof *ms);
	else
		ms[nmi++] = (int)(sod / 60 % 60);
	if (R.nbysecond)
		memcpy(ss, R.bysecond, (nse = R.nbysecond) * sizeof *ss);
	else
		ss[nse++] = (int)(sod % 60);
	if (nh * nmi * nse > 1440)
		nse = 1; /* every second of every minute: not a calendar's rule, kept to minutes */
	if (nh * nmi > 1440)
		nmi = 1;
	int ntimes = nh * nmi * nse;
	long long *set = malloc((372 * (size_t)ntimes + 1) * sizeof *set);
	if (!set)
		return;
	/* the first period, and for a rule without COUNT the one just before `from` */
	long long k = 0;
	int ws = sday - (day_weekday(sday) - R.wkst + 7) % 7;
	if (!R.count && from > dtstart) {
		int fday = (int)(from / 86400) - 1, fy, fm, fd;
		day_to_ymd(fday, &fy, &fm, &fd);
		long long gap = R.freq == RR_DAILY ? fday - sday
				: R.freq == RR_WEEKLY ? (fday - ws) / 7
				: R.freq == RR_MONTHLY ? (fy - sy) * 12LL + fm - sm
						     : fy - sy;
		if (gap > R.interval)
			k = gap / R.interval - 1;
	}
	int empty = 0, max_empty = R.freq == RR_DAILY ? 20000 : R.freq == RR_WEEKLY ? 3000 : 1000;
	for (; !w.done && empty < max_empty; k++) {
		long long step = k * R.interval;
		/* past any calendar's dates (some 8000 years): the rule ends */
		if ((R.freq == RR_DAILY ? step : R.freq == RR_WEEKLY ? step * 7 : R.freq == RR_MONTHLY ? step * 31 : step * 366) > 3000000)
			break;
		int d0, nd, ord = 0;
		if (R.freq == RR_DAILY)
			d0 = sday + (int)step, nd = 1;
		else if (R.freq == RR_WEEKLY)
			d0 = ws + (int)step * 7, nd = 7;
		else if (R.freq == RR_MONTHLY) {
			long long mm = sy * 12LL + sm - 1 + step;
			int y = (int)(mm / 12), m = (int)(mm % 12) + 1;
			d0 = day_from_ymd(y, m, 1), nd = days_in_month(y, m), ord = 1;
		} else {
			int y = sy + (int)step;
			d0 = day_from_ymd(y, 1, 1), nd = ndays_year(y);
			ord = R.nbymonth ? 1 : R.nbyweekno ? 0 : 2;
			if (R.nbyweekno && !R.nbymonth) /* its weeks: from its week 1 to the next year's */
				d0 = week1(y, R.wkst), nd = week1(y + 1, R.wkst) - d0;
		}
		if (d0 * 86400LL > to + 86400 && !R.count)
			break;
		int n = 0;
		for (int d = d0; d < d0 + nd; d++) {
			if (!day_ok(&R, d, ord))
				continue;
			for (int a = 0; a < nh; a++)
				for (int b = 0; b < nmi; b++)
					for (int c = 0; c < nse; c++)
						set[n++] = d * 86400LL + hs[a] * 3600 + ms[b] * 60 + ss[c];
		}
		qsort(set, n, sizeof *set, cmp_ll);
		if (R.nbysetpos && n) {
			long long pick[64];
			int np = 0;
			for (int i = 0; i < R.nbysetpos; i++) {
				int p = R.bysetpos[i], j = p > 0 ? p - 1 : n + p;
				if (j >= 0 && j < n)
					pick[np++] = set[j];
			}
			qsort(pick, np, sizeof *pick, cmp_ll);
			n = 0;
			for (int i = 0; i < np; i++)
				if (!n || pick[i] != set[n - 1])
					set[n++] = pick[i];
		}
		empty = n ? 0 : empty + 1;
		for (int i = 0; i < n && !w.done; i++)
			if (set[i] != dtstart)
				emit(&w, set[i]);
	}
	free(set);
}

char *rrule_with(const char *v, const char *part, const char *value)
{
	size_t cap = (v ? strlen(v) : 0) + strlen(part) + (value ? strlen(value) : 0) + 4;
	char *o = malloc(cap);
	if (!o)
		return NULL;
	o[0] = 0;
	size_t pl = strlen(part);
	for (const char *p = v; p && *p;) {
		size_t n = strcspn(p, ";");
		if (!(n > pl && p[pl] == '=' && !strncasecmp(p, part, pl))) {
			if (*o)
				strcat(o, ";");
			strncat(o, p, n);
		}
		p += n + (p[n] == ';');
	}
	if (value) {
		if (*o)
			strcat(o, ";");
		strcat(o, part);
		strcat(o, "=");
		strcat(o, value);
	}
	return o;
}
