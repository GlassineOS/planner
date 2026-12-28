/* SPDX-License-Identifier: GPL-2.0-or-later
 * The journal screen (spec 003; the boards journal.* in GlassineOS/ui designs/planner, Journal.dc.html):
 * a page of paper per date with the date's entries one after the other, the slot notes set apart above
 * them, the day's events faint in the margin on request, and the controls, the day's list and an entry's
 * card laid over it. Part of view.c (included there: it shares its drawing helpers and its context). */

#define JR_PITCH 40.0   /* a ruled line */
#define JR_TX 76.0      /* where an entry's lines start */
#define JR_TOP (V_BAR + 8.0) /* the page's first row: under the header bar, which is always shown (FR-003) */
#define JR_STRIP 48.0 /* the foot edge a finger tap on shows the tools */
#define JR_TOOLS_H 72.0 /* the tools at the foot (the board's .pj-tools) */
#define JR_MAX 256

static const char *const JIC_CLOCK = "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z M12 7v5l3 2";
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
	/* the margin for the day's events is reserved only while they are shown (FR-012); hidden, the
	 * writing area has the full width */
	double rm = !v->jr_events ? 0 : v->land ? 190 : 168;
	if (v->jr_events && v->W - JR_TX - rm - 6 < 240)
		rm = fmax(60, v->W - JR_TX - 6 - 240);
	struct jgeom g = { JR_TX, v->W - JR_TX - rm - 6, 0, 0 };
	g.mx = g.tx + g.tw + 12;
	g.mw = fmax(0, v->W - g.mx - 10);
	return g;
}

/* the pages (FR-009a): a page is the screen below the header bar. A unit (a line, a slot note, an entry's heading with
 * its first line) that would not fit whole in the page it is on begins the next page, so the fold cuts none. Called by the
 * layout in order, each unit once; the pages begin at page coordinates, nothing is moved. */
static void jr_brk(struct ctx *c, double y, double h)
{
	struct view *v = c->v;
	if (c->paint || v->jr_npg < 1)
		return;
	double cur = v->jr_pg[v->jr_npg - 1], ph = v->H - V_BAR;
	if (y > cur + 0.5 && y + h > cur + ph + 0.5 && v->jr_npg < V_JPAGES)
		v->jr_pg[v->jr_npg++] = y;
}

/* the page of page-coordinate y */
static int jr_page_of(const struct view *v, double y)
{
	int p = 0;
	for (int i = 1; i < v->jr_npg; i++)
		if (y >= v->jr_pg[i] - 0.5)
			p = i;
	return p;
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
	snprintf(o, n, "%s", !strcmp(slot, "notes") ? _("Notes") : slot_word(slot));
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
	double w1 = tw(c, &lf, _("Note on"));
	tc(c, &lf, _("Note on"), ev ? lx : hx + 2, y + 24, 0, 0, L->soft);
	double tx0 = (ev ? lx : hx + 2) + w1 + 10, endx = g->tx + g->tw - 4;
	UiFont mf = fam(L->mono, 400, 0, 11.5f);
	char when[40] = "";
	if (ev && !ev->allday)
		snprintf(when, sizeof when, "%02d:%02d–%02d:%02d", (ev->start / 60) % 24, ev->start % 60, (ev->end / 60) % 24, ev->end % 60);
	else if (ev)
		snprintf(when, sizeof when, "%s", _("all day"));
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
	double unit0 = y; /* where the heading, or else the first line, begins (the rule above stays on the page before) */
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
	jr_brk(c, unit0, y + JR_PITCH - unit0); /* the heading with the first line; then each further line, and the open one */
	for (int i = 1; i <= lines; i++)
		jr_brk(c, y + i * JR_PITCH, JR_PITCH);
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
		jr_brk(c, y, fh);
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
		tc(c, &L->tag, _("slot"), g->tx + 6 + nw + 10, y + 17, 0, 0, L->soft);
		UiFont mf = fam(L->mono, 400, 0, 11);
		double lw = tw(c, &mf, _("changed in the day view"));
		icon(c, JIC_LOCK, g->tx - 6 + fw - 12 - lw - 8 - 7, y + 17, 14, L->soft);
		tc(c, &mf, _("changed in the day view"), g->tx - 6 + fw - 12 - lw, y + 17, 0, 0, L->soft);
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
	double y = c->v->jr_pg[c->v->jr_page] + 12; /* the top of the page shown, under the header bar */
	cairo_t *cr = c->cr;
	for (int i = 0; i < n; i++) {
		double ey = y + 4 + i * 72;
		char t[16];
		if (e[i]->allday)
			snprintf(t, sizeof t, "%s", C_("short", "all day"));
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
	} else {
		v->njr = 0;
		v->jr_pg[0] = V_BAR, v->jr_npg = 1; /* the pages begin again with this layout */
	}
	int day = v->per.start;
	struct entry *ent[JR_MAX];
	int n = jr_day(s, day, ent, JR_MAX);
	double y = JR_TOP;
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
	if (fev) { /* the note asked for is made once the event has more notes than it had: its own heading stands above it */
		struct entry *l[128];
		if (jr_notes(s, fev, l, 128) > v->jr_for_n)
			fev = NULL;
	}
	if (fev && fev->per.start == day) { /* the next entry written is a note of this event (FR-014) */
		char hd[160];
		snprintf(hd, sizeof hd, "%s", fev->f.value ? fev->f.value : "");
		ny = jr_head(c, &g, fev, hd, ny);
	}
	v->jr_new_y = ny;
	jr_brk(c, ny, 2 * JR_PITCH); /* the open paper is two lines at least on its page */
	double pend = v->jr_pg[v->jr_npg - 1] + (v->H - V_BAR); /* the ruling runs to the end of the last page */
	double nh = fmax(JR_PITCH * 3, pend - ny);
	for (double yy = ny; yy + JR_PITCH <= pend + 0.5; yy += JR_PITCH)
		jr_rule(c, JR_TX, yy, g.tw);
	char where[32];
	snprintf(where, sizeof where, "journal%d", n);
	new_field(c, E_JOURNAL, v->per, NULL, fev && fev->per.start == day ? (int)fev->id : 0, where, g.tx, ny, g.tw, nh, JR_PITCH, JR_PITCH - 6);
	if (!c->paint) {
		int open_pg = jr_page_of(v, ny);
		if (v->jr_to_new) /* "Add note": the page with the open row */
			v->jr_page = open_pg, v->jr_to_new = false;
		else if (v->jr_to) { /* a note named in an event's card: the page with its rows */
			v->jr_page = jr_page_of(v, view_jr_scroll_to(v, v->jr_to));
			v->jr_to = 0;
		} else if (v->jr_open_pg >= 0 && open_pg > v->jr_open_pg) /* the paper gained a row on a later page: that page (FR-009a) */
			v->jr_page = open_pg;
		v->jr_open_pg = open_pg;
		if (v->jr_page >= v->jr_npg)
			v->jr_page = v->jr_npg - 1;
		if (v->jr_page < 0)
			v->jr_page = 0;
		if (!v->tm) /* typing: the keyboard moves the page by rows (view_scroll_to) as it does in the other views */
			v->scroll = v->jr_pg[v->jr_page] - V_BAR;
	}
	if (c->paint && v->jr_page + 1 < v->jr_npg) { /* what is of the next page is not shown at this one's foot */
		double top = v->jr_pg[v->jr_page + 1];
		cairo_rectangle(c->cr, 0, top, v->W, v->H + v->scroll - top + JR_PITCH);
		lk_fill(c->cr, L->paper);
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
	double lw = tw(c, &bf, _("Lined")) + 24, bw = tw(c, &bf, _("Blank")) + 24;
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
	tc(c, &bf, _("Lined"), x + lw / 2, cy, 1, 0, c->s->jr_blank ? L->ink : L->paper);
	tc(c, &bf, _("Blank"), x + lw + bw / 2, cy, 1, 0, c->s->jr_blank ? L->paper : L->ink);
	hitf(c, x, cy - 24, lw, 48, A_JR_PAPER, 0);
	hitf(c, x + lw, cy - 24, bw, 48, A_JR_PAPER, 1);
	x += lw + bw + 8;
	/* New entry */
	double nw = tw(c, &bf, _("New entry")) + 24 + 28;
	box(c, x, cy - 24, nw, 48, L->ui_r, L->edge, L->ink, L->paper);
	icon(c, JIC_PLUS, x + 12 + 10, cy, 20, L->ink);
	tc(c, &bf, _("New entry"), x + 12 + 28, cy, 0, 0, L->ink);
	hitf(c, x, cy - 24, nw, 48, A_JR_NEW, 0);
	x += nw + 8;
	/* Events in the margin */
	double ew = tw(c, &bf, _("Events")) + 24 + 28 + 48;
	box(c, x, cy - 24, ew, 48, L->ui_r, L->edge, L->ink, L->paper);
	icon(c, JIC_MARGIN, x + 12 + 10, cy, 20, L->ink);
	tc(c, &bf, _("Events"), x + 12 + 28, cy, 0, 0, L->ink);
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
	v->jr_bot = y;
	tc(c, &L->tag, _("The day’s entries"), x + 16, y + 24, 0, w - 80, L->soft);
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
			snprintf(k, sizeof k, _("note · %s"), hd);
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

/* ---- an entry's card (FR-039; boards journal.write card, card-confirm; journal.ask card, card-note, time, date) ---- */

#define JR_CARD_H 140.0    /* the card: the time and the date, then the actions, each a 48 px button */
#define JR_CONFIRM_H 137.0 /* the card that asks before Delete entry */
#define JR_TIME_H 252.0    /* the time picker beside the card */
#define JR_BTN 48.0

/* a button of the card's first row: its icon and text; live: a tap opens a picker (the one open is filled). Returns its width */
static double jr_chip(struct ctx *c, double x, double y, const char *ic, const char *label, bool open, int arg, uint32_t id)
{
	const struct look *L = c->L;
	UiFont bf = btn_font(L); /* the board's .pj-chip: White's button as it is, the others' in plain mono 600 16 px */
	if (L->caps)
		bf.family = L->mono, bf.weight = 600, bf.px = 16, bf.italic = 0, bf.smallcaps = 0, bf.ls = 0, bf.tcase = UI_CASE_LOWER;
	double w = 14 + 20 + 8 + tw(c, &bf, label) + 16;
	box(c, x, y, w, JR_BTN, L->ui_r, open ? 0 : L->edge, L->ink, open ? L->ink : L->paper);
	icon(c, ic, x + 14 + 10, y + JR_BTN / 2, 20, open ? L->paper : L->ink);
	tc(c, &bf, label, x + 14 + 20 + 8, y + JR_BTN / 2, 0, 0, open ? L->paper : L->ink);
	hit(c, x, y, w, JR_BTN, A_JR_WHEN, arg, id);
	return w;
}

/* where the card lies: under the entry's last line, above its first where there is no room below (the time picker
 * and the date's month take the same place) */
static void jr_card_pos(struct view *v, const struct jgeom *g, const struct jrow *row, double CW, double hgt, double *px, double *py)
{
	double x = g->tx - 6, top = v->scroll + V_BAR + POP_M, bot = v->H + v->scroll - POP_M;
	*px = fmax(8, fmin(x, v->W - 8 - CW));
	*py = row ? view_pop_y(top, bot, row->y0 - 4, row->y1, hgt, 4, false) : view_pop_clamp(top, bot, v->H / 3, hgt);
}

/* the time picker (board journal.ask time; the event page's − and + steppers, at touch size): the hour by 1, the minute by 5,
 * round the clock; what Set would do is said under them. Beside the card: below it, above it where there is no room, and
 * at the card's right in a landscape screen */
static void jr_time_pick(struct ctx *c, const struct entry *e, double cx, double cy, double CW, double chgt)
{
	const struct look *L = c->L;
	struct view *v = c->v;
	double x = cx, y = cy + chgt + 8;
	if (v->land && cx + CW + 14 + CW <= v->W - 8)
		x = cx + CW + 14, y = cy;
	else if (y + JR_TIME_H > v->H + v->scroll - 8)
		y = cy - JR_TIME_H - 8;
	y = view_pop_clamp(v->scroll + V_BAR + POP_M, v->H + v->scroll - POP_M, y, JR_TIME_H);
	v->pk_x = x, v->pk_y = y, v->pk_w = CW, v->pk_h = JR_TIME_H;
	pop_frame(c, x, y, CW, JR_TIME_H);
	UiFont qf = fpx(L->h1, 17), vf = fam(L->mono, 600, 0, 24);
	UiFont lf = L->voice == V_WHITE ? fam(L->mono, 400, 0, 12) : fam(L->text, 400, 1, 15); /* as the event page's from and to */
	tc(c, &qf, _("Begun at"), x + 8, y + 18, 0, CW - 16, L->ink);
	static const char *const LBL[2] = { N_("hour"), N_("min") };
	double bx0 = x + (CW - 210) / 2;
	for (int r = 0; r < 2; r++) {
		double by = y + 36 + r * 58, bx = bx0;
		tc(c, &lf, tr(LBL[r]), bx + 34, by + JR_BTN / 2, 2, 0, L->ink);
		bx += 34 + 8;
		step_btn(c, "−", bx, by, 56, JR_BTN, A_JR_STEP, r * 2, e->id);
		char vs[8];
		snprintf(vs, sizeof vs, "%02d", r ? v->jr_min % 60 : v->jr_min / 60);
		tc(c, &vf, vs, bx + 56 + 8 + 20, by + JR_BTN / 2, 1, 0, L->ink);
		step_btn(c, "+", bx + 56 + 8 + 40 + 8, by, 56, JR_BTN, A_JR_STEP, r * 2 + 1, e->id);
	}
	char fact[120], d[40];
	jr_date(e, d, sizeof d);
	snprintf(fact, sizeof fact, _("Set moves the entry to %02d:%02d · %s"), v->jr_min / 60, v->jr_min % 60, d);
	UiFont ff = fam(L->mono, 400, 0, 12);
	tc(c, &ff, fact, x + 12, y + 166, 0, CW - 24, L->ink);
	if (c->paint)
		lk_rule(c->cr, x, y + 181, CW, 1.5, L->ink, 2);
	btn_rh(c, x + CW - 12, y + 192, JR_BTN, _("Set"), 1, A_JR_SETTIME, 0, e->id);
	UiFont bf = btn_font(L);
	double w = tw(c, &bf, _("Cancel")) + 28;
	box(c, x + 12, y + 192, w, JR_BTN, L->ui_r, L->edge, L->ink, L->paper);
	tc(c, &bf, _("Cancel"), x + 12 + w / 2, y + 192 + JR_BTN / 2, 1, 0, L->ink);
	hit(c, x + 12, y + 192, w, JR_BTN, A_JR_WHEN, 0, e->id);
	hit(c, x, y, CW, JR_TIME_H, A_NONE, 0, 0);
}

/* the date's month (board journal.ask date; the move sheet's days and arrows), in the card's place, below the entry */
static void jr_date_pick(struct ctx *c, const struct entry *e, double cx, double cy, double CW, int rows)
{
	const struct look *L = c->L;
	struct view *v = c->v;
	double hgt = 216 + rows * 46;
	cy = view_pop_clamp(v->scroll + V_BAR + POP_M, v->H + v->scroll - POP_M, cy, hgt);
	v->pk_x = cx, v->pk_y = cy, v->pk_w = CW, v->pk_h = hgt;
	v->pop_x = cx, v->pop_y = cy, v->pop_w = CW, v->pop_h = hgt;
	pop_frame(c, cx, cy, CW, hgt);
	UiFont qf = fpx(L->h1, 17);
	tc(c, &qf, _("Move to another day"), cx + 8, cy + 18, 0, CW - 16, L->ink);
	int yr, m, d;
	day_to_ymd(v->move_at, &yr, &m, &d);
	char name[48];
	day_text(name, sizeof name, _("%B %Y"), v->move_at);
	struct mgrid mg = { .hx = cx + 26, .hw = CW - 52, .hy = cy + 34, .bh = JR_BTN, .gx = cx + 14, .gw = CW - 28, .gy = cy + 88, .rh = 46,
			    .ringh = 44, .ringdy = 1, .ry = 25, .ty = 23, .nav = A_MOVE_NAV, .day = A_JR_DAY };
	move_head(c, &mg, name);
	move_days(c, &mg, yr, m, e->per.start);
	double yy = cy + 113 + rows * 46;
	char fact[120];
	snprintf(fact, sizeof fact, _("a tap on a day moves the entry there · %02d:%02d"), jr_minute(e) / 60, jr_minute(e) % 60);
	UiFont ff = fam(L->mono, 400, 0, 12);
	tc(c, &ff, fact, cx + 12, yy + 16, 0, CW - 24, L->ink);
	if (c->paint)
		lk_rule(c->cr, cx, yy + 31, CW, 1.5, L->ink, 2);
	UiFont bf = btn_font(L);
	double w = tw(c, &bf, _("Cancel")) + 28;
	box(c, cx + 12, yy + 42, w, JR_BTN, L->ui_r, L->edge, L->ink, L->paper);
	tc(c, &bf, _("Cancel"), cx + 12 + w / 2, yy + 42 + JR_BTN / 2, 1, 0, L->ink);
	hit(c, cx + 12, yy + 42, w, JR_BTN, A_JR_WHEN, 0, e->id);
	hit(c, cx, cy, CW, hgt, A_NONE, 0, 0);
}

/* the row card (FR-039b; board journal.row): under the tapped row, or above it where there is no room */
static void jr_row_card(struct ctx *c)
{
	const struct look *L = c->L;
	struct view *v = c->v;
	double CW = v->land ? 420 : 392, hgt = 108, x = JR_TX - 6;
	double y = view_pop_y(v->scroll + V_BAR + POP_M, v->H + v->scroll - POP_M, v->jr_row_y, v->jr_row_y + JR_PITCH, hgt, 4, false);
	v->pk_w = 0;
	v->pop_x = x, v->pop_y = y, v->pop_w = CW, v->pop_h = hgt;
	pop_frame(c, x, y, CW, hgt);
	UiFont ff = fam(L->mono, 400, 0, 12);
	tc(c, &ff, _("Empty row · write with the pen, or type"), x + 12, y + 8 + 16, 0, CW - 24, L->ink);
	if (c->paint)
		lk_rule(c->cr, x, y + 39, CW, 1.5, L->ink, 2);
	btn_rh(c, x + CW - 12, y + 50, JR_BTN, _("Edit"), 1, A_JR_TYPE, 0, 0);
	hit(c, x, y, CW, hgt, A_NONE, 0, 0);
	hit(c, 0, 0, v->W, v->H + v->scroll, A_JR_WHEN, 0, 0); /* a tap outside closes it */
}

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
	if (!e) { /* a tap on empty paper (FR-039b): the row card, Edit the one thing on it */
		jr_row_card(c);
		return;
	}
	bool ask = v->jr_ask, ro = e && store_read_only(c->s, e), note = e && jr_day_fixed(e);
	double CW = v->land ? 420 : 392;
	v->pk_w = 0;
	if (e && !ask && v->jr_pick == 2) { /* the date: its month takes the card's place, below the entry */
		double x, y;
		int yr, m, d;
		day_to_ymd(v->move_at, &yr, &m, &d);
		int rows = (day_weekday(day_from_ymd(yr, m, 1)) + days_in_month(yr, m) + 6) / 7;
		jr_card_pos(v, &g, row, CW, 0, &x, &y); /* below the entry (the month is too tall to go above it): the page's foot at most */
		jr_date_pick(c, e, x, y, CW, rows);
		hit(c, 0, 0, v->W, v->H + v->scroll, A_JR_WHEN, 0, v->jr_entry); /* a tap outside leaves the entry as it was */
		return;
	}
	char fact[240], d[40], tm[16];
	if (e) {
		jr_time(e, tm, sizeof tm);
		jr_date(e, d, sizeof d);
		snprintf(fact, sizeof fact, "%s · %s", tm, d);
		if (e->kind == E_JOURNAL && e->head[0]) {
			char hd[160];
			jr_heading(c->s, e, hd, sizeof hd);
			snprintf(fact + strlen(fact), sizeof fact - strlen(fact), _(" · note on %s"), hd);
		}
	} else
		fact[0] = 0;
	bool reading = e && e->f.value && *e->f.value;
	UiFont bf = btn_font(L), qf = fpx(L->h1, 17);
	double qh = ask ? 28 : 0, hgt = ask ? JR_CONFIRM_H : JR_CARD_H;
	double x, y;
	jr_card_pos(v, &g, row, CW, hgt, &x, &y);
	v->pop_x = x, v->pop_y = y, v->pop_w = CW, v->pop_h = hgt;
	pop_frame(c, x, y, CW, hgt);
	double yy = y + 8;
	if (ask) {
		tc(c, &qf, _("Delete this entry?"), x + 12, yy + 14, 0, CW - 24, L->ink);
		yy += qh;
		if (c->paint)
			lk_rule(c->cr, x, yy, CW, 1.5, L->ink, 2);
		UiFont ff = fam(L->mono, 400, 0, 12);
		tc(c, &ff, fact, x + 12, yy + 16, 0, CW - 24, L->ink);
		yy += 31;
	} else if (!ro && e) { /* the time and the date, each a button (FR-039a); a note's date is its event's: no button */
		double cx = x + 12, cy = y + 15;
		tm[0] = 0;
		jr_time(e, tm, sizeof tm);
		cx += jr_chip(c, cx, cy, JIC_CLOCK, tm, v->jr_pick == 1, 1, e->id) + 8;
		if (!note) {
			jr_date(e, d, sizeof d);
			jr_chip(c, cx, cy, JIC_CAL, d, false, 2, e->id);
		} else {
			char rest[160];
			snprintf(rest, sizeof rest, "%s", fact + strlen(tm) + 3);
			UiFont ff = fam(L->mono, 400, 0, 14);
			tc(c, &ff, rest, cx, cy + JR_BTN / 2, 0, x + CW - 12 - cx, L->soft);
		}
		yy = y + 70;
	} else {
		UiFont ff = fam(L->mono, 400, 0, 12);
		tc(c, &ff, fact, x + 12, yy + 16, 0, CW - 24, L->ink);
		yy += 31;
	}
	if (c->paint)
		lk_rule(c->cr, x, yy, CW, 1.5, L->ink, 2);
	double by = ask ? yy + 10 : yy + 11, bx = x + CW - 12;
	if (ask) {
		bx -= btn_rh(c, bx, by, JR_BTN, _("Delete entry"), 1, A_JR_DEL, 1, v->jr_entry) + 8;
		btn_rh(c, bx, by, JR_BTN, _("Keep"), 0, A_JR_DEL, 0, v->jr_entry);
	} else {
		if (reading) /* an entry with no reading has no Ask (FR-039) */
			bx -= btn_rh(c, bx, by, JR_BTN, _("Ask"), 1, A_JR_ASK, 0, v->jr_entry) + 8;
		bx -= btn_rh(c, bx, by, JR_BTN, _("Edit"), reading ? 0 : 1, A_JR_TYPE, 0, v->jr_entry) + 8;
		if (!ro) { /* Delete entry, left of the others (the board's pj-left) */
			double dw = tw(c, &bf, C_("card", "Delete entry")) + 28;
			double dx = x + 12;
			box(c, dx, by, dw, JR_BTN, L->ui_r, L->edge, L->ink, L->paper);
			tc(c, &bf, C_("card", "Delete entry"), dx + dw / 2, by + JR_BTN / 2, 1, 0, L->ink);
			hit(c, dx, by, dw, JR_BTN, A_JR_DEL, 2, v->jr_entry);
		}
	}
	hit(c, x, y, CW, hgt, A_NONE, 0, 0);
	if (e && v->jr_pick == 1) /* the time picker, beside the card; its own targets are first in line */
		jr_time_pick(c, e, x, y, CW, hgt);
	/* a tap outside closes it, the question's default being Keep; an open picker's: the entry as it was */
	hit(c, 0, 0, v->W, v->H + v->scroll, v->jr_pick ? A_JR_WHEN : A_JR_DEL, 0, v->jr_entry);
}


/* ---- the paper's reply (FR-041 to FR-043; boards journal.ask, .pj-sticky): a sticky note laid on the page at
 * the right, just below the asked entry, typed, never ink, with no title and no close mark ---- */

#define NT_PAD_X 16.0
#define NT_TOP 12.0
#define NT_BOT 10.0
#define NT_LEAD 30.0
#define NT_FOOT 33.0
#define NT_MORE 33.0   /* the More row, its dotted line with it */
#define NT_MIN_H 118.0 /* lead, More and foot: what is left when nothing fits */
#define NT_MIN_ROOM 150.0

struct nlay {
	double x, y, w, h, cw, room, content;
	int vis;
	bool more;
	int lines[ASK_MAX];
	double rowh[ASK_MAX];
	int mn, sn;     /* lines of the message and its small print */
	double msgh;
};

static ui_col mix(ui_col a, ui_col b, double pa)
{
	ui_col o = 0xff000000u;
	for (int s = 0; s <= 16; s += 8)
		o |= (ui_col)lround(((a >> s & 255) * pa + (b >> s & 255) * (1 - pa))) << s;
	return o;
}

static void jr_day_text(int day, char *o, size_t n)
{
	day_text(o, n, _("%a %-d %b"), day);
}

static const char *note_small(const struct view *v, const struct ask_note *n, char *buf, size_t bn)
{
	if (n->how == AH_MISSING)
		return _("Without it the paper can’t look by meaning.");
	if (n->how == AH_FAILED)
		return _("Ask again in a moment; the planner goes on as before.");
	if (n->how == AH_EMPTY) {
		static const char *const S[4] = {
			N_("The planner hands its entries over once a day; something written today may be found tomorrow."),
			N_("The planner hands its entries over when it is idle or charging; something written today may be found later."),
			N_("The planner hands its entries over every hour; something written just now may be found within the hour."),
			N_("The planner hands its entries over when you ask; they were just handed over, and are being read.")
		};
		return tr(S[n->index_mode < 0 || n->index_mode > 3 ? 0 : n->index_mode]);
	}
	if (n->foot_day) {
		char d[48];
		jr_day_text(n->foot_day, d, sizeof d);
		snprintf(buf, bn, _("Something written since %s may not be in the index yet."), d);
	} else
		snprintf(buf, bn, "%s", _("Something written just now may not be in the index yet."));
	return buf;
}

static const char *note_msg(const struct ask_note *n)
{
	return n->how == AH_MISSING  ? _("The search service isn’t there.")
	       : n->how == AH_FAILED ? _("The search service didn’t answer.")
	       : n->how == AH_EMPTY  ? _("Nothing is in the index yet.")
				     : _("Nothing related found.");
}

/* where the note lies and what it shows of its contents. In the layout pass the page may move for room
 * (the asked entry is never covered): what the scroll was is kept and put back when the note goes */
static void note_lay(struct ctx *c, struct nlay *g)
{
	struct view *v = c->v;
	const struct look *L = c->L;
	struct ask_note *n = &v->note;
	memset(g, 0, sizeof *g);
	g->w = round((v->land ? 0.5 : 0.66) * v->W);
	g->x = v->W - 10 - g->w;
	g->cw = g->w - 2 * NT_PAD_X;
	const struct jrow *row = NULL;
	for (int i = 0; i < v->njr; i++)
		if (v->jr[i].id == n->asked)
			row = &v->jr[i];
	for (int pass = 0; pass < 2; pass++) {
		g->y = fmax(v->scroll + V_BAR + POP_M, (row ? row->y1 : v->H / 3.0) + 6); /* never under the bar */
		g->room = (v->H + v->scroll) - g->y - 14; /* the page area below the asked entry (H is the page, the status bar not in it) */
		double want = fmax(NT_MIN_ROOM, 0.8 * (v->H - V_BAR)); /* room for the results the note holds, as far as the screen allows */
		if (!row || g->room >= want || c->paint || pass)
			break;
		/* the asked entry is never covered: the page moves up for the note, and goes back with it */
		double was = v->scroll, to = v->scroll + (want - g->room); /* plain paper past the ruling when the page ends */
		if (to != was) {
			v->scroll = to;
			if (n->scroll0 < 0)
				n->scroll0 = was;
		}
	}
	UiFont tf = typed_font(L, 16), mf = typed_font(L, 17), sf = typed_font(L, 14);
	if (n->how == AH_RESULTS) {
		int all = ask_note_shown(n);
		bool paged = n->shown <= ASK_PAGE, more = ask_note_more(n);
		double used = NT_TOP + NT_BOT + NT_LEAD + (n->foot_day ? NT_FOOT : 0);
		int vis = 0;
		for (int i = 0; i < all; i++) {
			struct tline tl[8];
			int k = wrap(c, &tf, n->row[i].text, g->cw, tl, 8);
			g->lines[i] = k > 2 ? 2 : k;
			g->rowh[i] = 6 + 18 + 3 + 21 * g->lines[i] + 6 + (i ? 1 : 0);
			if (paged && i > 0 && used + g->rowh[i] + ((i + 1 < all || more) ? NT_MORE : 0) > g->room)
				break; /* as many as fit, then More (FR-041) */
			used += g->rowh[i];
			vis++;
		}
		if (!paged)
			vis = all;
		g->vis = vis;
		g->more = vis < all || more;
		double rows = 0;
		for (int i = 0; i < vis; i++)
			rows += g->rowh[i];
		g->content = NT_TOP + NT_LEAD + rows + (g->more ? NT_MORE : 0) + (n->foot_day ? NT_FOOT : 0) + NT_BOT;
	} else {
		char sb[160];
		const char *small = note_small(v, n, sb, sizeof sb), *msg = note_msg(n);
		struct tline tl[8];
		g->mn = wrap(c, &mf, msg, g->cw, tl, 8);
		g->sn = wrap(c, &sf, small, g->cw, tl, 8);
		g->msgh = 4 + 24 * g->mn + 4 + 20 * g->sn + 6;
		g->content = NT_TOP + g->msgh + 60 + (n->how == AH_NOTHING && n->foot_day ? NT_FOOT : 0) + NT_BOT;
	}
	/* the first result is always shown: the note is as tall as that takes, even when the room is short */
	double floor_h = NT_MIN_H;
	if (n->how == AH_RESULTS && g->vis > 0)
		floor_h = fmax(floor_h, NT_TOP + NT_LEAD + g->rowh[0] + NT_MORE + (n->foot_day ? NT_FOOT : 0) + NT_BOT);
	g->h = fmin(g->content, fmax(g->room, floor_h));
	v->note_vis = g->vis;
	v->note_max = fmax(0, g->content - g->h);
	if (n->scroll > v->note_max)
		n->scroll = v->note_max;
	if (n->scroll < 0)
		n->scroll = 0;
}

static void note_shape(cairo_t *cr, double x, double y, double w, double h)
{
	double r = 2, bl = 14;
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
	cairo_arc(cr, x + bl, y + h - bl, bl, M_PI / 2, M_PI);
	cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
	cairo_close_path(cr);
}

static void note_foot(struct ctx *c, const struct nlay *g, double y)
{
	const struct ask_note *n = &c->v->note;
	if (!n->foot_day)
		return;
	const struct look *L = c->L;
	char d[48], t[64];
	jr_day_text(n->foot_day, d, sizeof d);
	snprintf(t, sizeof t, _("index up to %s"), d);
	if (c->paint)
		lk_rule(c->cr, g->x + NT_PAD_X, y + 4, g->cw, 1, L->soft, 1);
	UiFont ff = typed_font(L, 13);
	ff.italic = 1;
	tc(c, &ff, t, g->x + g->w - NT_PAD_X, y + 4 + 1 + 8 + 10, 2, g->cw, L->soft);
}

/* the note: laid out (its targets) or painted */
static void ask_note_run(struct ctx *c)
{
	struct view *v = c->v;
	struct ask_note *n = &v->note;
	const struct look *L = c->L;
	if (v->ov != OV_ASK || n->how == AH_NONE || n->how == AH_WAIT)
		return;
	struct nlay g;
	note_lay(c, &g);
	n->x = g.x, n->y = g.y, n->w = g.w, n->h = g.h;
	v->pop_x = g.x, v->pop_y = g.y, v->pop_w = g.w, v->pop_h = g.h;
	cairo_t *cr = c->cr;
	if (c->paint) {
		ui_col bg = mix(L->shade, L->paper, 0.28), rim = L->voice == V_STATIONERY ? L->ink : L->soft;
		ui_col off = L->voice == V_STATIONERY ? L->shade : mix(L->shade, L->paper, 0.7);
		note_shape(cr, g.x + 3, g.y + 4, g.w, g.h);
		lk_fill(cr, off);
		note_shape(cr, g.x - 1, g.y - 1, g.w + 2, g.h + 2);
		lk_fill(cr, rim);
		note_shape(cr, g.x, g.y, g.w, g.h);
		lk_fill(cr, bg);
		cairo_save(cr);
		note_shape(cr, g.x, g.y, g.w, g.h);
		cairo_clip(cr);
		/* the tape: only what is inside the note shows */
		cairo_rectangle(cr, g.x + g.w / 2 - 43, g.y - 6, 86, 16);
		lk_fill(cr, mix(mix(L->shade, L->paper, 0.55), bg, 0.9));
	} else
		hit(c, g.x, g.y, g.w, g.h, A_NONE, 0, 0); /* a tap on it is a tap on the note: the ink under it can't be changed by mistake */
	double sc = n->scroll, y = g.y + NT_TOP - sc, x = g.x + NT_PAD_X, rx = g.x + g.w - NT_PAD_X;
	UiFont tf = typed_font(L, 16), lf = typed_font(L, 15), mon = fam(L->mono, 500, 0, 11.5f);
	lf.italic = 1;
	if (c->paint) {
		cairo_rectangle(cr, g.x, g.y, g.w, g.h);
		cairo_clip(cr);
	}
	if (n->how == AH_RESULTS) {
		char lead[60];
		snprintf(lead, sizeof lead, "%s", n->n == 1 ? _("One thing is related:") : _("Related, closest first:"));
		tc(c, &lf, lead, x, y + 12, 0, g.cw, L->soft);
		y += NT_LEAD;
		for (int i = 0; i < g.vis; i++) {
			const struct ask_row *r = &n->row[i];
			double top = y;
			if (i && c->paint)
				lk_rule(cr, x, y, g.cw, 1, L->soft, 1);
			y += i ? 1 : 0;
			char dt[48], m[96];
			jr_day_text(r->day, dt, sizeof dt);
			snprintf(m, sizeof m, "%s · %s", r->kind, dt);
			tc(c, &mon, m, x, y + 6 + 9, 0, g.cw, L->soft);
			struct tline tl[8];
			wrap(c, &tf, r->text, g.cw, tl, 8);
			for (int k = 0; k < g.lines[i]; k++) {
				char ln[ASK_TEXT + 4];
				int len = tl[k].n;
				bool cut = k == 1 && g.lines[i] == 2 && tl[k].s + tl[k].n < (int)strlen(r->text) - 1;
				snprintf(ln, sizeof ln, "%.*s%s", len, r->text + tl[k].s, cut ? "…" : "");
				double ly = y + 6 + 18 + 3 + 21 * k + 10.5;
				double lw = tc(c, &tf, ln, x, ly, 0, g.cw, L->ink);
				if (r->done && c->paint) {
					cairo_set_line_width(cr, 1.5);
					cairo_move_to(cr, x, ly);
					cairo_line_to(cr, x + fmin(lw, g.cw), ly);
					col(cr, L->ink);
					cairo_stroke(cr);
				}
			}
			y += g.rowh[i] - (i ? 1 : 0);
			if (!c->paint) { /* its target: where it shows */
				double hy0 = fmax(top, g.y), hy1 = fmin(top + g.rowh[i], g.y + g.h);
				if (hy1 > hy0)
					hit(c, g.x, hy0, g.w, hy1 - hy0, A_ASK_RES, 0, r->id);
			}
		}
		if (g.more) {
			if (c->paint)
				lk_rule(cr, x, y, g.cw, 1, L->soft, 1);
			UiFont gf = typed_font(L, 15);
			gf.weight = 500;
			double mw = tw(c, &gf, _("More"));
			tc(c, &gf, _("More"), rx - 24, y + 17, 2, 0, L->ink);
			(void)mw;
			icon(c, IC_CHEV_R, rx - 9, y + 17, 18, L->ink);
			if (!c->paint) {
				double hy0 = fmax(y, g.y), hy1 = fmin(y + NT_MORE, g.y + g.h);
				if (hy1 > hy0)
					hit(c, g.x, hy0, g.w, hy1 - hy0, A_ASK_MORE, 0, 0);
			}
			y += NT_MORE;
		}
	} else {
		char sb[160];
		const char *small = note_small(v, n, sb, sizeof sb), *msg = note_msg(n);
		UiFont mf = typed_font(L, 17), sf = typed_font(L, 14);
		struct tline tl[8];
		int k = wrap(c, &mf, msg, g.cw, tl, 8);
		y += 4;
		for (int i = 0; i < k; i++) {
			char ln[200];
			snprintf(ln, sizeof ln, "%.*s", tl[i].n, msg + tl[i].s);
			tc(c, &mf, ln, x, y + 12, 0, g.cw, L->ink);
			y += 24;
		}
		y += 4;
		k = wrap(c, &sf, small, g.cw, tl, 8);
		for (int i = 0; i < k; i++) {
			char ln[240];
			snprintf(ln, sizeof ln, "%.*s", tl[i].n, small + tl[i].s);
			tc(c, &sf, ln, x, y + 10, 0, g.cw, L->soft);
			y += 20;
		}
		y += 6;
		/* "Search the words": the planner's own search over the same words (FR-048) */
		UiFont bf = btn_font(L);
		double bw = 18 + 8 + tw(c, &bf, _("Search the words")) + 28, bx = rx - bw, by = y + 8;
		box(c, bx, by, bw, 48, L->ui_r, L->edge, L->ink, L->paper);
		icon(c, IC_SEARCH, bx + 14 + 9, by + 24, 18, L->ink);
		tc(c, &bf, _("Search the words"), bx + 14 + 18 + 8, by + 24, 0, 0, L->ink);
		if (!c->paint) {
			double hy0 = fmax(by, g.y), hy1 = fmin(by + 48, g.y + g.h);
			if (hy1 > hy0)
				hit(c, bx, hy0, bw, hy1 - hy0, A_ASK_WORDS, 0, 0);
		}
		y += 60;
	}
	if (n->how == AH_RESULTS || (n->how == AH_NOTHING))
		note_foot(c, &g, y);
	if (c->paint)
		cairo_restore(cr);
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
		if (v->jr_page + 1 < v->jr_npg) { /* the foot of this page where the next begins: nothing of it answers */
			int m0 = v->nh;
			hit(c, 0, v->jr_pg[v->jr_page + 1], v->W, v->H + v->scroll - v->jr_pg[v->jr_page + 1] + JR_PITCH, A_NONE, 0, 0);
			hits_front(v, m0);
		}
		mark = v->nh;
		if (v->ov == OV_ENTRY) {
			jr_card(c);
			hits_front(v, mark);
		}
		if (v->ov == OV_ASK) { /* the reply note: its own targets first, then a tap anywhere else only takes it away */
			ask_note_run(c);
			if (v->note.how != AH_NONE)
				hit(c, 0, 0, v->W, v->H + v->scroll, A_ASK_OUT, 0, 0);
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
		if (v->tm) { /* text mode: the bar above the keyboard (Done, Neaten, Autograph) is first in line */
			int m3 = v->nh;
			c->fixed = true;
			tbar(c);
			c->fixed = false;
			hits_front(v, m3);
		}
		/* the header bar (always) and the tools (on a tap at the foot) over the page: fixed to the screen, first in line for taps */
		c->fixed = true;
		int m2 = v->nh;
		v->jr_top = v->jr_bot = 0;
		if (v->jr_ctl) {
			v->jr_top = V_BAR, v->jr_bot = v->H - JR_TOOLS_H;
			if (v->jr_list)
				jr_list(c);
			jr_tools(c);
		} else if (v->ov == OV_NONE && !v->tm) /* a finger tap on the foot edge shows the tools (FR-003) */
			hitf(c, 0, v->H - JR_STRIP, v->W, JR_STRIP, A_JR_CTL, 0);
		bar(c);
		hitf(c, 0, 0, fmax(0, v->W * 0.34), BAR, A_JR_DATE, 0); /* the date: its picker */
		if (v->jr_ctl)
			hitf(c, 0, BAR, v->W, v->H - BAR, A_JR_HIDE, 0); /* a tap outside them hides them */
		c->fixed = false;
		hits_front(v, m2);
		return;
	}
	cairo_save(cr);
	cairo_translate(cr, 0, -v->scroll);
	journal_page(c);
	if (v->tm) /* the field being typed in, as an ordinary text field with its caret, over its rows (the other views' text_fields) */
		text_fields(c);
	if (v->ov == OV_ENTRY)
		jr_card(c);
	if (v->ov == OV_ASK)
		ask_note_run(c);
	cairo_restore(cr);
	if (v->ov == OV_CARD || v->ov == OV_DELETE)
		event_card(c);
	if (v->ov == OV_SCOPE)
		scope_card(c);
	if (v->ov == OV_MOVE)
		sheet_move(c);
	c->fixed = true;
	if (v->jr_ctl) {
		jr_tools(c);
		if (v->jr_list)
			jr_list(c);
	}
	bar(c); /* the header bar is always there, over the page (FR-003) */
	c->fixed = false;
	if (v->tm)
		tbar(c);
}
