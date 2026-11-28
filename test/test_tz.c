// SPDX-License-Identifier: GPL-2.0-or-later
/* Time zones (spec 002 FR-040 to FR-044): VTIMEZONEs, zoneinfo and POSIX zones; events in
 * another zone, floating, in UTC and all-day before and after the device's zone changes and
 * across a daylight saving change; moves written in the event's own zone; new events in the
 * device's, with a VTIMEZONE; a skipped hour; an event with only a DURATION. The calendar
 * objects are made up, in the shapes GNOME Calendar (EDS), Outlook, a phone and a CalDAV
 * server write them. */
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/store.h"
#include "../src/tz.h"
#include "t.h"

#define BERLIN "CET-1CEST,M3.5.0,M10.5.0/3"
#define LONDON "GMT0BST,M3.5.0/1,M10.5.0"
#define NEWYORK "EST5EDT,M3.2.0,M11.1.0"

static long long W(int y, int m, int d, int hh, int mm)
{
	return day_from_ymd(y, m, d) * 86400LL + hh * 3600 + mm * 60;
}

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

static bool has_line(const char *u, const char *l)
{
	size_t n = strlen(l);
	for (const char *p = u; (p = strstr(p, l)); p++)
		if ((p == u || p[-1] == '\n') && p[n] == '\n')
			return true;
	return false;
}

static struct entry *by_title(struct store *s, const char *t)
{
	for (int i = 0; i < s->n; i++)
		if (s->e[i]->f.value && !strcmp(s->e[i]->f.value, t))
			return s->e[i];
	return NULL;
}

static void device_zone(struct store *s, const char *z)
{
	setenv("GLASSINE_PLANNER_TZ", z, 1);
	store_tz_check(s);
}

/* New York as GNOME Calendar writes it: a vendor-prefixed TZID with its VTIMEZONE */
#define EDS_NY \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Desktop Calendar//EN\r\n" \
	"BEGIN:VEVENT\r\nUID:20270310T120000Z-1234-1000-1-0@desktop.example.org\r\nDTSTAMP:20270310T120000Z\r\n" \
	"DTSTART;TZID=/freeassociation.sourceforge.net/America/New_York:20270311T090000\r\n" \
	"DTEND;TZID=/freeassociation.sourceforge.net/America/New_York:20270311T100000\r\n" \
	"SUMMARY:call with the New York team\r\nSEQUENCE:1\r\nEND:VEVENT\r\n" \
	"BEGIN:VTIMEZONE\r\nTZID:/freeassociation.sourceforge.net/America/New_York\r\n" \
	"X-LIC-LOCATION:America/New_York\r\nBEGIN:DAYLIGHT\r\nTZNAME:EDT\r\nTZOFFSETFROM:-0500\r\n" \
	"TZOFFSETTO:-0400\r\nDTSTART:19700308T020000\r\nRRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=2SU\r\nEND:DAYLIGHT\r\n" \
	"BEGIN:STANDARD\r\nTZNAME:EST\r\nTZOFFSETFROM:-0400\r\nTZOFFSETTO:-0500\r\nDTSTART:19701101T020000\r\n" \
	"RRULE:FREQ=YEARLY;BYMONTH=11;BYDAY=1SU\r\nEND:STANDARD\r\nEND:VTIMEZONE\r\nEND:VCALENDAR\r\n"

/* Outlook: a Windows zone name, its VTIMEZONE with BYDAY and no week number but month days */
#define OUTLOOK \
	"BEGIN:VCALENDAR\r\nPRODID:-//Example Corporation//Mail Client//EN\r\nVERSION:2.0\r\n" \
	"BEGIN:VTIMEZONE\r\nTZID:W. Europe Standard Time\r\nBEGIN:STANDARD\r\nDTSTART:16010101T030000\r\n" \
	"TZOFFSETFROM:+0200\r\nTZOFFSETTO:+0100\r\nRRULE:FREQ=YEARLY;BYDAY=-1SU;BYMONTH=10\r\nEND:STANDARD\r\n" \
	"BEGIN:DAYLIGHT\r\nDTSTART:16010101T020000\r\nTZOFFSETFROM:+0100\r\nTZOFFSETTO:+0200\r\n" \
	"RRULE:FREQ=YEARLY;BYDAY=-1SU;BYMONTH=3\r\nEND:DAYLIGHT\r\nEND:VTIMEZONE\r\n" \
	"BEGIN:VEVENT\r\nCLASS:PUBLIC\r\nCREATED:20270301T101010Z\r\nDTEND;TZID=\"W. Europe Standard Time\":20270701T150000\r\n" \
	"DTSTAMP:20270301T101010Z\r\nDTSTART;TZID=\"W. Europe Standard Time\":20270701T140000\r\n" \
	"SUMMARY:budget review\r\nUID:040000008200E00074C5B7101A82E0080000000010B2C3D4@mail.example.com\r\n" \
	"X-MICROSOFT-CDO-BUSYSTATUS:BUSY\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"

/* a phone's floating event, a server's UTC one, a holiday, one with only a DURATION, one in
 * Berlin by its IANA name without a VTIMEZONE, one at a skipped hour */
#define MIXED \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Phone Calendar//EN\r\n" \
	"BEGIN:VEVENT\r\nUID:float-1@phone.example.org\r\nDTSTAMP:20270301T080000Z\r\n" \
	"DTSTART:20270311T080000\r\nDTEND:20270311T083000\r\nSUMMARY:morning run\r\nEND:VEVENT\r\n" \
	"BEGIN:VEVENT\r\nUID:utc-1@server.example.org\r\nDTSTAMP:20270301T080000Z\r\n" \
	"DTSTART:20270311T120000Z\r\nDTEND:20270311T130000Z\r\nSUMMARY:server window\r\nEND:VEVENT\r\n" \
	"BEGIN:VEVENT\r\nUID:holiday-1@holidays.example.org\r\nDTSTAMP:20270101T000000Z\r\n" \
	"DTSTART;VALUE=DATE:20270311\r\nDTEND;VALUE=DATE:20270312\r\nSUMMARY:holiday\r\nEND:VEVENT\r\n" \
	"BEGIN:VEVENT\r\nUID:dur-1@server.example.org\r\nDTSTAMP:20270301T080000Z\r\n" \
	"DTSTART;TZID=Europe/Berlin:20270311T160000\r\nDURATION:PT2H30M\r\nSUMMARY:long meeting\r\nEND:VEVENT\r\n" \
	"BEGIN:VEVENT\r\nUID:gap-1@server.example.org\r\nDTSTAMP:20270301T080000Z\r\n" \
	"DTSTART;TZID=Europe/Berlin:20270328T023000\r\nDTEND;TZID=Europe/Berlin:20270328T033000\r\n" \
	"SUMMARY:at a skipped hour\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"

int main(void)
{
	/* ---- zones ---- */
	{
		struct tz *b = tz_from_posix(BERLIN);
		CHECK(b != NULL);
		/* winter +1, summer +2; the changes on the last Sundays of March and October */
		CHECK_INT(tz_offset(b, W(2027, 1, 15, 12, 0)), 3600);
		CHECK_INT(tz_offset(b, W(2027, 7, 15, 12, 0)), 7200);
		CHECK_INT(tz_offset(b, W(2027, 3, 28, 0, 59)), 3600);
		CHECK_INT(tz_offset(b, W(2027, 3, 28, 1, 0)), 7200);
		CHECK_INT(tz_offset(b, W(2027, 10, 31, 0, 59)), 7200);
		CHECK_INT(tz_offset(b, W(2027, 10, 31, 1, 0)), 3600);
		/* a wall time: 12:00 in July is 10:00 UTC; in the skipped hour after the offset
		 * before (RFC 5545), so 02:30 shows at 03:30; in the repeated hour the first */
		CHECK_INT(tz_to_utc(b, W(2027, 7, 15, 12, 0)), W(2027, 7, 15, 10, 0));
		CHECK_INT(tz_to_wall(b, tz_to_utc(b, W(2027, 3, 28, 2, 30))), W(2027, 3, 28, 3, 30));
		CHECK_INT(tz_to_utc(b, W(2027, 10, 31, 2, 30)), W(2027, 10, 31, 0, 30));
		/* its VTIMEZONE read back gives the same offsets */
		char *v = tz_vtimezone(b);
		CHECK(v && strstr(v, "RRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU\n") && strstr(v, "TZOFFSETTO:+0200\n"));
		struct tz *b2 = tz_from_vtimezone(v);
		CHECK(b2 != NULL);
		long long at[] = { W(2027, 1, 1, 0, 0), W(2027, 3, 28, 1, 0), W(2027, 6, 1, 0, 0), W(2027, 10, 31, 1, 0),
				   W(2030, 3, 31, 0, 59), W(2030, 3, 31, 1, 0) };
		for (size_t i = 0; b2 && i < sizeof at / sizeof *at; i++)
			CHECK_INT(tz_offset(b2, at[i]), tz_offset(b, at[i]));
		free(v);
		tz_free(b2);
		tz_free(b);

		struct tz *ny = tz_from_posix(NEWYORK);
		/* the second Sunday of March 2027 is the 14th */
		CHECK_INT(tz_offset(ny, W(2027, 3, 11, 14, 0)), -5 * 3600);
		CHECK_INT(tz_offset(ny, W(2027, 3, 18, 14, 0)), -4 * 3600);
		tz_free(ny);
		struct tz *fx = tz_from_posix("<+0530>-5:30");
		CHECK(fx && tz_offset(fx, W(2027, 1, 1, 0, 0)) == 19800);
		tz_free(fx);

		/* zoneinfo, when the system has it: the same answers, by a vendor-prefixed name too */
		struct tz *zi = tz_system("Europe/Berlin"), *zp = tz_system("/freeassociation.sourceforge.net/Europe/Berlin"),
			  *zw = tz_system("W. Europe Standard Time");
		CHECK(zi && zp && zw);
		if (zi && zp && zw) {
			CHECK_INT(tz_offset(zi, W(2027, 7, 15, 12, 0)), 7200);
			CHECK_INT(tz_offset(zi, W(1985, 7, 15, 12, 0)), 7200);
			CHECK_INT(tz_offset(zi, W(2060, 1, 15, 12, 0)), 3600); /* past its transitions: its rule */
			CHECK_INT(tz_offset(zp, W(2027, 3, 28, 1, 0)), 7200);
			CHECK_INT(tz_offset(zw, W(2027, 10, 31, 1, 0)), 3600);
			CHECK_STR(zp->id, "/freeassociation.sourceforge.net/Europe/Berlin");
		}
		tz_free(zi), tz_free(zp), tz_free(zw);
		CHECK(tz_system("No/Such_Zone") == NULL && tz_system("../etc/passwd") == NULL);
	}

	/* ---- Scenario 6: Berlin, then London ---- */
	{
		setenv("GLASSINE_PLANNER_TZ", BERLIN, 1);
		struct store s;
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, EDS_NY));
		CHECK(store_parse_ics(&s, MIXED));
		struct entry *ny = by_title(&s, "call with the New York team"), *fl = by_title(&s, "morning run"),
			     *ut = by_title(&s, "server window"), *ho = by_title(&s, "holiday"), *du = by_title(&s, "long meeting"),
			     *gp = by_title(&s, "at a skipped hour");
		CHECK(ny && fl && ut && ho && du && gp);
		if (!(ny && fl && ut && ho && du && gp))
			return t_done("tz");
		/* 9:00 New York (still -5 on 11 March) is 15:00 in Berlin */
		CHECK_INT(ny->per.start, day_from_ymd(2027, 3, 11));
		CHECK_INT(ny->start, 15 * 60);
		CHECK_INT(ny->end, 16 * 60);
		CHECK_INT(fl->start, 8 * 60);
		CHECK_INT(ut->start, 13 * 60);
		CHECK(ho->allday && ho->per.start == day_from_ymd(2027, 3, 11));
		/* only a DURATION: two and a half hours, not one */
		CHECK_INT(du->start, 16 * 60);
		CHECK_INT(du->end, 18 * 60 + 30);
		/* a skipped hour: after the gap */
		CHECK_INT(gp->start, 3 * 60 + 30);
		/* its page tells its own zone's times (FR-042); a Berlin event doesn't */
		char zn[64];
		int a = 0, b = 0;
		CHECK(store_event_zone(&s, ny, zn, sizeof zn, &a, &b));
		CHECK_STR(zn, "New York");
		CHECK_INT(a, 9 * 60);
		CHECK_INT(b, 10 * 60);
		CHECK(!store_event_zone(&s, fl, zn, sizeof zn, &a, &b));
		/* one the person writes in Berlin at 14:00 */
		struct entry *mine = store_add(&s, E_EVENT, period_of(P_DAY, day_from_ymd(2027, 3, 11)));
		mine->start = 14 * 60, mine->end = 15 * 60;
		char *out = store_ics(&s), *u = unfold(out);
		/* written in the device's zone, with a VTIMEZONE for it (FR-041) */
		CHECK(has_line(u, "DTSTART;TZID=\"" BERLIN "\":20270311T140000"));
		CHECK(strstr(u, "TZID:" BERLIN "\n") != NULL);
		/* the outside entries' times as they came */
		CHECK(has_line(u, "DTSTART;TZID=/freeassociation.sourceforge.net/America/New_York:20270311T090000"));
		CHECK(has_line(u, "DTSTART:20270311T080000") && has_line(u, "DTSTART:20270311T120000Z"));
		CHECK(has_line(u, "DURATION:PT2H30M") && !strstr(u, "DTEND;TZID=Europe/Berlin:20270311T183000"));
		free(u);

		/* the device goes to London: the moment stays, the clock time follows */
		device_zone(&s, LONDON);
		CHECK_INT(ny->start, 14 * 60);
		CHECK_INT(mine->start, 13 * 60);
		CHECK_INT(ut->start, 12 * 60);
		CHECK_INT(fl->start, 8 * 60); /* floating: its clock time */
		CHECK(ho->allday && ho->per.start == day_from_ymd(2027, 3, 11) && ho->end == 1);
		/* nothing was changed: the file is the same */
		char *out2 = store_ics(&s);
		CHECK_STR(out2, out);
		free(out2);

		/* moved in London by an hour: written in its own zone, New York, an hour later;
		 * the person's own one in the device's zone now (FR-041) */
		ny->start += 60, ny->end += 60;
		mine->start += 60, mine->end += 60;
		char *out3 = store_ics(&s), *u3 = unfold(out3);
		CHECK(has_line(u3, "DTSTART;TZID=/freeassociation.sourceforge.net/America/New_York:20270311T100000"));
		CHECK(has_line(u3, "DTEND;TZID=/freeassociation.sourceforge.net/America/New_York:20270311T110000"));
		CHECK(has_line(u3, "DTSTART;TZID=\"" LONDON "\":20270311T140000"));
		/* the floating one moved stays floating */
		fl->start += 30, fl->end += 30;
		char *out4 = store_ics(&s), *u4 = unfold(out4);
		CHECK(has_line(u4, "DTSTART:20270311T083000"));
		/* read back, in Berlin again */
		setenv("GLASSINE_PLANNER_TZ", BERLIN, 1);
		struct store r;
		store_init(&r, NULL);
		CHECK(store_parse_ics(&r, out4));
		struct entry *rny = by_title(&r, "call with the New York team");
		CHECK(rny && rny->start == 16 * 60);
		free(out), free(out3), free(u3), free(out4), free(u4);
		store_free(&r);
		store_free(&s);
	}

	/* ---- the same event across a daylight saving change (FR-043) ---- */
	{
		/* New York changes on 14 March, Berlin on 28 March: in between, 9:00 there is 14:00 here */
		setenv("GLASSINE_PLANNER_TZ", BERLIN, 1);
		struct store s;
		store_init(&s, NULL);
		char t[4096];
		snprintf(t, sizeof t, "%s", EDS_NY);
		char *p = strstr(t, "20270311T09"), *q = strstr(t, "20270311T10");
		memcpy(p, "20270318", 8), memcpy(q, "20270318", 8);
		CHECK(store_parse_ics(&s, t));
		struct entry *x = by_title(&s, "call with the New York team");
		CHECK(x && x->start == 14 * 60);
		store_free(&s);
	}

	/* ---- Outlook's Windows zone, quoted TZID ---- */
	{
		setenv("GLASSINE_PLANNER_TZ", LONDON, 1);
		struct store s;
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, OUTLOOK));
		struct entry *x = by_title(&s, "budget review");
		CHECK(x && x->start == 13 * 60 && x->zk == Z_TZ && !strcmp(x->tzid, "W. Europe Standard Time"));
		if (x) {
			x->start += 30, x->end += 30;
			char *o = store_ics(&s), *u = unfold(o);
			CHECK(has_line(u, "DTSTART;TZID=W. Europe Standard Time:20270701T143000"));
			free(o), free(u);
		}
		store_free(&s);
	}

	/* ---- the journal: a zoned event noted and replayed, at its moment ---- */
	{
		setenv("GLASSINE_PLANNER_TZ", BERLIN, 1);
		char dir[] = "out/test-tz-XXXXXX";
		mkdir("out", 0755);
		CHECK(mkdtemp(dir) != NULL);
		struct store s;
		store_init(&s, dir);
		s.jid = 999999; /* an instance that ended */
		CHECK(store_parse_ics(&s, EDS_NY));
		struct entry *x = by_title(&s, "call with the New York team");
		CHECK(store_save(&s));
		x->start += 120, x->end += 120;
		CHECK(store_note(&s, x->id));
		struct store r;
		store_init(&r, dir);
		CHECK(store_load(&r));
		struct entry *y = by_title(&r, "call with the New York team");
		CHECK(y && y->start == 17 * 60 && y->zk == Z_TZ);
		store_free(&r);
		store_free(&s);
	}
	/* ---- change times past midnight: a VTIMEZONE others can read, the same offsets ---- */
	{
		const char *zs[] = { "<-02>2<-01>,M3.5.0/-1,M10.5.0/0", "IST-2IDT,M3.4.4/26,M10.5.0" };
		for (int i = 0; i < 2; i++) {
			struct tz *a = tz_from_posix(zs[i]);
			char *v = a ? tz_vtimezone(a) : NULL;
			CHECK(v && !strstr(v, "T-0") && !strstr(v, "T-1") && !strstr(v, "T24") && !strstr(v, "T25") && !strstr(v, "T26"));
			struct tz *b = v ? tz_from_vtimezone(v) : NULL;
			CHECK(b != NULL);
			for (long long t = W(2027, 1, 1, 0, 0); a && b && t < W(2029, 1, 1, 0, 0); t += 1800)
				if (tz_offset(a, t) != tz_offset(b, t)) {
					CHECK_INT(tz_offset(b, t), tz_offset(a, t));
					break;
				}
			free(v);
			tz_free(a), tz_free(b);
		}
	}

	/* ---- outside stays outside after a save; its to-do's due date; a zone nobody knows ---- */
	{
		setenv("GLASSINE_PLANNER_TZ", BERLIN, 1);
		struct store s;
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, EDS_NY));
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nBEGIN:VTODO\r\nUID:todo-1@server.example.org\r\n"
					 "DUE;VALUE=DATE:20270312\r\nSUMMARY:pay the rent\r\nEND:VTODO\r\n"
					 "BEGIN:VEVENT\r\nUID:odd-1@server.example.org\r\nDTSTART;TZID=Mars/Olympus:20270311T100000\r\n"
					 "DTEND;TZID=Mars/Olympus:20270311T110000\r\nSUMMARY:somewhere\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"));
		char *o1 = store_ics(&s);
		struct store r;
		store_init(&r, NULL);
		CHECK(store_parse_ics(&r, o1));
		struct entry *ny = by_title(&r, "call with the New York team"), *td = by_title(&r, "pay the rent"),
			     *od = by_title(&r, "somewhere");
		CHECK(ny && td && od);
		if (ny && td && od) {
			CHECK(ny->outside && td->per.start == day_from_ymd(2027, 3, 12));
			CHECK(od->start == 10 * 60);
			ny->start += 60, ny->end += 60;
			store_move(&r, td->id, day_from_ymd(2027, 3, 15));
			od->start += 60, od->end += 60;
			char *o2 = store_ics(&r), *u = unfold(o2);
			CHECK(has_line(u, "DTSTART;TZID=/freeassociation.sourceforge.net/America/New_York:20270311T100000"));
			CHECK(has_line(u, "DUE;VALUE=DATE:20270315") && !strstr(u, "DTSTART;VALUE=DATE:20270315"));
			CHECK(has_line(u, "DTSTART;TZID=Mars/Olympus:20270311T110000"));
			free(o2), free(u);
		}
		free(o1);
		store_free(&r);
		store_free(&s);
	}
	unsetenv("GLASSINE_PLANNER_TZ");
	return t_done("tz");
}
