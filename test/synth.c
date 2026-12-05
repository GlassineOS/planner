// SPDX-License-Identifier: GPL-2.0-or-later
/* A synthetic store (synth.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "synth.h"

static unsigned rnd(unsigned *s)
{
	*s = *s * 1103515245u + 12345u;
	return *s >> 16 & 0x7fff;
}

struct sb {
	char *p;
	size_t n, cap;
};

static void add(struct sb *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void add(struct sb *b, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	char t[1024];
	int k = vsnprintf(t, sizeof t, fmt, ap);
	va_end(ap);
	if (b->n + k + 1 > b->cap) {
		b->cap = (b->n + k + 1) * 2;
		b->p = realloc(b->p, b->cap);
	}
	memcpy(b->p + b->n, t, k + 1);
	b->n += k;
}

static const char *WORDS[] = { "call", "plumber", "dentist", "yoga", "market", "report", "lunch", "visit", "rent", "bake",
			       "garden", "flight", "review", "book club", "school", "swim", "tax", "parcel", "repair", "choir" };
#define NW (int)(sizeof WORDS / sizeof *WORDS)

static const char *RULES[] = { "FREQ=DAILY;COUNT=40", "FREQ=WEEKLY", "FREQ=WEEKLY;INTERVAL=2;BYDAY=TH",
			       "FREQ=MONTHLY;BYDAY=2TU", "FREQ=MONTHLY", "FREQ=YEARLY", "FREQ=WEEKLY;BYDAY=MO,WE,FR" };

int synth_fill(struct store *s, int n, unsigned seed)
{
	int today = day_today(), made = 0;
	struct sb b = { 0 };
	add(&b, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Synthetic//EN\r\n");
	for (int i = 0; i < n; i++) {
		int y, m, d, day = today - 700 + (int)(rnd(&seed) % 1000);
		day_to_ymd(day, &y, &m, &d);
		const char *w1 = WORDS[rnd(&seed) % NW], *w2 = WORDS[rnd(&seed) % NW];
		unsigned kind = rnd(&seed) % 100;
		if (kind < 62) { /* events: a few all-day, a tenth repeating, some zoned */
			bool allday = rnd(&seed) % 8 == 0, zoned = rnd(&seed) % 3 == 0;
			int h = 7 + (int)(rnd(&seed) % 12);
			add(&b, "BEGIN:VEVENT\r\nUID:syn-%d@example.org\r\nDTSTAMP:20260101T000000Z\r\nSUMMARY:%s %s %d\r\n", i, w1, w2, i);
			if (allday)
				add(&b, "DTSTART;VALUE=DATE:%04d%02d%02d\r\n", y, m, d);
			else if (zoned)
				add(&b, "DTSTART;TZID=Europe/Berlin:%04d%02d%02dT%02d0000\r\nDTEND;TZID=Europe/Berlin:%04d%02d%02dT%02d3000\r\n", y, m, d, h, y, m, d, h);
			else
				add(&b, "DTSTART:%04d%02d%02dT%02d0000\r\nDTEND:%04d%02d%02dT%02d3000\r\n", y, m, d, h, y, m, d, h);
			int rep = -1;
			if (rnd(&seed) % 10 == 0) {
				rep = (int)(rnd(&seed) % (sizeof RULES / sizeof *RULES));
				add(&b, "RRULE:%s\r\n", RULES[rep]);
				if (rep == 1 && !allday && !zoned) { /* a week's repeat with one date left out and one changed */
					int y2, m2, d2;
					day_to_ymd(day + 14, &y2, &m2, &d2);
					add(&b, "EXDATE:%04d%02d%02dT%02d0000\r\n", y2, m2, d2, h);
				}
			}
			add(&b, "DESCRIPTION:Notes about %s and %s.\r\nEND:VEVENT\r\n", w1, w2);
			if (rep == 1 && !allday && !zoned) {
				int y2, m2, d2;
				day_to_ymd(day + 7, &y2, &m2, &d2);
				add(&b, "BEGIN:VEVENT\r\nUID:syn-%d@example.org\r\nDTSTAMP:20260101T000000Z\r\nSUMMARY:%s moved %d\r\n"
					"RECURRENCE-ID:%04d%02d%02dT%02d0000\r\nDTSTART:%04d%02d%02dT%02d0000\r\nDTEND:%04d%02d%02dT%02d3000\r\nEND:VEVENT\r\n",
				    i, w2, i, y2, m2, d2, h, y2, m2, d2, h + 1, y2, m2, d2, h + 1);
			}
		} else if (kind < 85) { /* to-dos */
			add(&b, "BEGIN:VTODO\r\nUID:syn-%d@example.org\r\nDTSTAMP:20260101T000000Z\r\nSUMMARY:%s %s %d\r\n"
				"DTSTART;VALUE=DATE:%04d%02d%02d\r\nDUE;VALUE=DATE:%04d%02d%02d\r\n",
			    i, w1, w2, i, y, m, d, y, m, d);
			if (rnd(&seed) % 6 == 0)
				add(&b, "RRULE:FREQ=WEEKLY\r\n");
			if (rnd(&seed) % 3 == 0)
				add(&b, "STATUS:COMPLETED\r\n");
			add(&b, "END:VTODO\r\n");
		} else { /* journal entries */
			add(&b, "BEGIN:VJOURNAL\r\nUID:syn-%d@example.org\r\nDTSTAMP:20260101T000000Z\r\nCREATED:20260101T%02d0000Z\r\n"
				"DTSTART;VALUE=DATE:%04d%02d%02d\r\nSUMMARY:%s %s %d\r\nDESCRIPTION:A few lines about %s today, %s too.\r\nEND:VJOURNAL\r\n",
			    i, (int)(rnd(&seed) % 24), y, m, d, w1, w2, i, w1, w2);
		}
		made++;
	}
	add(&b, "END:VCALENDAR\r\n");
	store_parse_ics(s, b.p);
	free(b.p);
	return made;
}
