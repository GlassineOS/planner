/* SPDX-License-Identifier: GPL-2.0-or-later
 * The journal screen (spec 003; the boards journal.* in GlassineOS/ui designs/planner, Journal.dc.html):
 * a page of paper per date with the date's entries one after the other, the slot notes set apart above
 * them, the day's events faint in the margin on request, and the controls, the day's list and an entry's
 * card laid over it. Part of view.c (included there: it shares its drawing helpers and its context). */

#define JR_PITCH 40.0   /* a ruled line */
#define JR_TX 76.0      /* where an entry's lines start */
#define JR_TOP 8.0     /* the page's first row: the strip above it is the controls' (a finger tap) */
#define JR_STRIP 48.0
#define JR_TOOLS_H 72.0 /* the tools at the foot (the board's .pj-tools) */
#define JR_MAX 256

static const char *const JIC_PLUS = "M12 5v14 M5 12h14", *const JIC_CAL = "M4 6h16v14H4z M4 10h16 M8 3v5 M16 3v5",
		  *const JIC_LIST = "M4 7h2 M9 7h11 M4 12h2 M9 12h11 M4 17h2 M9 17h11",
		  *const JIC_MARGIN = "M4 5h16v14H4z M15 5v14 M17.5 9h.01 M17.5 12h.01 M17.5 15h.01",
		  *const JIC_LINK = "M10 14a4 4 0 0 0 5.7 0l3-3a4 4 0 0 0-5.7-5.7l-1 1 M14 10a4 4 0 0 0-5.7 0l-3 3a4 4 0 0 0 5.7 5.7l1-1",
		  *const JIC_LOCK = "M6 11h12v9H6z M8.5 11V8a3.5 3.5 0 0 1 7 0v3", *const JIC_CLOSE = "M6 6l12 12 M18 6L6 18";

struct jgeom {
	double tx, tw;  /* an entry's lines: from tx, tw wide (the ink's width is 8 less) */
	double mx, mw;  /* the margin's events */
};

static struct jgeom jr_geom(const struct view *v)
{
	double rm = v->land ? 190 : 168;
	if (v->W - JR_TX - rm - 6 < 240)
		rm = fmax(60, v->W - JR_TX - 6 - 240);
	struct jgeom g = { JR_TX, v->W - JR_TX - rm - 6, 0, 0 };
	g.mx = g.tx + g.tw + 12;
	g.mw = fmax(0, v->W - g.mx - 10);
	return g;
}

/* one overlay's targets go before the page's: a layout pass lays the page out first (its rows place
 * the card), then these are moved to the front where the first match wins */
static void hits_front(struct view *v, int from)
{
	int n = v->nh - from;
	if (n <= 0 || from == 0)
		return;
	struct vhit *tmp = malloc(n * sizeof *tmp);
	if (!tmp)
		return;
	memcpy(tmp, &v->hit[from], n * sizeof *tmp);
	memmove(&v->hit[n], &v->hit[0], from * sizeof *tmp);
	memcpy(&v->hit[0], tmp, n * sizeof *tmp);
	free(tmp);
}

/* "Thu 11 Mar" */
static void jr_date(const struct entry *e, char *o, size_t n)
{
	when_of(e, o, n);
}

static const char *jr_slot_name(const char *slot, char *o, size_t n)
{
	snprintf(o, n, "%s", !strcmp(slot, "notes") ? "Notes" : slot);
	if (o[0] >= 'a' && o[0] <= 'z')
		o[0] = (char)(o[0] - 'a' + 'A');
	return o;
}

/* a ruled row at y: the paper's ruling is part of the page, never of the ink (FR-004) */
static void jr_rule(struct ctx *c, double x, double y, double w)
{
	const struct look *L = c->L;
	if (!c->paint || c->s->jr_blank)
		return;
	if (L->voice == V_WHITE)
		lk_rule(c->cr, x, y + JR_PITCH - 6, w, 1.5, L->rule, 2);
	else
		lk_rule(c->cr, x, y + JR_PITCH - 6, w, L->row_w, L->row_c, L->row_dash);
}

/* an entry's lines: the rows its ink takes (and, for typed words of an entry made elsewhere, the lines
 * they wrap to). pl: its placement when its width asks for one (the caller frees it) */
static int jr_lines(struct ctx *c, struct entry *e, double w, struct rw_place *pl, bool *typed)
{
	struct field *f = &e->f;
	*typed = false;
	memset(pl, 0, sizeof *pl);
	if (f->ns && rw_wrap(f, w - 8, JR_PITCH, pl))
		return pl->lines;
	if (!f->ns && f->value && *f->value && (f->nout || outside_only(f))) { /* made elsewhere: typed */
		UiFont tf = outside_font(c, 18);
		struct tline tl[64];
		*typed = true;
		return wrap(c, &tf, f->value, w - 8, tl, 64);
	}
	double r, b;
	field_extent(f, &r, &b);
	int n = (int)ceil(b / JR_PITCH - 1e-6);
	return n < 1 ? 1 : n;
}

/* the small heading over a note: "Note on" and the event's title (its ink as written, else the last
 * known title), its time, a tap opens the event's card (FR-017, FR-018). ev NULL: a plain heading */
static double jr_head(struct ctx *c, const struct jgeom *g, struct entry *ev, const char *hd, double y)
{
	const struct look *L = c->L;
	UiFont lf = L->tag;
	if (L->voice == V_WHITE)
		lf = fam(L->mono, 600, 0, 11), lf.tcase = UI_CASE_UPPER, lf.ls = 0.08f;
	double hx = g->tx - 4, lx = hx + 2 + 18 + 10;
	if (ev)
		icon(c, JIC_LINK, hx + 2 + 9, y + 24, 18, L->soft);
	double w1 = tw(c, &lf, "Note on");
	tc(c, &lf, "Note on", ev ? lx : hx + 2, y + 24, 0, 0, L->soft);
	double tx0 = (ev ? lx : hx + 2) + w1 + 10, endx = g->tx + g->tw - 4;
	UiFont mf = fam(L->mono, 400, 0, 11.5f);
	char when[40] = "";
	if (ev && !ev->allday)
		snprintf(when, sizeof when, "%02d:%02d–%02d:%02d", (ev->start / 60) % 24, ev->start % 60, (ev->end / 60) % 24, ev->end % 60);
	else if (ev)
		snprintf(when, sizeof when, "all day");
	double ww = ev ? tw(c, &mf, when) : 0, ew = ev ? 14 : 0, room = endx - ew - ww - 10 - tx0;
	if (ev && ev->f.ns) { /* the event's title as the person wrote it, in the line */
		double r, b, top = ink_top(&ev->f), k = 0.8;
		field_extent(&ev->f, &r, &b);
		double iw = fmin(fmax((r) * k, 40), fmax(40, room));
		if (c->paint) {
			cairo_save(c->cr);
			cairo_rectangle(c->cr, tx0, y + 6, iw, 36);
			cairo_clip(c->cr);
			ink(c, &ev->f, tx0, y + 12 - top * k, k);
			cairo_restore(c->cr);
		}
		tx0 += iw + 10;
	} else if (hd && hd[0]) { /* the last known title, plain */
		UiFont pf = outside_font(c, 15);
		tc(c, &pf, hd, tx0, y + 24, 0, fmax(0, room), L->soft);
		tx0 += fmin(tw(c, &pf, hd), fmax(0, room)) + 10;
	}
	if (ev) {
		tc(c, &mf, when, tx0, y + 24, 0, 0, L->soft);
		tc(c, &mf, "›", endx - 4, y + 24, 2, 0, L->soft);
		hit(c, hx, y, g->tw + 4, 48, A_JR_HEAD, 0, ev->id);
	}
	return y + 48;
}

/* one entry: its time, an optional heading (an event note), its rows ruled, its ink */
static double jr_entry(struct ctx *c, const struct jgeom *g, struct entry *e, double y, bool sep, int index)
{
	const struct look *L = c->L;
	struct view *v = c->v;
	struct store *s = c->s;
	if (sep) {
		if (c->paint)
			lk_rule(c->cr, 14, y + 8, g->tx + g->tw - 14, 1, L->soft, 0);
		y += 22;
	}
	/* an event note: a small heading with the event's title, one tap from the event's card (FR-017, FR-018) */
	if (e->kind == E_JOURNAL && (e->ev[0] || e->head[0])) {
		char hd[160];
		jr_heading(s, e, hd, sizeof hd);
		y = jr_head(c, g, jr_note_event(s, e), hd, y);
	}
	struct rw_place pl;
	bool typed;
	int lines = jr_lines(c, e, g->tw, &pl, &typed);
	double h = lines * JR_PITCH, fh = h + JR_PITCH; /* the field has an open line to go on writing on */
	char tm[16];
	jr_time(e, tm, sizeof tm);
	UiFont mf = fam(L->mono, 500, 0, 12.5f);
	tb(c, &mf, tm, 12, y + JR_PITCH - 9, 0, 0, L->soft);
	for (int i = 0; i <= lines; i++)
		jr_rule(c, JR_TX, y + i * JR_PITCH, g->tw);
	struct vfield *f = entry_field(c, e, g->tx, y, g->tw, fh, JR_PITCH, JR_PITCH - 6);
	if (f)
		f->layer = 1;
	if (c->paint) {
		if (typed) { /* from elsewhere: its words, wrapped, in the voice chosen for them (spec 002 FR-016) */
			UiFont tf = outside_font(c, 18);
			ui_col cl = store_outside_font(s, NULL) ? L->pen : L->ink;
			ui_text_wrap(&c->g, &tf, e->f.value, g->tx + 2, y + JR_PITCH - 8 - 18, g->tw - 8, lines, JR_PITCH / 18.0, cl);
		} else {
			double x0 = g->tx - 2, x1 = g->tx + g->tw + 2;
			title_ink(c, &e->f, g->tx, y, 1, pl.moved ? &pl : NULL, L->pen, x0, y - 4, x1, y + fh, 0);
		}
	}
	/* where its ink lies, for a strike-through, and its rows for the card and the list */
	if (v->njr < V_JROWS && !c->paint) {
		struct jrow *r = &v->jr[v->njr++];
		r->id = e->id, r->y0 = y, r->y1 = y + h;
		double rr, bb, top = ink_top(&e->f);
		field_extent(&e->f, &rr, &bb);
		if (e->f.ns && bb > top)
			r->ink[0] = g->tx, r->ink[1] = y + (pl.moved ? 0 : top), r->ink[2] = fmax(rr, 4), r->ink[3] = fmax(bb - top, 8);
		else
			memset(r->ink, 0, sizeof r->ink);
		if (e->f.ns && pl.moved) { /* as placed: its words' extent */
			r->ink[2] = fmax(pl.w, 4), r->ink[3] = pl.lines * JR_PITCH;
			r->ink[1] = y;
		}
	}
	/* a finger tap on its ink, its lines or its time opens its card (FR-039) */
	hit(c, 0, y, g->tx + g->tw + 6, h, A_JR_ENTRY, 0, e->id);
	(void)index;
	rw_free(&pl);
	return y + fh;
}

/* the slot notes of the date, above the entries (FR-025a): each in a frame under its slot's name, the
 * lighter shade, read-only: nothing here takes a stroke or a tap */
static double jr_slots(struct ctx *c, const struct jgeom *g, double y)
{
	const struct look *L = c->L;
	struct entry *e[32];
	int n = store_list(c->s, E_NOTE, (struct period){ P_DAY, c->v->per.start }, NULL, e, 32);
	char done[8][32];
	int nd = 0;
	for (int i = 0; i < n; i++) {
		if (!e[i]->slot[0] || field_empty(&e[i]->f))
			continue;
		bool seen = false;
		for (int j = 0; j < nd; j++)
			seen = seen || !strcmp(done[j], e[i]->slot);
		if (seen || nd == 8)
			continue;
		snprintf(done[nd++], 32, "%s", e[i]->slot);
		double fw = g->tw + 8, ih = 0, r, b;
		struct rw_place pl = { 0 };
		bool moved = false;
		int lines = 1;
		for (int j = i; j < n; j++) /* the slot's notes' ink together */
			if (!strcmp(e[j]->slot, e[i]->slot)) {
				if (e[j]->f.ns && rw_wrap(&e[j]->f, fw - 28, PL_ROW, &pl) && pl.moved)
					moved = true;
				field_extent(&e[j]->f, &r, &b);
				ih = fmax(ih, moved ? pl.h : b);
				lines = fmax(lines, (int)ceil((moved ? pl.h : b) / JR_PITCH));
				rw_free(&pl);
			}
		(void)lines;
		double fh = 34 + fmax(JR_PITCH, ih + 10) + 8;
		if (c->paint) {
			lk_stroke_box(c->cr, g->tx - 6, y, fw, fh, L->voice == V_STATIONERY ? 3 : L->card_r, 1, L->soft);
			lk_rule(c->cr, g->tx - 6, y + 34, fw, 1, L->soft, 0);
		}
		char nm[48];
		jr_slot_name(e[i]->slot, nm, sizeof nm);
		UiFont nmf = L->tag;
		if (L->voice == V_WHITE)
			nmf = fam(L->mono, 600, 0, 11), nmf.tcase = UI_CASE_UPPER, nmf.ls = 0.08f;
		tc(c, &nmf, nm, g->tx + 6, y + 17, 0, fw - 200, L->ink);
		double nw = tw(c, &nmf, nm);
		tc(c, &L->tag, "slot", g->tx + 6 + nw + 10, y + 17, 0, 0, L->soft);
		UiFont mf = fam(L->mono, 400, 0, 11);
		double lw = tw(c, &mf, "changed in the day view");
		icon(c, JIC_LOCK, g->tx - 6 + fw - 12 - lw - 8 - 7, y + 17, 14, L->soft);
		tc(c, &mf, "changed in the day view", g->tx - 6 + fw - 12 - lw, y + 17, 0, 0, L->soft);
		for (int j = i; c->paint && j < n; j++)
			if (!strcmp(e[j]->slot, e[i]->slot)) {
				struct rw_place q = { 0 };
				bool mv = e[j]->f.ns && rw_wrap(&e[j]->f, fw - 28, PL_ROW, &q) && q.moved;
				double x0 = g->tx + 4, y0 = y + 34;
				title_ink(c, &e[j]->f, x0, y0 + 4, 1, mv ? &q : NULL, L->soft, g->tx - 4, y0, g->tx + fw - 12, y + fh - 2, 0);
				rw_free(&q);
			}
		/* the frame takes taps and strokes of its own and passes none on */
		hit(c, g->tx - 6, y, fw, fh, A_NONE, 0, 0);
		y += fh + 16;
	}
	return y;
}

/* the day's events, faint in the margin (FR-012): in time order, a tap opens the event's card */
static void jr_margin(struct ctx *c, const struct jgeom *g)
{
	const struct look *L = c->L;
	struct entry *e[32];
	int n = store_events(c->s, c->v->per.start, e, 32);
	if (n <= 0 || g->mw < 40)
		return;
	double y = 76;
	cairo_t *cr = c->cr;
	for (int i = 0; i < n; i++) {
		double ey = y + 4 + i * 72;
		char t[16];
		if (e[i]->allday)
			snprintf(t, sizeof t, "all day");
		else
			hm(t, sizeof t, e[i]->start);
		UiFont mf = fam(L->mono, 500, 0, 11);
		tc(c, &mf, t, g->mx + 12, ey + 14, 0, 0, L->soft);
		if (c->paint && e[i]->f.ns) {
			cairo_save(cr);
			cairo_rectangle(cr, g->mx + 10, ey + 22, g->mw - 12, 44);
			cairo_clip(cr);
			double r, b, top = ink_top(&e[i]->f), k = 16.0 / INK_SIZE;
			field_extent(&e[i]->f, &r, &b);
			title_ink(c, &e[i]->f, g->mx + 12, ey + 22 + 6 - top * k, k, NULL, L->soft, g->mx + 10, ey + 22, g->mx + g->mw, ey + 66, 0);
			cairo_restore(cr);
		} else if (e[i]->f.value) {
			UiFont tf = outside_font(c, 14);
			tc(c, &tf, e[i]->f.value, g->mx + 12, ey + 44, 0, g->mw - 16, L->soft);
		}
		hit(c, g->mx, ey, g->mw, 68, A_JR_EV, 0, e[i]->id);
	}
}

/* the page: paper, slot notes, entries (the open line after the last one is a field that begins the next
 * entry), the day's events when asked for. Lays out (fields, targets, rows) and paints */
static void journal_page(struct ctx *c)
{
	const struct look *L = c->L;
	struct view *v = c->v;
	struct store *s = c->s;
	struct jgeom g = jr_geom(v);
	if (c->paint) {
		cairo_rectangle(c->cr, 0, 0, v->W, v->H + v->scroll);
		lk_fill(c->cr, L->paper);
	} else
		v->njr = 0;
	int day = v->per.start;
	struct entry *ent[JR_MAX];
	int n = jr_day(s, day, ent, JR_MAX);
	double y = JR_TOP;
	/* a tap with a finger on the strip at the top shows the controls (FR-003) */
	hitf(c, 0, 0, v->W, JR_STRIP, A_JR_CTL, 0);
	y = jr_slots(c, &g, y);
	int made = 0;
	for (int i = 0; i < n; i++) {
		y = jr_entry(c, &g, ent[i], y, i > 0 || made, i);
		made++;
	}
	/* the empty paper after the last entry: a pen-down there begins a new one (FR-008); an entry left
	 * empty isn't kept, so this is one line of paper when the date has none */
	if (n > 0 && c->paint)
		lk_rule(c->cr, 14, y + 8, g.tx + g.tw - 14, 1, L->soft, 0);
	double ny = n > 0 ? y + 22 : y;
	struct entry *fev = v->jr_for ? store_get(s, v->jr_for) : NULL;
	if (fev && fev->per.start == day) { /* the next entry written is a note of this event (FR-014) */
		char hd[160];
		snprintf(hd, sizeof hd, "%s", fev->f.value ? fev->f.value : "");
		ny = jr_head(c, &g, fev, hd, ny);
	}
	v->jr_new_y = ny;
	double nh = fmax(JR_PITCH * 3, v->H - ny);
	for (double yy = ny; yy < ny + nh && yy < v->H + v->scroll + JR_PITCH; yy += JR_PITCH)
		jr_rule(c, JR_TX, yy, g.tw);
	char where[32];
	snprintf(where, sizeof where, "journal%d", n);
	new_field(c, E_JOURNAL, v->per, NULL, fev && fev->per.start == day ? (int)fev->id : 0, where, g.tx, ny, g.tw, nh, JR_PITCH, JR_PITCH - 6);
	if (!c->paint) {
		v->jr_h = fmax(v->H, ny + nh);
		if (v->jr_to_new) /* "Add note": the open row to the top */
			view_jr_scroll(v, ny - 120), v->jr_to_new = false;
		else if (v->jr_to) { /* a note named in an event's card: its rows */
			view_jr_scroll(v, view_jr_scroll_to(v, v->jr_to));
			v->jr_to = 0;
		}
	}
	if (v->jr_events)
		jr_margin(c, &g);
}

/* ---- the controls (FR-003): the bar over the top and the tools at the foot; nothing under them moves ---- */

static void jr_tools(struct ctx *c)
{
	const struct look *L = c->L;
	struct view *v = c->v;
	double W = v->W, y = v->H - JR_TOOLS_H, cy = y + JR_TOOLS_H / 2;
	if (c->paint) {
		cairo_rectangle(c->cr, 0, y, W, JR_TOOLS_H);
		lk_fill(c->cr, L->paper);
		lk_rule(c->cr, 0, y, W, 1.5, L->ink, 0);
	}
	UiFont bf = fam(L->text, 600, 0, 15); /* the strip's words as the board has them: plain, not capitals */
	double x = 12;
	/* Paper: Lined | Blank */
	double lw = tw(c, &bf, "Lined") + 24, bw = tw(c, &bf, "Blank") + 24;
	box(c, x, cy - 24, lw + bw, 48, L->ui_r, L->edge, L->ink, L->paper);
	if (c->paint) {
		cairo_save(c->cr);
		lk_rect(c->cr, x, cy - 24, lw + bw, 48, L->ui_r);
		cairo_clip(c->cr);
		cairo_rectangle(c->cr, c->s->jr_blank ? x + lw : x, cy - 24, c->s->jr_blank ? bw : lw, 48);
		lk_fill(c->cr, L->ink);
		cairo_restore(c->cr);
		lk_stroke_box(c->cr, x, cy - 24, lw + bw, 48, L->ui_r, L->edge, L->ink);
	}
	tc(c, &bf, "Lined", x + lw / 2, cy, 1, 0, c->s->jr_blank ? L->ink : L->paper);
	tc(c, &bf, "Blank", x + lw + bw / 2, cy, 1, 0, c->s->jr_blank ? L->paper : L->ink);
	hitf(c, x, cy - 24, lw, 48, A_JR_PAPER, 0);
	hitf(c, x + lw, cy - 24, bw, 48, A_JR_PAPER, 1);
	x += lw + bw + 8;
	/* New entry */
	double nw = tw(c, &bf, "New entry") + 24 + 28;
	box(c, x, cy - 24, nw, 48, L->ui_r, L->edge, L->ink, L->paper);
	icon(c, JIC_PLUS, x + 12 + 10, cy, 20, L->ink);
	tc(c, &bf, "New entry", x + 12 + 28, cy, 0, 0, L->ink);
	hitf(c, x, cy - 24, nw, 48, A_JR_NEW, 0);
	x += nw + 8;
	/* Events in the margin */
	double ew = tw(c, &bf, "Events") + 24 + 28 + 48;
	box(c, x, cy - 24, ew, 48, L->ui_r, L->edge, L->ink, L->paper);
	icon(c, JIC_MARGIN, x + 12 + 10, cy, 20, L->ink);
	tc(c, &bf, "Events", x + 12 + 28, cy, 0, 0, L->ink);
	tog(c, x + ew - 12 - 40, cy, v->jr_events);
	hitf(c, x, cy - 24, ew, 48, A_JR_EVENTS, 0);
	/* the day's entries, with their number, at the right */
	struct entry *e[JR_MAX];
	int n = jr_day(c->s, v->per.start, e, JR_MAX);
	char num[16];
	snprintf(num, sizeof num, "%d", n);
	UiFont nf = fam(L->mono, 600, 0, 12);
	double lb = 20 + 8 + tw(c, &nf, num) + 24;
	double lx = W - 12 - lb;
	box(c, lx, cy - 24, lb, 48, L->ui_r, L->edge, v->jr_list ? L->ink : L->ink, v->jr_list ? L->ink : L->paper);
	icon(c, JIC_LIST, lx + 12 + 10, cy, 20, v->jr_list ? L->paper : L->ink);
	tc(c, &nf, num, lx + 12 + 28, cy, 0, 0, v->jr_list ? L->paper : L->ink);
	hitf(c, lx, cy - 24, lb, 48, A_JR_LIST, 0);
	hitf(c, 0, y, W, JR_TOOLS_H, A_NONE, 0);
}

/* the day's entries (FR-009): a line of each one's ink and the time it was begun; a tap goes to it */
static void jr_list(struct ctx *c)
{
	const struct look *L = c->L;
	struct view *v = c->v;
	struct entry *e[JR_MAX];
	int n = jr_day(c->s, v->per.start, e, JR_MAX);
	double x = 12, w = v->W - 24, bot = v->H - JR_TOOLS_H - 12;
	double avail = bot - (V_BAR + 12) - 48;
	int rows = n < (int)(avail / 52) ? n : (int)(avail / 52);
	double h = 48 + rows * 52 + 4, y = bot - h;
	pop_frame(c, x, y, w, h);
	tc(c, &L->tag, "The day’s entries", x + 16, y + 24, 0, w - 80, L->soft);
	icon(c, JIC_CLOSE, x + w - 6 - 24, y + 24, 20, L->ink);
	hitf(c, x + w - 54, y, 54, 48, A_JR_LIST, 0);
	if (c->paint)
		rule(c, x, y + 48, w);
	for (int i = 0; i < rows; i++) {
		double ry = y + 48 + i * 52;
		char tm[16];
		jr_time(e[i], tm, sizeof tm);
		UiFont mf = fam(L->mono, 500, 0, 12.5f);
		tc(c, &mf, tm, x + 16, ry + 26, 0, 0, L->soft);
		if (c->paint && (e[i]->f.ns || e[i]->f.nw)) {
			double r, b, top = ink_top(&e[i]->f), k = fmin(1, 24.0 / fmax(b = 0, 1));
			field_extent(&e[i]->f, &r, &b);
			k = fmin(1, 30.0 / fmax(INK_SIZE + 6, 1)) * 0.9;
			cairo_save(c->cr);
			cairo_rectangle(c->cr, x + 62, ry + 4, w - 62 - 150, 44);
			cairo_clip(c->cr);
			double first = top < 1e8 ? top : 0;
			ink(c, &e[i]->f, x + 62, ry + 10 - first * k, k);
			cairo_restore(c->cr);
		} else if (e[i]->f.value) {
			UiFont tf = outside_font(c, 15);
			tc(c, &tf, e[i]->f.value, x + 62, ry + 26, 0, w - 62 - 150, L->ink);
		}
		if (e[i]->kind == E_JOURNAL && e[i]->head[0]) {
			char k[200], hd[160];
			jr_heading(c->s, e[i], hd, sizeof hd);
			snprintf(k, sizeof k, "note · %s", hd);
			UiFont kf = fam(L->mono, 400, 0, 11.5f);
			tc(c, &kf, k, x + w - 16, ry + 26, 2, 140, L->soft);
		}
		if (i + 1 < rows && c->paint)
			rule(c, x, ry + 51, w);
		hitf(c, x, ry, w, 52, A_JR_GO, 0);
		if (!c->paint)
			v->hit[v->nh - 1].id = e[i]->id;
	}
	hitf(c, x, y, w, h, A_NONE, 0);
}

/* ---- an entry's card (FR-039; board journal.write card, card-confirm) ---- */

static void jr_card(struct ctx *c)
{
	const struct look *L = c->L;
	struct view *v = c->v;
	struct entry *e = store_get(c->s, v->jr_entry);
	const struct jrow *row = NULL;
	for (int i = 0; i < v->njr; i++)
		if (v->jr[i].id == v->jr_entry)
			row = &v->jr[i];
	struct jgeom g = jr_geom(v);
	bool ask = v->jr_ask, ro = e && store_read_only(c->s, e);
	char fact[160], d[40], tm[16];
	if (e) {
		jr_time(e, tm, sizeof tm);
		jr_date(e, d, sizeof d);
		snprintf(fact, sizeof fact, "%s · %s", tm, d);
		if (e->kind == E_JOURNAL && e->head[0]) {
			char hd[160];
			jr_heading(c->s, e, hd, sizeof hd);
			snprintf(fact + strlen(fact), sizeof fact - strlen(fact), " · note on %s", hd);
		}
	} else
		fact[0] = 0;
	bool reading = e && e->f.value && *e->f.value;
	UiFont bf = btn_font(L), qf = fpx(L->h1, 17);
	double CW = v->land ? 420 : 392, qh = ask ? 28 : 0, hgt = 8 + qh + 31 + 60;
	double x = g.tx - 6, y = row ? row->y1 + 4 : v->H / 3;
	if (row && y + hgt > v->H - JR_TOOLS_H * 0 - 8) /* no room below: above its first line */
		y = row->y0 - hgt - 8;
	x = fmax(8, fmin(x, v->W - 8 - CW));
	y = fmax(8, fmin(y, v->H + v->scroll - 8 - hgt));
	v->pop_x = x, v->pop_y = y, v->pop_w = CW, v->pop_h = hgt;
	pop_frame(c, x, y, CW, hgt);
	double yy = y + 8;
	if (ask) {
		tc(c, &qf, "Delete this entry?", x + 12, yy + 14, 0, CW - 24, L->ink);
		yy += qh;
	}
	if (c->paint)
		lk_rule(c->cr, x, yy, CW, 1.5, L->ink, 2);
	UiFont ff = fam(L->mono, 400, 0, 12);
	tc(c, &ff, fact, x + 12, yy + 16, 0, CW - 24, L->ink);
	yy += 31;
	if (c->paint)
		lk_rule(c->cr, x, yy, CW, 1.5, L->ink, 2);
	double bx = x + CW - 12;
	if (ask) {
		bx -= btn_r(c, bx, yy + 10, "Delete entry", 1, A_JR_DEL, 1, v->jr_entry) + 8;
		btn_r(c, bx, yy + 10, "Keep", 0, A_JR_DEL, 0, v->jr_entry);
	} else {
#if PL_JOURNAL_ASK
		if (reading)
			bx -= btn_r(c, bx, yy + 10, "Ask", 1, A_JR_ASK, 0, v->jr_entry) + 8;
#endif
		bx -= btn_r(c, bx, yy + 10, "Type", PL_JOURNAL_ASK ? 0 : 1, A_JR_TYPE, 0, v->jr_entry) + 8;
		if (!ro) { /* Delete entry, left of the others (the board's pj-left) */
			double dw = tw(c, &bf, "Delete entry") + 28;
			double dx = x + 12;
			box(c, dx, yy + 10, dw, 40, L->ui_r, L->edge, L->ink, L->paper);
			tc(c, &bf, "Delete entry", dx + dw / 2, yy + 30, 1, 0, L->ink);
			hit(c, dx, yy + 10, dw, 40, A_JR_DEL, 2, v->jr_entry);
		}
	}
	(void)reading;
	hit(c, x, y, CW, hgt, A_NONE, 0, 0);
	/* a tap outside closes it, the question's default being Keep */
	hit(c, 0, 0, v->W, v->H + v->scroll, A_JR_DEL, 0, v->jr_entry);
}

/* the whole journal screen */
static void journal_run(struct ctx *c)
{
	struct view *v = c->v;
	cairo_t *cr = c->cr;
	if (!c->paint) {
		int mark = 0;
		v->nev = 0; /* no agenda: a card's event is not on this page */
		journal_page(c);
		mark = v->nh;
		if (v->ov == OV_ENTRY) {
			jr_card(c);
			hits_front(v, mark);
		}
		if (v->ov == OV_CARD || v->ov == OV_DELETE || v->ov == OV_SCOPE) { /* an event's card, from a heading or the margin */
			c->fixed = true;
			if (v->ov == OV_SCOPE)
				scope_card(c);
			else
				event_card(c);
			c->fixed = false;
			hits_front(v, mark);
		}
		if (v->ov == OV_MOVE) {
			c->fixed = true;
			sheet_move(c);
			c->fixed = false;
			hits_front(v, mark);
		}
		/* the controls over the page: fixed to the screen, first in line for taps */
		c->fixed = true;
		int m2 = v->nh;
		if (v->jr_ctl) {
			if (v->jr_list)
				jr_list(c);
			jr_tools(c);
			bar(c);
			hitf(c, 0, 0, fmax(0, v->W * 0.34), BAR, A_JR_DATE, 0); /* the date: its picker */
			hitf(c, 0, 0, v->W, v->H, A_JR_HIDE, 0); /* a tap outside them hides them */
		}
		c->fixed = false;
		hits_front(v, m2);
		return;
	}
	cairo_save(cr);
	cairo_translate(cr, 0, -v->scroll);
	journal_page(c);
	if (v->ov == OV_ENTRY)
		jr_card(c);
	cairo_restore(cr);
	if (v->ov == OV_CARD || v->ov == OV_DELETE)
		event_card(c);
	if (v->ov == OV_SCOPE)
		scope_card(c);
	if (v->ov == OV_MOVE)
		sheet_move(c);
	if (v->jr_ctl) {
		c->fixed = true;
		bar(c);
		jr_tools(c);
		if (v->jr_list)
			jr_list(c);
		c->fixed = false;
	}
	if (v->tm)
		tbar(c);
}
