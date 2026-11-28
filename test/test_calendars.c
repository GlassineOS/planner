// SPDX-License-Identifier: GPL-2.0-or-later
/* Calendars (spec 002 FR-001 to FR-004, FR-011, FR-020): new entries in each kind's default,
 * hidden calendars out of every view and search and back again, the choice kept with the
 * settings, read-only calendars' entries unchanged by deletes and scopes, a series moved to
 * another calendar whole, and what an outside event keeps listed for its page's Also. The
 * calendars are made up, in the shapes pim lists them. */
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/store.h"
#include "t.h"

static const struct pl_cal PERSONAL = { "/me/calendar/", "Personal", "on this device", CK_EVENT | CK_TODO | CK_JOURNAL, false, true, false },
			   TEAM = { "/me/team-1/", "Team", "cloud.example.org", CK_EVENT | CK_TODO, false, false, false },
			   HOL = { "/me/holidays-2/", "Holidays", "example.org", CK_EVENT, true, false, false };

#define TEAMWEEK \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Server//EN\r\n" \
	"BEGIN:VEVENT\r\nUID:team-call-1@cloud.example.org\r\nDTSTAMP:20270101T000000Z\r\n" \
	"DTSTART:20270304T100000\r\nDTEND:20270304T110000\r\nRRULE:FREQ=WEEKLY\r\nSUMMARY:team call\r\n" \
	"URL:https://meet.example.org/team\r\nATTACH:https://files.example.org/agenda.pdf\r\nSTATUS:CONFIRMED\r\n" \
	"BEGIN:VALARM\r\nACTION:DISPLAY\r\nTRIGGER:-PT15M\r\nEND:VALARM\r\n" \
	"BEGIN:VALARM\r\nACTION:DISPLAY\r\nTRIGGER:-PT1H\r\nEND:VALARM\r\n" \
	"BEGIN:VALARM\r\nACTION:DISPLAY\r\nTRIGGER:-P1D\r\nEND:VALARM\r\nEND:VEVENT\r\n" \
	"BEGIN:VEVENT\r\nUID:team-call-1@cloud.example.org\r\nDTSTAMP:20270101T000000Z\r\n" \
	"RECURRENCE-ID:20270311T100000\r\nDTSTART:20270311T120000\r\nDTEND:20270311T130000\r\n" \
	"SUMMARY:team call\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"
#define HOLIDAY \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Holidays//EN\r\n" \
	"BEGIN:VEVENT\r\nUID:spring@holidays.example.org\r\nDTSTAMP:20270101T000000Z\r\n" \
	"DTSTART;VALUE=DATE:20270311\r\nDTEND;VALUE=DATE:20270312\r\nSUMMARY:Spring holiday\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"

static void in_cal(struct store *s, const char *href, int from)
{
	for (int i = from; i < s->n; i++)
		snprintf(s->e[i]->cal, sizeof s->e[i]->cal, "%s", href);
}

static int on(struct store *s, int d, const char *t)
{
	struct entry *e[32];
	int n = store_events(s, d, e, 32), k = 0;
	for (int i = 0; i < n; i++)
		k += e[i]->f.value && !strcmp(e[i]->f.value, t);
	return k;
}

int main(void)
{
	setenv("GLASSINE_PLANNER_TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
	int d11 = day_from_ymd(2027, 3, 11);
	char dir[] = "out/test-cal-XXXXXX";
	CHECK(mkdtemp(dir) != NULL);
	struct store s;
	store_init(&s, dir);
	store_cal_set(&s, &PERSONAL);
	store_cal_set(&s, &TEAM);
	store_cal_set(&s, &HOL);
	store_cal_defaults(&s, "/me/team-1/", "/me/calendar/", "/me/calendar/");
	CHECK_INT(s.ncal, 3);

	/* FR-002: each kind to its default */
	struct entry *ev = store_add(&s, E_EVENT, period_of(P_DAY, d11)), *td = store_add(&s, E_TODO, period_of(P_DAY, d11)),
		     *nt = store_add(&s, E_NOTE, period_of(P_DAY, d11)), *pr = store_add(&s, E_PRIO, period_of(P_DAY, d11));
	CHECK_STR(ev->cal, "/me/team-1/");
	CHECK_STR(td->cal, "/me/calendar/");
	CHECK_STR(nt->cal, "/me/calendar/");
	CHECK_STR(pr->cal, "/me/calendar/");
	ev->start = 8 * 60, ev->end = 9 * 60;
	field_set_value(&ev->f, "standup", NULL, 0);
	field_set_value(&td->f, "call back", NULL, 0);

	int n0 = s.n;
	CHECK(store_parse_ics(&s, TEAMWEEK));
	in_cal(&s, "/me/team-1/", n0);
	n0 = s.n;
	CHECK(store_parse_ics(&s, HOLIDAY));
	in_cal(&s, "/me/holidays-2/", n0);
	CHECK_INT(on(&s, d11, "team call"), 1);
	CHECK_INT(on(&s, d11, "Spring holiday"), 1);

	/* FR-004: Team hidden: out of the views and search, still in the store; back in one go */
	store_cal_show(&s, "/me/team-1/", false);
	CHECK(store_cal(&s, "/me/team-1/")->hidden);
	CHECK_INT(on(&s, d11, "team call"), 0);
	CHECK_INT(on(&s, d11, "standup"), 0);
	struct entry *l[16];
	CHECK_INT(store_search(&s, "team", l, 16), 0);
	CHECK_INT(store_list(&s, E_TODO, period_of(P_DAY, d11), NULL, l, 16), 1); /* Personal's to-do */
	CHECK(store_save_settings(&s));
	struct store r;
	store_init(&r, dir);
	CHECK(store_load(&r));
	store_cal_set(&r, &TEAM); /* listed again by the store: still hidden here */
	CHECK(store_cal(&r, "/me/team-1/")->hidden);
	store_free(&r);
	store_cal_show(&s, "/me/team-1/", true);
	CHECK_INT(on(&s, d11, "team call"), 1);
	CHECK(store_search(&s, "team", l, 16) >= 1);

	/* FR-020: a read-only calendar's entry: not deleted, no scope applies */
	struct entry *ho = NULL, *e[32];
	int n = store_events(&s, d11, e, 32);
	for (int i = 0; i < n; i++)
		if (e[i]->f.value && !strcmp(e[i]->f.value, "Spring holiday"))
			ho = e[i];
	CHECK(ho && store_read_only(&s, ho));
	if (ho) {
		store_delete(&s, ho->id);
		CHECK_INT(on(&s, d11, "Spring holiday"), 1);
		CHECK(!store_cal_move(&s, ho->id, "/me/calendar/"));
	}
	CHECK(!store_cal_move(&s, ev->id, "/me/holidays-2/")); /* not into one either */

	/* FR-003: an occurrence moved to Personal: the whole series, its exception too */
	struct entry *oc = NULL;
	n = store_events(&s, day_from_ymd(2027, 3, 18), e, 32);
	for (int i = 0; i < n; i++)
		if (e[i]->f.value && !strcmp(e[i]->f.value, "team call"))
			oc = e[i];
	CHECK(oc && store_cal_move(&s, oc->id, "/me/calendar/"));
	int moved = 0, all = 0;
	for (int i = 0; i < s.n; i++)
		if (!strcmp(s.e[i]->uid, "team-call-1@cloud.example.org"))
			all++, moved += !strcmp(s.e[i]->cal, "/me/calendar/");
	CHECK_INT(all, 2);
	CHECK_INT(moved, 2);
	/* a to-do doesn't go to a calendar that takes no to-dos */
	CHECK(!store_cal_move(&s, td->id, "/me/holidays-2/"));

	/* FR-011: what the team call keeps, for Also */
	char also[160];
	struct entry *m = store_series_of(&s, oc, NULL);
	store_also(m, also, sizeof also);
	CHECK_STR(also, "Link · Attachment · 2 more reminders · Status");
	store_also(ev, also, sizeof also);
	CHECK_STR(also, "");
	/* its Remind changed here: the other two kept, written and listed as before */
	m->remind = 60;
	store_also(m, also, sizeof also);
	CHECK_STR(also, "Link · Attachment · 2 more reminders · Status");
	char *ics = store_ics(&s);
	int nal = 0;
	for (const char *q = ics; q && (q = strstr(q, "BEGIN:VALARM")); q++)
		nal++;
	CHECK_INT(nal, 3);
	CHECK(ics && strstr(ics, "TRIGGER:-PT1H") && strstr(ics, "TRIGGER:-P1D") && !strstr(ics, "TRIGGER:-PT15M"));
	free(ics);

	/* a read-only entry: nothing typed into it, not moved to another day */
	if (ho) {
		uint32_t hid = ho->id;
		CHECK(field_typed(&s, &hid, 0, NULL, "changed") == NULL);
		CHECK_STR(ho->f.value, "Spring holiday");
		CHECK(!store_move(&s, ho->id, d11 + 1));
		CHECK(!field_value(&s, &hid, 0, "changed", NULL, 0, NULL, 0, NULL, 0));
		CHECK_STR(ho->f.value, "Spring holiday");
	}
	/* the same UID in another calendar is another entry: a move leaves it where it is */
	n0 = s.n;
	CHECK(store_parse_ics(&s, HOLIDAY));
	in_cal(&s, "/me/calendar/", n0);
	struct entry *mine = s.n > n0 ? s.e[n0] : NULL;
	CHECK(mine && store_cal_move(&s, mine->id, "/me/team-1/"));
	CHECK(ho && !strcmp(ho->cal, "/me/holidays-2/"));
	/* the to-do default hidden here: a new to-do goes to a shown calendar that takes it */
	store_cal_show(&s, "/me/calendar/", false);
	struct entry *t2 = store_add(&s, E_TODO, period_of(P_DAY, d11));
	CHECK(t2 && !strcmp(t2->cal, "/me/team-1/"));
	store_cal_show(&s, "/me/calendar/", true);
	t2 = store_add(&s, E_TODO, period_of(P_DAY, d11));
	CHECK(t2 && !strcmp(t2->cal, "/me/calendar/"));

	store_free(&s);
	char cmd[96];
	snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
	CHECK(system(cmd) == 0);
	return t_done("calendars");
}
