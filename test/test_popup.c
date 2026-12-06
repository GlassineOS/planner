// SPDX-License-Identifier: GPL-2.0-or-later
/* Popups that belong to a tapped item keep clear of the header bar, which is always shown (#77): for every popup that
 * is anchored to an item (the event card and its delete / scope cards, the journal's entry card, its time and date
 * pickers, the row card of empty paper, the event page's delete dialog) an item at the very top row and at the very
 * bottom row, in portrait and landscape, gives a rectangle inside [V_BAR, H] (page coordinates: scroll + that). Driven
 * without Wayland as test_jview drives it. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/journal.h"
#include "../src/view.h"
#include "t.h"

/* the rectangle lies in [top, bot] */
#define INSIDE(y0, h, top, bot) ((y0) >= (top) - 0.01 && (y0) + (h) <= (bot) + 0.01)

static void test_helper(void)
{
	double top = 60, bot = 800;
	/* an item at the top row: the popup goes below it; at the bottom row: above it; in the middle: below */
	CHECK(view_pop_y(top, bot, 70, 120, 200, 6, false) == 126);
	CHECK(view_pop_y(top, bot, 700, 760, 200, 6, false) == 700 - 6 - 200);
	CHECK(view_pop_y(top, bot, 300, 360, 200, 6, false) == 366);
	/* above preferred: above where it fits, else below */
	CHECK(view_pop_y(top, bot, 400, 460, 200, 6, true) == 400 - 6 - 200);
	CHECK(view_pop_y(top, bot, 70, 120, 200, 6, true) == 126);
	/* neither side fits (a tall popup, a middle item): clamped inside; too tall: the top is kept */
	double y = view_pop_y(top, bot, 400, 460, 600, 6, false);
	CHECK(y >= top && y + 600 <= bot);
	CHECK(view_pop_y(top, bot, 400, 460, 900, 6, false) == top);
	/* centred dialogs: the same clamp */
	CHECK(view_pop_clamp(top, bot, 10, 170) == top);
	CHECK(view_pop_clamp(top, bot, 790, 170) == bot - 170);
	CHECK(view_pop_clamp(top, bot, 300, 170) == 300);
	/* every item position in a screen: always inside */
	for (double a = 0; a < 900; a += 7)
		for (double h = 40; h < 700; h += 53)
			for (int up = 0; up < 2; up++) {
				double r = view_pop_y(top, bot, a, a + 40, h, 6, up);
				CHECK(r >= top && r + h <= bot);
			}
}

/* the day view: the events at the top and at the bottom of the agenda, their card, their asking card, their scope cards */
static void test_cards(const struct look *L, cairo_t *cr, int W, int H, int day)
{
	struct store s;
	store_init(&s, NULL);
	static const int starts[] = { 0, 3 * 60, 6 * 60, 9 * 60, 12 * 60, 15 * 60, 18 * 60, 21 * 60, 22 * 60 + 30 };
	for (unsigned i = 0; i < sizeof starts / sizeof *starts; i++) {
		struct entry *e = store_add(&s, E_EVENT, (struct period){ P_DAY, day });
		e->start = starts[i], e->end = starts[i] + 50;
		char t[24];
		snprintf(t, sizeof t, "event %u", i);
		field_set_value(&e->f, t, NULL, 0);
	}
	struct view v = { .per = period_of(P_DAY, day), .today = day, .W = W, .H = H, .hidden_kind = -1 };
	view_layout(&v, &s, L, cr);
	CHECK(v.nev > 2);
	double lo = 1e9, hi = -1e9;
	uint32_t top_id = 0, bot_id = 0;
	for (int i = 0; i < v.nev; i++) {
		if (v.ev[i].y < lo)
			lo = v.ev[i].y, top_id = v.ev[i].id;
		if (v.ev[i].y > hi)
			hi = v.ev[i].y, bot_id = v.ev[i].id;
	}
	CHECK(top_id && bot_id && top_id != bot_id);
	uint32_t ids[2] = { top_id, bot_id };
	for (int k = 0; k < 2; k++)
		for (int kind = 0; kind < 5; kind++) {
			v.title = ids[k];
			v.ov = kind == 0 ? OV_CARD : kind == 1 ? OV_DELETE : OV_SCOPE;
			v.sc_kind = kind == 2 ? SC_TIME : kind == 3 ? SC_TEXT : SC_DELETE;
			v.sc_was = 9 * 60;
			view_layout(&v, &s, L, cr);
			CHECK(v.pop_w > 0);
			if (!INSIDE(v.pop_y, v.pop_h, V_BAR, H))
				fprintf(stderr, "day card %dx%d item %d kind %d: popup y %.1f h %.1f (bar %.1f, H %d)\n", W, H, k, kind, v.pop_y, v.pop_h, V_BAR, H);
			CHECK(INSIDE(v.pop_y, v.pop_h, V_BAR, H));
			view_paint(&v, &s, L, cr);
		}
	store_free(&s);
}

/* the journal: an entry's card, its time and date pickers, the row card, on the first and on the last page */
static void test_journal(const struct look *L, cairo_t *cr, int W, int H, int day)
{
	struct store s;
	store_init(&s, NULL);
	for (int i = 0; i < 40; i++) {
		struct fmake mk = { E_JOURNAL, { P_DAY, day }, "", 0 };
		uint32_t id = 0;
		struct pl_point pt[2] = { { 4, 20, 0.5f, 0 }, { 50, 22, 0.5f, 8 } };
		struct entry *x = field_stroke(&s, &id, 0, &mk, 1, pt, 2);
		x->age = 1000000 + 100 * i;
	}
	struct view v = { .per = period_of(P_DAY, day), .today = day, .W = W, .H = H, .hidden_kind = -1 };
	view_journal_open(&v, day);
	view_layout(&v, &s, L, cr);
	CHECK(v.njr > 10);
	for (int pg = 0; pg < 2; pg++) {
		if (pg) { /* the last page: scrolled */
			CHECK(view_jr_turn(&v, 1)); /* the second page: scrolled, its first row right under the bar */
			view_layout(&v, &s, L, cr);
		}
		double top = v.scroll + V_BAR, bot = v.scroll + H;
		/* the first and the last row on this page */
		int r0 = -1, r1 = -1;
		for (int i = 0; i < v.njr; i++)
			if (v.jr[i].y0 >= top && v.jr[i].y0 < bot - 20) {
				if (r0 < 0)
					r0 = i;
				r1 = i;
			}
		CHECK(r0 >= 0 && r1 >= 0);
		int rows[2] = { r0, r1 };
		for (int k = 0; k < 2; k++)
			for (int mode = 0; mode < 4; mode++) {
				v.jr_entry = v.jr[rows[k]].id, v.ov = OV_ENTRY, v.jr_ask = mode == 1, v.jr_pick = mode == 3 ? 2 : 0;
				v.move_at = day;
				view_layout(&v, &s, L, cr);
				if (mode == 2) { /* its time picker, beside the card */
					view_jr_when(&v, store_get(&s, v.jr_entry), 1);
					view_layout(&v, &s, L, cr);
				}
				if (mode >= 2) {
					if (!(v.pk_w > 0 && INSIDE(v.pk_y, v.pk_h, v.scroll + V_BAR, v.scroll + H)))
						fprintf(stderr, "journal picker %dx%d page %d row %d mode %d: y %.1f h %.1f (scroll %.1f)\n", W, H, pg, k, mode, v.pk_y, v.pk_h, v.scroll);
					CHECK(v.pk_w > 0 && INSIDE(v.pk_y, v.pk_h, v.scroll + V_BAR, v.scroll + H));
				} else {
					CHECK(v.pop_w > 0);
					if (!INSIDE(v.pop_y, v.pop_h, v.scroll + V_BAR, v.scroll + H))
						fprintf(stderr, "journal card %dx%d page %d row %d mode %d: y %.1f h %.1f (scroll %.1f)\n", W, H, pg, k, mode, v.pop_y, v.pop_h, v.scroll);
					CHECK(INSIDE(v.pop_y, v.pop_h, v.scroll + V_BAR, v.scroll + H));
				}
				view_paint(&v, &s, L, cr);
			}
		/* the row card of empty paper: at the first row of the page and at its last */
		v.jr_ask = false, v.jr_pick = 0;
		double ys[2] = { top + 4, bot - 60 };
		for (int k = 0; k < 2; k++) {
			v.jr_entry = 0, v.jr_row_y = ys[k], v.ov = OV_ENTRY;
			view_layout(&v, &s, L, cr);
			CHECK(v.pop_w > 0);
			if (!INSIDE(v.pop_y, v.pop_h, v.scroll + V_BAR, v.scroll + H))
				fprintf(stderr, "row card %dx%d page %d row %d: y %.1f h %.1f (scroll %.1f)\n", W, H, pg, k, v.pop_y, v.pop_h, v.scroll);
			CHECK(INSIDE(v.pop_y, v.pop_h, v.scroll + V_BAR, v.scroll + H));
			view_paint(&v, &s, L, cr);
		}
		v.ov = OV_NONE;
	}
	store_free(&s);
}

/* the event page's dialog before Delete, the page scrolled */
static void test_page_ask(const struct look *L, cairo_t *cr, int W, int H, int day)
{
	struct store s;
	store_init(&s, NULL);
	struct entry *e = store_add(&s, E_EVENT, (struct period){ P_DAY, day });
	e->start = 14 * 60, e->end = 15 * 60;
	field_set_value(&e->f, "Review", NULL, 0);
	struct view v = { .per = period_of(P_DAY, day), .today = day, .W = W, .H = H, .hidden_kind = -1 };
	v.title = e->id, v.ov = OV_PAGE;
	for (int sc = 0; sc < 2; sc++) {
		v.scroll = sc * 300, v.page_ask = true;
		view_layout(&v, &s, L, cr);
		CHECK(v.pop_w > 0);
		if (!INSIDE(v.pop_y, v.pop_h, v.scroll + V_BAR, v.scroll + H))
			fprintf(stderr, "page ask %dx%d scroll %.1f: y %.1f h %.1f\n", W, H, v.scroll, v.pop_y, v.pop_h);
		CHECK(INSIDE(v.pop_y, v.pop_h, v.scroll + V_BAR, v.scroll + H));
	}
	store_free(&s);
}

int main(void)
{
	setenv("GLASSINE_PLANNER_TODAY", "2026-03-11", 1);
	struct look L;
	look_init(&L, "white");
	int day = day_today();
	test_helper();
	static const int dims[2][2] = { { 702, 884 }, { 884, 702 } };
	for (int d = 0; d < 2; d++) {
		cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, dims[d][0], dims[d][1]);
		cairo_t *cr = cairo_create(sf);
		test_cards(&L, cr, dims[d][0], dims[d][1], day);
		test_journal(&L, cr, dims[d][0], dims[d][1], day);
		test_page_ask(&L, cr, dims[d][0], dims[d][1], day);
		cairo_destroy(cr);
		cairo_surface_destroy(sf);
	}
	return t_done("popup");
}
