// SPDX-License-Identifier: GPL-2.0-or-later
/* Repeat rules (spec 002 FR-030): the examples of RFC 5545 3.8.5.3, read and walked. */
#include <stdlib.h>
#include <string.h>

#include "../src/rrule.h"
#include "../src/store.h"
#include "t.h"

struct got {
	char s[2048];
	int n, max;
};

static bool take(void *ud, long long w)
{
	struct got *g = ud;
	int day = (int)(w / 86400), y, m, d;
	day_to_ymd(day, &y, &m, &d);
	long long r = w - day * 86400LL;
	size_t l = strlen(g->s);
	snprintf(g->s + l, sizeof g->s - l, "%s%04d%02d%02d", g->n ? " " : "", y, m, d);
	if (r != 9 * 3600) {
		l = strlen(g->s);
		snprintf(g->s + l, sizeof g->s - l, "T%02d", (int)(r / 3600));
	}
	return ++g->n < g->max;
}

/* the first max occurrences of rule from start (YYYYMMDD at 9:00) */
static const char *walk(const char *rule, int y, int m, int d, int max)
{
	static struct got g;
	memset(&g, 0, sizeof g);
	g.max = max;
	struct rrule r;
	if (!rrule_parse(rule, &r))
		return "(not read)";
	rrule_each(&r, day_from_ymd(y, m, d) * 86400LL + 9 * 3600, NULL, NULL, 0, 1LL << 40, take, &g);
	return g.s;
}

int main(void)
{
	CHECK_STR(walk("FREQ=DAILY;COUNT=10", 1997, 9, 2, 99),
		  "19970902 19970903 19970904 19970905 19970906 19970907 19970908 19970909 19970910 19970911");
	struct got g = { .max = 1000 };
	struct rrule r;
	CHECK(rrule_parse("FREQ=DAILY;UNTIL=19971224T000000", &r));
	rrule_each(&r, day_from_ymd(1997, 9, 2) * 86400LL + 9 * 3600, NULL, NULL, 0, 1LL << 40, take, &g);
	CHECK_INT(g.n, 113);
	CHECK_STR(walk("FREQ=DAILY;INTERVAL=10;COUNT=5", 1997, 9, 2, 99), "19970902 19970912 19970922 19971002 19971012");
	CHECK_STR(walk("FREQ=WEEKLY;COUNT=10;WKST=SU;BYDAY=TU,TH", 1997, 9, 2, 99),
		  "19970902 19970904 19970909 19970911 19970916 19970918 19970923 19970925 19970930 19971002");
	CHECK_STR(walk("FREQ=MONTHLY;COUNT=10;BYDAY=1FR", 1997, 9, 5, 99),
		  "19970905 19971003 19971107 19971205 19980102 19980206 19980306 19980403 19980501 19980605");
	CHECK_STR(walk("FREQ=MONTHLY;COUNT=6;BYDAY=-2MO", 1997, 9, 22, 99),
		  "19970922 19971020 19971117 19971222 19980119 19980216");
	CHECK_STR(walk("FREQ=MONTHLY;BYMONTHDAY=-3", 1997, 9, 28, 6), "19970928 19971029 19971128 19971229 19980129 19980226");
	CHECK_STR(walk("FREQ=YEARLY;COUNT=10;BYMONTH=6,7", 1997, 6, 10, 99),
		  "19970610 19970710 19980610 19980710 19990610 19990710 20000610 20000710 20010610 20010710");
	/* Friday the 13th (DTSTART itself excluded by the example's EXDATE: skipped here) */
	CHECK_STR(walk("FREQ=MONTHLY;BYDAY=FR;BYMONTHDAY=13", 1997, 9, 2, 6), "19970902 19980213 19980313 19981113 19990813 20001013");
	CHECK_STR(walk("FREQ=MONTHLY;BYDAY=MO,TU,WE,TH,FR;BYSETPOS=-1", 1997, 9, 30, 6),
		  "19970930 19971031 19971128 19971231 19980130 19980227");
	CHECK_STR(walk("FREQ=YEARLY;BYWEEKNO=20;BYDAY=MO", 1997, 5, 12, 3), "19970512 19980511 19990517");
	CHECK_STR(walk("FREQ=HOURLY;INTERVAL=3;UNTIL=19970902T170000", 1997, 9, 2, 99), "19970902 19970902T12 19970902T15");
	CHECK_STR(walk("FREQ=YEARLY;BYMONTH=3;BYDAY=TH", 1997, 3, 13, 7),
		  "19970313 19970320 19970327 19980305 19980312 19980319 19980326");
	CHECK_STR(walk("FREQ=WEEKLY;INTERVAL=2;COUNT=4;BYDAY=TU,SU;WKST=MO", 1997, 8, 5, 99), "19970805 19970810 19970819 19970824");
	CHECK_STR(walk("FREQ=WEEKLY;INTERVAL=2;COUNT=4;BYDAY=TU,SU;WKST=SU", 1997, 8, 5, 99), "19970805 19970817 19970819 19970831");
	CHECK_STR(walk("FREQ=MONTHLY;BYMONTHDAY=15,30;COUNT=5", 2007, 1, 15, 99), "20070115 20070130 20070215 20070315 20070330");
	CHECK_STR(walk("FREQ=YEARLY;INTERVAL=4;BYMONTH=11;BYDAY=TU;BYMONTHDAY=2,3,4,5,6,7,8", 1996, 11, 5, 3),
		  "19961105 20001107 20041102");
	CHECK_STR(walk("FREQ=MONTHLY;COUNT=3;BYDAY=TU,WE,TH;BYSETPOS=3", 1997, 9, 4, 99), "19970904 19971007 19971106");
	CHECK_STR(walk("FREQ=DAILY;BYHOUR=9,10;COUNT=4", 1997, 9, 2, 99), "19970902 19970902T10 19970903 19970903T10");
	/* a series that started long ago: its occurrences near today, without COUNT */
	{
		struct got h = { .max = 3 };
		CHECK(rrule_parse("FREQ=WEEKLY;BYDAY=MO", &r));
		long long from = day_from_ymd(2027, 3, 10) * 86400LL;
		rrule_each(&r, day_from_ymd(1990, 1, 1) * 86400LL + 9 * 3600, NULL, NULL, from, 1LL << 40, take, &h);
		CHECK_STR(h.s, "20270315 20270322 20270329");
	}
	CHECK(!rrule_parse("FREQ=MONTHLY;RSCALE=HEBREW", &r));
	CHECK(!rrule_parse("COUNT=3", &r));
	char *w = rrule_with("FREQ=WEEKLY;COUNT=10;BYDAY=TH,FR", "COUNT", NULL);
	CHECK_STR(w, "FREQ=WEEKLY;BYDAY=TH,FR");
	char *w2 = rrule_with(w, "UNTIL", "20270317T225959Z");
	CHECK_STR(w2, "FREQ=WEEKLY;BYDAY=TH,FR;UNTIL=20270317T225959Z");
	free(w), free(w2);
	/* week 1 that starts in December, the year before's last week in January (ISO weeks) */
	CHECK_STR(walk("FREQ=YEARLY;BYWEEKNO=1;BYDAY=MO", 2024, 1, 1, 5), "20240101 20241230 20251229 20270104 20280103");
	CHECK_STR(walk("FREQ=YEARLY;BYWEEKNO=53;BYDAY=FR", 2026, 1, 2, 3), "20260102 20270101 20321231");
	/* an interval past any calendar's dates: only DTSTART */
	CHECK_STR(walk("FREQ=WEEKLY;INTERVAL=306783379", 2027, 1, 4, 9), "20270104");
	CHECK_STR(walk("FREQ=DAILY;INTERVAL=2147483647", 2027, 1, 4, 9), "20270104");
	return t_done("rrule");
}
