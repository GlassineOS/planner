// SPDX-License-Identifier: GPL-2.0-or-later
/* Repeating events (spec 002 FR-030 to FR-037): series from other apps with removed and added
 * dates and exceptions shown on the right days over two years; each scope for a move, a delete
 * and a title change, checked in the calendar objects written; an occurrence changed in the
 * views kept as its exception; the journal keeping a series and its exceptions apart; repeating
 * to-dos and search. The calendar objects are made up, in the shapes a desktop calendar, a phone
 * and a holiday calendar write them. */
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/store.h"
#include "t.h"

#define BERLIN "CET-1CEST,M3.5.0,M10.5.0/3"

static char *unfold(const char *t)
{
	char *o = malloc(strlen(t) + 1), *q = o;
	for (const char *p = t; *p; p++) {
		if (*p == '\r')
			continue;
		if (*p == '\n' && (p[1] == ' ' || p[1] == '\t')) {
			p++;
			continue;
		}
		*q++ = *p;
	}
	*q = 0;
	return o;
}

static int count(const char *u, const char *l)
{
	int n = 0;
	size_t k = strlen(l);
	for (const char *p = u; (p = strstr(p, l)); p++)
		if ((p == u || p[-1] == '\n') && (p[k] == '\n' || l[k - 1] == ':' || l[k - 1] == ';'))
			n++;
	return n;
}

/* the event titled t on day d: its start (minutes), -1 none */
static int on(struct store *s, int d, const char *t)
{
	struct entry *e[64];
	int n = store_events(s, d, e, 64);
	for (int i = 0; i < n; i++)
		if (e[i]->f.value && !strcmp(e[i]->f.value, t) && e[i]->per.start == d)
			return e[i]->allday ? 0 : e[i]->start;
	return -1;
}

static struct entry *occ(struct store *s, int d, const char *t)
{
	struct entry *e[64];
	int n = store_events(s, d, e, 64);
	for (int i = 0; i < n; i++)
		if (e[i]->f.value && !strcmp(e[i]->f.value, t) && e[i]->per.start == d)
			return e[i];
	return NULL;
}

static int D(int y, int m, int d)
{
	return day_from_ymd(y, m, d);
}

/* a weekly meeting as a desktop calendar writes it: in Berlin, one Monday removed, one moved
 * (with its own place), an extra Wednesday added */
#define WEEKLY \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Desktop Calendar//EN\r\n" \
	"BEGIN:VEVENT\r\nUID:weekly-1@desktop.example.org\r\nDTSTAMP:20270101T090000Z\r\n" \
	"DTSTART;TZID=Europe/Berlin:20270104T090000\r\nDTEND;TZID=Europe/Berlin:20270104T100000\r\n" \
	"RRULE:FREQ=WEEKLY;BYDAY=MO\r\nEXDATE;TZID=Europe/Berlin:20270118T090000\r\n" \
	"RDATE;TZID=Europe/Berlin:20270120T090000\r\nSUMMARY:team meeting\r\n" \
	"ATTENDEE;CN=Sam:mailto:sam@example.org\r\nEND:VEVENT\r\n" \
	"BEGIN:VEVENT\r\nUID:weekly-1@desktop.example.org\r\nDTSTAMP:20270101T090000Z\r\n" \
	"RECURRENCE-ID;TZID=Europe/Berlin:20270125T090000\r\n" \
	"DTSTART;TZID=Europe/Berlin:20270125T110000\r\nDTEND;TZID=Europe/Berlin:20270125T120000\r\n" \
	"SUMMARY:team meeting\r\nLOCATION:room 3\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"

/* a holiday calendar's yearly all-day event; a phone's floating monthly one (second Tuesday,
 * ten times); a rule the planner can't pick (every second Thursday) */
#define OTHERS \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Holidays//EN\r\n" \
	"BEGIN:VEVENT\r\nUID:may-day@holidays.example.org\r\nDTSTAMP:20200101T000000Z\r\n" \
	"DTSTART;VALUE=DATE:20200501\r\nDTEND;VALUE=DATE:20200502\r\nRRULE:FREQ=YEARLY\r\n" \
	"SUMMARY:may day\r\nEND:VEVENT\r\n" \
	"BEGIN:VEVENT\r\nUID:club-1@phone.example.org\r\nDTSTAMP:20270101T000000Z\r\n" \
	"DTSTART:20270112T190000\r\nDTEND:20270112T210000\r\nRRULE:FREQ=MONTHLY;BYDAY=2TU;COUNT=10\r\n" \
	"SUMMARY:book club\r\nEND:VEVENT\r\n" \
	"BEGIN:VEVENT\r\nUID:fort-1@phone.example.org\r\nDTSTAMP:20270101T000000Z\r\n" \
	"DTSTART:20270107T080000\r\nDTEND:20270107T083000\r\nRRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=TH\r\n" \
	"SUMMARY:bins out\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"

static void load(struct store *s)
{
	store_init(s, NULL);
	CHECK(store_parse_ics(s, WEEKLY));
	CHECK(store_parse_ics(s, OTHERS));
}

int main(void)
{
	setenv("GLASSINE_PLANNER_TZ", BERLIN, 1);

	/* ---- shown on the right days over two years (FR-030) ---- */
	{
		struct store s;
		load(&s);
		int mondays = 0, other = 0;
		for (int d = D(2027, 1, 1); d < D(2029, 1, 1); d++) {
			int t = on(&s, d, "team meeting");
			int y, m, dd;
			day_to_ymd(d, &y, &m, &dd);
			if (d == D(2027, 1, 18))
				CHECK_INT(t, -1); /* removed */
			else if (d == D(2027, 1, 25))
				CHECK_INT(t, 11 * 60); /* its exception */
			else if (d == D(2027, 1, 20))
				CHECK_INT(t, 9 * 60); /* added */
			else if ((d + 3) % 7 == 0 && d >= D(2027, 1, 4)) { /* a Monday (1970-01-01 a Thursday) */
				CHECK_INT(t, 9 * 60);
				mondays += t == 9 * 60;
			} else
				other += t != -1;
			int md = on(&s, d, "may day");
			CHECK_INT(md, m == 5 && dd == 1 ? 0 : -1);
		}
		CHECK_INT(other, 0);
		CHECK(mondays > 100);
		/* summer: still 9:00 on the clock */
		CHECK_INT(on(&s, D(2027, 7, 5), "team meeting"), 9 * 60);
		/* the exception keeps its own place; the series' attendee is the exception's too */
		struct entry *ex = occ(&s, D(2027, 1, 25), "team meeting");
		CHECK(ex && ex->has_rid && ex->xf[0].value && !strcmp(ex->xf[0].value, "room 3"));
		/* the monthly one: second Tuesdays, ten of them; it started long ago: may day 2020 on */
		CHECK_INT(on(&s, D(2027, 2, 9), "book club"), 19 * 60);
		CHECK_INT(on(&s, D(2027, 10, 12), "book club"), 19 * 60);
		CHECK_INT(on(&s, D(2027, 11, 9), "book club"), -1);
		CHECK_INT(on(&s, D(2027, 2, 2), "book club"), -1);
		CHECK_INT(on(&s, D(2021, 5, 1), "may day"), 0);
		CHECK_INT(on(&s, D(2027, 1, 21), "bins out"), 8 * 60);
		CHECK_INT(on(&s, D(2027, 1, 14), "bins out"), -1);
		/* every occurrence is an event of its own (FR-031): one id each, the same each time */
		struct entry *a = occ(&s, D(2027, 2, 1), "team meeting"), *b = occ(&s, D(2027, 2, 8), "team meeting");
		CHECK(a && b && a->id != b->id && store_get(&s, a->id) == a && occ(&s, D(2027, 2, 1), "team meeting") == a);
		/* a series in another zone: the device in New York shows it at 3:00 */
		setenv("GLASSINE_PLANNER_TZ", "EST5EDT,M3.2.0,M11.1.0", 1);
		store_tz_check(&s);
		CHECK_INT(on(&s, D(2027, 2, 1), "team meeting"), 3 * 60);
		CHECK_INT(on(&s, D(2027, 1, 25), "team meeting"), 5 * 60);
		setenv("GLASSINE_PLANNER_TZ", BERLIN, 1);
		store_tz_check(&s);
		CHECK_INT(on(&s, D(2027, 2, 1), "team meeting"), 9 * 60);

		/* unchanged, everything is written back as it came */
		char *u = unfold(store_ics(&s));
		CHECK(count(u, "RRULE:FREQ=WEEKLY;BYDAY=MO") == 1 && count(u, "EXDATE;TZID=Europe/Berlin:20270118T090000") == 1);
		CHECK(count(u, "RDATE;TZID=Europe/Berlin:20270120T090000") == 1);
		CHECK(count(u, "RECURRENCE-ID;TZID=Europe/Berlin:20270125T090000") == 1);
		CHECK(count(u, "RRULE:FREQ=MONTHLY;BYDAY=2TU;COUNT=10") == 1 && count(u, "UID:weekly-1@desktop.example.org") == 2);
		free(u);
		store_free(&s);
	}

	/* ---- an occurrence changed in the views: This event (FR-033) ---- */
	{
		struct store s;
		load(&s);
		/* laid out by the views (its words placed): not a change */
		struct entry *lo = occ(&s, D(2027, 2, 15), "team meeting");
		struct pl_word lw[1] = { { .start = 0, .len = 4, .set = true, .box = { 0, 4, 40, 20 } } };
		field_set_words(&lo->f, lw, 1);
		CHECK(store_note(&s, lo->id) && store_get(&s, lo->id)->series);
		struct entry *o = occ(&s, D(2027, 2, 1), "team meeting");
		CHECK(o && store_series_of(&s, o, NULL) != NULL);
		uint32_t id = o->id;
		o->start = 11 * 60, o->end = 12 * 60;
		CHECK(store_note(&s, id));
		CHECK_INT(on(&s, D(2027, 2, 1), "team meeting"), 11 * 60);
		CHECK_INT(on(&s, D(2027, 2, 8), "team meeting"), 9 * 60);
		CHECK(store_get(&s, id) && store_get(&s, id)->has_rid);
		char *u = unfold(store_ics(&s));
		CHECK(count(u, "RECURRENCE-ID;TZID=Europe/Berlin:20270201T090000") == 1);
		CHECK_INT(count(u, "RECURRENCE-ID;TZID=Europe/Berlin:20270215T090000"), 0);
		CHECK(count(u, "DTSTART;TZID=Europe/Berlin:20270201T110000") == 1);
		CHECK(count(u, "RRULE:FREQ=WEEKLY;BYDAY=MO") == 1);
		/* the exception keeps what the planner doesn't show of the series (its attendee) */
		CHECK_INT(count(u, "ATTENDEE;CN=Sam:mailto:sam@example.org"), 2);
		/* read back: the same */
		struct store r;
		store_init(&r, NULL);
		CHECK(store_parse_ics(&r, u));
		CHECK_INT(on(&r, D(2027, 2, 1), "team meeting"), 11 * 60);
		CHECK_INT(on(&r, D(2027, 2, 8), "team meeting"), 9 * 60);
		CHECK_INT(on(&r, D(2027, 1, 25), "team meeting"), 11 * 60);
		store_free(&r);
		free(u);

		/* a title written into one occurrence: its own ink and title (FR-035) */
		struct entry *t = occ(&s, D(2027, 3, 1), "team meeting");
		field_set_value(&t->f, "team meeting room 3", NULL, 0);
		CHECK(store_note(&s, t->id));
		CHECK(occ(&s, D(2027, 3, 1), "team meeting room 3") != NULL && occ(&s, D(2027, 3, 8), "team meeting") != NULL);
		/* a delete of one occurrence: an EXDATE */
		struct entry *d = occ(&s, D(2027, 3, 15), "team meeting");
		store_delete(&s, d->id);
		CHECK_INT(on(&s, D(2027, 3, 15), "team meeting"), -1);
		CHECK_INT(on(&s, D(2027, 3, 22), "team meeting"), 9 * 60);
		u = unfold(store_ics(&s));
		CHECK(count(u, "EXDATE;TZID=Europe/Berlin:20270118T090000") == 1 && count(u, "EXDATE;TZID=Europe/Berlin:20270315T090000") == 1);
		/* the RDATE stays */
		CHECK(count(u, "RDATE;TZID=Europe/Berlin:20270120T090000") == 1);
		free(u);
		/* deleting an exception removes the occurrence */
		struct entry *ex = occ(&s, D(2027, 1, 25), "team meeting");
		store_delete(&s, ex->id);
		CHECK_INT(on(&s, D(2027, 1, 25), "team meeting"), -1);
		u = unfold(store_ics(&s));
		CHECK(count(u, "RECURRENCE-ID;TZID=Europe/Berlin:20270125T090000") == 0 && count(u, "EXDATE;TZID=Europe/Berlin:20270125T090000") == 1);
		free(u);
		store_free(&s);
	}

	/* ---- This and following events ---- */
	{
		struct store s;
		load(&s);
		struct entry *o = occ(&s, D(2027, 3, 1), "team meeting");
		o->start = 10 * 60, o->end = 11 * 60;
		uint32_t nid = store_scope_change(&s, o->id, SCOPE_FOLLOWING);
		struct entry *n = store_get(&s, nid);
		CHECK(n && n->rule && strcmp(n->uid, "weekly-1@desktop.example.org"));
		CHECK_INT(on(&s, D(2027, 2, 22), "team meeting"), 9 * 60);
		CHECK_INT(on(&s, D(2027, 3, 1), "team meeting"), 10 * 60);
		CHECK_INT(on(&s, D(2027, 5, 3), "team meeting"), 10 * 60);
		CHECK_INT(on(&s, D(2027, 1, 25), "team meeting"), 11 * 60); /* an earlier exception stays */
		char *u = unfold(store_ics(&s));
		/* the old series ends before the 1st of March (UTC, as RFC 5545 asks with a zone) */
		CHECK(strstr(u, "RRULE:FREQ=WEEKLY;BYDAY=MO;UNTIL=20270301T075959Z\n") != NULL);
		CHECK(count(u, "DTSTART;TZID=Europe/Berlin:20270301T100000") == 1);
		CHECK_INT(count(u, "RRULE:FREQ=WEEKLY;BYDAY=MO"), 1); /* the new one */
		free(u);
		/* a COUNT is split: the book club's ten become four and six */
		struct entry *b = occ(&s, D(2027, 5, 11), "book club");
		field_set_value(&b->f, "reading group", NULL, 0);
		b->start = 18 * 60, b->end = 20 * 60;
		store_scope_change(&s, b->id, SCOPE_FOLLOWING);
		u = unfold(store_ics(&s));
		CHECK(strstr(u, "RRULE:FREQ=MONTHLY;BYDAY=2TU;COUNT=4\n") && strstr(u, "RRULE:FREQ=MONTHLY;BYDAY=2TU;COUNT=6\n"));
		free(u);
		CHECK_INT(on(&s, D(2027, 4, 13), "book club"), 19 * 60);
		CHECK_INT(on(&s, D(2027, 5, 11), "reading group"), 18 * 60);
		CHECK_INT(on(&s, D(2027, 10, 12), "reading group"), 18 * 60);
		CHECK_INT(on(&s, D(2027, 11, 9), "reading group"), -1);
		/* on the first occurrence it is All events (edge cases) */
		bool first = false;
		struct entry *f = occ(&s, D(2027, 1, 7), "bins out");
		CHECK(store_series_of(&s, f, &first) && first);
		/* delete This and following */
		struct entry *bo = occ(&s, D(2027, 3, 4), "bins out");
		CHECK(store_scope_delete(&s, bo->id, SCOPE_FOLLOWING));
		CHECK_INT(on(&s, D(2027, 2, 18), "bins out"), 8 * 60);
		CHECK_INT(on(&s, D(2027, 3, 4), "bins out"), -1);
		CHECK_INT(on(&s, D(2027, 6, 10), "bins out"), -1);
		u = unfold(store_ics(&s));
		CHECK(strstr(u, "RRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=TH;UNTIL=20270304T075959\n") != NULL);
		free(u);
		store_free(&s);
	}

	/* ---- All events ---- */
	{
		struct store s;
		load(&s);
		/* moved to Tuesday 10:00: every one moves, BYDAY with it, the exception keeps its own
		 * time but follows to its new day, the removed Monday stays removed */
		struct entry *o = occ(&s, D(2027, 2, 1), "team meeting");
		o->per.start += 1;
		o->start = 10 * 60, o->end = 11 * 60;
		store_scope_change(&s, o->id, SCOPE_ALL);
		CHECK_INT(on(&s, D(2027, 2, 1), "team meeting"), -1);
		CHECK_INT(on(&s, D(2027, 2, 2), "team meeting"), 10 * 60);
		CHECK_INT(on(&s, D(2027, 1, 5), "team meeting"), 10 * 60);
		CHECK_INT(on(&s, D(2027, 1, 19), "team meeting"), -1);
		CHECK_INT(on(&s, D(2027, 1, 21), "team meeting"), 10 * 60); /* the added date moved too */
		CHECK_INT(on(&s, D(2027, 1, 25), "team meeting"), 11 * 60); /* its own time kept */
		char *u = unfold(store_ics(&s));
		CHECK(strstr(u, "RRULE:FREQ=WEEKLY;BYDAY=TU\n") && count(u, "DTSTART;TZID=Europe/Berlin:20270105T100000") == 1);
		CHECK(count(u, "RECURRENCE-ID;TZID=Europe/Berlin:20270126T100000") == 1);
		free(u);
		/* a title change for All: the series' and an exception's that had the same title */
		struct entry *t = occ(&s, D(2027, 3, 2), "team meeting");
		field_set_value(&t->f, "weekly sync", NULL, 0);
		store_scope_change(&s, t->id, SCOPE_ALL);
		CHECK(occ(&s, D(2027, 3, 9), "weekly sync"));
		CHECK(occ(&s, D(2027, 1, 25), "weekly sync"));
		/* delete All */
		struct entry *x = occ(&s, D(2027, 3, 9), "weekly sync");
		CHECK(store_scope_delete(&s, x->id, SCOPE_ALL));
		CHECK_INT(on(&s, D(2027, 3, 16), "weekly sync"), -1);
		CHECK_INT(on(&s, D(2027, 1, 25), "weekly sync"), -1);
		u = unfold(store_ics(&s));
		CHECK_INT(count(u, "UID:weekly-1@desktop.example.org"), 0);
		free(u);
		store_free(&s);
	}

	/* ---- the planner's own Repeat (001 FR-018), and a series written and read back ---- */
	{
		struct store s;
		store_init(&s, NULL);
		struct entry *e = store_add(&s, E_EVENT, period_of(P_DAY, D(2027, 4, 5)));
		e->start = 8 * 60, e->end = 9 * 60;
		field_set_value(&e->f, "swim", NULL, 0);
		e->repeat = REP_WEEKLY;
		CHECK_INT(on(&s, D(2027, 4, 12), "swim"), 8 * 60);
		char *u = unfold(store_ics(&s));
		CHECK(strstr(u, "RRULE:FREQ=WEEKLY\n") != NULL);
		free(u);
		e->repeat = REP_NEVER;
		CHECK_INT(on(&s, D(2027, 4, 12), "swim"), -1);
		CHECK_INT(on(&s, D(2027, 4, 5), "swim"), 8 * 60);
		/* a custom rule is kept while Repeat isn't changed */
		store_free(&s);
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, OTHERS));
		struct entry *b = occ(&s, D(2027, 1, 21), "bins out"), *m = store_series_of(&s, b, NULL);
		CHECK(m && m->repeat == REP_WEEKLY && !strcmp(m->rule, "FREQ=WEEKLY;INTERVAL=2;BYDAY=TH"));
		u = unfold(store_ics(&s));
		CHECK(strstr(u, "RRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=TH\n") != NULL);
		free(u);
		store_free(&s);
	}

	/* ---- the journal: an exception never takes its series' place ---- */
	{
		char jd[] = "out/test-repeat-XXXXXX";
		CHECK(mkdtemp(jd) != NULL);
		struct store a;
		store_init(&a, jd);
		CHECK(store_load(&a));
		CHECK(store_parse_ics(&a, WEEKLY));
		CHECK(store_save(&a));
		struct entry *o = occ(&a, D(2027, 2, 1), "team meeting");
		o->start = 12 * 60, o->end = 13 * 60;
		CHECK(store_note(&a, o->id)); /* journalled, planner.ics not written again */
		/* another instance reads the file and the journal */
		struct store b;
		store_init(&b, jd);
		CHECK(store_load(&b));
		CHECK_INT(on(&b, D(2027, 2, 1), "team meeting"), 12 * 60);
		CHECK_INT(on(&b, D(2027, 2, 8), "team meeting"), 9 * 60);
		CHECK_INT(on(&b, D(2027, 1, 25), "team meeting"), 11 * 60);
		int series = 0;
		for (int i = 0; i < b.n; i++)
			series += b.e[i]->rule != NULL;
		CHECK_INT(series, 1);
		store_free(&b);
		store_free(&a);
		char cmd[128];
		snprintf(cmd, sizeof cmd, "rm -rf %s", jd);
		CHECK(system(cmd) == 0);
	}

	/* ---- repeating to-dos (FR-036) and search (FR-037) ---- */
	{
		struct store s;
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Tasks//EN\r\n"
					  "BEGIN:VTODO\r\nUID:plants-1@tasks.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					  "DTSTART;VALUE=DATE:20270104\r\nDUE;VALUE=DATE:20270104\r\nRRULE:FREQ=WEEKLY\r\n"
					  "SUMMARY:water plants\r\nEND:VTODO\r\nEND:VCALENDAR\r\n"));
		struct entry *l[16];
		int n = store_list(&s, E_TODO, period_of(P_DAY, D(2027, 1, 4)), NULL, l, 16);
		CHECK_INT(n, 1);
		CHECK_INT(store_list(&s, E_TODO, period_of(P_DAY, D(2027, 1, 11)), NULL, l + 1, 15), 0);
		if (n == 1) {
			l[0]->done = true;
			CHECK(store_note(&s, l[0]->id));
		}
		CHECK_INT(store_list(&s, E_TODO, period_of(P_DAY, D(2027, 1, 11)), NULL, l, 16), 1);
		char *u = unfold(store_ics(&s));
		CHECK(count(u, "RECURRENCE-ID;VALUE=DATE:20270104") == 1 && count(u, "STATUS:COMPLETED") == 1);
		free(u);
		store_free(&s);

		load(&s);
		/* the series once, at its next occurrence; its exception with a place of its own on
		 * its own */
		n = store_search(&s, "team", l, 16);
		CHECK_INT(n, 2);
		int seen = 0;
		for (int i = 0; i < n; i++)
			seen |= l[i]->has_rid && l[i]->series ? 1 : l[i]->has_rid && !l[i]->series && l[i]->per.start == D(2027, 1, 25) ? 2 : 0;
		CHECK_INT(seen, 3);
		CHECK_INT(store_search(&s, "room 3", l, 16), 1);
		/* an exception with the series' text is not listed again */
		struct entry *o = occ(&s, D(2027, 2, 1), "team meeting");
		o->start = 11 * 60, o->end = 12 * 60;
		CHECK(store_note(&s, o->id));
		CHECK_INT(store_search(&s, "team", l, 16), 2);
		n = store_search(&s, "book club", l, 16);
		CHECK(n == 1 && l[0]->per.start == D(2027, 1, 12)); /* the next from today (2026-11: its first) */
		store_free(&s);
	}
	{ /* what the review of the scopes found: each as its own case */
		struct store s;
		store_init(&s, NULL);
		struct entry *l[16];
		/* a weekly to-do, one date removed, its title changed for all: the rule and the date as
		 * they were */
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Phone//EN\r\n"
					 "BEGIN:VTODO\r\nUID:plants@phone.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					 "DTSTART;VALUE=DATE:20270104\r\nDUE;VALUE=DATE:20270104\r\nRRULE:FREQ=WEEKLY;BYDAY=MO\r\n"
					 "EXDATE;VALUE=DATE:20270111\r\nSUMMARY:water plants\r\nEND:VTODO\r\nEND:VCALENDAR\r\n"));
		int n = store_list(&s, E_TODO, period_of(P_DAY, D(2027, 1, 4)), NULL, l, 16);
		CHECK_INT(n, 1);
		if (n) {
			field_set_value(&l[0]->f, "water the plants", NULL, 0);
			store_scope_change(&s, l[0]->id, SCOPE_ALL);
		}
		char *t = store_ics(&s), *u = unfold(t);
		CHECK(strstr(u, "RRULE:FREQ=WEEKLY;BYDAY=MO\n") != NULL);
		CHECK(strstr(u, "EXDATE;VALUE=DATE:20270111\n") != NULL);
		CHECK(strstr(u, "SUMMARY:water the plants\n") != NULL);
		free(t), free(u);
		/* an open exception: the to-do listed once, as it */
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Phone//EN\r\n"
					 "BEGIN:VTODO\r\nUID:water@phone.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					 "DTSTART;VALUE=DATE:20270101\r\nDUE;VALUE=DATE:20270101\r\nRRULE:FREQ=DAILY\r\nSUMMARY:drink water\r\nEND:VTODO\r\n"
					 "BEGIN:VTODO\r\nUID:water@phone.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					 "RECURRENCE-ID;VALUE=DATE:20270101\r\nDTSTART;VALUE=DATE:20270101\r\nDUE;VALUE=DATE:20270101\r\nSTATUS:COMPLETED\r\n"
					 "SUMMARY:drink water\r\nEND:VTODO\r\n"
					 "BEGIN:VTODO\r\nUID:water@phone.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					 "RECURRENCE-ID;VALUE=DATE:20270104\r\nDTSTART;VALUE=DATE:20270104\r\nDUE;VALUE=DATE:20270104\r\n"
					 "SUMMARY:drink more water\r\nEND:VTODO\r\nEND:VCALENDAR\r\n"));
		int listed = 0;
		for (int d = D(2027, 1, 1); d < D(2027, 12, 31); d++) {
			n = store_list(&s, E_TODO, period_of(P_DAY, d), NULL, l, 16);
			for (int i = 0; i < n; i++)
				listed += !l[i]->done && l[i]->f.value && strstr(l[i]->f.value, "water") && strcmp(l[i]->f.value, "water the plants");
		}
		/* Jan 2 (the first open one, DTSTART's series) and the open exception on Jan 4 */
		CHECK_INT(listed, 2);
		/* a to-do whose DTSTART has a time, ahead of DUE: ticked once, its RECURRENCE-ID is
		 * its DTSTART's */
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Phone//EN\r\n"
					 "BEGIN:VTODO\r\nUID:report@phone.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					 "DTSTART:20270104T080000Z\r\nDUE:20270106T170000Z\r\nRRULE:FREQ=WEEKLY\r\nSUMMARY:weekly report\r\n"
					 "END:VTODO\r\nEND:VCALENDAR\r\n"));
		n = store_list(&s, E_TODO, period_of(P_DAY, D(2027, 1, 6)), NULL, l, 16);
		struct entry *rp = NULL;
		for (int i = 0; i < n; i++)
			if (l[i]->f.value && !strcmp(l[i]->f.value, "weekly report"))
				rp = l[i];
		CHECK(rp != NULL);
		if (rp) {
			rp->done = true;
			store_scope_change(&s, rp->id, SCOPE_THIS);
		}
		t = store_ics(&s), u = unfold(t);
		CHECK(strstr(u, "RECURRENCE-ID:20270104T080000Z\n") != NULL);
		free(t), free(u);
		store_free(&s);

		/* an exception moved on its own, then its title changed for all: the series stays at
		 * its time, the exception at its own; an exception's own place stays its own */
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Desktop//EN\r\n"
					 "BEGIN:VEVENT\r\nUID:mtg@desktop.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					 "DTSTART:20270104T090000\r\nDTEND:20270104T100000\r\nRRULE:FREQ=WEEKLY;UNTIL=20270308T090000\r\n"
					 "SUMMARY:review\r\nLOCATION:room 1\r\nEND:VEVENT\r\n"
					 "BEGIN:VEVENT\r\nUID:mtg@desktop.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					 "RECURRENCE-ID:20270118T090000\r\nDTSTART:20270118T090000\r\nDTEND:20270118T100000\r\n"
					 "SUMMARY:review\r\nLOCATION:room 9\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"));
		struct entry *o = occ(&s, D(2027, 2, 1), "review");
		o->start = 11 * 60, o->end = 12 * 60;
		store_note(&s, o->id);                   /* kept while the card is open */
		store_scope_change(&s, o->id, SCOPE_THIS); /* answered: This event */
		CHECK_INT(on(&s, D(2027, 2, 1), "review"), 11 * 60);
		o = occ(&s, D(2027, 2, 1), "review");
		field_set_value(&o->f, "design review", NULL, 0);
		store_scope_change(&s, o->id, SCOPE_ALL);
		CHECK_INT(on(&s, D(2027, 2, 8), "design review"), 9 * 60);
		CHECK_INT(on(&s, D(2027, 2, 1), "design review"), 11 * 60);
		o = occ(&s, D(2027, 1, 18), "design review");
		CHECK(o && o->xf[0].value && !strcmp(o->xf[0].value, "room 9"));
		field_set_value(&o->f, "final review", NULL, 0);
		store_scope_change(&s, o->id, SCOPE_ALL);
		o = occ(&s, D(2027, 2, 8), "final review");
		CHECK(o && o->xf[0].value && !strcmp(o->xf[0].value, "room 1"));
		/* moved an hour for all: UNTIL with it, its last one stays */
		o = occ(&s, D(2027, 1, 25), "final review");
		o->start = 10 * 60, o->end = 11 * 60;
		store_scope_change(&s, o->id, SCOPE_ALL);
		CHECK_INT(on(&s, D(2027, 3, 8), "final review"), 10 * 60);
		CHECK_INT(on(&s, D(2027, 3, 15), "final review"), -1);
		/* and for this and following: the new series' UNTIL too */
		o = occ(&s, D(2027, 2, 22), "final review");
		o->start = 12 * 60, o->end = 13 * 60;
		store_scope_change(&s, o->id, SCOPE_FOLLOWING);
		CHECK_INT(on(&s, D(2027, 3, 8), "final review"), 12 * 60);
		CHECK_INT(on(&s, D(2027, 2, 15), "final review"), 10 * 60);
		/* search: the exception with its own place once, the series by another occurrence */
		n = store_search(&s, "final", l, 16);
		CHECK(n >= 1);
		for (int i = 0; i < n; i++)
			for (int j = i + 1; j < n; j++)
				CHECK(l[i] != l[j]);
		store_free(&s);

		/* a drag answered This event, nothing kept before: written as its exception */
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Desktop//EN\r\n"
					 "BEGIN:VEVENT\r\nUID:drag@desktop.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					 "DTSTART:20270104T090000\r\nDTEND:20270104T100000\r\nRRULE:FREQ=WEEKLY\r\n"
					 "SUMMARY:yoga\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"));
		o = occ(&s, D(2027, 1, 11), "yoga");
		o->start += 60, o->end += 60;
		store_scope_change(&s, o->id, SCOPE_THIS);
		t = store_ics(&s), u = unfold(t);
		CHECK_INT(count(u, "RECURRENCE-ID:"), 1);
		free(t), free(u);
		/* kept while the card was open, then a tap outside: no exception left */
		o = occ(&s, D(2027, 1, 18), "yoga");
		o->start += 60, o->end += 60;
		CHECK(store_note(&s, o->id));
		o->start -= 60, o->end -= 60;
		CHECK(store_scope_revert(&s, o->id));
		t = store_ics(&s), u = unfold(t);
		CHECK_INT(count(u, "RECURRENCE-ID:"), 1);
		free(t), free(u);
		CHECK_INT(on(&s, D(2027, 1, 18), "yoga"), 9 * 60);
		o = occ(&s, D(2027, 1, 11), "yoga");
		CHECK(!store_scope_revert(&s, o->id)); /* one with a time of its own stays */
		store_free(&s);

		/* an all-day exception of a timed series: its day shows it, not also the occurrence */
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Desktop//EN\r\n"
					 "BEGIN:VEVENT\r\nUID:day@desktop.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					 "RECURRENCE-ID:20270111T090000\r\nDTSTART;VALUE=DATE:20270111\r\nDTEND;VALUE=DATE:20270112\r\n"
					 "SUMMARY:standup\r\nEND:VEVENT\r\n"
					 "BEGIN:VEVENT\r\nUID:day@desktop.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					 "DTSTART:20270104T090000\r\nDTEND:20270104T091500\r\nRRULE:FREQ=WEEKLY\r\n"
					 "SUMMARY:standup\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"));
		struct entry *e[64];
		n = store_events(&s, D(2027, 1, 11), e, 64);
		int k = 0;
		for (int i = 0; i < n; i++)
			k += e[i]->f.value && !strcmp(e[i]->f.value, "standup");
		CHECK_INT(k, 1);
		/* a rule every 15 minutes: all of the day's */
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Desktop//EN\r\n"
					 "BEGIN:VEVENT\r\nUID:pulse@desktop.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
					 "DTSTART:20270201T000000\r\nDTEND:20270201T000500\r\nRRULE:FREQ=MINUTELY;INTERVAL=15\r\n"
					 "SUMMARY:pulse\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"));
		n = store_events(&s, D(2027, 2, 10), e, 64);
		k = 0;
		for (int i = 0; i < n; i++)
			k += e[i]->f.value && !strcmp(e[i]->f.value, "pulse");
		CHECK_INT(k, 64); /* e holds 64: the store gave the day's 96 up to it */
		static struct entry *big[128];
		n = store_events(&s, D(2027, 2, 10), big, 128);
		k = 0;
		for (int i = 0; i < n; i++)
			k += big[i]->f.value && !strcmp(big[i]->f.value, "pulse");
		CHECK_INT(k, 96);
		store_free(&s);
	}
	return t_done("repeat");
}
