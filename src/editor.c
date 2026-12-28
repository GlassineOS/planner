// SPDX-License-Identifier: GPL-2.0-or-later
/* The template editor (editor.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <strings.h>
#include <ctype.h>

#include "editor.h"
#include "i18n.h"

static void reset(struct editor *e)
{
	const struct store *data = e->data;
	tmpl_free(e->t);
	field_free(&e->name);
	field_free(&e->slot);
	memset(e, 0, sizeof *e);
	e->data = data;
	e->uses = -1;
	ui_flex_arrange_init(&e->a, &tmpl_flex_ops, NULL);
}

void editor_close(struct editor *e)
{
	reset(e);
	e->data = NULL;
}

void editor_open_edit(struct editor *e, const struct tmpl *t)
{
	reset(e);
	e->t = tmpl_clone(t);
	e->a.tree = e->t;
	/* FR-032: an edit applies wherever the template is used; ask first (board templates.used) */
	e->ov = EO_USED;
}

static void make_copy(struct editor *e)
{
	char id[TMPL_ID], name[160];
	tmpl_new_id(id, sizeof id);
	snprintf(name, sizeof name, "%s, copy", e->t->name ? e->t->name : "");
	tmpl_set_str(&e->t->id, id);
	tmpl_set_str(&e->t->name, name);
	char note[200];
	snprintf(note, sizeof note, "A copy of %s", e->t->name);
	note[strlen(note) - 6] = 0; /* without ", copy" */
	tmpl_set_str(&e->t->note, note);
	e->fresh = true;
}

void editor_open_copy(struct editor *e, const struct tmpl *t)
{
	reset(e);
	e->t = tmpl_clone(t);
	e->a.tree = e->t;
	make_copy(e);
}

void editor_open_new(struct editor *e, enum pkind k)
{
	reset(e);
	struct tmpl blank = { NULL, k, NULL, NULL, NULL };
	e->t = tmpl_clone(&blank);
	e->a.tree = e->t;
	char id[TMPL_ID], name[64];
	tmpl_new_id(id, sizeof id);
	snprintf(name, sizeof name, "New %s template", pkind_name(k));
	tmpl_set_str(&e->t->id, id);
	tmpl_set_str(&e->t->name, name);
	e->fresh = true;
}

/* ---- the tree (the library's: glassine-ui-flex.h) ---- */

struct tnode *editor_parent(struct tnode *root, const struct tnode *n, int *idx)
{
	struct tmpl sub = { .root = root };
	return ui_flex_parent(&tmpl_flex_ops, &sub, n, idx);
}

int editor_widgets(const struct tnode *n)
{
	return ui_flex_items(&tmpl_flex_ops, n);
}

static const char *default_title(enum wkind k, int period)
{
	switch (k) {
	case W_TODO: return period == P_DAY ? "Today" : period == P_WEEK ? "This week" : "This month";
	case W_PRIO: return "Priorities";
	case W_HABITS: return "Habits";
	case W_NOTES: return "Notes";
	default: return NULL;
	}
}

static struct tnode *new_widget(struct editor *e, enum wkind k)
{
	struct tnode *n = tnode_new(N_WIDGET);
	if (!n)
		return NULL;
	n->wg = k;
	if (k == W_AGENDA || k == W_CAGENDA)
		n->from = 7, n->to = 21;
	if (k == W_TODO || k == W_PRIO || k == W_HABITS || k == W_NOTES)
		n->period = e->t->kind;
	if (k == W_NOTES)
		tmpl_set_str(&n->slot, "notes");
	const char *ti = default_title(k, n->period);
	if (ti)
		tmpl_set_str(&n->title, ti);
	return n;
}

static bool add_widget(struct editor *e, enum wkind k)
{
	if (editor_widgets(e->t->root) >= GRID_MAX)
		return false;
	struct tnode *n = new_widget(e, k);
	if (!n)
		return false;
	if (!ui_flex_add(&e->a, n)) {
		tnode_free(n);
		return false;
	}
	return true;
}

/* ---- slots ---- */

static void slot_add(const char **out, int *n, int max, const char *s)
{
	if (!s || !*s)
		return;
	for (int i = 0; i < *n; i++)
		if (!strcmp(out[i], s))
			return;
	if (*n < max)
		out[(*n)++] = s;
}

static void slots_of(const struct tnode *n, const char **out, int *k, int max)
{
	if (n->k == N_WIDGET && n->wg == W_NOTES)
		slot_add(out, k, max, n->slot ? n->slot : "notes");
	for (int i = 0; i < n->nc; i++)
		slots_of(n->c[i], out, k, max);
}

int editor_slots(const struct store *s, const char **out, int max)
{
	int n = 0;
	for (int i = 0; i < pl_ntemplates; i++)
		slots_of(pl_templates[i]->root, out, &n, max);
	const struct tmpl *ts[64];
	for (int k = 0; k < 3; k++) {
		int m = tmpl_list(k, ts, 64);
		for (int i = 0; i < m; i++)
			slots_of(ts[i]->root, out, &n, max);
	}
	for (int i = 0; s && i < s->n; i++)
		if (s->e[i]->kind == E_NOTE)
			slot_add(out, &n, max, s->e[i]->slot);
	return n;
}

/* ---- actions ---- */

void editor_name_value(struct editor *e, const char *text)
{
	if (!e->t || !text)
		return;
	while (*text == ' ')
		text++;
	if (!*text)
		return;
	char n[120];
	snprintf(n, sizeof n, "%s", text);
	for (size_t l = strlen(n); l && n[l - 1] == ' '; l--)
		n[l - 1] = 0;
	if (!e->t->name || strcmp(e->t->name, n)) {
		tmpl_set_str(&e->t->name, n);
		e->a.dirty = true;
	}
}

static bool is_widget(const struct editor *e, const struct tnode *n);

/* a notes widget shows slot `name`; a title that named the old slot follows */
static void set_slot(struct editor *e, struct tnode *s, const char *name)
{
	const char *old = s->slot ? s->slot : "notes";
	bool titled = !s->title || !strcasecmp(s->title, old) || !strcmp(s->title, "Notes");
	tmpl_set_str(&s->slot, name);
	if (titled) {
		char t[32];
		snprintf(t, sizeof t, "%s", name);
		t[0] = (char)toupper((unsigned char)t[0]);
		tmpl_set_str(&s->title, t);
	}
	e->a.dirty = true;
}

/* FR-027 and the edge case "a template edit removes the only widget showing a slot that has
 * entries": the edit goes ahead, and says what stays stored */
static bool shows_slot(const struct tnode *n, const struct tnode *skip, const char *slot, int period, int kind)
{
	if (n != skip && n->k == N_WIDGET && n->wg == W_NOTES && (n->period < 0 ? kind : n->period) == period &&
	    !strcmp(n->slot ? n->slot : "notes", slot))
		return true;
	for (int i = 0; i < n->nc; i++)
		if (shows_slot(n->c[i], skip, slot, period, kind))
			return true;
	return false;
}

static void removal_notice(struct editor *e, const struct tnode *s)
{
	if (s->wg != W_NOTES)
		return;
	const char *slot = s->slot ? s->slot : "notes";
	int per = s->period < 0 ? (int)e->t->kind : s->period;
	if (shows_slot(e->t->root, s, slot, per, (int)e->t->kind))
		return;
	int n = editor_slot_days(e->data, slot, per);
	if (!n)
		return;
	const char *one = per == P_DAY ? _("Notes on %d day stay stored, unchanged.") : per == P_WEEK ? _("Notes on %d week stay stored, unchanged.")
		       : _("Notes on %d month stay stored, unchanged.");
	const char *many = per == P_DAY ? _("Notes on %d days stay stored, unchanged.") : per == P_WEEK ? _("Notes on %d weeks stay stored, unchanged.")
			: _("Notes on %d months stay stored, unchanged.");
	snprintf(e->notice, sizeof e->notice, n == 1 ? one : many, n);
}

void editor_turned_size(double W, double H, double *tw, double *th)
{
	ui_flex_turned_size(W, H, SYS_BAR, tw, th);
}

bool editor_edited_shipped(const struct editor *e)
{
	return e->t && !e->fresh && e->t->id && tmpl_is_shipped(e->t->id) && tmpl_user_find(e->t->id);
}

int editor_slot_days(const struct store *s, const char *slot, int k)
{
	int n = 0;
	for (int i = 0; s && i < s->n; i++) {
		const struct entry *x = s->e[i];
		if (x->kind != E_NOTE || (int)x->per.kind != k || strcmp(x->slot[0] ? x->slot : "notes", slot) || field_empty(&x->f))
			continue;
		bool seen = false;
		for (int j = 0; j < i && !seen; j++) {
			const struct entry *y = s->e[j];
			seen = y->kind == E_NOTE && y->per.kind == x->per.kind && y->per.start == x->per.start &&
			       !strcmp(y->slot[0] ? y->slot : "notes", slot) && !field_empty(&y->f);
		}
		n += !seen;
	}
	return n;
}

/* the periods of kind k anything is known about: those holding entries, and those chosen one by one */
static int known_periods(const struct store *s, int k, int **out)
{
	int cap = s->n + s->nc + 1, n = 0;
	int *o = malloc(cap * sizeof *o);
	if (!o)
		return 0;
	for (int i = 0; i < s->n + s->nc; i++) {
		int st;
		if (i < s->n) {
			if ((int)s->e[i]->per.kind > k) /* a week's entry doesn't make its days used */
				continue;
			st = period_of(k, s->e[i]->per.start).start;
		} else {
			const struct choice *c = &s->c[i - s->n];
			if ((int)c->from.kind != k || c->to != c->from.start)
				continue;
			st = c->from.start;
		}
		bool dup = false;
		for (int j = 0; j < n && !dup; j++)
			dup = o[j] == st;
		if (!dup)
			o[n++] = st;
	}
	*out = o;
	return n;
}

int editor_uses(const struct store *s, const struct tmpl *t, bool *def)
{
	if (def)
		*def = false;
	if (!s || !t || !t->id)
		return 0;
	int k = t->kind, n = 0;
	const char *d = s->def[k][0] ? s->def[k] : tmpl_default(k)->id;
	if (def)
		*def = !strcmp(d, t->id);
	int *ps = NULL, np = known_periods(s, k, &ps);
	for (int i = 0; i < np; i++) {
		const char *id = store_template(s, (struct period){ k, ps[i] }, NULL);
		const struct tmpl *u = id && *id ? tmpl_find(id) : NULL;
		if (!u || (int)u->kind != k)
			u = tmpl_default(k);
		n += !strcmp(u->id, t->id);
	}
	free(ps);
	return n;
}

void editor_flex_grid(const struct grid *g, UiFlexGrid *out)
{
	out->n = g->n;
	out->short_ = g->short_;
	out->deficit = g->deficit;
	out->w = g->w, out->h = g->h, out->land = g->land;
	for (int i = 0; i < g->n; i++)
		out->p[i] = (UiFlexPlaced){ g->p[i].n, g->p[i].x, g->p[i].y, g->p[i].w, g->p[i].h,
					    g->p[i].min_w, g->p[i].need_w, g->p[i].min_h, g->p[i].need_h };
}

int editor_drop_at(const struct grid *g, const struct tnode *sel, double x, double y, const struct tnode **target)
{
	UiFlexGrid f;
	const void *t = NULL;
	editor_flex_grid(g, &f);
	int side = ui_flex_drop_at(&f, sel, x, y, &t);
	if (target)
		*target = t;
	return side;
}

int editor_press(struct editor *e, const struct grid *g, double x, double y, double ox, double oy)
{
	UiFlexGrid f;
	editor_flex_grid(g, &f);
	return ui_flex_press(&e->a, &f, x, y, ox, oy);
}

int editor_motion(struct editor *e, const struct grid *g, double x, double y, double ox, double oy)
{
	UiFlexGrid f;
	editor_flex_grid(g, &f);
	return ui_flex_motion(&e->a, &f, x, y, ox, oy);
}

int editor_release(struct editor *e, const struct grid *g, double x, double y, double ox, double oy)
{
	UiFlexGrid f;
	editor_flex_grid(g, &f);
	int r = ui_flex_release(&e->a, &f, x, y, ox, oy);
	if (r & UI_FLEX_R_ACTED) { /* an action done by hand: as any other, it ends naming and the last notice */
		e->naming = false;
		e->notice[0] = 0;
	}
	return r;
}

void editor_fit(struct editor *e, need_fn need, void *ud, double w, double h, double tw, double th, int land)
{
	struct grid_ctx c = { need, ud };
	ui_flex_fit(&e->a, &c, w, h, tw, th, land);
}

void editor_ink(struct editor *e, int which, uint32_t k, const struct pl_point *p, int n)
{
	field_add_stroke(which ? &e->slot : &e->name, k, p, n);
}

/* a slot's name as read: lower case, letters, digits, spaces and dashes, at most 31 bytes */
static void slot_clean(char *o, int len, const char *t)
{
	int j = 0;
	for (; *t == ' '; t++)
		;
	for (; *t && j < len - 1; t++) {
		unsigned char c = (unsigned char)*t;
		if (c >= 0x80 || isalnum(c) || c == ' ' || c == '-')
			o[j++] = c < 0x80 ? (char)tolower(c) : (char)c;
	}
	while (j && o[j - 1] == ' ')
		j--;
	/* a cut UTF-8 sequence goes */
	while (j && ((unsigned char)o[j - 1] & 0xC0) == 0x80)
		j--;
	if (j && (unsigned char)o[j - 1] >= 0xC0)
		j--;
	o[j] = 0;
}

void editor_ink_value(struct editor *e, int which, const char *text, const uint32_t *gone, int ngone, const void *state,
		      size_t len)
{
	struct field *f = which ? &e->slot : &e->name;
	for (int i = 0; i < ngone; i++)
		field_remove_stroke(f, gone[i]);
	field_set_value(f, text, state, len);
	if (!which) {
		editor_name_value(e, text);
		return;
	}
	struct tnode *s = is_widget(e, ED_SEL(e)) ? ED_SEL(e) : NULL;
	char name[32];
	slot_clean(name, sizeof name, text ? text : "");
	if (s && s->wg == W_NOTES && *name && strcmp(s->slot ? s->slot : "notes", name))
		set_slot(e, s, name);
}

static bool is_widget(const struct editor *e, const struct tnode *n)
{
	return n && n->k == N_WIDGET && editor_parent(e->t->root, n, NULL);
}

enum ed_result editor_act(struct editor *e, enum ed_op op, int arg, const char *dir)
{
	if (!e->t)
		return ER_NONE;
	struct tnode *s = is_widget(e, ED_SEL(e)) ? ED_SEL(e) : NULL;
	if (op != ED_NAME)
		e->naming = false;
	e->notice[0] = 0;
	switch (op) {
	case ED_SELECT:
		ui_flex_act(&e->a, UI_FLEX_SELECT, 0);
		e->ov = EO_NONE;
		return ER_CHANGED;
	case ED_GROW:
	case ED_LAND:
	case ED_DROP:
		return ui_flex_act(&e->a, op, arg) ? ER_CHANGED : ER_NONE;
	case ED_SETTINGS:
		if (!s)
			return ER_NONE;
		e->ov = EO_WSET;
		return ER_CHANGED;
	case ED_REMOVE:
		if (!s)
			return ER_NONE;
		removal_notice(e, s);
		ui_flex_act(&e->a, UI_FLEX_REMOVE, 0);
		return ER_CHANGED;
	case ED_ADD:
		e->ov = EO_ADD;
		return ER_CHANGED;
	case ED_ADD_W:
		if (arg < 0 || arg >= W_NWIDGETS || !add_widget(e, arg))
			return ER_NONE;
		e->ov = EO_NONE;
		e->a.dirty = true;
		return ER_CHANGED;
	case ED_TURN:
		ui_flex_act(&e->a, UI_FLEX_TURN, 0);
		return ER_CHANGED;
	case ED_NAME:
		e->naming = true;
		e->ov = EO_NONE;
		return ER_CHANGED;
	case ED_SAVE: {
		if (!ui_flex_done(&e->a))
			return ER_NONE; /* FR-044: not until it fits */
		if (e->name.value && *e->name.value)
			editor_name_value(e, e->name.value);
		struct tmpl *k = tmpl_clone(e->t);
		if (!k)
			return ER_NONE;
		tmpl_user_put(dir, k);
		return ER_SAVED;
	}
	case ED_CANCEL:
		if (ui_flex_cancel(&e->a, e->ov == EO_DISCARD)) {
			e->ov = EO_DISCARD;
			return ER_CHANGED;
		}
		return ER_CLOSED;
	case ED_DISCARD:
		return ER_CLOSED;
	case ED_KEEP:
		if (e->ov == EO_USED)
			return ER_CLOSED; /* the in-use dialog's Cancel: nothing was changed */
		e->ov = e->ov == EO_SLOT ? EO_WSET : EO_NONE;
		return ER_CHANGED;
	case ED_RESTORE:
		if (!editor_edited_shipped(e))
			return ER_NONE;
		e->ov = EO_RESTORE;
		return ER_CHANGED;
	case ED_RESTORE_YES:
		if (e->ov != EO_RESTORE || !editor_edited_shipped(e))
			return ER_NONE;
		tmpl_user_remove(dir, e->t->id);
		return ER_SAVED;
	case ED_COPY_FIRST:
		make_copy(e);
		e->ov = EO_NONE;
		return ER_CHANGED;
	case ED_EDIT_ALL:
		e->ov = EO_NONE;
		return ER_CHANGED;
	case ED_FROM:
	case ED_TO: {
		if (!s || (s->wg != W_AGENDA && s->wg != W_CAGENDA))
			return ER_NONE;
		int f = s->from + (op == ED_FROM ? arg : 0), t = s->to + (op == ED_TO ? arg : 0);
		if (f < 0 || t > 24 || t - f < 2)
			return ER_NONE;
		s->from = f, s->to = t;
		e->a.dirty = true;
		return ER_CHANGED;
	}
	case ED_PERIOD: {
		if (!s || !(s->wg == W_TODO || s->wg == W_PRIO || s->wg == W_HABITS || s->wg == W_NOTES))
			return ER_NONE;
		int cur = s->period < 0 ? (int)e->t->kind : s->period;
		const char *old = default_title(s->wg, cur);
		s->period = (cur + 1) % 3;
		if (s->wg == W_TODO && (!s->title || (old && !strcmp(s->title, old))))
			tmpl_set_str(&s->title, default_title(s->wg, s->period));
		e->a.dirty = true;
		return ER_CHANGED;
	}
	case ED_SLOTS:
		if (!s || s->wg != W_NOTES)
			return ER_NONE;
		field_free(&e->slot);
		e->ov = EO_SLOT;
		return ER_CHANGED;
	case ED_SLOT_PICK: {
		const char *sl[32];
		int n = editor_slots(e->data, sl, 32);
		if (!s || s->wg != W_NOTES || arg < 0 || arg >= n)
			return ER_NONE;
		char name[32];
		snprintf(name, sizeof name, "%s", sl[arg]);
		set_slot(e, s, name);
		e->ov = EO_WSET;
		return ER_CHANGED;
	}
	}
	return ER_NONE;
}
