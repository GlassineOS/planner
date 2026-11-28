// SPDX-License-Identifier: GPL-2.0-or-later
/* Time zones (tz.h). */
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "store.h"
#include "tz.h"

static long long fdiv(long long a, long long b)
{
	return a >= 0 ? a / b : -((-a + b - 1) / b);
}

static int sunday_wday(int day) /* 0 Sunday */
{
	return (day_weekday(day) + 1) % 7;
}

/* the day of rule r in year y (days since 1970) */
static int rule_day(const struct tz_rule *r, int y)
{
	int m = r->month < 1 || r->month > 12 ? 1 : r->month;
	int d1 = day_from_ymd(y, m, 1), dl = d1 + days_in_month(y, m) - 1;
	if (r->week > 0 && r->wday >= 0) {
		int d = d1 + (r->wday - sunday_wday(d1) + 7) % 7 + (r->week - 1) * 7;
		while (d > dl)
			d -= 7;
		return d;
	}
	if (r->week < 0 && r->wday >= 0) {
		int d = dl - (sunday_wday(dl) - r->wday + 7) % 7 + (r->week + 1) * 7;
		while (d < d1)
			d += 7;
		return d;
	}
	int dim = dl - d1 + 1, md = r->mday < 0 ? dim + 1 + r->mday : r->mday;
	md = md < 1 ? 1 : md > dim ? dim : md;
	int d = d1 + md - 1;
	if (r->wday >= 0)
		d += (r->wday - sunday_wday(d) + 7) % 7;
	return d;
}

static int year_of(long long wall)
{
	int y, m, d;
	day_to_ymd((int)fdiv(wall, 86400), &y, &m, &d);
	return y;
}

/* the latest onset of o at or before utc, as UTC; false: none */
static bool onset_le(const struct tz_obs *o, long long utc, long long *out)
{
	bool got = false;
	long long best = 0;
#define TAKE(w)                                                                                                        \
	do {                                                                                                           \
		long long u_ = (w) - o->from;                                                                         \
		if (u_ <= utc && u_ <= o->until && (!got || u_ > best))                                               \
			best = u_, got = true;                                                                         \
	} while (0)
	if (o->start != LLONG_MIN)
		TAKE(o->start);
	for (int i = 0; i < o->nrdate; i++)
		TAKE(o->rdate[i]);
	if (o->yearly) {
		int y = year_of(utc + o->from), y0 = o->start == LLONG_MIN ? INT_MIN : year_of(o->start);
		for (int yy = y + 1; yy >= y - 1; yy--) {
			if (yy < y0)
				break;
			long long w = rule_day(&o->r, yy) * 86400LL + o->r.at;
			if (o->start != LLONG_MIN && w < o->start)
				continue;
			TAKE(w);
		}
	}
#undef TAKE
	*out = best;
	return got;
}

int tz_offset(const struct tz *z, long long utc)
{
	if (!z)
		return 0;
	if (z->ntt && (utc < z->tt[z->ntt - 1] || !z->no)) {
		int lo = 0, hi = z->ntt - 1, k = -1;
		while (lo <= hi) {
			int mid = (lo + hi) / 2;
			if (z->tt[mid] <= utc)
				k = mid, lo = mid + 1;
			else
				hi = mid - 1;
		}
		return k < 0 ? z->off0 : z->toff[k];
	}
	bool got = false;
	long long best = 0;
	int off = z->ntt ? z->toff[z->ntt - 1] : z->off0;
	for (int i = 0; i < z->no; i++) {
		long long u;
		if (onset_le(&z->o[i], utc, &u) && (!got || u > best))
			best = u, got = true, off = z->o[i].to;
	}
	if (!got && !z->ntt && z->no) {
		/* before every onset: the offset the earliest one comes from */
		const struct tz_obs *e = &z->o[0];
		for (int i = 1; i < z->no; i++)
			if (z->o[i].start < e->start)
				e = &z->o[i];
		off = e->from;
	}
	return off;
}

long long tz_to_utc(const struct tz *z, long long wall)
{
	if (!z)
		return wall;
	int a = tz_offset(z, wall - 86400), b = tz_offset(z, wall + 86400);
	long long ua = wall - a, ub = wall - b;
	bool va = tz_offset(z, ua) == a, vb = tz_offset(z, ub) == b;
	if (va && vb)
		return ua < ub ? ua : ub;
	if (va)
		return ua;
	if (vb)
		return ub;
	return ua; /* in the gap: the offset before it */
}

void tz_free(struct tz *z)
{
	if (!z)
		return;
	for (int i = 0; i < z->no; i++)
		free(z->o[i].rdate);
	free(z->o);
	free(z->tt);
	free(z->toff);
	free(z);
}

static struct tz_obs *obs_add(struct tz *z)
{
	struct tz_obs *o = realloc(z->o, (z->no + 1) * sizeof *o);
	if (!o)
		return NULL;
	z->o = o;
	o = &z->o[z->no++];
	memset(o, 0, sizeof *o);
	o->start = LLONG_MIN;
	o->until = LLONG_MAX;
	o->r.wday = -1;
	return o;
}

bool tz_parse_offset(const char *s, int *off)
{
	int sign = 1, hh = 0, mm = 0, ss = 0;
	while (*s == ' ')
		s++;
	if (*s == '+' || *s == '-')
		sign = *s++ == '-' ? -1 : 1;
	else
		return false;
	if (sscanf(s, "%2d%2d", &hh, &mm) != 2)
		return false;
	if (isdigit((unsigned char)s[4]))
		sscanf(s + 4, "%2d", &ss);
	*off = sign * (hh * 3600 + mm * 60 + ss);
	return true;
}

int tz_parse_value(const char *v, long long *wall)
{
	int y, m, d, hh = 0, mi = 0, ss = 0;
	if (sscanf(v, "%4d%2d%2d", &y, &m, &d) != 3 || m < 1 || m > 12 || d < 1 || d > 31)
		return -1;
	long long day = day_from_ymd(y, m, d);
	if (v[8] != 'T') {
		*wall = day * 86400;
		return 0;
	}
	if (sscanf(v + 9, "%2d%2d%2d", &hh, &mi, &ss) < 2)
		return -1;
	*wall = day * 86400 + hh * 3600 + mi * 60 + ss;
	return v[15] == 'Z' ? 2 : 1;
}

static const char *WD[] = { "SU", "MO", "TU", "WE", "TH", "FR", "SA" };

/* a VTIMEZONE observance's RRULE: yearly onsets only */
static bool obs_rule(struct tz_obs *o, const char *v)
{
	if (!strstr(v, "FREQ=YEARLY"))
		return false;
	o->yearly = true;
	o->r.week = 0;
	o->r.mday = 0;
	o->r.wday = -1;
	int sd = -1, minmd = 0, negmd = 0;
	if (o->start != LLONG_MIN) {
		int y, m, d;
		day_to_ymd((int)fdiv(o->start, 86400), &y, &m, &d);
		o->r.month = m;
		sd = d;
		o->r.at = (int)(o->start - fdiv(o->start, 86400) * 86400);
	}
	for (const char *p = v; p && *p; p = strchr(p, ';') ? strchr(p, ';') + 1 : NULL) {
		if (!strncmp(p, "BYMONTH=", 8))
			o->r.month = atoi(p + 8);
		else if (!strncmp(p, "BYDAY=", 6)) {
			const char *q = p + 6;
			int n = 0;
			if (*q == '+' || *q == '-' || isdigit((unsigned char)*q)) {
				n = atoi(q);
				q += (*q == '+' || *q == '-');
				while (isdigit((unsigned char)*q))
					q++;
			}
			for (int i = 0; i < 7; i++)
				if (!strncmp(q, WD[i], 2))
					o->r.wday = i;
			o->r.week = n;
		} else if (!strncmp(p, "BYMONTHDAY=", 11)) {
			for (const char *q = p + 11; *q && *q != ';';) {
				int md = atoi(q);
				if (md > 0 && (!minmd || md < minmd))
					minmd = md;
				if (md < 0 && (!negmd || md < negmd))
					negmd = md;
				while (*q && *q != ',' && *q != ';')
					q++;
				if (*q == ',')
					q++;
			}
		} else if (!strncmp(p, "UNTIL=", 6)) {
			long long w;
			int k = tz_parse_value(p + 6, &w);
			if (k == 2)
				o->until = w;
			else if (k >= 0)
				o->until = w - o->from;
		}
	}
	if (o->r.wday >= 0 && !o->r.week) /* BYDAY=SU;BYMONTHDAY=8,...: the first Sunday on or after */
		o->r.mday = minmd ? minmd : negmd ? negmd : 1;
	else if (o->r.wday < 0)
		o->r.mday = minmd ? minmd : sd > 0 ? sd : 1;
	return true;
}

struct tz *tz_from_vtimezone(const char *lines)
{
	struct tz *z = calloc(1, sizeof *z);
	if (!z)
		return NULL;
	struct tz_obs *o = NULL;
	char *rule = NULL;
	char *t = strdup(lines ? lines : "");
	for (char *l = t, *e; l && *l; l = e) {
		e = strchr(l, '\n');
		if (e)
			*e++ = 0;
		char *c = strchr(l, ':');
		if (!c)
			continue;
		*c = 0;
		char *name = l, *val = c + 1, *semi = strchr(name, ';');
		if (semi)
			*semi = 0;
		size_t vl = strlen(val);
		while (vl && val[vl - 1] == '\r')
			val[--vl] = 0;
		if (!strcmp(name, "TZID") && !o)
			snprintf(z->id, sizeof z->id, "%s", val);
		else if (!strcmp(name, "BEGIN") && (!strcmp(val, "STANDARD") || !strcmp(val, "DAYLIGHT"))) {
			o = obs_add(z);
			if (o)
				o->dst = !strcmp(val, "DAYLIGHT");
			free(rule);
			rule = NULL;
		} else if (!o)
			continue;
		else if (!strcmp(name, "END")) {
			if (rule)
				obs_rule(o, rule);
			free(rule);
			rule = NULL;
			o = NULL;
		} else if (!strcmp(name, "DTSTART"))
			tz_parse_value(val, &o->start);
		else if (!strcmp(name, "TZOFFSETFROM"))
			tz_parse_offset(val, &o->from);
		else if (!strcmp(name, "TZOFFSETTO"))
			tz_parse_offset(val, &o->to);
		else if (!strcmp(name, "TZNAME"))
			snprintf(o->name, sizeof o->name, "%s", val);
		else if (!strcmp(name, "RRULE")) {
			free(rule);
			rule = strdup(val);
		} else if (!strcmp(name, "RDATE"))
			for (char *q = val; *q;) {
				long long w;
				if (tz_parse_value(q, &w) >= 0) {
					long long *r = realloc(o->rdate, (o->nrdate + 1) * sizeof *r);
					if (r) {
						o->rdate = r;
						r[o->nrdate++] = w;
					}
				}
				q += strcspn(q, ",");
				q += *q == ',';
			}
	}
	free(rule);
	free(t);
	if (!z->no) {
		tz_free(z);
		return NULL;
	}
	/* before every onset: the earliest observance's offset from */
	z->off0 = z->o[0].from;
	long long first = z->o[0].start;
	for (int i = 1; i < z->no; i++)
		if (z->o[i].start < first)
			first = z->o[i].start, z->off0 = z->o[i].from;
	return z;
}

/* ---- POSIX TZ strings ("CET-1CEST,M3.5.0,M10.5.0/3") ---- */

static const char *posix_name(const char *s, char *out, size_t n)
{
	size_t k = 0;
	if (*s == '<') {
		for (s++; *s && *s != '>'; s++)
			if (k + 1 < n)
				out[k++] = *s;
		s += *s == '>';
	} else
		for (; isalpha((unsigned char)*s); s++)
			if (k + 1 < n)
				out[k++] = *s;
	out[k] = 0;
	return s;
}

static const char *posix_time(const char *s, int *out) /* [+-]hh[:mm[:ss]], seconds */
{
	int sign = 1, h = 0, m = 0, sec = 0;
	if (*s == '+' || *s == '-')
		sign = *s++ == '-' ? -1 : 1;
	if (!isdigit((unsigned char)*s))
		return NULL;
	h = (int)strtol(s, (char **)&s, 10);
	if (*s == ':') {
		m = (int)strtol(s + 1, (char **)&s, 10);
		if (*s == ':')
			sec = (int)strtol(s + 1, (char **)&s, 10);
	}
	*out = sign * (h * 3600 + m * 60 + sec);
	return s;
}

static const char *posix_rule(const char *s, struct tz_rule *r)
{
	r->at = 7200;
	r->wday = -1;
	r->week = 0;
	r->mday = 0;
	if (*s == 'M') {
		int m, w, d, used = 0;
		if (sscanf(s + 1, "%d.%d.%d%n", &m, &w, &d, &used) != 3)
			return NULL;
		r->month = m, r->week = w == 5 ? -1 : w, r->wday = d;
		s += 1 + used;
	} else if (*s == 'J' || isdigit((unsigned char)*s)) {
		bool j = *s == 'J';
		int n = (int)strtol(s + j, (char **)&s, 10);
		/* Jn: 1..365, February 29 never counted; n: 0..365, approximated the same */
		static const int cum[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365 };
		int doy = j ? n : n + 1, m = 1;
		while (m < 12 && doy > cum[m])
			m++;
		r->month = m, r->mday = doy - cum[m - 1];
	} else
		return NULL;
	if (*s == '/') {
		s = posix_time(s + 1, &r->at);
		if (!s)
			return NULL;
	}
	return s;
}

struct tz *tz_from_posix(const char *s)
{
	if (!s || !*s)
		return NULL;
	struct tz *z = calloc(1, sizeof *z);
	if (!z)
		return NULL;
	snprintf(z->id, sizeof z->id, "%s", s);
	char sn[16], dn[16];
	int so, dof;
	const char *p = posix_name(s, sn, sizeof sn);
	if (!*sn || !(p = posix_time(p, &so)))
		goto bad;
	z->off0 = -so;
	if (!*p)
		return z;
	p = posix_name(p, dn, sizeof dn);
	if (!*dn)
		goto bad;
	dof = so - 3600;
	if (*p && *p != ',' && !(p = posix_time(p, &dof)))
		goto bad;
	struct tz_rule a = { 3, 2, 0, 0, 7200 }, b = { 11, 1, 0, 0, 7200 }; /* POSIX's US default */
	if (*p == ',') {
		if (!(p = posix_rule(p + 1, &a)) || *p != ',' || !(p = posix_rule(p + 1, &b)))
			goto bad;
	}
	struct tz_obs *d = obs_add(z), *st = d ? obs_add(z) : NULL;
	if (!st)
		goto bad;
	d = &z->o[0];
	*d = (struct tz_obs){ .from = -so, .to = -dof, .dst = true, .start = LLONG_MIN, .yearly = true, .r = a,
			      .until = LLONG_MAX };
	*st = (struct tz_obs){ .from = -dof, .to = -so, .start = LLONG_MIN, .yearly = true, .r = b, .until = LLONG_MAX };
	snprintf(d->name, sizeof d->name, "%s", dn);
	snprintf(st->name, sizeof st->name, "%s", sn);
	return z;
bad:
	tz_free(z);
	return NULL;
}

/* ---- zoneinfo ---- */

static long long be(const unsigned char *d, int n)
{
	unsigned long long v = 0;
	for (int i = 0; i < n; i++)
		v = v << 8 | d[i];
	if (n == 4)
		return (int32_t)(uint32_t)v;
	return (long long)v;
}

struct tz *tz_from_tzif(const char *id, const unsigned char *d, unsigned long len)
{
	if (len < 44 || memcmp(d, "TZif", 4))
		return NULL;
	const unsigned char *h = d;
	int ver = d[4];
	int sz = 4;
	unsigned long off = 0;
	for (int pass = 0; pass < 2; pass++) {
		if (off + 44 > len || memcmp(d + off, "TZif", 4))
			return NULL;
		h = d + off;
		long long isut = be(h + 20, 4), isstd = be(h + 24, 4), leap = be(h + 28, 4), timecnt = be(h + 32, 4),
			  typecnt = be(h + 36, 4), charcnt = be(h + 40, 4);
		unsigned long body = timecnt * sz + timecnt + typecnt * 6 + charcnt + leap * (sz + 4) + isstd + isut;
		if (timecnt < 0 || typecnt <= 0 || isut < 0 || isstd < 0 || leap < 0 || charcnt < 0 || timecnt > 100000 ||
		    typecnt > 256 || leap > 100000 || charcnt > 100000 || isut > 256 || isstd > 256 || off + 44 + body > len)
			return NULL;
		if (pass == 0 && ver >= '2') {
			off += 44 + body;
			sz = 8;
			continue;
		}
		const unsigned char *p = h + 44, *idx = p + timecnt * sz, *types = idx + timecnt;
		struct tz *z = calloc(1, sizeof *z);
		if (!z)
			return NULL;
		snprintf(z->id, sizeof z->id, "%s", id);
		z->tt = malloc((timecnt ? timecnt : 1) * sizeof *z->tt);
		z->toff = malloc((timecnt ? timecnt : 1) * sizeof *z->toff);
		if (!z->tt || !z->toff) {
			tz_free(z);
			return NULL;
		}
		for (long long i = 0; i < timecnt; i++) {
			int ti = idx[i] < typecnt ? idx[i] : 0;
			z->tt[i] = be(p + i * sz, sz);
			z->toff[i] = (int)be(types + ti * 6, 4);
		}
		z->ntt = (int)timecnt;
		/* before the first transition: the first standard-time type (RFC 8536 3.2) */
		z->off0 = (int)be(types, 4);
		for (long long i = 0; i < typecnt; i++)
			if (!types[i * 6 + 4]) {
				z->off0 = (int)be(types + i * 6, 4);
				break;
			}
		unsigned long end = (unsigned long)(h - d) + 44 + body;
		if (sz == 8 && end < len && d[end] == '\n') {
			const char *f = (const char *)d + end + 1;
			size_t n = 0;
			while (end + 1 + n < len && f[n] != '\n')
				n++;
			char *ps = strndup(f, n);
			struct tz *r = ps && *ps ? tz_from_posix(ps) : NULL;
			if (r) {
				/* the rule after the last transition */
				z->o = r->o, z->no = r->no;
				r->o = NULL, r->no = 0;
			}
			tz_free(r);
			free(ps);
		}
		return z;
	}
	return NULL;
}

static unsigned char *slurp(const char *path, unsigned long *len)
{
	FILE *f = fopen(path, "rbe");
	if (!f)
		return NULL;
	unsigned char *b = NULL;
	unsigned long n = 0, cap = 0;
	for (;;) {
		if (n == cap) {
			cap = cap ? cap * 2 : 8192;
			unsigned char *c = cap > (1 << 22) ? NULL : realloc(b, cap);
			if (!c) {
				free(b);
				fclose(f);
				return NULL;
			}
			b = c;
		}
		size_t k = fread(b + n, 1, cap - n, f);
		if (!k)
			break;
		n += k;
	}
	fclose(f);
	*len = n;
	return b;
}

static struct tz *tzif_file(const char *id, const char *path)
{
	unsigned long n;
	unsigned char *d = slurp(path, &n);
	struct tz *z = d ? tz_from_tzif(id, d, n) : NULL;
	free(d);
	return z;
}

static bool zone_name_ok(const char *n)
{
	if (!*n || *n == '/' || strstr(n, ".."))
		return false;
	for (; *n; n++)
		if (!isalnum((unsigned char)*n) && !strchr("/_-+", *n))
			return false;
	return true;
}

static struct tz *zoneinfo(const char *name)
{
	if (!zone_name_ok(name))
		return NULL;
	const char *dir = getenv("TZDIR");
	char p[512];
	snprintf(p, sizeof p, "%s/%s", dir && *dir ? dir : "/usr/share/zoneinfo", name);
	return tzif_file(name, p);
}

/* the Windows names Outlook and Exchange write, for the zones people use most */
static const char *const WIN[][2] = {
	{ "W. Europe Standard Time", "Europe/Berlin" },
	{ "Romance Standard Time", "Europe/Paris" },
	{ "Central Europe Standard Time", "Europe/Budapest" },
	{ "Central European Standard Time", "Europe/Warsaw" },
	{ "GMT Standard Time", "Europe/London" },
	{ "GTB Standard Time", "Europe/Bucharest" },
	{ "FLE Standard Time", "Europe/Kiev" },
	{ "E. Europe Standard Time", "Europe/Chisinau" },
	{ "Russian Standard Time", "Europe/Moscow" },
	{ "Eastern Standard Time", "America/New_York" },
	{ "Central Standard Time", "America/Chicago" },
	{ "Mountain Standard Time", "America/Denver" },
	{ "US Mountain Standard Time", "America/Phoenix" },
	{ "Pacific Standard Time", "America/Los_Angeles" },
	{ "Alaskan Standard Time", "America/Anchorage" },
	{ "Hawaiian Standard Time", "Pacific/Honolulu" },
	{ "Atlantic Standard Time", "America/Halifax" },
	{ "E. South America Standard Time", "America/Sao_Paulo" },
	{ "India Standard Time", "Asia/Kolkata" },
	{ "China Standard Time", "Asia/Shanghai" },
	{ "Tokyo Standard Time", "Asia/Tokyo" },
	{ "Korea Standard Time", "Asia/Seoul" },
	{ "Singapore Standard Time", "Asia/Singapore" },
	{ "AUS Eastern Standard Time", "Australia/Sydney" },
	{ "New Zealand Standard Time", "Pacific/Auckland" },
	{ "UTC", "Etc/UTC" },
};

struct tz *tz_system(const char *name)
{
	if (!name || !*name)
		return NULL;
	for (size_t i = 0; i < sizeof WIN / sizeof *WIN; i++)
		if (!strcmp(name, WIN[i][0])) {
			struct tz *z = zoneinfo(WIN[i][1]);
			if (z)
				snprintf(z->id, sizeof z->id, "%s", name);
			return z;
		}
	/* "Europe/Berlin"; a vendor prefix taken off a component at a time */
	for (const char *n = name; n && *n; n = strchr(n + 1, '/')) {
		const char *t = *n == '/' ? n + 1 : n;
		struct tz *z = zoneinfo(t);
		if (z) {
			snprintf(z->id, sizeof z->id, "%s", name);
			return z;
		}
	}
	return NULL;
}

/* ---- a VTIMEZONE for a zone ---- */

__attribute__((format(printf, 3, 4)))
static void add(char **b, size_t *n, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	char t[512];
	int k = vsnprintf(t, sizeof t, fmt, ap);
	va_end(ap);
	if (k < 0)
		return;
	if (k >= (int)sizeof t)
		k = sizeof t - 1;
	char *p = realloc(*b, *n + k + 1);
	if (!p)
		return;
	memcpy(p + *n, t, k + 1);
	*b = p;
	*n += k;
}

static void fmt_off(char *o, int off)
{
	int a = off < 0 ? -off : off;
	if (a % 60)
		sprintf(o, "%c%02d%02d%02d", off < 0 ? '-' : '+', a / 3600, a / 60 % 60, a % 60);
	else
		sprintf(o, "%c%02d%02d", off < 0 ? '-' : '+', a / 3600, a / 60 % 60);
}

char *tz_vtimezone(const struct tz *z)
{
	char *b = NULL;
	size_t n = 0;
	add(&b, &n, "BEGIN:VTIMEZONE\n");
	/* a TZID with characters a parameter can't hold bare is quoted where it is named */
	add(&b, &n, "TZID:%s\n", z->id);
	int nr = 0;
	for (int i = 0; i < z->no; i++)
		nr += z->o[i].yearly;
	if (nr == 2 && z->no == 2) {
		for (int i = 0; i < 2; i++) {
			const struct tz_obs *o = &z->o[i];
			/* a change time past midnight either way (POSIX "/26", "/-1"): on the day it falls on */
			int sh = o->r.at >= 0 ? o->r.at / 86400 : -((-o->r.at + 86399) / 86400), at = o->r.at - sh * 86400;
			int day = rule_day(&o->r, 1970) + sh, y, m, d;
			day_to_ymd(day, &y, &m, &d);
			char f[16], t[16];
			fmt_off(f, o->from);
			fmt_off(t, o->to);
			add(&b, &n, "BEGIN:%s\n", o->dst ? "DAYLIGHT" : "STANDARD");
			add(&b, &n, "DTSTART:%04d%02d%02dT%02d%02d%02d\n", y, m, d, at / 3600, at / 60 % 60, at % 60);
			if (sh && o->r.wday >= 0 && o->r.week) {
				/* the nth weekday, a day or more on: that weekday among the month days it can be */
				int wd = ((o->r.wday + sh) % 7 + 7) % 7, lo = o->r.week > 0 ? 7 * (o->r.week - 1) + 1 + sh : 7 * o->r.week + sh;
				char md[64] = "";
				for (int k = lo; k < lo + 7; k++)
					if (k && k >= -31 && k <= 31)
						snprintf(md + strlen(md), sizeof md - strlen(md), "%s%d", *md ? "," : "", k);
				add(&b, &n, "RRULE:FREQ=YEARLY;BYMONTH=%d;BYDAY=%s;BYMONTHDAY=%s\n", o->r.month, WD[wd], md);
			} else if (o->r.wday >= 0 && o->r.week)
				add(&b, &n, "RRULE:FREQ=YEARLY;BYMONTH=%d;BYDAY=%d%s\n", o->r.month, o->r.week, WD[o->r.wday]);
			else if (o->r.wday >= 0)
				add(&b, &n, "RRULE:FREQ=YEARLY;BYMONTH=%d;BYDAY=%s;BYMONTHDAY=%d,%d,%d,%d,%d,%d,%d\n", o->r.month,
				    WD[o->r.wday], o->r.mday, o->r.mday + 1, o->r.mday + 2, o->r.mday + 3, o->r.mday + 4,
				    o->r.mday + 5, o->r.mday + 6);
			else
				add(&b, &n, "RRULE:FREQ=YEARLY;BYMONTH=%d;BYMONTHDAY=%d\n", o->r.month, o->r.mday);
			add(&b, &n, "TZOFFSETFROM:%s\nTZOFFSETTO:%s\n", f, t);
			if (o->name[0] && isalpha((unsigned char)o->name[0]))
				add(&b, &n, "TZNAME:%s\n", o->name);
			add(&b, &n, "END:%s\n", o->dst ? "DAYLIGHT" : "STANDARD");
		}
	} else {
		/* no daylight saving time now: one observance with today's offset */
		int off = tz_offset(z, (long long)time(NULL));
		char f[16];
		fmt_off(f, off);
		add(&b, &n, "BEGIN:STANDARD\nDTSTART:19700101T000000\nTZOFFSETFROM:%s\nTZOFFSETTO:%s\nEND:STANDARD\n", f, f);
	}
	add(&b, &n, "END:VTIMEZONE\n");
	return b;
}

/* ---- the device's zone ---- */

static struct tz *local_z;
static char local_src[600];

const struct tz *tz_local(bool *changed)
{
	char src[600] = "";
	const char *e = getenv("GLASSINE_PLANNER_TZ");
	if (!e || !*e)
		e = getenv("TZ");
	struct stat st;
	if (e && *e)
		snprintf(src, sizeof src, "env %s", e);
	else {
		char l[512];
		ssize_t k = readlink("/etc/localtime", l, sizeof l - 1);
		long long mt = stat("/etc/localtime", &st) == 0 ? (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec : 0;
		if (k > 0)
			l[k] = 0;
		else
			l[0] = 0;
		snprintf(src, sizeof src, "file %lld %s", mt, l);
	}
	if (changed)
		*changed = local_z && strcmp(src, local_src);
	if (local_z && !strcmp(src, local_src))
		return local_z;
	struct tz *z = NULL;
	if (e && *e) {
		const char *v = *e == ':' ? e + 1 : e;
		if (*v == '/')
			z = tzif_file(v, v);
		else {
			z = zoneinfo(v);
			if (!z)
				z = tz_from_posix(v);
		}
	} else {
		char l[512];
		ssize_t k = readlink("/etc/localtime", l, sizeof l - 1);
		const char *name = NULL;
		if (k > 0) {
			l[k] = 0;
			const char *zi = strstr(l, "zoneinfo/");
			name = zi ? zi + 9 : NULL;
		}
		char tzn[128] = "";
		if (!name) {
			FILE *f = fopen("/etc/timezone", "re");
			if (f) {
				if (fscanf(f, "%127s", tzn) == 1)
					name = tzn;
				fclose(f);
			}
		}
		/* a copy of the zone without its name: named for what it is (its VTIMEZONE carries
		 * the rules to other devices) */
		z = tzif_file(name ? name : "localtime", "/etc/localtime");
	}
	if (!z) {
		z = calloc(1, sizeof *z);
		if (z)
			snprintf(z->id, sizeof z->id, "UTC");
	}
	if (z) {
		/* the zone before stays: a store converts its entries from it (store_tz_check) */
		local_z = z;
		snprintf(local_src, sizeof local_src, "%s", src);
	}
	return local_z;
}
