// SPDX-License-Identifier: GPL-2.0-or-later
/* Templates and the fluid grid (grid.h). The shipped templates are the design's
 * (GlassineOS/ui designs/planner). */
#include <stdio.h>
#include <string.h>

#include <glassine-ui-flex.h>

#include "grid.h"
#include "i18n.h"
#include "tfile.h"

_Static_assert((int)N_ROW == UI_FLEX_ROW && (int)N_COL == UI_FLEX_COL && (int)N_WIDGET == UI_FLEX_ITEM, "the kinds are the library's");

#define W(...) &(struct tnode){ .k = N_WIDGET, .land = N_WIDGET, .period = -1, __VA_ARGS__ }
#define ROW(LAND, ...) .k = N_ROW, .land = LAND, .c = { __VA_ARGS__ }, .nc = sizeof((struct tnode *[]){ __VA_ARGS__ }) / sizeof(struct tnode *)
#define COL(LAND, ...) .k = N_COL, .land = LAND, .c = { __VA_ARGS__ }, .nc = sizeof((struct tnode *[]){ __VA_ARGS__ }) / sizeof(struct tnode *)
#define N(...) &(struct tnode){ __VA_ARGS__ }

static const struct tmpl day_lists = { "day-lists", P_DAY, N_("Agenda and lists"),
	N_("The hours beside the mini month and the day’s to-dos; the week’s to-dos and notes underneath"),
	N(COL(N_ROW,
	      N(.w = 3, ROW(N_ROW, W(.wg = W_AGENDA, .w = 3, .grow = true, .from = 7, .to = 21),
			    N(.w = 2, COL(N_COL, W(.wg = W_MINIMONTH),
					  W(.wg = W_TODO, .period = P_DAY, .title = N_("Today"), .grow = true))))),
	      N(.w = 1, ROW(N_COL, W(.wg = W_TODO, .period = P_WEEK, .title = N_("This week"), .w = 1),
			    W(.wg = W_NOTES, .period = P_DAY, .slot = "notes", .title = N_("Notes"), .grow = true, .w = 1))))) };

static const struct tmpl day_diary = { "day-diary", P_DAY, N_("Diary"),
	N_("Priorities and habits on top; the hours beside a morning and an evening slot"),
	N(COL(N_ROW,
	      N(.w = 1, ROW(N_COL, W(.wg = W_PRIO, .period = P_DAY, .title = N_("Priorities"), .w = 1),
			    W(.wg = W_HABITS, .period = P_DAY, .title = N_("Habits"), .w = 1))),
	      N(.w = 3, .grow = true,
		ROW(N_ROW, W(.wg = W_AGENDA, .from = 7, .to = 21, .w = 2),
		    N(.w = 3, COL(N_COL, W(.wg = W_NOTES, .period = P_DAY, .slot = "morning", .title = N_("Morning"), .grow = true),
				  W(.wg = W_NOTES, .period = P_DAY, .slot = "evening", .title = N_("Evening"), .grow = true))))))) };

static const struct tmpl day_agenda = { "day-agenda", P_DAY, N_("Agenda only"),
	N_("Only the hours: to-dos and notes are kept and counted as hidden"),
	N(COL(N_COL, W(.wg = W_AGENDA, .grow = true, .from = 6, .to = 23))) };

#define CA(D) W(.wg = W_CAGENDA, .day = D, .from = 8, .to = 21)
static const struct tmpl week_columns = { "week-columns", P_WEEK, N_("Seven columns"),
	N_("A compact agenda per day over the week’s lists"),
	N(COL(N_COL, N(.w = 3, .grow = true, ROW(N_ROW, CA(0), CA(1), CA(2), CA(3), CA(4), CA(5), CA(6))),
	      N(.w = 1, ROW(N_ROW, W(.wg = W_TODO, .period = P_WEEK, .title = N_("This week"), .w = 2),
			    W(.wg = W_NOTES, .period = P_WEEK, .slot = "notes", .title = N_("Notes"), .w = 2))))) };

static const struct tmpl week_spread = { "week-spread", P_WEEK, N_("Spread"),
	N_("The days in short on the left, the week’s lists on the right"),
	N(ROW(N_ROW, W(.wg = W_WEEKOV, .w = 3, .grow = true),
	      N(.w = 2, COL(N_COL, W(.wg = W_PRIO, .period = P_WEEK, .title = N_("Priorities")),
			    W(.wg = W_TODO, .period = P_WEEK, .title = N_("This week"), .grow = true),
			    W(.wg = W_HABITS, .period = P_WEEK, .title = N_("Habits")))))) };

static const struct tmpl week_lists = { "week-lists", P_WEEK, N_("Lists and notes"),
	N_("No hours: the week’s events are counted as hidden"),
	N(COL(N_COL, N(ROW(N_ROW, W(.wg = W_MINIMONTH, .w = 1), W(.wg = W_TODO, .period = P_WEEK, .title = N_("This week"), .w = 2))),
	      W(.wg = W_NOTES, .period = P_WEEK, .slot = "notes", .title = N_("Notes"), .grow = true))) };

static const struct tmpl month_grid = { "month-grid", P_MONTH, N_("Calendar"),
	N_("The month as a grid of days with their events, its lists beneath"),
	N(COL(N_ROW, W(.wg = W_MINIMONTH, .large = true, .grow = true, .w = 3),
	      N(.w = 1, ROW(N_COL, W(.wg = W_TODO, .period = P_MONTH, .title = N_("This month"), .w = 1),
			    W(.wg = W_PRIO, .period = P_MONTH, .title = N_("Priorities"), .w = 1))))) };

static const struct tmpl month_goals = { "month-goals", P_MONTH, N_("Goals"),
	N_("Priorities and habits for the month, a mini month and notes"),
	N(COL(N_COL, N(ROW(N_ROW, W(.wg = W_MINIMONTH, .w = 1), W(.wg = W_PRIO, .period = P_MONTH, .title = N_("Priorities"), .w = 2))),
	      W(.wg = W_HABITS, .period = P_MONTH, .title = N_("Habits")),
	      W(.wg = W_NOTES, .period = P_MONTH, .slot = "notes", .title = N_("Notes"), .grow = true))) };

const struct tmpl *const pl_templates[] = { &day_lists, &day_diary, &day_agenda, &week_columns, &week_spread,
	&week_lists, &month_grid, &month_goals };
const int pl_ntemplates = sizeof pl_templates / sizeof *pl_templates;

const struct tmpl *tmpl_find(const char *id)
{
	const struct tmpl *u = tmpl_user_find(id); /* the person's edit of it, or their own */
	if (u)
		return u;
	for (int i = 0; id && i < pl_ntemplates; i++)
		if (!strcmp(pl_templates[i]->id, id))
			return pl_templates[i];
	return NULL;
}

const struct tmpl *tmpl_default(enum pkind k)
{
	const struct tmpl *d = k == P_DAY ? &day_lists : k == P_WEEK ? &week_columns : &month_grid;
	const struct tmpl *u = tmpl_user_find(d->id);
	return u && u->kind == k ? u : d;
}

/* ---- the planner's own words in templates, as they are shown ---- */

/* The files keep the English words; a shipped template's, and those the editor made from them
 * ("..., copy", "New day template"), are shown in the device's language. What the person wrote
 * is shown as written. */
static const char *shipped_name(const char *s)
{
	for (int i = 0; i < pl_ntemplates; i++)
		if (!strcmp(pl_templates[i]->name, s))
			return tr(pl_templates[i]->name);
	return NULL;
}

const char *tmpl_label(const struct tmpl *t, char *o, size_t n)
{
	const char *s = t->name ? t->name : "", *w;
	for (int i = 0; t->id && i < pl_ntemplates; i++)
		if (!strcmp(pl_templates[i]->id, t->id) && !strcmp(pl_templates[i]->name, s))
			return tr(pl_templates[i]->name);
	if (!strcmp(s, "New day template"))
		return _("New day template");
	if (!strcmp(s, "New week template"))
		return _("New week template");
	if (!strcmp(s, "New month template"))
		return _("New month template");
	size_t l = strlen(s);
	if (l > 6 && !strcmp(s + l - 6, ", copy")) {
		char base[160];
		snprintf(base, sizeof base, "%.*s", (int)(l - 6), s);
		w = shipped_name(base);
		snprintf(o, n, _("%s, copy"), w ? w : base);
		return o;
	}
	return s;
}

const char *tmpl_note_label(const struct tmpl *t, char *o, size_t n)
{
	const char *s = t->note ? t->note : "", *w;
	for (int i = 0; t->id && i < pl_ntemplates; i++)
		if (!strcmp(pl_templates[i]->id, t->id) && !strcmp(pl_templates[i]->note, s))
			return tr(pl_templates[i]->note);
	if (!strncmp(s, "A copy of ", 10)) {
		w = shipped_name(s + 10);
		snprintf(o, n, _("A copy of %s"), w ? w : s + 10);
		return o;
	}
	return s;
}

const char *widget_title(const char *s)
{
	/* the titles the shipped templates and the editor give a widget, and a shipped slot's */
	static const char *const OWN[] = { N_("Today"), N_("This week"), N_("This month"), N_("Priorities"), N_("Habits"), N_("Notes"),
		N_("Morning"), N_("Evening") };
	for (size_t i = 0; i < sizeof OWN / sizeof *OWN; i++)
		if (!strcmp(s, OWN[i]))
			return tr(OWN[i]);
	return s;
}

const char *slot_word(const char *slot)
{
	return !strcmp(slot, "notes") ? C_("slot", "notes") : !strcmp(slot, "morning") ? C_("slot", "morning")
	       : !strcmp(slot, "evening") ? C_("slot", "evening") : slot;
}

/* ---- the widgets' declarations (FR-041) ---- */

static double min_w(enum wkind k)
{
	static const double v[] = { 200, 84, 180, 200, 240, 170, 260, 180 };
	return v[k];
}

static double pref_w(enum wkind k)
{
	static const double v[] = { 360, 100, 300, 400, 360, 230, 420, 300 };
	return v[k];
}

static double min_h(enum wkind k, struct need c, int hours)
{
	switch (k) {
	case W_AGENDA: return PL_HEAD + (c.allday ? 26 : 0) + 6 * 20;
	case W_CAGENDA: return 30 + 6 * 16;
	case W_HABITS: return PL_HEAD + 22 + 2 * 30 + PL_MORE;
	case W_MINIMONTH: return PL_HEAD + 22 + 6 * 22;
	case W_WEEKOV: return PL_HEAD + 7 * 30;
	default: return PL_HEAD + 2 * PL_ROW + PL_MORE;
	}
}

static double need_h(enum wkind k, struct need c, int hours)
{
	switch (k) {
	case W_AGENDA: return PL_HEAD + (c.allday ? 26 : 0) + hours * 34;
	case W_CAGENDA: return 30 + hours * 26;
	case W_TODO:
	case W_PRIO: return PL_HEAD + (c.n + 1) * PL_ROW + PL_PAD;
	case W_NOTES: return PL_HEAD + (c.n + 1 > 2 ? c.n + 1 : 2) * PL_ROW + PL_PAD;
	case W_HABITS: return PL_HEAD + 22 + (c.n + 1) * 30 + PL_PAD;
	case W_MINIMONTH: return PL_HEAD + 22 + 6 * 26;
	case W_WEEKOV: return PL_HEAD + 7 * 58;
	default: return 0;
	}
}

/* ---- the tree for the library (glassine-ui-flex.h) ---- */

static void *f_root(const void *t) { return ((const struct tmpl *)t)->root; }
static void f_set_root(void *t, void *n) { ((struct tmpl *)t)->root = n; }
static int f_kind(const void *n) { return ((const struct tnode *)n)->k; }
static int f_land(const void *n) { return ((const struct tnode *)n)->land; }
static double f_weight(const void *n) { return ((const struct tnode *)n)->w; }
static int f_grow(const void *n) { return ((const struct tnode *)n)->grow; }
static int f_nkids(const void *n) { return ((const struct tnode *)n)->nc; }
static void *f_kid(const void *n, int i) { return ((const struct tnode *)n)->c[i]; }
static void f_set_weight(void *n, double w) { ((struct tnode *)n)->w = w; }
static void f_set_grow(void *n, int g) { ((struct tnode *)n)->grow = g; }
static void f_set_land(void *n, int k) { ((struct tnode *)n)->land = k; }
static void f_set_kid(void *n, int i, void *k) { ((struct tnode *)n)->c[i] = k; }

static void f_insert(void *n, int i, void *k)
{
	struct tnode *p = n;
	memmove(&p->c[i + 1], &p->c[i], (p->nc - i) * sizeof *p->c);
	p->c[i] = k;
	p->nc++;
}

static void f_remove(void *n, int i)
{
	struct tnode *p = n;
	memmove(&p->c[i], &p->c[i + 1], (p->nc - i - 1) * sizeof *p->c);
	p->nc--;
}

static void *f_make(void *t, int kind) { return tnode_new(kind); }
static void f_drop(void *n) { tnode_free(n); }

/* a widget's declaration (FR-041): its width, and its height as the content needs it */
static void f_size(void *ctx, const void *item, int width, double *min, double *need)
{
	const struct tnode *n = item;
	const struct grid_ctx *c = ctx;
	if (width) {
		*min = min_w(n->wg);
		*need = n->large ? pref_w(n->wg) + 400 : pref_w(n->wg);
		return;
	}
	struct need k = c && c->fn ? c->fn(n, c->ud) : (struct need){ 0 };
	double mi = min_h(n->wg, k, n->to - n->from), ne = need_h(n->wg, k, n->to - n->from);
	if (ne < mi)
		ne = mi;
	*min = mi;
	*need = n->large ? ne + 300 : ne;
}

const UiFlexOps tmpl_flex_ops = {
	.max_kids = TN_KIDS, .gap = PL_GAP,
	.root = f_root, .set_root = f_set_root, .kind = f_kind, .land = f_land, .weight = f_weight, .grow = f_grow,
	.nkids = f_nkids, .kid = f_kid, .set_weight = f_set_weight, .set_grow = f_set_grow, .set_land = f_set_land,
	.set_kid = f_set_kid, .insert = f_insert, .remove = f_remove, .make = f_make, .drop = f_drop, .size = f_size,
};

_Static_assert(GRID_MAX == UI_FLEX_MAX, "the layout's item count is the library's");

void grid_solve(const struct tmpl *t, double w, double h, bool land, need_fn need, void *ud, struct grid *out)
{
	UiFlexGrid g;
	struct grid_ctx c = { need, ud };
	ui_flex_solve(&tmpl_flex_ops, t, w, h, land, &c, &g);
	memset(out, 0, sizeof *out);
	for (int i = 0; i < g.n; i++)
		out->p[i] = (struct placed){ g.p[i].n, g.p[i].x, g.p[i].y, g.p[i].w, g.p[i].h,
					     g.p[i].min_w, g.p[i].need_w, g.p[i].min_h, g.p[i].need_h };
	out->n = g.n;
	out->w = g.w, out->h = g.h, out->land = g.land;
	out->short_ = g.short_;
	out->deficit = g.deficit;
}
