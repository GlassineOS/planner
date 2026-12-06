// SPDX-License-Identifier: GPL-2.0-or-later
/* The journal screen (spec 003 FR-001 to FR-012, FR-039): the page of a date, the controls
 * that are hidden until asked for, the day's list, an entry's card, the date's picker, and the
 * ink placed on the ruled lines (rw_wrap). Driven without Wayland as wl.c drives it. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/journal.h"
#include "../src/rewrap.h"
#include "../src/view.h"
#include "t.h"

static const struct vhit *find(const struct view *v, enum act a, int arg)
{
	for (int i = 0; i < v->nh; i++)
		if (v->hit[i].a == a && (arg < 0 || v->hit[i].arg == arg))
			return &v->hit[i];
	return NULL;
}

/* the target with exactly this arg (find's -1 is any) */
static const struct vhit *findx(const struct view *v, enum act a, int arg)
{
	for (int i = 0; i < v->nh; i++)
		if (v->hit[i].a == a && v->hit[i].arg == arg)
			return &v->hit[i];
	return NULL;
}

static int count(const struct view *v, enum act a)
{
	int n = 0;
	for (int i = 0; i < v->nh; i++)
		n += v->hit[i].a == a;
	return n;
}

static struct entry *write_entry(struct store *s, int day, long long begun, int nstrokes)
{
	struct fmake mk = { E_JOURNAL, { P_DAY, day }, "", 0 };
	uint32_t id = 0;
	struct entry *x = NULL;
	for (int i = 0; i < nstrokes; i++) {
		struct pl_point pt[2] = { { (float)(4 + 60 * i), 20, 0.5f, 0 }, { (float)(50 + 60 * i), 22, 0.5f, 8 } };
		x = field_stroke(s, &id, 0, &mk, (uint32_t)(i + 1), pt, 2);
	}
	if (x)
		x->age = begun;
	return x;
}


/* a copy of the pixels of the rectangle (x, y, w, h) of what was painted */
static unsigned char *grab(cairo_surface_t *sf, int x, int y, int w, int h, int *n)
{
	cairo_surface_flush(sf);
	int st = cairo_image_surface_get_stride(sf);
	unsigned char *d = cairo_image_surface_get_data(sf), *o = malloc((size_t)w * h * 4);
	for (int j = 0; j < h; j++)
		memcpy(o + (size_t)j * w * 4, d + (size_t)(y + j) * st + (size_t)x * 4, (size_t)w * 4);
	*n = w * h * 4;
	return o;
}

/* typing into an entry (Edit, text mode; spec 001 FR-012): the page shows the field as a text field with its
 * caret, and what is typed or moved shows in the very next paint; the bar above the keyboard has its targets */
static void test_typing(struct store *s, const struct look *L, cairo_t *cr, cairo_surface_t *sf, int day)
{
	struct view v = { .per = period_of(P_DAY, day), .today = day, .W = 702, .H = 884, .hidden_kind = -1 };
	view_journal_open(&v, day);
	view_layout(&v, s, L, cr);
	const struct vfield *fe = NULL;
	for (int i = 0; i < v.nf; i++)
		if (v.f[i].k == F_ENTRY && !fe)
			fe = &v.f[i];
	CHECK(fe != NULL);
	if (!fe)
		return;
	int fx = (int)fe->x - 6, fy = (int)fe->y, fw = (int)fe->w + 10, fh = 60;
	view_paint(&v, s, L, cr);
	int n0, n1, n2, n3;
	unsigned char *ink = grab(sf, fx, fy, fw, fh, &n0);
	/* text mode on this entry: the bar above the keyboard (Done) answers first, the field is a text field */
	snprintf(v.tm_name, sizeof v.tm_name, "%s", fe->name);
	v.tm = 1;
	static char text[64];
	snprintf(text, sizeof text, "Dentist at nine");
	v.tm_text = text, v.tm_cur = 7;
	view_layout(&v, s, L, cr);
	CHECK(find(&v, A_TM_DONE, -1) && find(&v, A_TM_DONE, -1)->fixed);
	CHECK(find(&v, A_TM_NEATEN, -1) && find(&v, A_TM_AUTOGRAPH, -1));
	view_paint(&v, s, L, cr);
	unsigned char *a = grab(sf, fx, fy, fw, fh, &n1);
	CHECK(memcmp(ink, a, n0) != 0); /* the text field is over the ink */
	/* a key typed: the text and the caret move; the next paint shows both */
	snprintf(text, sizeof text, "Dentist at nine!");
	v.tm_cur = (int)strlen(text);
	view_paint(&v, s, L, cr);
	unsigned char *b = grab(sf, fx, fy, fw, fh, &n2);
	CHECK(memcmp(a, b, n1) != 0);
	/* only the caret moved: the paint differs by it alone, in the field */
	v.tm_cur = 3;
	view_paint(&v, s, L, cr);
	unsigned char *c = grab(sf, fx, fy, fw, fh, &n3);
	CHECK(memcmp(b, c, n2) != 0);
	/* out of text mode the ink is back as it was */
	v.tm = 0, v.tm_name[0] = 0, v.tm_text = NULL;
	view_layout(&v, s, L, cr);
	view_paint(&v, s, L, cr);
	unsigned char *d = grab(sf, fx, fy, fw, fh, &n3);
	CHECK(memcmp(ink, d, n0) == 0);
	free(ink), free(a), free(b), free(c), free(d);
}

/* a long day is pages (spec 003 FR-009a): the fold cuts no line, the marks and turns, ink never moves, the row card */
static void test_pages(struct store *s, const struct look *L, cairo_t *cr)
{
	int day = day_today() + 3;
	for (int i = 0; i < 14; i++)
		write_entry(s, day, 3000000 + 1000 * i, 4 + i % 5);
	struct view v = { .per = period_of(P_DAY, day), .today = day_today(), .W = 702, .H = 700, .hidden_kind = -1 };
	view_journal_open(&v, day);
	view_layout(&v, s, L, cr);
	CHECK(v.jr_npg > 1 && v.jr_page == 0 && v.scroll == 0 && v.jr_pg[0] == V_BAR);
	for (int i = 1; i < v.jr_npg; i++) {
		double b = v.jr_pg[i];
		CHECK(b > v.jr_pg[i - 1] && b - v.jr_pg[i - 1] <= v.H - V_BAR + 0.5);
		for (int k = 0; k < v.njr; k++) { /* b is a line's start in every entry it falls in: no line is cut */
			const struct jrow *r = &v.jr[k];
			if (b > r->y0 + 0.5 && b < r->y1 + 40 - 0.5)
				CHECK(fabs(fmod(b - r->y0, 40.0)) < 0.5 || fabs(fmod(b - r->y0, 40.0) - 40.0) < 0.5);
		}
	}
	CHECK(v.jr_new_y >= v.jr_pg[v.jr_npg - 1]);
	/* page one: the right mark only; the marks are in the header bar, always */
	CHECK(findx(&v, A_JR_PAGE, 1) && !findx(&v, A_JR_PAGE, -1) && findx(&v, A_JR_PAGE, 1)->fixed && findx(&v, A_JR_PAGE, 1)->y < V_BAR);
	view_paint(&v, s, L, cr);
	double fy[V_FIELDS], fx[V_FIELDS];
	int nf = v.nf;
	for (int i = 0; i < nf; i++)
		fy[i] = v.f[i].y, fx[i] = v.f[i].x;
	CHECK(view_jr_turn(&v, 1) && v.jr_page == 1 && v.scroll == v.jr_pg[1] - V_BAR);
	view_layout(&v, s, L, cr);
	CHECK(v.jr_page == 1 && v.scroll == v.jr_pg[1] - V_BAR && findx(&v, A_JR_PAGE, -1));
	CHECK_INT(v.nf, nf);
	for (int i = 0; i < nf; i++) /* a page turn moves no ink: the fields are where they were (FR-009a) */
		CHECK(v.f[i].y == fy[i] && v.f[i].x == fx[i]);
	view_paint(&v, s, L, cr);
	/* the last page: only the left mark; the open row is on it; turning past either end does nothing */
	while (view_jr_turn(&v, 1))
		;
	CHECK(v.jr_page == v.jr_npg - 1 && !view_jr_turn(&v, 1));
	view_layout(&v, s, L, cr);
	CHECK(findx(&v, A_JR_PAGE, -1) && !findx(&v, A_JR_PAGE, 1));
	CHECK(v.jr_new_y >= v.jr_pg[v.jr_page] && v.jr_new_y < v.jr_pg[v.jr_page] + v.H - V_BAR);
	while (view_jr_turn(&v, -1))
		;
	CHECK(v.jr_page == 0 && !view_jr_turn(&v, -1));
	/* every entry is on exactly one page, and the list of the day reaches it */
	for (int k = 0; k < v.njr; k++) {
		view_jr_show(&v, view_jr_scroll_to(&v, v.jr[k].id));
		view_layout(&v, s, L, cr);
		double top = v.jr_pg[v.jr_page], end = v.jr_page + 1 < v.jr_npg ? v.jr_pg[v.jr_page + 1] : 1e9;
		CHECK(v.jr[k].y0 >= top - 0.5 && v.jr[k].y0 < end);
	}
	/* a row gained on a later page shows that page (the pause after writing) */
	view_jr_show(&v, 0);
	view_layout(&v, s, L, cr);
	int pages0 = v.jr_npg, was = v.jr_page;
	for (int i = 0; i < 12 && v.jr_npg == pages0; i++) {
		write_entry(s, day, 4000000 + 1000 * i, 8);
		view_layout(&v, s, L, cr);
	}
	CHECK(v.jr_npg > pages0 || v.jr_page >= was);
	CHECK(v.jr_page == v.jr_npg - 1 || v.jr_npg == pages0);
	/* another date opens on its first page; with one page there are no marks */
	view_journal_open(&v, day + 1);
	view_layout(&v, s, L, cr);
	CHECK(v.jr_page == 0 && v.jr_npg == 1 && !find(&v, A_JR_PAGE, -1));
	/* the row card of a tap on empty paper: Edit, and nothing to delete or ask; a tap outside closes it */
	v.jr_entry = 0, v.jr_row_y = v.jr_new_y, v.ov = OV_ENTRY;
	view_layout(&v, s, L, cr);
	const struct vhit *ty = find(&v, A_JR_TYPE, -1);
	CHECK(ty && ty->id == 0 && ty->h >= 48 && !find(&v, A_JR_DEL, -1) && !find(&v, A_JR_ASK, -1) && !find(&v, A_JR_WHEN, 1));
	CHECK(find(&v, A_JR_WHEN, 0) && view_hit(&v, v.W - 20, 120) && view_hit(&v, ty->x + 4, ty->y + 4 + (ty->fixed ? 0 : -v.scroll)) == ty);
	view_paint(&v, s, L, cr);
	CHECK(view_journal_pen(&v) && v.ov == OV_NONE);
}

int main(void)
{
	setenv("GLASSINE_PLANNER_TODAY", "2026-03-11", 1);
	struct store s;
	store_init(&s, NULL);
	int day = day_today();
	struct look L;
	look_init(&L, "white");
	cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 702, 884);
	cairo_t *cr = cairo_create(sf);
	struct entry *a = write_entry(&s, day, 1000000, 2), *b = write_entry(&s, day, 1000900, 1);
	CHECK(a && b);
	test_typing(&s, &L, cr, sf, day);
	struct view v = { .per = period_of(P_DAY, day), .today = day, .W = 702, .H = 884, .hidden_kind = -1 };
	view_journal_open(&v, day);
	CHECK(v.journal && v.per.kind == P_DAY && v.per.start == day);
	view_layout(&v, &s, &L, cr);
	/* one writing field per entry, in the order begun, then the open row after the last */
	int fe = 0, fn = 0;
	uint32_t first = 0, second = 0;
	for (int i = 0; i < v.nf; i++) {
		if (v.f[i].k == F_ENTRY)
			(fe++ ? &second : &first)[0] = v.f[i].entry;
		fn += v.f[i].k == F_NEW;
		CHECK(v.f[i].x >= 0 && v.f[i].x + v.f[i].w <= 702);
	}
	CHECK_INT(fe, 2);
	CHECK_INT(fn, 1);
	CHECK(first == a->id && second == b->id);
	CHECK_INT(v.njr, 2);
	CHECK(v.jr[0].y1 <= v.jr[1].y0 && v.jr[1].y1 <= v.jr_new_y);
	/* the header bar is there with the tools hidden (FR-003): its date and Month | Week | Day | Journal answer, the
	 * foot edge shows the tools, and the page is all else there is */
	CHECK(find(&v, A_JR_CTL, -1) && !find(&v, A_JR_PAPER, -1) && !find(&v, A_JR_NEW, -1) && !find(&v, A_JR_HIDE, -1));
	CHECK(find(&v, A_JR_DATE, -1) && find(&v, A_VIEW, 3) && find(&v, A_VIEW, P_DAY) && find(&v, A_PREV, -1) && find(&v, A_NEXT, -1));
	CHECK(find(&v, A_JR_CTL, -1)->y >= v.H - 60 && find(&v, A_JR_CTL, -1)->fixed);
	CHECK(v.jr_pg[0] == V_BAR && v.jr[0].y0 >= V_BAR && v.scroll == 0);
	CHECK(find(&v, A_JR_ENTRY, -1) && !find(&v, A_JR_DEL, -1));
	/* shown: the paper, New entry, the events switch and the list; a tap outside hides them */
	v.jr_ctl = true;
	view_layout(&v, &s, &L, cr);
	CHECK(find(&v, A_JR_PAPER, 0) && find(&v, A_JR_PAPER, 1) && find(&v, A_JR_NEW, -1) && find(&v, A_JR_EVENTS, -1));
	CHECK(find(&v, A_JR_LIST, -1) && find(&v, A_JR_HIDE, -1) && find(&v, A_JR_DATE, -1));
	const struct vhit *nw = find(&v, A_JR_NEW, -1), *hd = find(&v, A_JR_HIDE, -1);
	CHECK(nw && nw->fixed && hd && hd->fixed);
	CHECK(nw && view_hit(&v, nw->x + 4, nw->y + 4) == nw);
	CHECK(view_hit(&v, 300, 400) == hd);
	{
		const struct vhit *bh = view_hit(&v, v.W - 30, 30); /* the (i) of the bar is not under the tap that hides the tools */
		CHECK(bh && bh->a == A_INFO);
	}
	/* the bar has its fourth segment, Journal */
	CHECK(find(&v, A_VIEW, 3) && find(&v, A_VIEW, P_DAY));
	/* the day's list: one line per entry, a tap goes to it */
	v.jr_list = true;
	view_layout(&v, &s, &L, cr);
	int gos = 0;
	for (int i = 0; i < v.nh; i++)
		gos += v.hit[i].a == A_JR_GO && (v.hit[i].id == a->id || v.hit[i].id == b->id);
	CHECK_INT(gos, 2);
	/* the pen on the page: controls, list and card go (FR-003, FR-039) */
	CHECK(view_journal_pen(&v) && !v.jr_ctl && !v.jr_list && !view_journal_pen(&v));
	/* both paints run, with the paper lined and blank */
	view_layout(&v, &s, &L, cr);
	view_paint(&v, &s, &L, cr);
	s.jr_blank = true;
	view_paint(&v, &s, &L, cr);
	s.jr_blank = false;
	/* an entry's card: Delete entry and Edit, no Ask while that is the search part's */
	v.jr_entry = a->id, v.ov = OV_ENTRY, v.jr_ask = false;
	view_layout(&v, &s, &L, cr);
	CHECK(find(&v, A_JR_DEL, 2) && find(&v, A_JR_TYPE, -1) && !find(&v, A_JR_ASK, -1));
	view_paint(&v, &s, &L, cr);
	const struct vhit *dl = find(&v, A_JR_DEL, 2);
	CHECK(dl && view_hit(&v, dl->x + 2, dl->y + 2) == dl);
	/* its question: Delete entry or Keep, a tap outside is Keep */
	v.jr_ask = true;
	view_layout(&v, &s, &L, cr);
	CHECK(find(&v, A_JR_DEL, 1) && find(&v, A_JR_DEL, 0));
	view_paint(&v, &s, &L, cr);
	const struct vhit *out = view_hit(&v, 5, 880);
	CHECK(out && out->a == A_JR_DEL && out->arg == 0);
	v.ov = OV_NONE, v.jr_ask = false;
	/* an entry's time and date (FR-039a): both are buttons of the card, 48 px at least; the time opens its picker beside the card */
	v.jr_entry = a->id, v.ov = OV_ENTRY, v.jr_pick = 0;
	view_layout(&v, &s, &L, cr);
	const struct vhit *wt = find(&v, A_JR_WHEN, 1), *wd = find(&v, A_JR_WHEN, 2);
	CHECK(wt && wd && wt->w >= 48 && wt->h >= 48 && wd->w >= 48 && wd->h >= 48);
	CHECK(find(&v, A_JR_DEL, 2) && find(&v, A_JR_TYPE, -1) && find(&v, A_JR_DEL, 2)->h >= 48);
	view_paint(&v, &s, &L, cr);
	long long age0 = a->age;
	view_jr_when(&v, a, 1);
	CHECK(v.ov == OV_ENTRY && v.jr_pick == 1 && v.jr_min == jr_minute(a));
	view_layout(&v, &s, &L, cr);
	for (int i = 0; i < 4; i++) { /* the hour and the minute each between − and +, at touch size */
		const struct vhit *sb = find(&v, A_JR_STEP, i);
		CHECK(sb && sb->w >= 48 && sb->h >= 48);
	}
	const struct vhit *set = find(&v, A_JR_SETTIME, -1), *cn = find(&v, A_JR_WHEN, 0);
	CHECK(set && cn && set->h >= 48 && cn->h >= 48);
	CHECK(v.pk_w > 0 && v.pk_y >= 0 && v.pk_y + v.pk_h <= v.H + v.scroll);
	view_paint(&v, &s, &L, cr);
	/* the steps: the hour by 1, the minute by 5, round the clock, each leaving the other */
	v.jr_min = 23 * 60 + 55;
	view_jr_step(&v, 1);
	CHECK_INT(v.jr_min, 0 * 60 + 55);
	view_jr_step(&v, 0);
	CHECK_INT(v.jr_min, 23 * 60 + 55);
	view_jr_step(&v, 3);
	CHECK_INT(v.jr_min, 23 * 60 + 0);
	view_jr_step(&v, 2);
	CHECK_INT(v.jr_min, 23 * 60 + 55);
	v.jr_min = 11 * 60 + 30;
	view_jr_step(&v, 1), view_jr_step(&v, 3);
	CHECK_INT(v.jr_min, 12 * 60 + 35);
	view_jr_step(&v, 4);
	CHECK_INT(v.jr_min, 12 * 60 + 35);
	/* Cancel (or a tap outside, or the pen put down) leaves the entry as it was */
	view_jr_when(&v, a, 0);
	CHECK(v.ov == OV_NONE && v.jr_pick == 0 && a->age == age0 && a->per.start == day);
	v.jr_entry = a->id, v.ov = OV_ENTRY;
	view_jr_when(&v, a, 1);
	CHECK(view_journal_pen(&v) && v.ov == OV_NONE && v.jr_pick == 0 && a->age == age0);
	/* the date: its month takes the card's place (no card, the arrows and a day of it each at touch size), the entry's day ringed */
	v.jr_entry = a->id, v.ov = OV_ENTRY;
	view_jr_when(&v, a, 2);
	CHECK(v.jr_pick == 2 && v.move_at == day);
	view_layout(&v, &s, &L, cr);
	CHECK(!find(&v, A_JR_TYPE, -1) && !find(&v, A_JR_DEL, -1) && count(&v, A_JR_DAY) == 31 && find(&v, A_JR_DAY, day));
	CHECK(find(&v, A_MOVE_NAV, -1) && find(&v, A_MOVE_NAV, -1)->w >= 48 && find(&v, A_MOVE_NAV, 1)->h >= 48 && find(&v, A_JR_WHEN, 0));
	CHECK(find(&v, A_JR_DAY, day)->h >= 46);
	CHECK(v.pk_w > 0 && v.pk_y + v.pk_h <= v.H + v.scroll);
	view_paint(&v, &s, &L, cr);
	CHECK(a->age == age0 && a->per.start == day);
	v.move_at = day_from_ymd(2026, 4, 1); /* the arrows step the month: April has 30 days */
	view_layout(&v, &s, &L, cr);
	CHECK_INT(count(&v, A_JR_DAY), 30);
	view_jr_when(&v, a, 0);
	CHECK(v.ov == OV_NONE && v.jr_pick == 0);
	/* a note's card: only its time is a button (its date is its event's day) */
	struct entry *nev = store_add(&s, E_EVENT, (struct period){ P_DAY, day });
	nev->start = 9 * 60, nev->end = 10 * 60;
	field_set_value(&nev->f, "Dentist", NULL, 0);
	jr_link(&s, b, nev);
	v.jr_entry = b->id, v.ov = OV_ENTRY, v.jr_pick = 0;
	view_layout(&v, &s, &L, cr);
	CHECK(find(&v, A_JR_WHEN, 1) && !find(&v, A_JR_WHEN, 2) && find(&v, A_JR_TYPE, -1));
	view_paint(&v, &s, &L, cr);
	jr_link(&s, b, NULL);
	store_delete(&s, nev->id);
	v.ov = OV_NONE;
	/* the date's picker: the existing sheet with any day */
	v.ov = OV_MOVE, v.move = 0, v.move_at = day;
	view_layout(&v, &s, &L, cr);
	CHECK(find(&v, A_MOVE_TO, -1) && find(&v, A_MOVE_NAV, 1));
	view_paint(&v, &s, &L, cr);
	v.ov = OV_NONE;
	/* the day's events in the margin: laid out, not kept, a tap on one is its card */
	struct entry *ev = store_add(&s, E_EVENT, (struct period){ P_DAY, day });
	ev->start = 9 * 60, ev->end = 10 * 60;
	field_set_value(&ev->f, "Standup", NULL, 0);
	/* the margin is reserved only while the events are shown (FR-012): hidden, an entry's lines have
	 * the full width; shown, they are narrower by the margin, and the margin holds the events */
	view_layout(&v, &s, &L, cr);
	double wide = 0, edge = 0;
	for (int i = 0; i < v.nf; i++)
		if (v.f[i].k == F_ENTRY) {
			wide = v.f[i].w;
			edge = v.f[i].x + v.f[i].w;
		}
	CHECK(wide > 0 && edge >= 702 - 6 - 8 && !find(&v, A_JR_EV, -1));
	v.jr_events = true;
	view_layout(&v, &s, &L, cr);
	CHECK(find(&v, A_JR_EV, -1));
	for (int i = 0; i < v.nf; i++)
		if (v.f[i].k == F_ENTRY)
			CHECK(wide - v.f[i].w == 168 && v.f[i].x + v.f[i].w <= find(&v, A_JR_EV, -1)->x);
	view_paint(&v, &s, &L, cr);
	v.jr_events = false;
	/* a strike through an entry, from before its first word to past its last, is found */
	view_layout(&v, &s, &L, cr);
	const struct jrow *r = &v.jr[0];
	CHECK(r->ink[2] > 0);
	struct pl_point st[8];
	for (int i = 0; i < 8; i++)
		st[i] = (struct pl_point){ (float)(r->ink[0] - 10 + (r->ink[2] + 40) * i / 7.0), (float)(r->ink[1] + r->ink[3] / 2), 0.5f, (uint32_t)(i * 5) };
	CHECK_INT(view_jr_strike(&v, st, 8), (long long)r->id);
	for (int i = 0; i < 8; i++) /* a stroke that stops short of the last word is writing */
		st[i].x = (float)(r->ink[0] - 10 + (r->ink[2] * 0.4) * i / 7.0);
	CHECK_INT(view_jr_strike(&v, st, 8), 0);
	/* one page: no page marks, no turn */
	CHECK_INT(v.jr_npg, 1);
	CHECK(!view_jr_turn(&v, 1) && !view_jr_turn(&v, -1) && !find(&v, A_JR_PAGE, -1));
	/* the journal of another date is its own page */
	view_journal_open(&v, day + 1);
	view_layout(&v, &s, &L, cr);
	CHECK_INT(v.njr, 0);
	{
		int ne = 0, nn = 0;
		for (int i = 0; i < v.nf; i++)
			ne += v.f[i].k == F_ENTRY, nn += v.f[i].k == F_NEW;
		CHECK(ne == 0 && nn == 1);
	}
	/* narrow */
	struct view vn = { .per = period_of(P_DAY, day), .today = day, .W = 540, .H = 700, .hidden_kind = -1 };
	view_journal_open(&vn, day);
	vn.jr_ctl = true;
	view_layout(&vn, &s, &L, cr);
	view_paint(&vn, &s, &L, cr);
	CHECK(find(&vn, A_JR_NEW, -1));

	/* rw_wrap: ink on ruled lines, as written while it fits, else packed and never changed */
	struct entry *w = write_entry(&s, day, 2000000, 6);
	double rr, bb;
	field_extent(&w->f, &rr, &bb);
	struct rw_place pl;
	if (rw_wrap(&w->f, rr + 40, 40, &pl)) {
		CHECK(!pl.moved && pl.lines >= 1);
		rw_free(&pl);
	}
	int ns = w->f.ns;
	float x0 = w->f.s[0].pt[0].x;
	if (rw_wrap(&w->f, rr / 2, 40, &pl)) {
		CHECK(pl.moved || pl.lines >= 1);
		rw_free(&pl);
	}
	CHECK(w->f.ns == ns && w->f.s[0].pt[0].x == x0); /* the strokes are never changed */
	struct field none;
	memset(&none, 0, sizeof none);
	CHECK(!rw_wrap(&none, 100, 40, &pl));

	/* ---- event notes (FR-013 to FR-019) ---- */
	struct store s2;
	store_init(&s2, NULL);
	struct entry *evn = store_add(&s2, E_EVENT, (struct period){ P_DAY, day });
	evn->start = 14 * 60, evn->end = 15 * 60;
	field_set_value(&evn->f, "Review", NULL, 0);
	/* the day's marks: none yet; the day view's bar has none */
	struct view vd = { .per = period_of(P_DAY, day), .today = day, .W = 702, .H = 884, .hidden_kind = -1 };
	view_layout(&vd, &s2, &L, cr);
	CHECK(!find(&vd, A_JR_MARK, -1));
	/* the event's card: Add note, and no notes listed yet */
	vd.title = evn->id, vd.ov = OV_CARD;
	view_layout(&vd, &s2, &L, cr);
	CHECK(find(&vd, A_EV_NOTE, -1) && !find(&vd, A_JR_NOTE, -1));
	CHECK_INT(find(&vd, A_EV_NOTE, -1)->id, evn->id);
	vd.ov = OV_NONE;
	/* Add note: the journal of that date, its open row heading a note of the event */
	struct view vj = { .per = period_of(P_DAY, day), .today = day, .W = 702, .H = 884, .hidden_kind = -1 };
	view_journal_open(&vj, day);
	vj.jr_for = evn->id, vj.jr_to_new = true;
	view_layout(&vj, &s2, &L, cr);
	CHECK(!vj.jr_to_new && find(&vj, A_JR_HEAD, -1) && find(&vj, A_JR_HEAD, -1)->id == evn->id);
	int rank = 0;
	for (int i = 0; i < vj.nf; i++)
		if (vj.f[i].k == F_NEW)
			rank = vj.f[i].rank;
	CHECK_INT(rank, evn->id); /* what is written there is a note of the event */
	/* a note written there: listed on the card, headed on the page, the day marked */
	{
		struct fmake mk = { E_JOURNAL, { P_DAY, day }, "", (int)evn->id };
		struct pl_point pt[2] = { { 4, 20, 0.5f, 0 }, { 50, 22, 0.5f, 8 } };
		uint32_t id = 0;
		struct entry *n1 = field_stroke(&s2, &id, 0, &mk, 1, pt, 2);
		CHECK(n1 && !strcmp(n1->ev, evn->uid));
	}
	view_layout(&vd, &s2, &L, cr);
	CHECK(find(&vd, A_JR_MARK, day)); /* the day's header bar */
	vd.title = evn->id, vd.ov = OV_CARD;
	view_layout(&vd, &s2, &L, cr);
	CHECK(find(&vd, A_EV_NOTE, -1) && !find(&vd, A_JR_NOTE, -1)); /* the card counts the notes ("1 note"), its page lists them */
	view_paint(&vd, &s2, &L, cr);
	vd.ov = OV_PAGE; /* the event's page: its notes under Journal, each opening the note, Add note below */
	view_layout(&vd, &s2, &L, cr);
	CHECK(find(&vd, A_JR_NOTE, -1) && find(&vd, A_EV_NOTE, -1));
	CHECK(find(&vd, A_JR_NOTE, -1)->y + 48 <= find(&vd, A_EV_NOTE, -1)->y + 8);
	/* the notes are listed in the order begun, whatever order they were added in: a note begun
	 * later but added first still stands below the earlier one */
	{
		struct entry *pre[8];
		long long top = 0;
		for (int i = 0, k = jr_notes(&s2, evn, pre, 8); i < k; i++)
			top = pre[i]->age > top ? pre[i]->age : top;
		struct entry *late = jr_add(&s2, day, evn);
		field_set_value(&late->f, "late", NULL, 0);
		late->age = top + 2000;
		struct entry *early = jr_add(&s2, day, evn);
		field_set_value(&early->f, "early", NULL, 0);
		early->age = top + 1000;
		struct entry *nl[8];
		int nn = jr_notes(&s2, evn, nl, 8);
		CHECK(nn >= 3);
		for (int i = 1; i < nn; i++)
			CHECK(nl[i - 1]->age <= nl[i]->age);
		CHECK(nl[nn - 1] == late && nl[nn - 2] == early);
		view_layout(&vd, &s2, &L, cr);
		double py = -1;
		int cnt = 0;
		for (int i = 0; i < vd.nh; i++)
			if (vd.hit[i].a == A_JR_NOTE) {
				CHECK(vd.hit[i].y > py);
				py = vd.hit[i].y, cnt++;
			}
		CHECK_INT(cnt, nn);
		store_delete(&s2, late->id);
		store_delete(&s2, early->id);
	}
	/* one Notes row: the event's notes stand below the typed notes' field, in the same row, and
	 * Add note below them; nothing else is between (no row of its own) */
	for (int i = 0; i < vd.nf; i++)
		if (vd.f[i].k == F_ENTRY && vd.f[i].sub == EF_NOTES) {
			double nb = vd.f[i].y + vd.f[i].h, jn = find(&vd, A_JR_NOTE, -1)->y;
			CHECK(jn >= nb && jn - nb < 24);
			CHECK(find(&vd, A_JR_NOTE, -1)->x == vd.f[i].x);
		} else if (vd.f[i].k == F_ENTRY && vd.f[i].sub == EF_WITH)
			CHECK(vd.f[i].y >= find(&vd, A_EV_NOTE, -1)->y + 48);
	view_paint(&vd, &s2, &L, cr);
	vd.ov = OV_NONE;
	view_layout(&vj, &s2, &L, cr);
	CHECK(find(&vj, A_JR_HEAD, -1));
	vj.jr_for = 0;
	view_layout(&vj, &s2, &L, cr);
	CHECK(find(&vj, A_JR_HEAD, -1) && find(&vj, A_JR_HEAD, -1)->id == evn->id); /* the note's own heading */
	/* the card from the journal page (a heading tap): the same card, over the page */
	vj.title = evn->id, vj.ov = OV_CARD;
	view_layout(&vj, &s2, &L, cr);
	CHECK(find(&vj, A_EV_NOTE, -1) && !find(&vj, A_JR_NOTE, -1) && find(&vj, A_EV_OPEN, -1));
	view_paint(&vj, &s2, &L, cr);
	vj.ov = OV_NONE;
	/* Add note, then the note written: its heading stands once, above the note; the open row under it is a plain
	 * entry again (it showed a second "Note on" heading, a copy of the event's row, until the app was restarted),
	 * and the event is still one row in the day view */
	{
		struct store s4;
		store_init(&s4, NULL);
		struct entry *e4 = store_add(&s4, E_EVENT, (struct period){ P_DAY, day });
		e4->start = 11 * 60, e4->end = 12 * 60;
		field_set_value(&e4->f, "Dentist", NULL, 0);
		struct view v4 = { .per = period_of(P_DAY, day), .today = day, .W = 702, .H = 884, .hidden_kind = -1 };
		view_journal_add_note(&v4, &s4, e4);
		view_layout(&v4, &s4, &L, cr);
		CHECK_INT(count(&v4, A_JR_HEAD), 1); /* the open row's, a note of the event to come */
		struct fmake mk = { E_JOURNAL, { P_DAY, day }, "", (int)e4->id };
		struct pl_point pt[2] = { { 4, 20, 0.5f, 0 }, { 50, 22, 0.5f, 8 } };
		uint32_t id = 0;
		struct entry *n4 = field_stroke(&s4, &id, 0, &mk, 1, pt, 2);
		CHECK(n4 && !strcmp(n4->ev, e4->uid));
		view_layout(&v4, &s4, &L, cr);
		CHECK_INT(count(&v4, A_JR_HEAD), 1); /* the note's own, not a second one under it */
		int rank = -1, nheads_below = 0;
		for (int i = 0; i < v4.nf; i++)
			if (v4.f[i].k == F_NEW)
				rank = v4.f[i].rank;
		for (int i = 0; i < v4.nh; i++)
			nheads_below += v4.hit[i].a == A_JR_HEAD && v4.hit[i].y > v4.jr[0].y1;
		CHECK_INT(rank, 0);
		CHECK_INT(nheads_below, 0);
		view_paint(&v4, &s4, &L, cr);
		/* a second Add note on the same event: the heading is there again for the next note */
		view_journal_add_note(&v4, &s4, e4);
		view_layout(&v4, &s4, &L, cr);
		CHECK_INT(count(&v4, A_JR_HEAD), 2);
		CHECK_INT(v4.f[v4.nf - 1].rank, (int)e4->id);
		/* the day view: the event is one row, before and after */
		struct view d4 = { .per = period_of(P_DAY, day), .today = day, .W = 702, .H = 884, .hidden_kind = -1 };
		view_layout(&d4, &s4, &L, cr);
		CHECK_INT(count(&d4, A_EVENT), 1);
		store_free(&s4);
	}
	/* the week overview and the month's days mark it too */
	struct view vw = { .per = period_of(P_WEEK, day), .today = day, .W = 702, .H = 884, .hidden_kind = -1 };
	view_layout(&vw, &s2, &L, cr);
	CHECK(find(&vw, A_JR_MARK, day));
	struct view vm = { .per = period_of(P_MONTH, day), .today = day, .W = 702, .H = 884, .hidden_kind = -1 };
	view_layout(&vm, &s2, &L, cr);
	CHECK(find(&vm, A_JR_MARK, day));
	/* deleting the event asks about its notes: two choices (FR-019) */
	vd.title = evn->id, vd.ov = OV_DELETE, vd.del_notes = 1, vd.del_sc = -1;
	view_layout(&vd, &s2, &L, cr);
	CHECK(find(&vd, A_DEL_NOTES, 1) && find(&vd, A_DEL_NOTES, 2) && find(&vd, A_DEL_KEEP, -1) && !find(&vd, A_DEL_YES, -1));
	view_paint(&vd, &s2, &L, cr);
	store_free(&s2);

	/* ---- the settings' Journal section (FR-050, FR-024) ---- */
	{
		struct store s3;
		store_init(&s3, NULL);
		struct view vs = { .per = period_of(P_DAY, day), .today = day, .W = 702, .H = 896, .hidden_kind = -1, .ov = OV_SETTINGS };
		bool paper = false, place = false, sync = false, idx = false, rep = false;
		int pg_paper = -1, pg_neat = -1;
		double y_paper = 0, y_neat = 0;
		for (int pg = 0; pg < 3; pg++) {
			vs.set_page = pg;
			view_layout(&vs, &s3, &L, cr);
			paper = paper || find(&vs, A_JR_PAPER, -1);
			place = place || find(&vs, A_SET_SHEET, 3);
			sync = sync || find(&vs, A_SET_SHEET, 4) || find(&vs, A_JR_SET, 0);
			idx = idx || find(&vs, A_SET_SHEET, 5);
			rep = rep || find(&vs, A_JR_SET, 2);
			const struct vhit *hp = find(&vs, A_JR_PAPER, -1), *hn = find(&vs, A_SET_NEATEN, -1);
			if (hp && pg_paper < 0)
				pg_paper = pg, y_paper = hp->y;
			if (hn && pg_neat < 0)
				pg_neat = pg, y_neat = hn->y;
		}
		CHECK(paper && place && !sync && idx && rep); /* the sync interval is dimmed while the journal is on this device */
		/* the board's order (journal.settings): the Journal rows, then Ink in every field */
		CHECK(pg_paper >= 0 && pg_neat >= 0 && (pg_paper < pg_neat || (pg_paper == pg_neat && y_paper < y_neat)));
		/* the intervals are sheets of their own, not rows that go round (boards set-sync, set-index) */
		vs.set_sheet = 5, vs.set_page = 0;
		view_layout(&vs, &s3, &L, cr);
		for (int val = 0; val < 4; val++) {
			bool got = false;
			for (int i = 0; i < vs.nh; i++)
				got = got || (vs.hit[i].a == A_JR_PICK && vs.hit[i].arg == 1 && vs.hit[i].id == (uint32_t)val);
			CHECK(got);
		}
		CHECK(!find(&vs, A_JR_PICK, 0));
		vs.idx_foot = day - 1;
		view_paint(&vs, &s3, &L, cr);
		vs.set_sheet = 4;
		view_layout(&vs, &s3, &L, cr);
		for (int val = 0; val < 3; val++) {
			bool got = false;
			for (int i = 0; i < vs.nh; i++)
				got = got || (vs.hit[i].a == A_JR_PICK && vs.hit[i].arg == 0 && vs.hit[i].id == (uint32_t)val);
			CHECK(got);
		}
		view_paint(&vs, &s3, &L, cr);
		/* with an account as the place the sync row opens its sheet */
		{
			struct pl_cal acc = { "/dav/j/", "cloud.example.org", "cloud.example.org", CK_EVENT | CK_TODO | CK_JOURNAL, false, false, false, "a" };
			store_cal_set(&s3, &acc);
			jr_cal_choose(&s3, acc.href);
			CHECK_STR(jr_cal(&s3), acc.href);
			vs.set_sheet = 0;
			bool opens = false;
			for (int pg = 0; pg < 3; pg++) {
				vs.set_page = pg;
				view_layout(&vs, &s3, &L, cr);
				opens = opens || find(&vs, A_SET_SHEET, 4);
			}
			CHECK(opens);
		}
		vs.set_sheet = 3, vs.set_page = 0;
		view_layout(&vs, &s3, &L, cr);
		view_paint(&vs, &s3, &L, cr);
		/* the choices are stored */
		s3.jr_sync = 2, s3.jr_index = 3, s3.jr_reply = 1, s3.jr_blank = true;
		view_layout(&vs, &s3, &L, cr);
		vs.jr_move = 1;
		view_layout(&vs, &s3, &L, cr);
		CHECK(find(&vs, A_JR_PLACE_GO, 1) && find(&vs, A_JR_PLACE_GO, 0));
		view_paint(&vs, &s3, &L, cr);
		store_free(&s3);
	}
	test_pages(&s, &L, cr);
	return t_done("jview");
}
