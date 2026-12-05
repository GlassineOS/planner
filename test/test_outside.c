// SPDX-License-Identifier: GPL-2.0-or-later
/* Outside entries (spec 002 FR-010, FR-011, FR-016 to FR-018): entries the planner didn't write
 * keep every line it doesn't model; their words are marked as from elsewhere until the person
 * changes them, through closing and opening; they are drawn typed, never as the person's font,
 * and in another hand only while it is chosen and available, the stored text the same either way. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/view.h"
#include "outside.h"
#include "sample.h"
#include "t.h"

/* the text unfolded, without CRs: one content line per '\n' */
static char *unfold(const char *t)
{
	size_t n = strlen(t);
	char *o = malloc(n + 1), *q = o;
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

/* every line of in (unfolded) but those named in skip is a line of out */
static int lines_kept(const char *in, const char *out, const char *const *skip)
{
	char *a = unfold(in), *b = unfold(out);
	int missing = 0;
	for (char *l = strtok(a, "\n"); l; l = strtok(NULL, "\n")) {
		bool sk = false;
		for (int i = 0; skip && skip[i]; i++)
			sk |= !strncmp(l, skip[i], strlen(skip[i]));
		if (!sk && !has_line(b, l)) {
			fprintf(stderr, "  not kept: %s\n", l);
			missing++;
		}
	}
	free(a), free(b);
	return missing;
}

/* the entry with that title; one from elsewhere first */
static struct entry *by_text(struct store *s, const char *v)
{
	struct entry *own = NULL;
	for (int i = 0; i < s->n; i++)
		if (s->e[i]->f.value && !strcmp(s->e[i]->f.value, v)) {
			if (s->e[i]->f.nout || s->e[i]->keep)
				return s->e[i];
			own = own ? own : s->e[i];
		}
	return own;
}

/* the words of f's value marked from elsewhere, as "a|b|c" */
static const char *marked(const struct field *f)
{
	static char o[256];
	o[0] = 0;
	for (int i = 0; i < f->nout; i++)
		snprintf(o + strlen(o), sizeof o - strlen(o), "%s%.*s", i ? "|" : "", (int)f->out[i].len, f->value + f->out[i].start);
	return o;
}

/* the stand-in generator (spec 002 Acceptance): one stroke across each word's box */
static int hand_calls;
static const struct pl_stroke *stand_in(void *ud, const char *text, size_t len, double px, int *n)
{
	static struct pl_point pt[2];
	static struct pl_stroke st = { 0, pt, 2 };
	hand_calls++;
	pt[0] = (struct pl_point){ 0, (float)(px * 0.6), 0.6f, 0 };
	pt[1] = (struct pl_point){ (float)(len * px * 0.5), (float)(px * 0.6), 0.6f, 10 };
	*n = 1;
	return &st;
}
static const struct pl_stroke *not_ready(void *ud, const char *text, size_t len, double px, int *n)
{
	hand_calls++;
	return NULL;
}

/* the ink pixels (darker than mid grey) in a rectangle */
static int dark(cairo_surface_t *sf, int x0, int y0, int x1, int y1)
{
	cairo_surface_flush(sf);
	const unsigned char *d = cairo_image_surface_get_data(sf);
	int st = cairo_image_surface_get_stride(sf), n = 0;
	for (int y = y0; y < y1; y++)
		for (int x = x0; x < x1; x++) {
			uint32_t p = ((const uint32_t *)(d + y * st))[x];
			n += ((p >> 16 & 255) + (p >> 8 & 255) + (p & 255)) < 3 * 128;
		}
	return n;
}

/* the day agenda of the sample's Thursday painted; the outside "team call"'s title field on it */
#define ANY (-999)
static const struct vhit *find_hit(const struct view *v, enum act a, int arg, int id)
{
	for (int i = 0; i < v->nh; i++)
		if (v->hit[i].a == a && (arg == ANY || v->hit[i].arg == arg) && (id < 0 || v->hit[i].id == (uint32_t)id))
			return &v->hit[i];
	return NULL;
}

static void lay(struct store *s, struct view *v, const struct look *L)
{
	cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)v->W, (int)v->H);
	cairo_t *cr = cairo_create(sf);
	view_layout(v, s, L, cr);
	view_paint(v, s, L, cr);
	cairo_destroy(cr);
	cairo_surface_destroy(sf);
}

static cairo_surface_t *paint_day(struct store *s, struct view *v, const struct look *L, const struct vfield **tf)
{
	cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 702, 896);
	cairo_t *cr = cairo_create(sf);
	view_layout(v, s, L, cr);
	view_paint(v, s, L, cr);
	cairo_destroy(cr);
	struct entry *x = by_text(s, "team call");
	*tf = NULL;
	for (int i = 0; x && i < v->nf; i++)
		if (v->f[i].k == F_ENTRY && v->f[i].entry == x->id && v->f[i].sub == EF_TITLE)
			*tf = &v->f[i];
	return sf;
}

int main(void)
{
	setenv("GLASSINE_PLANNER_TODAY", SAMPLE_TODAY, 1);
	setenv("GLASSINE_PLANNER_TZ", "UTC0", 1);
	setenv("GLASSINE_PLANNER_NOW", "860", 1);

	/* ---- the set from elsewhere: every line the planner doesn't model kept, also after an edit ---- */
	{
		struct store s;
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, OUTSIDE_SET));
		CHECK_INT(s.n, 3);
		struct entry *ev = by_text(&s, "weekly review"), *td = by_text(&s, "send the invoice"),
			     *jn = by_text(&s, "long walk by the river");
		CHECK(ev && ev->kind == E_EVENT && td && td->kind == E_TODO && jn && jn->kind == E_NOTE);
		/* a long uid stays whole (another app knows the entry by it) */
		CHECK(ev && strlen(ev->uid) > 100 && strstr(ev->uid, "@calendar.example.org"));
		/* its place and notes are its page's (FR-011) */
		CHECK(ev && ev->xf[EF_WHERE - 1].value && !strcmp(ev->xf[EF_WHERE - 1].value, "Room 3, second floor"));
		CHECK(ev && ev->xf[EF_NOTES - 1].value && !strncmp(ev->xf[EF_NOTES - 1].value, "Agenda: numbers, then", 21));
		/* the text came from elsewhere: every word marked (FR-010) */
		CHECK_STR(marked(&ev->f), "weekly|review");
		CHECK_STR(marked(&ev->xf[EF_WHERE - 1]), "Room|3,|second|floor");
		CHECK_STR(marked(&td->f), "send|the|invoice");
		CHECK_STR(marked(&jn->f), "long|walk|by|the|river");
		/* a to-do of the day it is due (FR-012), not the event's before it */
		CHECK(td && td->per.start == day_from_ymd(2027, 3, 12) && ev && ev->per.start == day_from_ymd(2027, 3, 11));
		static const char *const HEAD[] = { "BEGIN:VCALENDAR", "VERSION:", "PRODID:", "END:VCALENDAR", NULL };
		char *out = store_ics(&s);
		CHECK_INT(lines_kept(OUTSIDE_SET, out, HEAD), 0);
		/* the planner's data added: its kind, and the marks */
		CHECK(strstr(out, "X-GLASSINE-KIND:event\r\n") && strstr(out, "X-GLASSINE-OUTSIDE:0+6 7+6\r\n"));
		/* written and read again: the same text, the same marks (closed and opened, FR-017) */
		struct store r;
		store_init(&r, NULL);
		CHECK(store_parse_ics(&r, out));
		char *out2 = store_ics(&r);
		CHECK_STR(out2, out);
		struct entry *rev = by_text(&r, "weekly review");
		CHECK(rev && !strcmp(marked(&rev->f), "weekly|review"));
		free(out2);
		store_free(&r);

		/* the person writes after the title with the pen: the title is the region's value, the
		 * typed words stay typed (marked), the new ones are ink; every other line is kept */
		uint32_t id = ev->id;
		struct pl_point pt[3] = { { 150, 10, 0.5f, 0 }, { 160, 14, 0.5f, 8 }, { 170, 10, 0.5f, 16 } };
		field_stroke(&s, &id, EF_TITLE, NULL, 7, pt, 3);
		uint32_t ks[] = { 7 };
		struct pl_word w[3] = { { .start = 0, .len = 6, .set = true, .box = { 0, 4, 60, 20 } },
					{ .start = 7, .len = 6, .set = true, .box = { 66, 4, 60, 20 } },
					{ .start = 14, .len = 5, .ks = ks, .nks = 1 } };
		CHECK(!field_value(&s, &id, EF_TITLE, "weekly review notes", w, 3, NULL, 0, NULL, 0));
		CHECK_STR(marked(&ev->f), "weekly|review");
		char *out3 = store_ics(&s);
		static const char *const EDITED[] = { "BEGIN:VCALENDAR", "VERSION:", "PRODID:", "END:VCALENDAR", "SUMMARY", NULL };
		CHECK_INT(lines_kept(OUTSIDE_SET, out3, EDITED), 0);
		char *u3 = unfold(out3);
		CHECK(has_line(u3, "SUMMARY:weekly review notes"));
		CHECK(!strstr(u3, "SUMMARY;LANGUAGE=en:weekly review\n"));
		free(u3);
		/* moved to another time: written in the event's own zone (FR-041), an hour later */
		ev->start += 60, ev->end += 60;
		char *out4 = store_ics(&s), *u4 = unfold(out4);
		CHECK(has_line(u4, "DTSTART;TZID=Europe/Berlin:20270311T100000") &&
		      has_line(u4, "DTEND;TZID=Europe/Berlin:20270311T110000"));
		CHECK(has_line(u4, "RRULE:FREQ=WEEKLY;BYDAY=TH,FR;COUNT=10")); /* its repeat rule unchanged */
		/* the file's time zone stays for the entries that name it */
		CHECK(has_line(u4, "TZID:Europe/Berlin") && has_line(u4, "TZNAME:CEST"));
		free(out4), free(u4), free(out3), free(out);
		store_free(&s);
	}

	/* ---- the marks follow the person's changes (FR-017) ---- */
	{
		struct store s;
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, OUTSIDE_DAY11));
		struct entry *x = by_text(&s, "team call");
		CHECK(x != NULL);
		uint32_t id = x ? x->id : 0;
		/* a word changed in text mode is the person's from then on; the others stay */
		CHECK(field_typed(&s, &id, EF_TITLE, NULL, "team meeting") == x);
		CHECK_STR(marked(&x->f), "team");
		/* the region's value of that text: still only "team" */
		struct pl_word w[2] = { { .start = 0, .len = 4, .set = true, .box = { 0, 4, 40, 20 } },
					{ .start = 5, .len = 7, .set = true, .box = { 46, 4, 70, 20 } } };
		field_value(&s, &id, EF_TITLE, "team meeting", w, 2, NULL, 0, NULL, 0);
		CHECK_STR(marked(&x->f), "team");
		/* a word added before it shifts it; the mark goes with the word */
		field_value(&s, &id, EF_TITLE, "big team meeting", NULL, 0, NULL, 0, NULL, 0);
		CHECK_STR(marked(&x->f), "team");
		/* the word written over in ink (it has strokes in the region's layout): the person's */
		uint32_t ks[] = { 3 };
		struct pl_word wi[1] = { { .start = 4, .len = 4, .ks = ks, .nks = 1 } };
		field_value(&s, &id, EF_TITLE, "big team meeting", wi, 1, NULL, 0, NULL, 0);
		CHECK_STR(marked(&x->f), "");
		/* the same word typed again is not from elsewhere again */
		field_value(&s, &id, EF_TITLE, "team call", NULL, 0, NULL, 0, NULL, 0);
		CHECK_STR(marked(&x->f), "");
		/* a new region for it reads nothing at first (it hasn't the text yet): that empty value
		 * leaves the field as it is; a value once it has the text is the field's */
		struct store e;
		store_init(&e, NULL);
		store_parse_ics(&e, OUTSIDE_DAY11);
		struct entry *y = by_text(&e, "team call");
		uint32_t yid = y ? y->id : 0;
		CHECK(!field_value(&e, &yid, EF_TITLE, "", NULL, 0, NULL, 0, NULL, 0));
		CHECK(y && y->f.value && !strcmp(y->f.value, "team call") && !strcmp(marked(&y->f), "team|call"));
		static const unsigned char ST[] = { 1, 2, 3 };
		field_value(&e, &yid, EF_TITLE, "team call", w, 2, NULL, 0, ST, sizeof ST);
		CHECK_STR(marked(&y->f), "team|call");
		field_value(&e, &yid, EF_TITLE, "", NULL, 0, NULL, 0, ST, sizeof ST); /* the person emptied it */
		CHECK(y && !y->f.value && y->f.nout == 0);
		/* ink without the planner's kind (an older planner's, or another ink app's) isn't from elsewhere */
		struct store k;
		store_init(&k, NULL);
		struct entry *kt = store_add(&k, E_TODO, period_of(P_DAY, day_today()));
		sample_ink(&kt->f, "post", 2, 24, 5);
		field_set_value(&kt->f, "post", NULL, 0);
		char *ki = store_ics(&k), *kk = strstr(ki, "X-GLASSINE-KIND:todo\r\n");
		CHECK(kk != NULL);
		if (kk)
			memmove(kk, kk + strlen("X-GLASSINE-KIND:todo\r\n"), strlen(kk + strlen("X-GLASSINE-KIND:todo\r\n")) + 1);
		store_parse_ics(&e, ki);
		free(ki);
		store_free(&k);
		struct entry *z = by_text(&e, "post");
		CHECK(z && z->f.ns > 0 && z->f.nout == 0);
		store_free(&e);
		/* the planner's own entries have no marks, nor does text typed into an empty row */
		struct store m;
		store_init(&m, NULL);
		sample_fill(&m);
		int marks = 0;
		for (int i = 0; i < m.n; i++)
			for (int f = 0; f < EF_N; f++)
				marks += entry_sub(m.e[i], f) ? entry_sub(m.e[i], f)->nout : 0;
		CHECK_INT(marks, 0);
		uint32_t nid = 0;
		struct fmake mk = { E_TODO, period_of(P_DAY, day_today()), "", 1 };
		struct entry *t = field_typed(&m, &nid, EF_TITLE, &mk, "typed here");
		CHECK(t && t->f.nout == 0);
		char *a = store_ics(&m);
		CHECK(!strstr(a, "OUTSIDE"));
		/* and the planner's own file reads back byte for byte */
		struct store r;
		store_init(&r, NULL);
		store_parse_ics(&r, a);
		char *b = store_ics(&r);
		CHECK_STR(b, a);
		free(a), free(b);
		store_free(&r), store_free(&m), store_free(&s);
	}

	/* ---- the choice (FR-016): typed by default, another hand only while available ---- */
	{
		char dir[] = "/tmp/pl-outside-XXXXXX";
		CHECK(mkdtemp(dir) != NULL);
		struct store s;
		store_init(&s, dir);
		CHECK_INT(s.outside_hand, 0);
		CHECK(!store_outside_hand(&s));
		s.outside_hand = 1;
		CHECK(!store_outside_hand(&s)); /* chosen, not available: typed */
		s.hand_ready = true;
		CHECK(store_outside_hand(&s));
		CHECK(store_save_settings(&s));
		struct store r;
		store_init(&r, dir);
		CHECK(store_load(&r));
		CHECK_INT(r.outside_hand, 1);
		CHECK(!r.hand_ready); /* the system says so again in each run */
		r.outside_hand = 0;
		CHECK(store_save_settings(&r));
		struct store q;
		store_init(&q, dir);
		store_load(&q);
		CHECK_INT(q.outside_hand, 0);
		store_free(&q), store_free(&r), store_free(&s);
		char p[64];
		snprintf(p, sizeof p, "%s/settings.conf", dir);
		remove(p);
		remove(dir);
	}

	/* ---- drawn typed: never the person's font, also with Set in Autograph (FR-017) ---- */
	{
		struct store s;
		store_init(&s, NULL);
		sample_fill(&s);
		for (int i = 0; i < s.n; i++) /* the board drops the sample's own team call that day */
			if (s.e[i]->f.value && !strcmp(s.e[i]->f.value, "team call") && s.e[i]->per.start == day_today()) {
				store_delete(&s, s.e[i]->id);
				break;
			}
		CHECK(store_parse_ics(&s, OUTSIDE_DAY11));
		int today = day_today();
		struct period d = period_of(P_DAY, today);
		store_choose(&s, d, d.start, "day-agenda");
		struct look L;
		look_init(&L, "white");
		struct view v = { .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1 };
		const struct vfield *tf;
		cairo_surface_t *a = paint_day(&s, &v, &L, &tf);
		struct entry *x = by_text(&s, "team call");
		CHECK(tf != NULL);
		/* laid out typed on its first line, from the left */
		CHECK(x && x->f.nw == 2 && x->f.w[0].set && !x->f.w[0].nks && !x->f.w[0].npath && x->f.w[1].box[0] > x->f.w[0].box[2]);
		int ta = tf ? dark(a, (int)tf->x, (int)tf->y, (int)(tf->x + fmin(tf->w, 120)), (int)(tf->y + 28)) : 0;
		CHECK(ta > 20); /* its words are drawn */
		/* the region's layout for it, as a set word in the person's font would come: a filled square.
		 * A word from elsewhere never takes that outline, with Set in Autograph on or off */
		float sq[] = { 0, 0, 4, 1, 30, 4, 1, 30, 18, 1, 0, 18, 4 };
		struct pl_word w[2] = { { .start = 0, .len = 4, .set = true, .box = { 0, 4, 34, 18 }, .path = sq, .npath = 13 },
					{ .start = 5, .len = 4, .set = true, .box = { 40, 4, 34, 18 } } };
		field_set_words(&x->f, w, 2);
		for (int ag = 0; ag < 2; ag++) {
			s.autograph = ag;
			cairo_surface_t *b = paint_day(&s, &v, &L, &tf);
			/* the square's middle stays mostly paper: typed letters, not a filled outline */
			int in = tf ? dark(b, (int)tf->x + 4, (int)tf->y + 8, (int)tf->x + 26, (int)tf->y + 18) : 999;
			CHECK(in < 22 * 10 * 6 / 10);
			cairo_surface_destroy(b);
		}
		/* the person's word in that title (not marked) does take its outline */
		x->f.nout = 1; /* "team" no longer from elsewhere */
		x->f.out[0] = (struct pl_span){ 5, 4 };
		field_set_words(&x->f, w, 2); /* a new version of its ink: the painted one isn't kept */
		cairo_surface_t *c = paint_day(&s, &v, &L, &tf);
		int filled = tf ? dark(c, (int)tf->x + 4, (int)tf->y + 8, (int)tf->x + 26, (int)tf->y + 18) : 0;
		CHECK(filled > 22 * 10 * 8 / 10);
		cairo_surface_destroy(c);
		field_mark_outside(&x->f);
		s.autograph = false;

		/* another hand (FR-016, FR-018): the hook is asked only while it is chosen and available */
		v.hand = (struct pl_hand){ stand_in, NULL };
		hand_calls = 0;
		s.outside_hand = 1, s.hand_ready = false;
		cairo_surface_t *t1 = paint_day(&s, &v, &L, &tf);
		CHECK_INT(hand_calls, 0);
		s.outside_hand = 0, s.hand_ready = true;
		cairo_surface_t *t2 = paint_day(&s, &v, &L, &tf);
		CHECK_INT(hand_calls, 0);
		/* typed either way: the same pixels */
		CHECK(!memcmp(cairo_image_surface_get_data(t1), cairo_image_surface_get_data(t2),
			      (size_t)cairo_image_surface_get_stride(t1) * 896));
		char *typed = store_ics(&s);
		s.outside_hand = 1;
		cairo_surface_t *h = paint_day(&s, &v, &L, &tf);
		CHECK(hand_calls >= 2); /* each outside word in view */
		CHECK(memcmp(cairo_image_surface_get_data(t1), cairo_image_surface_get_data(h),
			     (size_t)cairo_image_surface_get_stride(t1) * 896));
		/* the entry's stored text the same with either choice (FR-018) */
		char *hand = store_ics(&s);
		CHECK_STR(hand, typed);
		/* not ready yet: typed, as without it */
		v.hand = (struct pl_hand){ not_ready, NULL };
		cairo_surface_t *nr = paint_day(&s, &v, &L, &tf);
		CHECK(!memcmp(cairo_image_surface_get_data(t1), cairo_image_surface_get_data(nr),
			      (size_t)cairo_image_surface_get_stride(t1) * 896));
		free(typed), free(hand);
		cairo_surface_destroy(nr), cairo_surface_destroy(h), cairo_surface_destroy(t2), cairo_surface_destroy(t1);
		cairo_surface_destroy(a);
		store_free(&s);
	}
	{ /* a journal entry with only a SUMMARY: its text, written back as SUMMARY (FR-012, FR-013) */
		struct store s;
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Phone//EN\r\n"
					 "BEGIN:VJOURNAL\r\nUID:j-9@phone.example.org\r\nDTSTAMP:20270311T200000Z\r\n"
					 "DTSTART;VALUE=DATE:20270311\r\nSUMMARY:rain all afternoon\r\nEND:VJOURNAL\r\nEND:VCALENDAR\r\n"));
		struct entry *j = by_text(&s, "rain all afternoon");
		CHECK(j && j->kind == E_NOTE && j->f.nout == 3);
		char *t = store_ics(&s), *u = unfold(t);
		CHECK(has_line(u, "SUMMARY:rain all afternoon"));
		CHECK(!strstr(u, "DESCRIPTION:"));
		free(t), free(u);
		if (j)
			field_set_value(&j->f, "rain all afternoon, then sun", NULL, 0);
		t = store_ics(&s), u = unfold(t);
		CHECK(has_line(u, "SUMMARY:rain all afternoon\\, then sun"));
		CHECK(!strstr(u, "DESCRIPTION:"));
		free(t), free(u);
		store_free(&s);
	}
	{ /* an event's participants in With, typed; unchanged, nothing is added to it (FR-011) */
		struct store s;
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Server//EN\r\n"
					 "BEGIN:VEVENT\r\nUID:p-3@cloud.example.org\r\nDTSTAMP:20270301T080000Z\r\n"
					 "DTSTART:20270311T150000Z\r\nDTEND:20270311T160000Z\r\nSUMMARY:planning call\r\n"
					 "ORGANIZER;CN=Robin:mailto:robin@example.org\r\n"
					 "ATTENDEE;CN=Kai;PARTSTAT=ACCEPTED:mailto:kai@example.org\r\n"
					 "ATTENDEE;PARTSTAT=NEEDS-ACTION:mailto:noor@example.org\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"));
		struct entry *e = by_text(&s, "planning call");
		CHECK(e && e->xf[EF_WITH - 1].value && !strcmp(e->xf[EF_WITH - 1].value, "Kai · noor"));
		CHECK(e && e->xf[EF_WITH - 1].nout == 3);
		char *t = store_ics(&s);
		CHECK(!strstr(t, "X-GLASSINE-WITH:"));
		CHECK(strstr(t, "ATTENDEE;CN=Kai") != NULL);
		free(t);
		if (e)
			field_set_value(&e->xf[EF_WITH - 1], "Kai · Noor · Sam", NULL, 0);
		t = store_ics(&s);
		CHECK(strstr(t, "X-GLASSINE-WITH:Kai · Noor · Sam") != NULL);
		free(t);
		store_free(&s);
	}
	{ /* a handwritten title another app changed (001 FR-025a): typed, its ink gone */
		struct store s;
		store_init(&s, NULL);
		struct entry *e = store_add(&s, E_EVENT, period_of(P_DAY, day_from_ymd(2027, 3, 11)));
		e->start = 9 * 60, e->end = 10 * 60;
		struct pl_point pt[3] = { { 2, 20, 0.5f, 0 }, { 30, 22, 0.5f, 5 }, { 60, 18, 0.5f, 9 } };
		field_add_stroke(&e->f, 1, pt, 3);
		field_set_value(&e->f, "dentist", NULL, 0);
		char *t = store_ics(&s);
		struct store r;
		store_init(&r, NULL);
		CHECK(store_parse_ics(&r, t)); /* as it was: its ink */
		struct entry *a = by_text(&r, "dentist");
		CHECK(a && a->f.ns == 1 && a->f.nout == 0);
		store_free(&r);
		char *at = strstr(t, "SUMMARY:dentist\r\n"), c[8192];
		CHECK(at != NULL);
		if (at) {
			snprintf(c, sizeof c, "%.*sSUMMARY:dentist at 3%s", (int)(at - t), t, at + strlen("SUMMARY:dentist"));
			store_init(&r, NULL);
			CHECK(store_parse_ics(&r, c));
			a = by_text(&r, "dentist at 3");
			CHECK(a && a->f.ns == 0 && a->f.nw == 0 && !strcmp(marked(&a->f), "dentist|at|3"));
			store_free(&r);
		}
		free(t);
		store_free(&s);
	}
	{ /* review of the above: ink without text kept when another app adds text beside it; a
	   * cleared With stays cleared; a CR in a typed text keeps its ink; an empty CN */
		struct pl_point pt[3] = { { 2, 20, 0.5f, 0 }, { 30, 22, 0.5f, 5 }, { 60, 18, 0.5f, 9 } };
		struct store s, r;
		store_init(&s, NULL);
		struct entry *n = store_add(&s, E_NOTE, period_of(P_DAY, day_from_ymd(2027, 3, 11)));
		field_add_stroke(&n->f, 1, pt, 3); /* a sketch: ink, no text */
		struct entry *e = store_add(&s, E_EVENT, period_of(P_DAY, day_from_ymd(2027, 3, 11)));
		e->start = 9 * 60, e->end = 10 * 60;
		field_set_value(&e->f, "sketch review", NULL, 0);
		field_add_stroke(&e->xf[EF_WITH - 1], 1, pt, 3); /* With drawn, no text */
		struct entry *c = store_add(&s, E_EVENT, period_of(P_DAY, day_from_ymd(2027, 3, 12)));
		c->start = 9 * 60, c->end = 10 * 60;
		field_add_stroke(&c->f, 1, pt, 3);
		field_set_value(&c->f, "cr\rhere", NULL, 0);
		char *t = store_ics(&s);
		/* another app adds a SUMMARY to the note and attendees to the event */
		char buf[65536];
		snprintf(buf, sizeof buf, "%s", t);
		char *nj = strstr(buf, "BEGIN:VJOURNAL\r\n"), *ev = strstr(buf, "SUMMARY:sketch review\r\n");
		CHECK(nj && ev);
		if (nj && ev) {
			char out[65536];
			size_t o = 0;
			const char *ins[2] = { "SUMMARY:Sketch\r\n", "ATTENDEE;CN=\"\":mailto:sam@example.org\r\n" };
			char *at[2] = { nj + strlen("BEGIN:VJOURNAL\r\n"), ev + strlen("SUMMARY:sketch review\r\n") };
			int first = at[0] < at[1] ? 0 : 1;
			const char *src = buf;
			for (int k = 0; k < 2; k++) {
				int w = k ? 1 - first : first;
				o += (size_t)snprintf(out + o, sizeof out - o, "%.*s%s", (int)(at[w] - src), src, ins[w]);
				src = at[w];
			}
			snprintf(out + o, sizeof out - o, "%s", src);
			store_init(&r, NULL);
			CHECK(store_parse_ics(&r, out));
			struct entry *rn = NULL, *re = by_text(&r, "sketch review"), *rc = by_text(&r, "crhere");
			for (int i = 0; i < r.n; i++)
				if (r.e[i]->kind == E_NOTE)
					rn = r.e[i];
			CHECK(rn && rn->f.ns == 1); /* the sketch kept */
			CHECK(re && re->xf[EF_WITH - 1].ns == 1 && !re->xf[EF_WITH - 1].value);
			CHECK(rc && rc->f.ns == 1);
			char *t2 = store_ics(&r);
			CHECK(strstr(t2, "SUMMARY:Sketch") != NULL); /* the other app's line kept */
			free(t2);
			store_free(&r);
		}
		free(t);
		store_free(&s);
		/* an empty CN: the address's name; With cleared stays cleared */
		store_init(&s, NULL);
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Server//EN\r\n"
					 "BEGIN:VEVENT\r\nUID:p-4@cloud.example.org\r\nDTSTAMP:20270301T080000Z\r\n"
					 "DTSTART:20270311T150000Z\r\nDTEND:20270311T160000Z\r\nSUMMARY:standup\r\n"
					 "ATTENDEE;CN=\"\":mailto:sam@example.org\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"));
		e = by_text(&s, "standup");
		CHECK(e && e->xf[EF_WITH - 1].value && !strcmp(e->xf[EF_WITH - 1].value, "sam"));
		if (e)
			field_set_value(&e->xf[EF_WITH - 1], "", NULL, 0);
		t = store_ics(&s);
		store_init(&r, NULL);
		CHECK(store_parse_ics(&r, t));
		e = by_text(&r, "standup");
		CHECK(e && (!e->xf[EF_WITH - 1].value || !*e->xf[EF_WITH - 1].value));
		CHECK(strstr(t, "ATTENDEE;CN=") != NULL);
		free(t);
		store_free(&r);
		store_free(&s);
	}
	/* ---- the handwriting fonts (FR-016): chosen, kept, used for every outside word ---- */
	{
		char dir[] = "/tmp/pl-outside-XXXXXX";
		CHECK(mkdtemp(dir) != NULL);
		struct store s;
		store_init(&s, dir);
		double k = 0;
		CHECK(store_outside_font(&s, &k) == NULL && k == 1); /* typed by default */
		const char *nm = NULL;
		CHECK(store_face_font(OUT_PATRICK, &nm, &k) && !strcmp(nm, "Patrick Hand") && k > 1);
		CHECK(store_face_font(OUT_ITIM, &nm, NULL) && !strcmp(nm, "Itim"));
		CHECK(store_face_font(OUT_N + 3, &nm, NULL) == NULL && !strcmp(nm, "Typed")); /* out of range: typed */
		static const int C[] = { OUT_PATRICK, OUT_ITIM, OUT_HAND, OUT_TYPED };
		for (int i = 0; i < 4; i++) {
			s.outside_hand = C[i];
			CHECK(store_save_settings(&s));
			struct store r;
			store_init(&r, dir);
			store_load(&r);
			CHECK_INT(r.outside_hand, C[i]);
			CHECK((store_outside_font(&r, NULL) != NULL) == (C[i] == OUT_PATRICK || C[i] == OUT_ITIM));
			CHECK(!store_outside_hand(&r)); /* another hand: never without the generator */
			store_free(&r);
		}
		store_free(&s);
		char cmd[96];
		snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
		CHECK(system(cmd) == 0);
	}
	/* in the font, the outside title is drawn in the pen colour and the stored text is the same */
	{
		struct store s;
		store_init(&s, NULL);
		sample_fill(&s);
		for (int i = 0; i < s.n; i++)
			if (s.e[i]->f.value && !strcmp(s.e[i]->f.value, "team call") && s.e[i]->per.start == day_today()) {
				store_delete(&s, s.e[i]->id);
				break;
			}
		CHECK(store_parse_ics(&s, OUTSIDE_DAY11));
		int today = day_today();
		struct period d = period_of(P_DAY, today);
		store_choose(&s, d, d.start, "day-agenda");
		struct look L;
		look_init(&L, "white");
		struct view v = { .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1 };
		const struct vfield *tf;
		cairo_surface_destroy(paint_day(&s, &v, &L, &tf));
		char *before = store_ics(&s); /* laid out typed */
		s.outside_hand = OUT_ITIM;
		struct view w = { .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1 };
		cairo_surface_t *b = paint_day(&s, &w, &L, &tf);
		CHECK(tf != NULL);
		int tb_ = tf ? dark(b, (int)tf->x, (int)tf->y, (int)(tf->x + fmin(tf->w, 120)), (int)(tf->y + 28)) : 0;
		CHECK(tb_ > 20); /* drawn, kept in the words' places */
		cairo_surface_destroy(b);
		s.outside_hand = OUT_TYPED;
		char *after = store_ics(&s);
		CHECK(before && after && !strcmp(before, after)); /* the stored text the same with every choice */
		free(before), free(after);
		store_free(&s);
	}
	/* ---- the settings (FR-002, FR-004, FR-016): two pages upright, one turned; the sheets ---- */
	{
		static const struct pl_cal CALS[] = {
			{ "/me/calendar/", "Personal", "on this device", CK_EVENT | CK_TODO | CK_JOURNAL, false, true, false },
			{ "/me/team-1/", "Team", "cloud.example.org", CK_EVENT | CK_TODO, false, false, false },
			{ "/me/family-2/", "Family", "cloud.example.org", CK_EVENT, false, false, false },
			{ "/me/holidays-3/", "Holidays", "example.org", CK_EVENT, true, false, false },
		};
		struct store s;
		store_init(&s, NULL);
		for (size_t c = 0; c < sizeof CALS / sizeof *CALS; c++)
			store_cal_set(&s, &CALS[c]);
		store_cal_defaults(&s, "/me/calendar/", "/me/team-1/", "/me/calendar/");
		sample_fill(&s);
		int today = day_today();
		struct period d = period_of(P_DAY, today);
		store_choose(&s, d, d.start, "day-agenda");
		struct look L;
		look_init(&L, "white");
		struct view v = { .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1, .ov = OV_SETTINGS };
		lay(&s, &v, &L);
		CHECK_INT(v.set_pages, 2);
		CHECK(find_hit(&v, A_SET_PAGE, 1, -1) && !find_hit(&v, A_SET_PAGE, -1, -1));
		CHECK(find_hit(&v, A_SET_SHEET, 1, -1) && find_hit(&v, A_SET_SHEET, 2, -1));
		CHECK(find_hit(&v, A_SET_CAL, 3, -1)); /* Holidays: its Show switch */
		v.set_page = 1;
		lay(&s, &v, &L);
		CHECK(find_hit(&v, A_SET_PAGE, -1, -1) && !find_hit(&v, A_SET_PAGE, 1, -1));
		CHECK(!find_hit(&v, A_SET_CAL, ANY, -1)); /* the calendars are on the first page */
		v.set_page = 7; /* past the last: the last */
		lay(&s, &v, &L);
		CHECK_INT(v.set_page, 1);
		struct view t = v;
		t.W = 936, t.H = 662, t.set_page = 0;
		lay(&s, &t, &L);
		CHECK_INT(t.set_pages, 2); /* turned: two columns, two pages (the Journal section is on the second) */
		CHECK(find_hit(&t, A_SET_PAGE, 1, -1));
		/* where new entries go: per kind, only writable calendars that take it */
		v.set_sheet = 2, v.set_page = 0;
		lay(&s, &v, &L);
		CHECK(find_hit(&v, A_SET_DEFAULT, 0, 0) && find_hit(&v, A_SET_DEFAULT, 1, 0) && find_hit(&v, A_SET_DEFAULT, 2, 0));
		CHECK(!find_hit(&v, A_SET_DEFAULT, 3, -1)); /* (any kind) */ /* Holidays: read-only */
		CHECK(find_hit(&v, A_SET_DEFAULT, 1, 1) && !find_hit(&v, A_SET_DEFAULT, 2, 1)); /* Family takes no to-dos */
		CHECK(find_hit(&v, A_SET_DEFAULT, 0, 2) && !find_hit(&v, A_SET_DEFAULT, 1, 2)); /* notes: Personal only */
		/* how outside words are shown: Another hand can't be picked without the generator */
		v.set_sheet = 1;
		lay(&s, &v, &L);
		CHECK(find_hit(&v, A_SET_FACE, OUT_TYPED, -1) && find_hit(&v, A_SET_FACE, OUT_PATRICK, -1) &&
		      find_hit(&v, A_SET_FACE, OUT_ITIM, -1));
		CHECK(!find_hit(&v, A_SET_FACE, OUT_HAND, -1));
		s.hand_ready = true;
		lay(&s, &v, &L);
		CHECK(find_hit(&v, A_SET_FACE, OUT_HAND, -1));
		/* another hand chosen, the generator not there: Typed is the one shown picked (and hit
		 * targets stay), as the settings row and the words say */
		s.hand_ready = false, s.outside_hand = OUT_HAND;
		lay(&s, &v, &L);
		CHECK(find_hit(&v, A_SET_FACE, OUT_TYPED, -1) && !find_hit(&v, A_SET_FACE, OUT_HAND, -1));
		s.outside_hand = OUT_TYPED;
		/* a hidden calendar takes no new entries: not offered as where they go */
		store_cal_show(&s, "/me/family-2/", false);
		v.set_sheet = 2;
		lay(&s, &v, &L);
		CHECK(!find_hit(&v, A_SET_DEFAULT, 2, -1));
		store_cal_show(&s, "/me/family-2/", true);
		/* many calendars: every kind still has its choices, over the pages */
		struct store m;
		store_init(&m, NULL);
		for (int i = 0; i < 40; i++) {
			struct pl_cal c = { .kinds = CK_EVENT | CK_TODO | CK_JOURNAL };
			snprintf(c.href, sizeof c.href, "/me/c%d/", i);
			snprintf(c.name, sizeof c.name, "C%d", i);
			store_cal_set(&m, &c);
		}
		struct view mv = { .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1, .ov = OV_SETTINGS, .set_sheet = 2 };
		int seen[3] = { 0 };
		for (int pg = 0; pg < 20; pg++) {
			mv.set_page = pg;
			lay(&m, &mv, &L);
			if (mv.set_page != pg)
				break;
			for (int i = 0; i < mv.nh; i++)
				if (mv.hit[i].a == A_SET_DEFAULT && mv.hit[i].id < 3)
					seen[mv.hit[i].id]++;
		}
		CHECK_INT(seen[0], 40);
		CHECK_INT(seen[1], 40);
		CHECK_INT(seen[2], 40);
		struct view m0 = { .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1, .ov = OV_SETTINGS };
		int last = 0;
		for (int pg = 0; pg < 20; pg++) {
			m0.set_page = pg;
			lay(&m, &m0, &L);
			if (m0.set_page != pg)
				break;
			last = find_hit(&m0, A_SET_SHEET, 1, -1) ? 1 : last;
		}
		CHECK(last); /* Outside entries is on one of the pages */
		store_free(&m);
		/* the samples: any index gives one of the made-up titles */
		CHECK(!strcmp(view_sample(3), "duck parade") && !strcmp(view_sample(-1), view_sample(7)) && view_sample(12345));
		store_free(&s);
	}
	/* ---- words from elsewhere never move (FR-010): a region's layout, an earlier one kept ----
	 * The region is given an outside title as text and answers with its own layout of the
	 * words, set as it would set the person's (wider, spread along the line, on their own
	 * heights); the planner's typed line stays as it was drawn first */
	for (int round = 0; round < 3; round++) {
		struct store s;
		store_init(&s, NULL);
		static const char EV[] = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Calendar Server//EN\r\n"
					 "BEGIN:VEVENT\r\nUID:theater-1@cloud.example.org\r\nDTSTAMP:20270301T080000Z\r\n"
					 "DTSTART:20270311T150000\r\nDTEND:20270311T170000\r\n"
					 "SUMMARY:Theaterkinder mit Omigret\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
		/* round 2: the entry came back from the store with a spread layout kept with it */
		char ev[1024];
		snprintf(ev, sizeof ev, "%s", EV);
		CHECK(store_parse_ics(&s, ev));
		struct entry *e = by_text(&s, "Theaterkinder mit Omigret");
		CHECK(e != NULL);
		if (!e)
			break;
		struct pl_word sp[3] = {
			{ .start = 0, .len = 13, .set = true, .box = { 0, 14, 190, 30 } },
			{ .start = 14, .len = 3, .set = true, .box = { 260, 21, 50, 26 } },
			{ .start = 18, .len = 7, .set = true, .box = { 380, 22, 120, 28 } },
		};
		if (round == 2)
			field_set_words(&e->f, sp, 3);
		struct period d = period_of(P_DAY, e->per.start);
		store_choose(&s, d, d.start, "day-agenda");
		struct look L;
		look_init(&L, "white");
		struct view v = { .per = d, .today = e->per.start, .W = 702, .H = 896, .hidden_kind = -1 };
		uint32_t id = e->id;
		if (round == 1) { /* the region answers before the first drawing: no layout taken */
			field_value(&s, &id, EF_TITLE, "Theaterkinder mit Omigret", sp, 3, NULL, 0, NULL, 0);
			e = by_text(&s, "Theaterkinder mit Omigret");
			CHECK(e && e->f.nw == 0);
			if (!e)
				break;
		}
		lay(&s, &v, &L); /* drawn first */
		float first[3][4];
		CHECK_INT(e->f.nw, 3);
		for (int i = 0; i < 3 && i < e->f.nw; i++)
			memcpy(first[i], e->f.w[i].box, sizeof first[i]);
		/* one baseline, typed spacing */
		CHECK(e->f.nw == 3 && e->f.w[0].box[1] == e->f.w[1].box[1] && e->f.w[1].box[1] == e->f.w[2].box[1]);
		CHECK(e->f.nw == 3 && e->f.w[1].box[0] - (e->f.w[0].box[0] + e->f.w[0].box[2]) < 12 &&
		      e->f.w[2].box[0] - (e->f.w[1].box[0] + e->f.w[1].box[2]) < 12);
		/* the region's answer: nothing new, and the words stay where they were */
		id = e->id;
		CHECK(field_value_same(&s, id, EF_TITLE, "Theaterkinder mit Omigret", sp, 3, 0, NULL, 0));
		field_value(&s, &id, EF_TITLE, "Theaterkinder mit Omigret", sp, 3, NULL, 0, NULL, 0);
		lay(&s, &v, &L);
		e = by_text(&s, "Theaterkinder mit Omigret");
		CHECK(e && e->f.nw == 3);
		for (int i = 0; e && i < 3 && i < e->f.nw; i++) {
			CHECK(fabsf(e->f.w[i].box[0] - first[i][0]) < 0.01f);
			CHECK(fabsf(e->f.w[i].box[1] - first[i][1]) < 0.01f);
		}
		/* the person's ink after them: the region's layout is taken for the ink, the words
		 * from elsewhere stay */
		store_free(&s);
	}
	return t_done("outside");
}
