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
	/* the controls are hidden: only the strip at the top answers, and the page is all there is */
	CHECK(find(&v, A_JR_CTL, -1) && !find(&v, A_JR_PAPER, -1) && !find(&v, A_JR_NEW, -1) && !find(&v, A_JR_HIDE, -1));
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
	/* an entry's card: Delete entry and Type, no Ask while that is the search part's */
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
	v.jr_events = true;
	view_layout(&v, &s, &L, cr);
	CHECK(find(&v, A_JR_EV, -1));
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
	/* the scroll is kept within the page */
	CHECK(!view_jr_scroll(&v, -50));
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
	return t_done("jview");
}
