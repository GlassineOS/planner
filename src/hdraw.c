// SPDX-License-Identifier: GPL-2.0-or-later
/* The planner's widgets on Home, drawn (hdraw.h). The measures are the boards' (GlassineOS/ui designs/shell,
 * home2.css, data/home2.js): rows of 34 and 48, the "+n more" line of 26, week rows of 30 to 58, month rows of
 * 24 to 40 under a weekday row of 22. */
#include "hdraw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "view.h"

#define ROW_EV 34
#define ROW_TD 48
#define MORE_H 26
#define WK_MIN 30
#define WK_MAX 58
#define WK_TWO 46
#define MM_HDR 22
#define MM_MIN 24
#define MM_MAX 40

/* ---- areas ---- */

void hw_areas_clear(struct hw_areas *a)
{
	a->n = 0;
}

void hw_areas_free(struct hw_areas *a)
{
	free(a->a);
	*a = (struct hw_areas){ 0 };
}

static void area(const struct hw_card *c, struct hw_rect r, double radius, struct place pl)
{
	struct hw_areas *a = c->areas;
	if (!a || c->edit || r.w <= 0 || r.h <= 0)
		return;
	if (a->n == a->cap) {
		int nc = a->cap ? a->cap * 2 : 32;
		struct hw_area *l = realloc(a->a, nc * sizeof *l);
		if (!l)
			return;
		a->a = l;
		a->cap = nc;
	}
	a->a[a->n++] = (struct hw_area){ r, radius, pl };
}

struct place hw_areas_at(const struct hw_areas *a, double x, double y)
{
	for (int i = 0; i < a->n; i++) {
		const struct hw_rect *r = &a->a[i].r;
		if (x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h)
			return a->a[i].place;
	}
	return (struct place){ PLACE_NONE };
}

static struct place place_per(enum pkind k, int day)
{
	return (struct place){ .kind = PLACE_PERIOD, .per = period_of(k, day) };
}

/* an entry's place (FR-030): itself on its day, an occurrence of a series (it has no uid of its own to find) its day */
static struct place place_of(const struct entry *e, struct period fallback)
{
	if (e->series || e->has_rid || e->rule || !e->uid[0])
		return (struct place){ .kind = PLACE_PERIOD, .per = fallback };
	struct place p = { .kind = PLACE_ENTRY, .per = period_of(P_DAY, e->per.kind == P_DAY ? e->per.start : fallback.start) };
	snprintf(p.uid, sizeof p.uid, "%s", e->uid);
	return p;
}

/* ---- measures ---- */

double hw_row_h(const struct look *L, int kind)
{
	return ui_grow(kind == HK_TODO ? ROW_TD : ROW_EV, &L->body, 1, 1.3);
}

double hw_least(enum hw_kind k)
{
	switch (k) {
	case HW_TODAY: return 2 * ROW_EV + MORE_H;
	case HW_WEEK: return 7 * WK_MIN;
	case HW_TODO: return 2 * ROW_TD + MORE_H;
	default: return MM_HDR + 6 * MM_MIN;
	}
}

static const char *const WD3[] = { "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" };
static const char *const WD2[] = { "Mo", "Tu", "We", "Th", "Fr", "Sa", "Su" };
static const char *const MON[] = { "January", "February", "March", "April", "May", "June", "July", "August", "September",
				   "October", "November", "December" };

void hw_tag(enum hw_kind k, int today, enum pkind period, char *out, size_t n)
{
	int y, m, d;
	day_to_ymd(today, &y, &m, &d);
	switch (k) {
	case HW_TODAY: snprintf(out, n, "%s %d %s", WD3[day_weekday(today)], d, MON[m - 1]); break;
	case HW_WEEK: snprintf(out, n, "week %d", week_number(today)); break;
	case HW_TODO: snprintf(out, n, "%s", period == P_DAY ? "today" : period == P_MONTH ? "this month" : "this week"); break;
	default: snprintf(out, n, "%s", MON[m - 1]); break;
	}
}

static void time_label(const struct hd_row *r, char *out, size_t n)
{
	if (r->kind == HK_ALLDAY)
		snprintf(out, n, "all day");
	else
		snprintf(out, n, "%02d:%02d", r->at / 60 % 24, r->at % 60);
}

/* ---- pieces ---- */

static double text_h(UiGc *g, const UiFont *f)
{
	double h = 0;
	ui_text_w(g, f, "Ag", &h);
	return h;
}

static void rule(const struct hw_card *c, double x, double y, double w)
{
	const struct look *L = c->L;
	if (c->g->paint)
		lk_rule(c->g->cr, x, y, w, L->row_w, L->row_c, L->row_dash);
}

static void more_line(const struct hw_card *c, int n, double y)
{
	char m[24];
	snprintf(m, sizeof m, "+%d more", n);
	double h = text_h(c->g, &c->L->more);
	ui_text(c->g, &c->L->more, m, c->body.x + 10, y + (MORE_H - h) / 2, 0, c->body.w - 20, c->L->soft, NULL);
}

static void empty(const struct hw_card *c, const char *a, const char *b, struct place pl)
{
	const struct look *L = c->L;
	UiFont af = { L->text, 500, 0, 16, 0, 0, UI_CASE_NONE };
	UiFont bf = L->voice == V_WHITE ? (UiFont){ L->mono, 400, 0, 12, 0, 0, UI_CASE_NONE }
					: (UiFont){ L->text, 400, 1, 14, 0, 0, UI_CASE_NONE };
	double x = c->body.x + 12, y = c->body.y + 14, w = c->body.w - 24, h;
	ui_text(c->g, &af, a, x, y, 0, w, L->ink, &h);
	double bh = ui_text_wrap(c->g, &bf, b, x, y + h + 6, w, 3, 1.35, L->soft), dw, dh;
	/* a sticker of the voice's in the empty corner, where there is room under the words */
	if (ui_decoration_size(L->uv, UI_ACCENT_MEDIUM, (unsigned)c->kind, &dw, &dh) && y + h + 6 + bh + 12 + dh <= c->body.y + c->body.h - 8 &&
	    dw + 24 <= c->body.w)
		ui_decoration(c->g, UI_ACCENT_MEDIUM, (unsigned)c->kind, c->body.x + c->body.w - 12 - dw, c->body.y + c->body.h - 8 - dh);
	area(c, c->body, L->ui_r, pl);
}

/* the title of an entry in the line y, h from x to the card's edge: its look (FR-007); returns the right edge of it */
static double title(const struct hw_card *c, const struct entry *e, double x, double y, double h, double right, bool bottom,
		    bool done)
{
	double r = view_row_field(&c->snap->s, c->L, c->g, &e->f, x, y, right - x, h, bottom);
	if (done && r > x && c->g->paint) /* a done to-do is struck through in its ink, as the planner's list does */
		lk_rule(c->g->cr, x, y + h / 2 + 2, r - x, 1.5, c->L->ink, 0);
	return r;
}

/* ---- Today and To-dos: rows ---- */

static void draw_rows(const struct hw_card *c, const struct hd_row *rows, int n, struct period whole, const char *e1,
		      const char *e2)
{
	const struct look *L = c->L;
	double hk[HK_KINDS] = { hw_row_h(L, HK_ALLDAY), hw_row_h(L, HK_EVENT), hw_row_h(L, HK_TODO) };
	if (!n) {
		empty(c, e1, e2, (struct place){ .kind = PLACE_PERIOD, .per = whole });
		return;
	}
	bool keep[HD_MAX];
	int hidden = hd_fit(rows, n, hk, c->body.h - 6, MORE_H, keep);
	double y = c->body.y, x = c->body.x, w = c->body.w;
	UiFont lf = L->small;
	for (int i = 0; i < n; i++) {
		if (!keep[i])
			continue;
		const struct hd_row *r = &rows[i];
		double h = hk[r->kind];
		struct place pl = place_of(r->e, whole);
		if (r->kind == HK_TODO) {
			double bx = x + 14, by = y + (h - 20) / 2;
			if (c->g->paint)
				lk_tick(c->g->cr, L, bx, by, 20, r->done, true);
			title(c, r->e, x + 56, y + 6, h - 6, x + w - 8, false, r->done);
		} else {
			char t[16];
			time_label(r, t, sizeof t);
			double th = text_h(c->g, &lf);
			ui_text(c->g, &lf, t, x + 4, y + h - 6 - th - 1, 0, 56, r->kind == HK_ALLDAY ? L->ink : L->soft, NULL);
			title(c, r->e, x + 4 + 56 + 8, y + 2, h - 8, x + w - 8, true, false);
		}
		rule(c, x, y + h - L->row_w, w);
		area(c, (struct hw_rect){ x, y, w, h }, L->ui_r, pl);
		y += h;
	}
	if (hidden) {
		more_line(c, hidden, y);
		area(c, (struct hw_rect){ x, y, w, MORE_H }, L->ui_r, (struct place){ .kind = PLACE_PERIOD, .per = whole });
	}
}

/* ---- This week ---- */

static int week_rowh(const struct hw_card *c)
{
	return (int)fmax(WK_MIN, fmin(WK_MAX, floor((c->body.h - 4) / 7)));
}

static void draw_week(const struct hw_card *c)
{
	const struct look *L = c->L;
	struct hd_wday days[7];
	hd_week(&c->snap->s, c->today, days);
	int rh = week_rowh(c), lines = rh >= WK_TWO ? 2 : 1;
	double x = c->body.x, w = c->body.w, y = c->body.y;
	UiFont wf = L->small, nf = { L->head, 600, 0, 16, 0, 0, UI_CASE_NONE }, mf = L->small;
	for (int i = 0; i < 7; i++, y += rh) {
		const struct hd_wday *d = &days[i];
		bool today = d->day == c->today;
		if (today && c->g->paint) {
			cairo_t *cr = c->g->cr;
			cairo_rectangle(cr, x, y, w, rh);
			lk_fill(cr, L->highlight);
			cairo_rectangle(cr, x, y, 4, rh);
			lk_fill(cr, L->ink);
		}
		int yy, mm, dd;
		day_to_ymd(d->day, &yy, &mm, &dd);
		char num[8];
		snprintf(num, sizeof num, "%d", dd);
		double nh = text_h(c->g, &nf), wh = text_h(c->g, &wf);
		double tx = x + 10, ty = y + 6;
		double ww = ui_text_w(c->g, &wf, WD3[i], NULL);
		ui_text(c->g, &wf, WD3[i], tx, ty + (nh - wh) / 2 + 1, 0, 0, L->soft, NULL);
		ui_text(c->g, &nf, num, tx + ww + 5, ty, 0, 0, L->ink, NULL);
		int shown = d->n < lines ? d->n : lines, left = d->n - shown;
		double ex = x + 10 + 50 + 8, right = x + w - 10, ew = right - ex;
		if (left > 0) {
			char m[12];
			snprintf(m, sizeof m, "+%d", left);
			double mw = ui_text_w(c->g, &mf, m, NULL), mh = text_h(c->g, &mf);
			ui_text(c->g, &mf, m, right - mw, y + (rh - mh) / 2, 0, 0, L->soft, NULL);
			ew -= mw + 8;
		}
		double ey = y + (rh - shown * 24) / 2;
		for (int k = 0; k < shown; k++, ey += 24) {
			const struct hd_row *r = &d->row[k];
			char t[16];
			time_label(r, t, sizeof t);
			double th = text_h(c->g, &mf);
			ui_text(c->g, &mf, t, ex, ey + 24 - 6 - th - 1, 0, 46, L->soft, NULL);
			title(c, r->e, ex + 46 + 8, ey, 24 - 2, ex + ew, true, false);
		}
		rule(c, x, y + rh - L->row_w, w);
		area(c, (struct hw_rect){ x, y, w, rh }, L->ui_r, place_per(P_DAY, d->day));
	}
}

/* ---- Month ---- */

static void draw_month(const struct hw_card *c)
{
	const struct look *L = c->L;
	bool dots[32];
	hd_month_dots(&c->snap->s, c->today, dots);
	struct period m = period_of(P_MONTH, c->today);
	int y0, m0, d0, nd = period_end(m) - m.start + 1;
	day_to_ymd(m.start, &y0, &m0, &d0);
	int first = day_weekday(m.start);
	double gx = c->body.x + 8, gw = c->body.w - 16, gy = c->body.y, gh = c->body.h - 6;
	double cw = gw / 7, rh = fmax(MM_MIN, fmin(MM_MAX, (gh - MM_HDR) / 6));
	UiFont hf = L->small, nf = { L->text, 500, 0, 13, 0, 0, UI_CASE_NONE }, bf = { L->text, 700, 0, 13, 0, 0, UI_CASE_NONE };
	for (int i = 0; i < 7; i++) {
		double th = text_h(c->g, &hf);
		ui_text(c->g, &hf, WD2[i], gx + i * cw + cw / 2, gy + (MM_HDR - th) / 2, 1, cw, L->soft, NULL);
	}
	for (int d = 1; d <= nd; d++) {
		int idx = first + d - 1;
		double cx = gx + (idx % 7) * cw, cy = gy + MM_HDR + (idx / 7) * rh;
		bool today = m.start + d - 1 == c->today;
		const UiFont *f = today ? &bf : &nf;
		char num[4];
		snprintf(num, sizeof num, "%d", d);
		double th = text_h(c->g, f);
		ui_text(c->g, f, num, cx + cw / 2, cy + (rh - th) / 2, 1, cw, L->ink, NULL);
		if (today && c->g->paint) {
			cairo_t *cr = c->g->cr;
			cairo_new_sub_path(cr);
			cairo_arc(cr, cx + cw / 2, cy + rh / 2, 12 - 0.75, 0, 2 * M_PI);
			cairo_set_source_rgba(cr, (L->ink >> 16 & 255) / 255.0, (L->ink >> 8 & 255) / 255.0, (L->ink & 255) / 255.0, 1);
			cairo_set_line_width(cr, 1.5);
			cairo_stroke(cr);
		}
		if (dots[d] && c->g->paint) {
			cairo_t *cr = c->g->cr;
			cairo_arc(cr, cx + cw / 2, cy + rh - 4, 2, 0, 2 * M_PI);
			cairo_set_source_rgba(cr, (L->ink >> 16 & 255) / 255.0, (L->ink >> 8 & 255) / 255.0, (L->ink & 255) / 255.0, 1);
			cairo_fill(cr);
		}
		area(c, (struct hw_rect){ cx, cy, cw, rh }, L->ui_r, place_per(P_DAY, m.start + d - 1));
	}
}

/* ---- the card ---- */

void hw_draw(const struct hw_card *c)
{
	const struct look *L = c->L;
	cairo_t *cr = c->g->cr;
	view_row_prepare(&c->snap->s, L, c->g);
	/* the tag, at the right of the header */
	char tag[32];
	hw_tag(c->kind, c->today, c->period, tag, sizeof tag);
	double th = text_h(c->g, &L->tag), tw = fmin(ui_text_w(c->g, &L->tag, tag, NULL), c->head.w * 0.5);
	/* the header opens the planner on the card's period (FR-011, FR-016, FR-021, FR-026) */
	area(c, c->head, L->ui_r,
	     place_per(c->kind == HW_WEEK ? P_WEEK : c->kind == HW_MONTH ? P_MONTH : c->kind == HW_TODO ? c->period : P_DAY, c->today));
	bool dim = c->edit && c->g->paint;
	if (dim)
		cairo_push_group(cr);
	ui_text(c->g, &L->tag, tag, c->head.x + c->head.w - tw, c->head.y + (c->head.h - th) / 2, 0, tw, L->soft, NULL);
	struct hd_row rows[HD_MAX];
	int n;
	switch (c->kind) {
	case HW_TODAY:
		n = hd_day_rows(&c->snap->s, c->today, true, rows, HD_MAX);
		draw_rows(c, rows, n, period_of(P_DAY, c->today), "Nothing planned today", "Tap to open the day in the planner");
		break;
	case HW_TODO: {
		struct period p = period_of(c->period, c->today);
		n = hd_todo_rows(&c->snap->s, p, rows, HD_MAX);
		const char *a = c->period == P_DAY ? "Nothing to do today" : c->period == P_MONTH ? "Nothing to do this month" : "Nothing to do this week";
		const char *b = c->period == P_DAY ? "Tap to open the day in the planner" : c->period == P_MONTH ? "Tap to open the month in the planner"
											  : "Tap to open the week in the planner";
		draw_rows(c, rows, n, p, a, b);
		break;
	}
	case HW_WEEK: draw_week(c); break;
	default: draw_month(c); break;
	}
	if (dim) {
		cairo_pop_group_to_source(cr);
		cairo_paint_with_alpha(cr, 0.35);
	}
}

double hw_preferred(const struct hw_card *c, double body_w)
{
	const struct look *L = c->L;
	struct hd_row rows[HD_MAX];
	double h = 0;
	switch (c->kind) {
	case HW_TODAY:
	case HW_TODO: {
		int n = c->kind == HW_TODAY ? hd_day_rows(&c->snap->s, c->today, true, rows, HD_MAX)
					    : hd_todo_rows(&c->snap->s, period_of(c->period, c->today), rows, HD_MAX);
		for (int i = 0; i < n; i++)
			h += hw_row_h(L, rows[i].kind);
		return n ? h + 12 : 2 * hw_row_h(L, HK_EVENT) + MORE_H;
	}
	case HW_WEEK: return 7 * 56;
	default: return MM_HDR + 6 * MM_MAX;
	}
	(void)body_w;
}
