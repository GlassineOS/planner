// SPDX-License-Identifier: GPL-2.0-or-later
/* The journal's data (spec 003 FR-008, FR-016 to FR-025a, FR-026): a journal entry is a calendar
 * journal object of its date, with no slot, its reading as the text and its ink beside it; many
 * entries of a date in the order begun; event notes linked to their event, following it and
 * released on its deletion; a note of one occurrence of a repeating event; the marks; the journal
 * calendar and its place. Everything made up. */
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../src/ask.h"
#include "../src/journal.h"
#include "sample.h"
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

/* line is a whole line of the unfolded text u */
static bool has_line(const char *u, const char *line)
{
	size_t n = strlen(line);
	for (const char *p = u; (p = strstr(p, line)); p++)
		if ((p == u || p[-1] == '\n') && p[n] == '\n')
			return true;
	return false;
}

static bool has_prefix(const char *u, const char *pre)
{
	for (const char *p = u; (p = strstr(p, pre)); p++)
		if (p == u || p[-1] == '\n')
			return true;
	return false;
}

/* the object of entry x alone, unfolded */
static char *obj(struct store *s, const struct entry *x)
{
	char *t = store_item_ics(s, x->uid, x->item), *u = t ? unfold(t) : strdup("");
	free(t);
	return u;
}

/* a written entry: its stroke came to its field (the day's new row), then its reading */
static struct entry *write_entry(struct store *s, int day, const char *text, long long begun, uint32_t ev)
{
	struct fmake mk = { E_JOURNAL, { P_DAY, day }, "", (int)ev };
	struct pl_point pt[2] = { { 2, 20, 0.5f, 0 }, { 40, 21, 0.5f, 8 } };
	uint32_t id = 0;
	struct entry *x = field_stroke(s, &id, 0, &mk, 1, pt, 2);
	if (!x)
		return NULL;
	x->age = begun;
	field_value(s, &id, 0, text, NULL, 0, NULL, 0, "st", 2);
	return x;
}

static struct entry *event(struct store *s, int day, const char *title, int start, int end)
{
	struct entry *e = store_add(s, E_EVENT, (struct period){ P_DAY, day });
	e->start = start, e->end = end;
	field_set_value(&e->f, title, NULL, 0);
	return e;
}

#define T0 1800000000LL /* a moment of the day, made up */

static const struct pl_cal DEV = { "/me/device/", "On this device", "on this device", CK_EVENT | CK_TODO | CK_JOURNAL, false, true, false },
			   ACC = { "/me/acc-1/", "Calendar", "cloud.example.org", CK_EVENT | CK_TODO | CK_JOURNAL, false, false, false },
			   OLD = { "/me/old-2/", "Old", "calendar.example.net", CK_EVENT | CK_TODO, false, false, false };

#define WEEKLY \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Desktop Calendar//EN\r\n" \
	"BEGIN:VEVENT\r\nUID:weekly-1@desktop.example.org\r\nDTSTAMP:20270101T090000Z\r\n" \
	"DTSTART;TZID=Europe/Berlin:20270104T090000\r\nDTEND;TZID=Europe/Berlin:20270104T100000\r\n" \
	"RRULE:FREQ=WEEKLY;BYDAY=MO\r\nSUMMARY:team meeting\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"

/* the moment of minute m of the day d, local time (what the planner shows as when an entry was begun) */
static long long at_(int d, int h, int m, int sec)
{
	int y, mo, dd;
	day_to_ymd(d, &y, &mo, &dd);
	struct tm tm = { .tm_year = y - 1900, .tm_mon = mo - 1, .tm_mday = dd, .tm_hour = h, .tm_min = m, .tm_sec = sec, .tm_isdst = -1 };
	return (long long)mktime(&tm);
}

/* the ids of the day's entries, in the order shown */
static int order(struct store *s, int day, uint32_t *ids, int max)
{
	struct entry *l[32];
	int n = jr_day(s, day, l, 32 < max ? 32 : max);
	for (int i = 0; i < n; i++)
		ids[i] = l[i]->id;
	return n;
}

int main(void)
{
	setenv("GLASSINE_PLANNER_TZ", BERLIN, 1);
	setenv("TZ", BERLIN, 1);
	tzset();
	int d = day_from_ymd(2027, 3, 11);

	{ /* a written entry: a journal object of its date, no slot, the reading as its text, the ink beside it */
		struct store s;
		store_init(&s, NULL);
		struct entry *a = write_entry(&s, d, "light on the kitchen wall again", T0, 0);
		CHECK(a && a->kind == E_JOURNAL && a->per.kind == P_DAY && a->per.start == d && !a->slot[0]);
		CHECK(a && a->f.value && !strcmp(a->f.value, "light on the kitchen wall again") && a->f.ns == 1);
		char *t = store_ics(&s), *u = unfold(t);
		CHECK(has_line(u, "BEGIN:VJOURNAL"));
		CHECK(has_line(u, "DTSTART;VALUE=DATE:20270311"));
		CHECK(has_line(u, "DESCRIPTION:light on the kitchen wall again"));
		CHECK(has_line(u, "CREATED:20270115T080000Z"));
		CHECK(has_line(u, "X-GLASSINE-KIND:journal"));
		CHECK(!has_prefix(u, "X-GLASSINE-SLOT") && !has_prefix(u, "RELATED-TO"));
		CHECK(strstr(u, "X-GLASSINE-INK:") != NULL);
		/* an app that knows nothing of the ink reads the text and the date */
		char *plain = malloc(strlen(u) + 1), *q = plain;
		for (char *l = strtok(u, "\n"); l; l = strtok(NULL, "\n"))
			if (strncmp(l, "X-GLASSINE-", 11))
				q += sprintf(q, "%s\r\n", l);
		*q = 0;
		struct store o;
		store_init(&o, NULL);
		CHECK(store_parse_ics(&o, plain));
		CHECK_INT(o.n, 1);
		struct entry *y = o.n ? o.e[0] : NULL;
		CHECK(y && y->f.value && !strcmp(y->f.value, "light on the kitchen wall again") && y->per.start == d);
		CHECK(y && y->age == T0);
		store_free(&o);
		/* and the planner reads its own back, byte for byte */
		struct store r;
		store_init(&r, NULL);
		CHECK(store_parse_ics(&r, t));
		CHECK(r.n == 1 && r.e[0]->kind == E_JOURNAL && r.e[0]->age == T0);
		char *t2 = store_ics(&r);
		CHECK_STR(t2, t);
		free(t2), free(plain), free(t), free(u);
		store_free(&r), store_free(&s);
	}

	{ /* several entries of a date, in the order begun; an empty one isn't kept; deleting one leaves the others byte for byte */
		struct store s;
		store_init(&s, NULL);
		struct entry *c = write_entry(&s, d, "third", T0 + 3000, 0), *a = write_entry(&s, d, "first", T0, 0),
			     *b = write_entry(&s, d, "second", T0 + 1000, 0);
		write_entry(&s, d + 1, "another day", T0 + 90000, 0);
		struct entry *e[16];
		CHECK_INT(jr_day(&s, d, e, 16), 3);
		CHECK(e[0] == a && e[1] == b && e[2] == c);
		CHECK_INT(jr_day(&s, d + 1, e, 16), 1);
		CHECK_INT(jr_day(&s, d + 2, e, 16), 0);
		/* a pen-down after the last entry begins another: a field of its own, never joined */
		CHECK(a->uid[0] && strcmp(a->uid, b->uid) && strcmp(b->uid, c->uid));
		/* an entry left empty (its only stroke struck out) is not kept */
		uint32_t id = 0;
		struct fmake mk = { E_JOURNAL, { P_DAY, d }, "", 0 };
		struct pl_point pt[2] = { { 2, 20, 0.5f, 0 }, { 40, 21, 0.5f, 8 } };
		struct entry *x = field_stroke(&s, &id, 0, &mk, 1, pt, 2);
		CHECK(x != NULL);
		uint32_t g1 = 1;
		CHECK(field_value(&s, &id, 0, "", NULL, 0, &g1, 1, NULL, 0));
		CHECK_INT(jr_day(&s, d, e, 16), 3);
		char *ob = obj(&s, a), *oc = obj(&s, c);
		uint32_t bid = b->id;
		store_delete(&s, bid);
		CHECK_INT(jr_day(&s, d, e, 16), 2);
		char *ob2 = obj(&s, a), *oc2 = obj(&s, c);
		CHECK_STR(ob2, ob);
		CHECK_STR(oc2, oc);
		free(ob), free(oc), free(ob2), free(oc2);
		store_free(&s);
	}

	{ /* an event with three notes: linked, following the event, released on its deletion */
		struct store s;
		store_init(&s, NULL);
		struct entry *ev = event(&s, d, "dentist", 840, 900);
		uint32_t evid = ev->id;
		struct entry *n1 = write_entry(&s, d, "a quick visit", T0, evid), *n2 = write_entry(&s, d, "asked about the x-ray", T0 + 600, evid),
			     *n3 = write_entry(&s, d, "bring the card", T0 + 1200, evid);
		write_entry(&s, d, "a plain entry", T0 + 300, 0);
		struct entry *l[16];
		CHECK_INT(jr_notes(&s, ev, l, 16), 3);
		CHECK(l[0] == n1 && l[1] == n2 && l[2] == n3);
		CHECK_INT(jr_day(&s, d, l, 16), 4); /* among the date's entries, in the order begun */
		CHECK(l[0] == n1 && l[1]->kind == E_JOURNAL && !l[1]->ev[0] && l[2] == n2 && l[3] == n3);
		CHECK_STR(n1->head, "dentist");
		char *u = obj(&s, n1);
		CHECK(has_line(u, "RELATED-TO;RELTYPE=PARENT:") == false);
		CHECK(strstr(u, "RELATED-TO;RELTYPE=PARENT:") != NULL);
		CHECK(strstr(u, ev->uid) != NULL);
		free(u);
		/* never an event, never in an agenda */
		struct entry *evs[16];
		CHECK_INT(store_events(&s, d, evs, 16), 1);
		/* read back from the file: the link is kept, and the note is its event's again */
		char *t = store_ics(&s);
		struct store r;
		store_init(&r, NULL);
		CHECK(store_parse_ics(&r, t));
		struct entry *rev = NULL;
		for (int i = 0; i < r.n; i++)
			if (r.e[i]->kind == E_EVENT)
				rev = r.e[i];
		CHECK(rev && jr_notes(&r, rev, l, 16) == 3);
		char *t2 = store_ics(&r);
		CHECK_STR(t2, t);
		free(t2), free(t);
		store_free(&r);
		/* moved to another day, the notes go with it; a change of its time changes nothing */
		CHECK(store_move(&s, evid, d + 3));
		CHECK(n1->per.start == d + 3 && n2->per.start == d + 3 && n3->per.start == d + 3);
		CHECK_INT(jr_day(&s, d, l, 16), 1);
		ev->start = 900, ev->end = 960;
		jr_follow(&s, ev, false);
		CHECK(n1->per.start == d + 3);
		/* its title changes: the headings follow */
		field_set_value(&ev->f, "dentist check", NULL, 0);
		jr_follow(&s, ev, false);
		CHECK_STR(n2->head, "dentist check");
		char h[200];
		jr_heading(&s, n2, h, sizeof h);
		CHECK_STR(h, "dentist check");
		/* its notes asked about on its deletion: keep them as plain entries of the date */
		CHECK_INT(jr_release(&s, ev, true, false), 3);
		u = obj(&s, n1);
		CHECK(!strstr(u, "RELATED-TO") && strstr(u, "X-GLASSINE-HEADING:dentist check"));
		free(u);
		store_delete(&s, evid);
		CHECK_INT(jr_day(&s, d + 3, l, 16), 3);
		CHECK(l[0]->kind == E_JOURNAL && !l[0]->ev[0]);
		jr_heading(&s, l[0], h, sizeof h);
		CHECK_STR(h, "dentist check");
		CHECK(jr_note_event(&s, l[0]) == NULL);
		store_free(&s);
	}
	{ /* the other choice: Delete event and its notes */
		struct store s;
		store_init(&s, NULL);
		struct entry *ev = event(&s, d, "dentist", 840, 900);
		uint32_t evid = ev->id;
		write_entry(&s, d, "one", T0, evid), write_entry(&s, d, "two", T0 + 5, evid);
		struct entry *keep = write_entry(&s, d, "my own entry", T0 + 7, 0);
		struct entry *l[8];
		CHECK_INT(jr_release(&s, ev, false, false), 2);
		store_delete(&s, evid);
		CHECK_INT(jr_day(&s, d, l, 8), 1);
		CHECK(l[0] == keep);
		store_free(&s);
	}

	{ /* a note of one occurrence of a repeating event: that occurrence's only */
		struct store s;
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, WEEKLY));
		int m1 = day_from_ymd(2027, 3, 1), m2 = m1 + 7, m3 = m1 + 14;
		struct entry *e[16];
		CHECK_INT(store_events(&s, m2, e, 16), 1);
		struct entry *occ2 = e[0];
		uint32_t oid = occ2->id;
		struct entry *n = write_entry(&s, m2, "notes from the second", T0, oid);
		CHECK(n && n->ev_occ && n->ev_key == occ2->rid && !strcmp(n->ev, "weekly-1@desktop.example.org"));
		CHECK_INT(jr_notes(&s, occ2, e, 16), 1);
		CHECK_INT(store_events(&s, m3, e, 16), 1);
		CHECK_INT(jr_notes(&s, e[0], e + 1, 15), 0); /* another occurrence: none */
		CHECK_INT(store_events(&s, m1, e, 16), 1);
		CHECK_INT(jr_notes(&s, e[0], e + 1, 15), 0);
		CHECK_INT(jr_day(&s, m2, e, 16), 1); /* in that occurrence's date, among the entries */
		CHECK_INT(jr_day(&s, m3, e, 16), 0);
		CHECK(jr_note_event(&s, n) != NULL);
		/* the series' own change doesn't move or remove it */
		struct entry *root = NULL;
		for (int i = 0; i < s.n; i++)
			if (s.e[i]->kind == E_EVENT)
				root = s.e[i];
		field_set_value(&root->f, "team sync", NULL, 0);
		CHECK_INT(jr_follow(&s, root, false), 0);
		CHECK(n->per.start == m2);
		char *u = obj(&s, n);
		CHECK(strstr(u, "X-GLASSINE-OCC:") != NULL);
		free(u);
		/* it reads back with its occurrence */
		char *t = store_ics(&s);
		struct store r;
		store_init(&r, NULL);
		CHECK(store_parse_ics(&r, t));
		struct entry *rn = NULL;
		for (int i = 0; i < r.n; i++)
			if (r.e[i]->kind == E_JOURNAL)
				rn = r.e[i];
		CHECK(rn && rn->ev_occ && rn->ev_key == n->ev_key);
		free(t);
		store_free(&r), store_free(&s);
	}

	for (int keep = 0; keep < 2; keep++) { /* "This and following events": the chosen occurrence's notes and the later ones'
	   * get the person's choice; the earlier ones' and an every-occurrence note's never change */
		struct store s;
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, WEEKLY));
		int m1 = day_from_ymd(2027, 3, 1), m2 = m1 + 7, m3 = m1 + 14, m4 = m1 + 21;
		struct entry *e[16], *occ[4], *nt[4];
		int days[4] = { m1, m2, m3, m4 };
		for (int i = 0; i < 4; i++) {
			CHECK_INT(store_events(&s, days[i], e, 16), 1);
			occ[i] = e[0];
			nt[i] = write_entry(&s, days[i], "n", T0 + i, occ[i]->id);
			CHECK(nt[i] && nt[i]->ev_occ);
		}
		CHECK_INT(jr_following(&s, occ[2]), 2); /* the third and fourth */
		CHECK_INT(jr_following(&s, occ[1]), 3);
		uint32_t before[2] = { nt[0]->id, nt[1]->id };
		CHECK_INT(jr_release_following(&s, occ[2], keep), 2);
		CHECK(store_get(&s, before[0]) && store_get(&s, before[1])); /* earlier ones stay */
		CHECK(store_get(&s, before[0])->ev[0] && store_get(&s, before[1])->ev[0]); /* and keep their event */
		CHECK(store_get(&s, before[0])->ev_occ && store_get(&s, before[1])->ev_occ);
		if (keep) { /* plain entries of their dates, headed by the event's title */
			CHECK_INT(jr_day(&s, m3, e, 16), 1);
			CHECK_INT(jr_day(&s, m4, e, 16), 1);
			CHECK(!e[0]->ev[0] && e[0]->head[0]);
		} else {
			CHECK_INT(jr_day(&s, m3, e, 16), 0);
			CHECK_INT(jr_day(&s, m4, e, 16), 0);
		}
		CHECK_INT(jr_day(&s, m1, e, 16) + jr_day(&s, m2, e, 16), 2);
		store_free(&s);
	}

	{ /* SC-002: the same recorded input through a slot note and a journal entry gives the same ink,
	   * reading and state: writing in the journal is the planner's writing */
		struct store s;
		store_init(&s, NULL);
		struct pl_point pt[3] = { { 2, 20, 0.5f, 0 }, { 40, 21, 0.7f, 8 }, { 80, 18, 0.6f, 16 } };
		struct fmake mk[2] = { { E_NOTE, { P_DAY, d }, "morning", 0 }, { E_JOURNAL, { P_DAY, d }, "", 0 } };
		struct entry *x[2];
		for (int i = 0; i < 2; i++) {
			uint32_t id = 0;
			x[i] = field_stroke(&s, &id, 0, &mk[i], 1, pt, 3);
			field_stroke(&s, &id, 0, &mk[i], 2, pt + 1, 2);
			struct pl_word w = { 0, 5, false, NULL, 0, 0, 0, { 0, 0, 40, 20 }, NULL, 0 };
			CHECK(!field_value(&s, &id, 0, "a day", &w, 1, NULL, 0, "state", 5));
		}
		CHECK(x[0] && x[1] && x[0]->f.ns == x[1]->f.ns && x[0]->f.nw == x[1]->f.nw);
		CHECK(x[0]->f.state_len == x[1]->f.state_len && !strcmp(x[0]->f.value, x[1]->f.value));
		CHECK(!memcmp(x[0]->f.s[0].pt, x[1]->f.s[0].pt, 3 * sizeof(struct pl_point)));
		char *a = obj(&s, x[0]), *b = obj(&s, x[1]);
		char *ia = strstr(a, "X-GLASSINE-INK:"), *ib = strstr(b, "X-GLASSINE-INK:");
		CHECK(ia && ib && !strncmp(ia, ib, strcspn(ia, "\n")) && strcspn(ia, "\n") == strcspn(ib, "\n"));
		free(a), free(b);
		store_free(&s);
	}

	{ /* the marks: dates with entries or notes, not slot notes; hidden calendars' left out */
		struct store s;
		store_init(&s, NULL);
		write_entry(&s, d, "x", T0, 0);
		write_entry(&s, d + 2, "y", T0, 0);
		struct entry *slot = store_add(&s, E_NOTE, (struct period){ P_DAY, d + 1 });
		snprintf(slot->slot, sizeof slot->slot, "morning");
		field_set_value(&slot->f, "a slot note", NULL, 0);
		bool m[8];
		CHECK_INT(jr_marks(&s, d - 1, d + 4, m), 2);
		CHECK(!m[0] && m[1] && !m[2] && m[3] && !m[4] && !m[5]);
		CHECK(!jr_is(slot)); /* a slot note isn't a journal entry (FR-025a) */
		store_free(&s);
	}

	{ /* the entries of a date made elsewhere, without a slot (FR-025), typed; slot notes aren't among them */
		struct store s;
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Phone//EN\r\n"
					  "BEGIN:VJOURNAL\r\nUID:j-9@phone.example.org\r\nDTSTAMP:20270311T200000Z\r\nCREATED:20270311T190000Z\r\n"
					  "DTSTART;VALUE=DATE:20270311\r\nSUMMARY:rain all afternoon\r\nEND:VJOURNAL\r\nEND:VCALENDAR\r\n"));
		struct entry *l[8];
		CHECK_INT(jr_day(&s, d, l, 8), 1);
		CHECK(l[0]->kind == E_NOTE && l[0]->outside && l[0]->age > 0);
		char *t = store_ics(&s), *u = unfold(t);
		CHECK(has_line(u, "CREATED:20270311T190000Z")); /* kept as it came */
		free(t), free(u);
		store_free(&s);
	}

	{ /* the journal calendar: on this device by default, whatever the store's journal default is;
	   * an event note lives there, not in its event's calendar; the place changed moves them */
		struct store s;
		store_init(&s, NULL);
		store_cal_set(&s, &DEV), store_cal_set(&s, &ACC), store_cal_set(&s, &OLD);
		store_cal_defaults(&s, "/me/acc-1/", "/me/acc-1/", "/me/acc-1/"); /* the account is the store's default */
		CHECK_STR(jr_cal(&s), "/me/device/");
		struct entry *ev = event(&s, d, "dentist", 840, 900);
		snprintf(ev->cal, sizeof ev->cal, "/me/old-2/"); /* an event of another calendar */
		struct entry *n = write_entry(&s, d, "a note", T0, ev->id), *j = write_entry(&s, d, "an entry", T0 + 1, 0);
		CHECK_STR(n->cal, "/me/device/");
		CHECK_STR(j->cal, "/me/device/");
		CHECK_STR(ev->cal, "/me/old-2/");
		for (int i = 0; i < s.n; i++) /* no sync pass of the account can see a journal object */
			CHECK(s.e[i]->kind != E_JOURNAL || strcmp(s.e[i]->cal, "/me/acc-1/"));
		/* a place that doesn't take journal entries isn't one */
		CHECK(!jr_cal_move(&s, "/me/old-2/"));
		CHECK_INT(jr_cal_pending(&s, "/me/acc-1/"), 2);
		CHECK(jr_cal_move(&s, "/me/acc-1/"));
		CHECK_STR(jr_cal(&s), "/me/acc-1/");
		CHECK_STR(n->cal, "/me/acc-1/");
		CHECK_STR(ev->cal, "/me/old-2/");
		struct entry *k = write_entry(&s, d, "later", T0 + 5, 0);
		CHECK_STR(k->cal, "/me/acc-1/");
		CHECK_INT(jr_cal_pending(&s, "/me/acc-1/"), 0);
		/* back on the device: moved there, nothing more goes to the account */
		CHECK(jr_cal_move(&s, ""));
		CHECK_STR(jr_cal(&s), "/me/device/");
		CHECK_STR(k->cal, "/me/device/");
		/* a hidden journal calendar: its entries are shown and counted nowhere, and not deleted */
		struct entry *l[8];
		CHECK_INT(jr_day(&s, d, l, 8), 3);
		store_cal_show(&s, "/me/device/", false);
		CHECK_INT(jr_day(&s, d, l, 8), 0);
		bool m[2];
		CHECK_INT(jr_marks(&s, d, d + 1, m), 0);
		CHECK_INT(jr_cal_pending(&s, "/me/device/"), 0);
		store_cal_show(&s, "/me/device/", true);
		CHECK_INT(jr_day(&s, d, l, 8), 3);
		store_free(&s);
	}

	{ /* the choice is kept with the settings */
		char dir[] = "out/test-journal-XXXXXX";
		mkdir("out", 0755);
		CHECK(mkdtemp(dir) != NULL);
		struct store s;
		store_init(&s, dir);
		store_cal_set(&s, &DEV), store_cal_set(&s, &ACC);
		jr_cal_move(&s, "/me/acc-1/");
		CHECK(store_save_settings(&s));
		struct store r;
		store_init(&r, dir);
		store_cal_set(&r, &DEV), store_cal_set(&r, &ACC);
		CHECK(store_load(&r));
		CHECK_STR(jr_cal(&r), "/me/acc-1/");
		store_free(&r), store_free(&s);
	}
	{ /* a fake server (Scenario 8): one that lists journal entries among a calendar's components is offered,
	   * one that lists only events and to-dos isn't, one that says nothing is tried once with a journal
	   * object and, when it refuses, isn't offered and the reason is kept */
		struct fake {
			struct pl_cal cal;
			bool refuses;
			const char *reason;
		};
		static struct fake F[4] = {
			{ { "/me/lists/", "Lists", "cloud.example.org", CK_EVENT | CK_TODO | CK_JOURNAL, false, false, false, "a" }, false, NULL },
			{ { "/me/ev/", "Events", "calendar.example.net", CK_EVENT | CK_TODO, false, false, false, "b" }, false, NULL },
			{ { "/me/quiet-ok/", "Quiet", "mail.example.com", CK_EVENT | CK_TODO | CK_UNSAID, false, false, false, "c" }, false, NULL },
			{ { "/me/quiet-no/", "Quiet too", "mail.example.org", CK_EVENT | CK_TODO | CK_UNSAID, false, false, false, "d" }, true,
			  "The server answered 403: no journal entries here." },
		};
		struct store s;
		store_init(&s, NULL);
		store_cal_set(&s, &DEV);
		for (int i = 0; i < 4; i++)
			store_cal_set(&s, &F[i].cal);
		CHECK_INT(jr_offer(store_cal(&s, "/me/lists/")), JR_OFFER_YES);
		CHECK_INT(jr_offer(store_cal(&s, "/me/ev/")), JR_OFFER_NO);
		CHECK_INT(jr_offer(store_cal(&s, "/me/quiet-ok/")), JR_OFFER_TRY);
		CHECK(!jr_place_pick(&s, "/me/ev/")); /* not offered: nothing moves */
		CHECK_STR(jr_cal(&s), "/me/device/");
		/* the server that lists it: the journal goes there at once, nothing is tried */
		struct entry *a = write_entry(&s, d, "one", T0, 0), *b = write_entry(&s, d, "two", T0 + 1, 0);
		CHECK(jr_place_pick(&s, "/me/lists/") && !s.jtry[0]);
		CHECK_STR(a->cal, "/me/lists/");
		CHECK(jr_place_pick(&s, "") && !strcmp(a->cal, "/me/device/"));
		/* one that says nothing and takes it: tried with the oldest entry, then kept */
		CHECK(jr_place_pick(&s, "/me/quiet-ok/"));
		CHECK_STR(s.jtry, "/me/quiet-ok/");
		CHECK(jr_try_object(&s) == a && !strcmp(a->cal, "/me/quiet-ok/"));
		jr_try_result(&s, !F[2].refuses, F[2].reason); /* the fake answers: accepted */
		CHECK(!s.jtry[0]);
		CHECK_STR(jr_cal(&s), "/me/quiet-ok/");
		CHECK_STR(b->cal, "/me/quiet-ok/");
		CHECK(!store_cal(&s, "/me/quiet-ok/")->jr_why[0]);
		CHECK(jr_place_pick(&s, ""));
		/* one that says nothing and refuses: the journal comes back, the calendar isn't offered, the reason shown */
		CHECK(jr_place_pick(&s, "/me/quiet-no/"));
		CHECK_STR(a->cal, "/me/quiet-no/");
		jr_try_result(&s, !F[3].refuses, F[3].reason);
		CHECK(!s.jtry[0]);
		CHECK_STR(jr_cal(&s), "/me/device/");
		CHECK_STR(a->cal, "/me/device/");
		CHECK_STR(b->cal, "/me/device/");
		CHECK_INT(jr_offer(store_cal(&s, "/me/quiet-no/")), JR_OFFER_NO);
		CHECK_STR(store_cal(&s, "/me/quiet-no/")->jr_why, "The server answered 403: no journal entries here.");
		CHECK(!jr_place_pick(&s, "/me/quiet-no/")); /* not offered again */
		/* a refusal without the server's words says it plainly */
		CHECK(jr_place_pick(&s, "/me/quiet-ok/"));
		jr_try_result(&s, false, NULL);
		CHECK(strstr(store_cal(&s, "/me/quiet-ok/")->jr_why, "wouldn’t take a journal entry") != NULL);
		store_free(&s);
	}
	{ /* changing when an entry was begun (spec 003 FR-039a): the time, the day, the order, a note's day, the ink untouched */
		struct store s;
		store_init(&s, NULL);
		struct entry *a = write_entry(&s, d, "light on the kitchen wall", at_(d, 7, 48, 0), 0),
			     *b = write_entry(&s, d, "a quick visit", at_(d, 14, 55, 0), 0),
			     *c = write_entry(&s, d, "a long walk after dinner", at_(d, 20, 10, 12), 0);
		CHECK(a && b && c);
		uint32_t ids[8];
		CHECK_INT(jr_minute(c), 20 * 60 + 10);
		/* the time: 11:30, the entry takes its place among the day's by it, on the same day */
		int ns = c->f.ns;
		char *reading = strdup(c->f.value);
		CHECK(jr_move(&s, c, d, 11 * 60 + 30));
		CHECK_INT(jr_minute(c), 11 * 60 + 30);
		CHECK_INT(c->per.start, d);
		CHECK_INT(order(&s, d, ids, 8), 3);
		CHECK(ids[0] == a->id && ids[1] == c->id && ids[2] == b->id);
		CHECK(c->f.ns == ns && !strcmp(c->f.value, reading)); /* its ink and its reading are not touched */
		free(reading);
		/* a tap that changes nothing changes nothing, its seconds included */
		long long age = c->age;
		CHECK(!jr_move(&s, c, d, 11 * 60 + 30) && c->age == age);
		/* the hour and the minute round the clock: 00:00 is the first of the day, 23:55 the last */
		CHECK(jr_move(&s, b, d, 0) && jr_minute(b) == 0 && order(&s, d, ids, 8) == 3 && ids[0] == b->id);
		CHECK(jr_move(&s, b, d, 23 * 60 + 55) && order(&s, d, ids, 8) == 3 && ids[2] == b->id);
		CHECK(!jr_move(&s, b, d, 24 * 60) && !jr_move(&s, b, d, -1));
		CHECK(jr_move(&s, b, d, 14 * 60 + 55));
		/* two at the same minute keep the order they had, the moved one last */
		struct entry *e = write_entry(&s, d, "second thoughts", at_(d, 11, 30, 40), 0);
		CHECK(jr_move(&s, a, d, 11 * 60 + 30)); /* 07:48 -> 11:30: after c (11:30:12) and e (11:30:40) */
		CHECK_INT(order(&s, d, ids, 8), 4);
		CHECK(ids[0] == c->id && ids[1] == e->id && ids[2] == a->id && ids[3] == b->id);
		CHECK(jr_move(&s, a, d, 7 * 60 + 48) && jr_move(&s, e, d, 21 * 60) && jr_move(&s, e, d, 11 * 60 + 30));
		CHECK(order(&s, d, ids, 8) == 4 && ids[0] == a->id && ids[1] == c->id && ids[2] == e->id); /* e last in its minute */
		/* another day: it shows there by its time, and no longer here; the page it was on stays */
		struct entry *f1 = write_entry(&s, d + 1, "next day, morning", at_(d + 1, 9, 0, 0), 0),
			     *f2 = write_entry(&s, d + 1, "next day, late", at_(d + 1, 21, 30, 0), 0);
		CHECK(jr_move(&s, c, d + 1, jr_minute(c)));
		CHECK_INT(c->per.start, d + 1);
		CHECK_INT(jr_minute(c), 11 * 60 + 30);
		CHECK_INT(order(&s, d, ids, 8), 3);
		for (int i = 0; i < 3; i++)
			CHECK(ids[i] != c->id);
		CHECK_INT(order(&s, d + 1, ids, 8), 3);
		CHECK(ids[0] == f1->id && ids[1] == c->id && ids[2] == f2->id);
		bool mk[3];
		CHECK_INT(jr_marks(&s, d, d + 2, mk), 2);
		/* it is journalled and saved as its own data: CREATED and the day follow, and read back they order the same */
		char *t = store_ics(&s), *u = unfold(t);
		char want[64];
		time_t ct = (time_t)c->age;
		strftime(want, sizeof want, "CREATED:%Y%m%dT%H%M%SZ", gmtime(&ct));
		CHECK(has_line(u, want));
		struct store r;
		store_init(&r, NULL);
		CHECK(store_parse_ics(&r, t));
		CHECK_INT(order(&r, d + 1, ids, 8), 3);
		CHECK(r.n == s.n && jr_day(&r, d + 1, (struct entry *[32]){ 0 }, 32) == 3);
		store_free(&r);
		free(t), free(u);
		/* only a journal entry moves */
		struct entry *ev = event(&s, d, "dentist", 14 * 60, 15 * 60);
		CHECK(!jr_move(&s, ev, d + 2, 9 * 60) && ev->per.start == d);
		/* the search index follows with the day: what is handed over changes when the day does, not with the time */
		struct ask_doc d0, d1, d2;
		CHECK(ask_doc_of(&s, a, &d0));
		CHECK(jr_move(&s, a, d, 9 * 60) && ask_doc_of(&s, a, &d1) && d1.hash == d0.hash);
		CHECK(jr_move(&s, a, d + 5, 9 * 60) && ask_doc_of(&s, a, &d2) && d2.hash != d0.hash && d2.dayn == d + 5);
		free((char *)d0.text), free((char *)d1.text), free((char *)d2.text);
		store_free(&s);
	}
	{ /* a note: its date is its event's day and is changed only by moving the event; its time changes among its date's entries */
		struct store s;
		store_init(&s, NULL);
		struct entry *ev = event(&s, d, "dentist", 14 * 60, 15 * 60);
		struct entry *n = write_entry(&s, d, "a quick visit", at_(d, 14, 55, 0), ev->id),
			     *p = write_entry(&s, d, "evening", at_(d, 18, 0, 0), 0);
		CHECK(n && p && n->ev[0] && jr_day_fixed(n) && !jr_day_fixed(p));
		uint32_t ids[8];
		CHECK(jr_move(&s, n, d + 4, 19 * 60)); /* a day asked for: it keeps its event's */
		CHECK_INT(n->per.start, d);
		CHECK_INT(jr_minute(n), 19 * 60);
		CHECK(order(&s, d, ids, 8) == 2 && ids[0] == p->id && ids[1] == n->id);
		CHECK(jr_move(&s, n, d, 9 * 60) && order(&s, d, ids, 8) == 2 && ids[0] == n->id);
		/* the event moves: its note follows with its time of day */
		ev->per = (struct period){ P_DAY, d + 2 };
		CHECK_INT(jr_follow(&s, ev, false), 1);
		CHECK_INT(n->per.start, d + 2);
		/* released from its event (kept as a plain entry), its date can be changed */
		CHECK(jr_release(&s, ev, true, false) == 1 && !jr_day_fixed(n));
		CHECK(jr_move(&s, n, d + 6, 9 * 60) && n->per.start == d + 6);
		store_free(&s);
	}
	return t_done("journal");
}
