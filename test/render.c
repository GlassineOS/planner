// SPDX-License-Identifier: GPL-2.0-or-later
/* Offscreen renders of every shipped template in each voice, upright and turned, and of
 * the overlays (spec 001 acceptance), into out/renders/. The window is the design's screen
 * less the system's status bar: 702 x 896 upright, 936 x 662 turned. Synthetic ink.
 *   render [SCALE [TEXT]]   at SCALE device pixels per design pixel (shell spec 012), laid
 *                           out and painted at it as the program does, the text
 *                           size TEXT percent: into out/renders-SCALE[-tTEXT] */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "../src/journal.h"
#include "../src/view.h"
#include "outside.h"
#include "sample.h"

static const char *VOICES[] = { "white", "editorial", "stationery", "scrapbook" };
static double SC;      /* 0: as the design, one pixel each */
static int TEXT;       /* 0: the text size not set */
static char DIR[64] = "out/renders";

static void shot(struct store *s, const char *voice, struct view *v, const char *name)
{
	struct look L;
	look_init(&L, voice);
	/* with the keyboard up the window is as tall as what it leaves (the page isn't laid out again) */
	int h = v->vis_h > 0 ? (int)v->vis_h : (int)v->H;
	if (TEXT)
		ui_metrics_voice(L.uv, 0, TEXT / 100.0);
	cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, SC ? ui_device_px(v->W, SC) : (int)v->W,
							 SC ? ui_device_px(h, SC) : h);
	cairo_t *cr = cairo_create(sf);
	if (SC) {
		view_layout_at(v, s, &L, SC); /* measured at the scale it is painted at, as the program does */
		cairo_scale(cr, SC, SC);
	} else
		view_layout(v, s, &L, cr);
	view_paint(v, s, &L, cr);
	char p[256];
	snprintf(p, sizeof p, "%s/%s.%s.png", DIR, name, voice);
	cairo_surface_write_to_png(sf, p);
	cairo_destroy(cr);
	cairo_surface_destroy(sf);
}


/* the journal's states (spec 003; the boards journal.*), the sample day's entries as the boards have
 * them: written in lines of ink, an event note on "dentist", the morning slot note */
static void jr_write(struct entry *e, const char *text, long long at)
{
	char line[64];
	int k = 0, row = 0;
	const char *p = text;
	e->age = at;
	field_set_value(&e->f, text, NULL, 0);
	while (*p) { /* lines of about 30 characters, broken at spaces */
		int n = 0, last = -1;
		while (p[n] && n < 30) {
			if (p[n] == ' ')
				last = n;
			n++;
		}
		if (p[n] && last > 0)
			n = last;
		snprintf(line, sizeof line, "%.*s", n, p);
		sample_ink(&e->f, line, 2, 34 + 40 * row++, e->id * 17u + (unsigned)k++);
		p += n;
		while (*p == ' ')
			p++;
	}
}

static void journal_shots(struct store *s, const char *voice, int *cnt)
{
	int today = day_today();
	struct period d = period_of(P_DAY, today);
	struct entry *ev = NULL, *x;
	struct entry *l[32];
	int ne = store_events(s, today, l, 32);
	for (int i = 0; i < ne; i++)
		if (l[i]->f.value && !strcmp(l[i]->f.value, "dentist"))
			ev = l[i];
	long long base = 1800000000LL; /* a day's seconds are added to the begun times below */
	struct tm tm = { .tm_year = 127, .tm_mon = 2, .tm_mday = 11, .tm_isdst = -1 };
	base = (long long)mktime(&tm);
	x = jr_add(s, today, NULL);
	jr_write(x, "light on the kitchen wall again. made soup for the week and had the radio on low.", base + 7 * 3600 + 48 * 60);
	x = jr_add(s, today, ev);
	jr_write(x, "a quick visit. no new fillings, next check in September. bring the insurance card again.", base + 14 * 3600 + 55 * 60);
	uint32_t note1 = x->id;
	x = jr_add(s, today, NULL);
	jr_write(x, "a long walk after dinner. the park smelled of rain. read two chapters and thought about the shelf. need longer screws, will look tomorrow.", base + 20 * 3600 + 10 * 60);
	uint32_t last = x->id;
	for (int i = 0; i < s->n; i++) /* the boards' day has no slot note on the page but its own board's */
		if (s->e[i]->kind == E_NOTE && s->e[i]->slot[0] && s->e[i]->per.start == today)
			store_delete(s, s->e[i]->id), i--;
	struct view v;
#define JV(...) do { v = (struct view){ .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1, ##__VA_ARGS__ }; \
	view_journal_open(&v, today); } while (0)
	JV();
	shot(s, voice, &v, "journal.page"), (*cnt)++;
	s->jr_blank = true;
	shot(s, voice, &v, "journal.blank"), (*cnt)++;
	s->jr_blank = false;
	v.jr_ctl = true;
	shot(s, voice, &v, "journal.controls"), (*cnt)++;
	v.jr_events = true;
	shot(s, voice, &v, "journal.events"), (*cnt)++;
	v.jr_events = false, v.jr_list = true;
	shot(s, voice, &v, "journal.entries"), (*cnt)++;
	JV();
	v.jr_entry = last, v.jr_to = last, v.ov = OV_ENTRY; /* the entry in view, as a tap on it leaves the page */
	shot(s, voice, &v, "journal.card"), (*cnt)++;
	v.jr_ask = true;
	shot(s, voice, &v, "journal.card.confirm"), (*cnt)++;
	/* typing into an entry (card: Edit; spec 001 FR-012): its text as a text field with the caret, the keyboard up */
	for (int land = 0; land < 2; land++) {
		JV(.W = land ? 936 : 702, .H = land ? 662 : 896, .land = land);
		shot(s, voice, &v, "tmp");
		const struct vfield *f = view_field_of(&v, last);
		static char text[160];
		snprintf(text, sizeof text, "a long walk after dinner. the park smelled of rain.");
		if (f) {
			snprintf(v.tm_name, sizeof v.tm_name, "%s", f->name);
			v.tm = 1, v.tm_text = text, v.tm_cur = 24, v.tm_neaten = true;
			v.vis_h = v.H - 236;
			v.scroll = view_scroll_to(&v, f);
		}
		shot(s, voice, &v, land ? "journal.type.landscape" : "journal.type"), (*cnt)++;
	}
	/* the reply note (spec 003 FR-041; boards journal.ask): the board's own page, a day with one entry and then
	 * the question, free paper below; the answers are made-up entries on other days */
	{
		int dq = today - 20;
		struct entry *e1 = jr_add(s, dq, NULL);
		jr_write(e1, "light on the kitchen wall again. made soup for the week and had the radio on low.", base - 20 * 86400 + 7 * 3600 + 48 * 60);
		struct entry *qe = jr_add(s, dq, NULL);
		jr_write(qe, "when was the dentist last?", base - 20 * 86400 + 21 * 3600 + 32 * 60);
		struct entry *r[10];
		r[0] = jr_add(s, today - 2, ev);
		jr_write(r[0], "she said the left side needs more care. a softer brush head, and floss every evening.", base - 2 * 86400 + 15 * 3600);
		r[1] = ev;
		r[2] = jr_add(s, today - 9, NULL);
		jr_write(r[2], "toothache again. called for an appointment, they could see me on the ninth.", base - 9 * 86400 + 10 * 3600);
		r[3] = store_add(s, E_TODO, (struct period){ P_DAY, today - 3 });
		field_set_value(&r[3]->f, "buy a softer toothbrush", NULL, 0);
		r[3]->done = true;
		r[4] = jr_add(s, today - 5, NULL);
		jr_write(r[4], "too many sweets at the party. my teeth hurt, remember to ask about it.", base - 5 * 86400 + 20 * 3600);
		for (int i = 5; i < 10; i++) {
			char tx[96];
			snprintf(tx, sizeof tx, "check-up number %d at the dentist, nothing found", i);
			r[i] = jr_add(s, today - 10 - i, NULL);
			jr_write(r[i], tx, base - (10 + i) * 86400LL + 9 * 3600);
		}
		struct ask_hit h[10];
		for (int i = 0; i < 10; i++) {
			ask_key(r[i], h[i].key);
			h[i].score = 0.9 - i * 0.05;
		}
		struct ask_state st = { 40, 0, 0, false, true };
		struct ask_state none = { 0, 0, 0, false, true };
		const char *names[] = { "ask", "ask.one", "ask.more", "ask.none", "ask.empty", "ask.missing" };
		for (int k = 0; k < 12; k++) { /* portrait, then landscape */
			v = (struct view){ .per = period_of(P_DAY, dq), .today = today, .W = k < 6 ? 702 : 936, .H = k < 6 ? 896 : 662,
					   .land = k >= 6, .hidden_kind = -1 };
			view_journal_open(&v, dq);
			v.jr_entry = qe->id, v.jr_to = qe->id;
			view_ask_begin(&v, qe->id, 1);
			struct ask_note n;
			memset(&n, 0, sizeof n);
			n.seq = 1;
			int kk = k % 6;
			if (kk == 0)
				ask_note_build(s, h, 5, &st, qe->id, today - 1, &n);
			else if (kk == 1)
				ask_note_build(s, h, 1, &st, qe->id, today - 1, &n);
			else if (kk == 2)
				ask_note_build(s, h, 10, &st, qe->id, today - 1, &n);
			else if (kk == 3)
				ask_note_build(s, h, 0, &st, qe->id, today - 1, &n);
			else if (kk == 4)
				ask_note_build(s, NULL, 0, &none, qe->id, today - 1, &n);
			else {
				n.how = AH_MISSING;
				n.asked = qe->id;
				strcpy(n.question, "x");
			}
			view_ask_show(&v, &n);
			char nm[64];
			snprintf(nm, sizeof nm, "journal.%s%s", names[kk], k < 6 ? "" : ".landscape");
			shot(s, voice, &v, nm), (*cnt)++;
		}
	}
	/* an entry's time and date (spec 003 FR-039a; boards journal.ask card, card-note, time, date, moved, moved-day), portrait then
	 * landscape: the card with its time and date as buttons, a note's card (its time only), the time picker at 11:30, the
	 * month, the entry moved to 11:30 (its place by time) and moved to the next day (on that day) */
	for (int land = 0; land < 2; land++) {
		const char *sfx = land ? ".landscape" : "";
		char nm[64];
#define JL() do { v = (struct view){ .per = d, .today = today, .W = land ? 936 : 702, .H = land ? 662 : 896, .hidden_kind = -1, .land = land }; \
	view_journal_open(&v, today); } while (0)
		struct entry *lx = store_get(s, last);
		JL();
		v.jr_entry = last, v.jr_to = last, v.ov = OV_ENTRY;
		snprintf(nm, sizeof nm, "journal.when.card%s", sfx);
		shot(s, voice, &v, nm), (*cnt)++;
		v.jr_entry = note1, v.jr_to = note1;
		snprintf(nm, sizeof nm, "journal.when.card.note%s", sfx);
		shot(s, voice, &v, nm), (*cnt)++;
		v.jr_entry = last, v.jr_to = last, v.jr_pick = 1, v.jr_min = 11 * 60 + 30;
		snprintf(nm, sizeof nm, "journal.when.time%s", sfx);
		shot(s, voice, &v, nm), (*cnt)++;
		v.jr_pick = 2, v.move_at = today;
		snprintf(nm, sizeof nm, "journal.when.date%s", sfx);
		shot(s, voice, &v, nm), (*cnt)++;
		jr_move(s, lx, today, 11 * 60 + 30);
		JL();
		snprintf(nm, sizeof nm, "journal.when.moved%s", sfx);
		shot(s, voice, &v, nm), (*cnt)++;
		jr_move(s, lx, today + 1, 11 * 60 + 30);
		JL();
		v.per = period_of(P_DAY, today + 1);
		view_journal_open(&v, today + 1);
		snprintf(nm, sizeof nm, "journal.when.moved.day%s", sfx);
		shot(s, voice, &v, nm), (*cnt)++;
		jr_move(s, lx, today, 20 * 60 + 10);
	}
	JV();
	v.jr_events = true;
	shot(s, voice, &v, "journal.margin"), (*cnt)++;
	JV();
	v.title = ev->id, v.ov = OV_CARD;
	shot(s, voice, &v, "journal.event.card"), (*cnt)++;
	JV();
	view_journal_add_note(&v, s, ev);
	shot(s, voice, &v, "journal.addnote"), (*cnt)++;
	/* the note written there: its own heading above it, and none for the open row under it (it was shown twice) */
	x = jr_add(s, today, ev);
	jr_write(x, "asked about the x-ray from May. they will post a copy, bring it to the next check.", base + 16 * 3600 + 10 * 60);
	v.jr_to_new = true;
	shot(s, voice, &v, "journal.addnote.written"), (*cnt)++;
	store_delete(s, x->id);
	/* the event's notes as the boards have them: this day's two (14:55 and 16:10), in the order begun; the
	 * reply note's sample entry of another day isn't one of them */
	for (int i = 0; i < s->n; i++)
		if (s->e[i]->kind == E_JOURNAL && s->e[i]->ev[0] && s->e[i]->per.start != today)
			jr_link(s, s->e[i], NULL);
	x = jr_add(s, today, ev);
	jr_write(x, "asked about the x-ray from May. they will post a copy, bring it to the next check.", base + 16 * 3600 + 10 * 60);
	/* the day, week and month with their marks, the event's card and page with the notes */
	struct view w = { .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1 };
	shot(s, voice, &w, "journal.marks.day"), (*cnt)++;
	w.per = period_of(P_WEEK, today);
	shot(s, voice, &w, "journal.marks.week"), (*cnt)++;
	w.per = period_of(P_MONTH, today);
	shot(s, voice, &w, "journal.marks.month"), (*cnt)++;
	w = (struct view){ .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1 };
	w.title = ev->id, w.ov = OV_CARD;
	shot(s, voice, &w, "journal.event.notes.card"), (*cnt)++;
	w.ov = OV_PAGE;
	shot(s, voice, &w, "journal.event.notes.page"), (*cnt)++;
	w.ov = OV_DELETE, w.del_notes = 1, w.del_sc = -1;
	shot(s, voice, &w, "journal.event.confirm"), (*cnt)++;
	/* settings: the section, the place sheet, the card that moves; the accounts of the board: one that lists
	 * journal entries, one that lists only events and to-dos, one that says nothing */
	{
		static struct pl_cal C[4] = {
			{ "/me/device/", "On this device", "on this device", CK_EVENT | CK_TODO | CK_JOURNAL, false, true, false, "" },
			{ "/me/cloud/", "cloud.example.org", "cloud.example.org", CK_EVENT | CK_TODO | CK_JOURNAL, false, false, false, "a" },
			{ "/me/cal/", "calendar.example.net", "calendar.example.net", CK_EVENT | CK_TODO, false, false, false, "b" },
			{ "/me/mail/", "mail.example.com", "mail.example.com", CK_EVENT | CK_TODO | CK_UNSAID, false, false, false, "c" },
		};
		for (int i = 0; i < 4; i++)
			store_cal_set(s, &C[i]);
	}
	w = (struct view){ .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1, .ov = OV_SETTINGS, .set_page = 1 };
	shot(s, voice, &w, "journal.settings"), (*cnt)++;
	w.set_page = 0; /* the Journal rows come before Ink in every field (board journal.settings) */
	shot(s, voice, &w, "journal.settings.first"), (*cnt)++;
	w.set_sheet = 3, w.set_page = 0;
	shot(s, voice, &w, "journal.settings.place"), (*cnt)++;
	w.set_sheet = 4; /* the intervals' sheets (boards journal.settings set-sync, set-index) */
	jr_cal_choose(s, "/me/cloud/"); /* the sync interval is of an account */
	shot(s, voice, &w, "journal.settings.sync"), (*cnt)++;
	jr_cal_choose(s, NULL);
	w.set_sheet = 5, w.idx_foot = today - 1;
	shot(s, voice, &w, "journal.settings.index"), (*cnt)++;
	/* a slot note of the day (001 FR-022, FR-025a) above the entries, read-only */
	x = store_add(s, E_NOTE, d);
	snprintf(x->slot, sizeof x->slot, "morning");
	field_set_value(&x->f, "slept well, a slow start", NULL, 0);
	sample_ink(&x->f, "slept well, a slow start", 2, 20, 5);
	sample_ink(&x->f, "coffee by the window", 2, 54, 6);
	JV();
	shot(s, voice, &v, "journal.slot"), (*cnt)++;
	(void)note1;
}

int main(int argc, char **argv)
{
	if (argc > 1) {
		SC = atof(argv[1]);
		TEXT = argc > 2 ? atoi(argv[2]) : 0;
		if (SC <= 0)
			return 2;
		if (TEXT)
			snprintf(DIR, sizeof DIR, "out/renders-%s-t%d", argv[1], TEXT);
		else
			snprintf(DIR, sizeof DIR, "out/renders-%s", argv[1]);
	}
	setenv("GLASSINE_PLANNER_TODAY", SAMPLE_TODAY, 1);
	setenv("GLASSINE_PLANNER_NOW", "860", 1);
	mkdir("out", 0755);
	mkdir(DIR, 0755);
	struct store s;
	store_init(&s, NULL);
	sample_fill(&s);
	int today = day_today(), n = 0;
	for (int vi = 0; vi < 4; vi++) {
		for (int i = 0; i < pl_ntemplates; i++) {
			const struct tmpl *t = pl_templates[i];
			for (int land = 0; land < 2; land++) {
				struct period p = period_of(t->kind, today);
				store_choose(&s, p, p.start, t->id);
				struct view v = { .per = p, .today = today, .W = land ? 936 : 702, .H = land ? 662 : 896 };
				char name[96];
				snprintf(name, sizeof name, "%s%s", t->id, land ? ".landscape" : "");
				shot(&s, VOICES[vi], &v, name);
				n++;
			}
		}
		struct period d = period_of(P_DAY, today);
		store_choose(&s, d, d.start, "day-lists");
		static const struct { enum overlay ov; const char *name; } OV[] = {
			{ OV_INFO, "info.popup" }, { OV_MENU, "cog.menu" }, { OV_PICKER, "templates.picker" } };
		for (int k = 0; k < 3; k++) {
			struct view v = { .per = d, .today = today, .W = 702, .H = 896, .ov = OV[k].ov };
			shot(&s, VOICES[vi], &v, OV[k].name);
			n++;
		}
		/* text mode: one field, then the whole view, the keyboard up (boards text.field, text.view) */
		{
			struct view w = { .per = d, .today = today, .W = 702, .H = 896 };
			shot(&s, VOICES[vi], &w, "tmp");
			const struct vfield *f = NULL;
			for (int i = 0; i < w.nf; i++)
				if (w.f[i].k == F_ENTRY && w.f[i].h <= 48 && store_get(&s, w.f[i].entry)->kind == E_TODO)
					f = f ? f : &w.f[i];
			static char text[128];
			snprintf(text, sizeof text, "%s", store_get(&s, f->entry)->f.value);
			snprintf(w.tm_name, sizeof w.tm_name, "%s", f->name);
			w.tm = 1, w.tm_text = text, w.tm_cur = (int)strlen(text), w.tm_neaten = true;
			w.vis_h = 896 - 236;
			w.scroll = view_scroll_to(&w, f);
			shot(&s, VOICES[vi], &w, "text.field");
			w.tm = 2;
			shot(&s, VOICES[vi], &w, "text.view");
			n += 2;
		}
		{
			struct view w = { .per = d, .today = today, .W = 702, .H = 896, .ov = OV_SETTINGS };
			shot(&s, VOICES[vi], &w, "cog.settings");
			w.ov = OV_INFO, w.search = true, w.q = "the", w.q_cur = 3;
			shot(&s, VOICES[vi], &w, "info.search");
			n += 2;
		}
		/* the template editor: a widget selected, the list to add one, the in-use question, a new one,
		 * a notes widget's slot, a drag's drop marker, a removal's notice, back to the shipped one */
		static const char *ED[] = { "templates.editor", "templates.editor.add", "templates.used", "templates.new",
					    "templates.editor.slot", "templates.editor.move", "templates.editor.remove",
					    "templates.editor.restore" };
		for (int k = 0; k < 8; k++) {
			struct editor e = { 0 };
			if (k == 3)
				editor_open_new(&e, P_DAY);
			else
				editor_open_edit(&e, tmpl_find("day-lists"));
			e.data = &s;
			if (k != 2 && k != 3)
				editor_act(&e, ED_EDIT_ALL, 0, NULL);
			struct view v = { .per = d, .today = today, .W = 702, .H = 896, .ed = &e };
			if (k != 2 && k != 3) {
				struct look L;
				look_init(&L, VOICES[vi]);
				cairo_surface_t *ms = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1, 1);
				cairo_t *mc = cairo_create(ms);
				view_layout(&v, &s, &L, mc);
				int want = k >= 4 && k <= 6 ? W_NOTES : W_AGENDA;
				const struct tnode *ag = NULL;
				for (int i = 0; i < v.g.n; i++) {
					if (v.g.p[i].n->wg == want)
						e.a.target = (struct tnode *)v.g.p[i].n;
					if (v.g.p[i].n->wg == W_AGENDA)
						ag = v.g.p[i].n;
				}
				editor_act(&e, ED_SELECT, 0, NULL);
				if (k == 1)
					editor_act(&e, ED_ADD, 0, NULL);
				if (k == 4) {
					editor_act(&e, ED_SETTINGS, 0, NULL);
					editor_act(&e, ED_SLOTS, 0, NULL);
				}
				if (k == 5)
					e.a.drop_target = ag, e.a.drop_side = 3;
				if (k == 6)
					editor_act(&e, ED_REMOVE, 0, NULL);
				if (k == 7) {
					/* an edited shipped template: its person's version, in memory only */
					struct tmpl *c = tmpl_clone(tmpl_find("day-lists"));
					c->root->c[0]->c[0]->w = 4;
					tmpl_user_put(NULL, c);
					editor_close(&e);
					editor_open_edit(&e, tmpl_find("day-lists"));
					e.data = &s;
					editor_act(&e, ED_EDIT_ALL, 0, NULL);
					editor_act(&e, ED_RESTORE, 0, NULL);
				}
				cairo_destroy(mc);
				cairo_surface_destroy(ms);
			}
			shot(&s, VOICES[vi], &v, ED[k]);
			if (k == 7)
				tmpl_user_remove(NULL, "day-lists");
			editor_close(&e);
			n++;
		}
		store_choose(&s, d, d.start, "day-agenda");
		/* titles (board event.title): one grows into the free time below it, one shrinks, one
		 * is cut at its block's edge */
		{
			struct entry *g = store_add(&s, E_EVENT, d), *k = store_add(&s, E_EVENT, d), *c = store_add(&s, E_EVENT, d);
			g->start = 11 * 60, g->end = 11 * 60 + 30;
			sample_ink(&g->f, "groceries", 2, 19, 11);
			sample_ink(&g->f, "and the pharmacy", 2, 46, 12);
			k->start = 12 * 60, k->end = 12 * 60 + 30;
			sample_ink(&k->f, "return the library books and pick up the reserved ones on the way", 2, 19, 13);
			c->start = 13 * 60, c->end = 13 * 60 + 30;
			sample_ink(&c->f, "pick up the parcel and the new keys from the neighbour across the road before six, then "
					  "bring the blue folder to the office", 2, 19, 14);
			struct view w = { .per = d, .today = today, .W = 702, .H = 896 };
			shot(&s, VOICES[vi], &w, "event.title");
			w.ov = OV_CARD, w.title = c->id;
			shot(&s, VOICES[vi], &w, "event.title.whole");
			store_delete(&s, g->id), store_delete(&s, k->id), store_delete(&s, c->id);
			n += 2;
		}
		/* the events as bracket pairs (boards event.stack, event.drag, event.draw, event.delete,
		 * event.open) */
		{
			struct entry *ev[64], *den = NULL;
			int ne = store_list(&s, E_EVENT, d, NULL, ev, 64);
			for (int i = 0; i < ne; i++)
				if (ev[i]->start == 14 * 60)
					den = ev[i];
			struct view w = { .per = d, .today = today, .W = 702, .H = 896 };
			int ds = den->start, de = den->end;
			/* overlapping: two lanes, then three, the pen writing in the second */
			struct entry *bank = store_add(&s, E_EVENT, d);
			bank->start = 14 * 60 + 30, bank->end = 15 * 60 + 30;
			sample_ink(&bank->f, "call the bank", 2, 19, 21);
			shot(&s, VOICES[vi], &w, "event.stack.two");
			w.focus = bank->id;
			shot(&s, VOICES[vi], &w, "event.stack.writing");
			w.focus = 0;
			struct entry *cafe = store_add(&s, E_EVENT, d);
			cafe->start = 13 * 60, cafe->end = 16 * 60;
			sample_ink(&cafe->f, "work from the café", 2, 19, 22);
			shot(&s, VOICES[vi], &w, "event.stack.three");
			/* a stroke begun in the gap before the dentist's "[": the dentist's, written where it
			 * was (the pen still in it); a line down the dentist's lane after it: a new event
			 * there, which joins the group (board event.route) */
			{
				struct field keep = den->f;
				den->f = (struct field){ 0 };
				sample_ink(&den->f, "dentist", 2, 19, 31);
				sample_ink(&den->f, "bring the card", -15, 38, 32);
				w.focus = den->id;
				shot(&s, VOICES[vi], &w, "event.route.gap");
				w.focus = 0;
				field_free(&den->f);
				den->f = keep;
				struct entry *r1 = store_add(&s, E_EVENT, d);
				r1->start = 15 * 60, r1->end = 16 * 60;
				shot(&s, VOICES[vi], &w, "event.route.joined");
				store_delete(&s, r1->id);
				n += 2;
			}
			/* too many at once for lanes: one row each, the hours drawn taller; turned, lanes
			 * (board event.more) */
			{
				struct entry *pl = store_add(&s, E_EVENT, d), *pa = store_add(&s, E_EVENT, d);
				pl->start = 13 * 60 + 30, pl->end = 15 * 60;
				sample_ink(&pl->f, "the plumber comes", 2, 19, 33);
				pa->start = 14 * 60 + 30, pa->end = 15 * 60;
				sample_ink(&pa->f, "sign for the parcel", 2, 19, 34);
				shot(&s, VOICES[vi], &w, "event.more.rows");
				struct view l = { .per = d, .today = today, .W = 936, .H = 662 };
				shot(&s, VOICES[vi], &l, "event.more.land");
				store_choose(&s, d, d.start, "day-diary");
				struct view sm = { .per = d, .today = today, .W = 936, .H = 420 };
				shot(&s, VOICES[vi], &sm, "event.more.widget");
				struct view sm2 = { .per = d, .today = today, .W = 540, .H = 420 };
				shot(&s, VOICES[vi], &sm2, "event.more.widget-small");
				struct view sm3 = { .per = d, .today = today, .W = 1100, .H = 640 };
				shot(&s, VOICES[vi], &sm3, "event.more.widget-pref");
				view_whole_open(&sm, d.start); /* its bar tapped: the whole day, with Back */
				shot(&s, VOICES[vi], &sm, "event.more.wday");
				store_choose(&s, d, d.start, "day-agenda");
				store_delete(&s, pl->id), store_delete(&s, pa->id);
				n += 6;
			}
			store_delete(&s, bank->id), store_delete(&s, cafe->id);
			/* a title written in free time, moved beside the dentist: held (as written, cut at
			 * its lane), dropped (rewrapped by its words), shorter (shrunk), the café around both
			 * (cut with a fade), its card (the whole title), back in free time (board event.wrap) */
			{
				struct entry *co = store_add(&s, E_EVENT, d);
				co->start = 16 * 60, co->end = 17 * 60;
				sample_ink(&co->f, "take the coats to the cleaner", 2, 19, 35);
				shot(&s, VOICES[vi], &w, "event.wrap.written");
				co->start = 14 * 60 + 30, co->end = 15 * 60 + 30;
				w.drag = co->id, w.drag_s0 = 16 * 60, w.drag_e0 = 17 * 60, w.drag_end = 0;
				shot(&s, VOICES[vi], &w, "event.wrap.held");
				w.drag = 0;
				shot(&s, VOICES[vi], &w, "event.wrap.dropped");
				co->end = 15 * 60;
				shot(&s, VOICES[vi], &w, "event.wrap.short");
				struct entry *cafe2 = store_add(&s, E_EVENT, d);
				cafe2->start = 13 * 60, cafe2->end = 16 * 60;
				sample_ink(&cafe2->f, "work from the café", 2, 19, 22);
				shot(&s, VOICES[vi], &w, "event.wrap.cut");
				w.ov = OV_CARD, w.title = co->id;
				shot(&s, VOICES[vi], &w, "event.wrap.card");
				w.ov = OV_NONE, w.title = 0;
				store_delete(&s, cafe2->id);
				co->start = 16 * 60, co->end = 16 * 60 + 30;
				shot(&s, VOICES[vi], &w, "event.wrap.back");
				store_delete(&s, co->id);
				n += 7;
			}
			/* moved by its title (dashed), its end and its start held, held past the first hour */
			den->start = 15 * 60, den->end = 16 * 60;
			w.drag = den->id, w.drag_s0 = ds, w.drag_e0 = de, w.drag_end = 0;
			shot(&s, VOICES[vi], &w, "event.drag.moved");
			den->start = ds, den->end = de + 60, w.drag_end = 2;
			shot(&s, VOICES[vi], &w, "event.drag.end");
			den->start = ds - 60, den->end = de, w.drag_end = 1;
			shot(&s, VOICES[vi], &w, "event.drag.start");
			den->start = 5 * 60, den->end = 6 * 60, w.drag_end = 0;
			shot(&s, VOICES[vi], &w, "event.drag.edge");
			den->start = ds, den->end = de, w.drag = 0;
			/* drawn down the margin: drawing, drawn, titled */
			w.draw_on = true, w.draw_day = d.start, w.draw_s = 16 * 60, w.draw_e = 17 * 60;
			shot(&s, VOICES[vi], &w, "event.draw.draw");
			w.draw_on = false;
			struct entry *nw = store_add(&s, E_EVENT, d);
			nw->start = 16 * 60, nw->end = 17 * 60;
			shot(&s, VOICES[vi], &w, "event.draw.drawn");
			sample_ink(&nw->f, "piano lesson", 2, 19, 23);
			shot(&s, VOICES[vi], &w, "event.draw.titled");
			store_delete(&s, nw->id);
			/* struck through: the card asks, the stroke shown; held: the same without it; Delete
			 * event: the time free again */
			shot(&s, VOICES[vi], &w, "tmp");
			const struct vev *ve = view_ev(&w, den->id);
			static struct pl_point xs[32];
			for (int i = 0; i < 32; i++)
				xs[i] = (struct pl_point){ (float)(ve->tx - 4 + i * (ve->ink[2] + 14) / 31.0),
							   (float)(ve->ink[1] + ve->ink[3] * 0.55 + (i % 5) * 0.4), 0.6f, 0 };
			w.ov = OV_DELETE, w.title = den->id, w.xout = xs, w.nxout = 32;
			shot(&s, VOICES[vi], &w, "event.delete.struck");
			w.xout = NULL, w.nxout = 0;
			shot(&s, VOICES[vi], &w, "event.delete.confirm");
			/* its card, its page, the page's dialog */
			w.ov = OV_CARD;
			shot(&s, VOICES[vi], &w, "event.open.card");
			w.ov = OV_PAGE;
			sample_ink(&den->xf[EF_WHERE - 1], "the practice by the station", 2, 25, 24);
			sample_ink(&den->xf[EF_NOTES - 1], "bring the insurance card", 2, 25, 25);
			sample_ink(&den->xf[EF_WITH - 1], "the dentist", 2, 25, 26);
			den->remind = 60;
			shot(&s, VOICES[vi], &w, "event.open.page");
			w.page_ask = true;
			shot(&s, VOICES[vi], &w, "event.open.page-confirm");
			w.page_ask = false, w.ov = OV_NONE;
			struct entry keep = *den;
			den->per.start += 1; /* as if deleted, without losing it for the next voice */
			shot(&s, VOICES[vi], &w, "event.delete.deleted");
			den->per = keep.per;
			for (int k = 0; k < 3; k++)
				field_free(&den->xf[k]), den->xf[k] = (struct field){ 0 };
			den->remind = -1;
			n += 16;
		}
		/* a small agenda beside other widgets: its hours at the smallest pitch, the titles on
		 * one line (board widget.agenda) */
		{
			store_choose(&s, d, d.start, "day-diary");
			struct view w = { .per = d, .today = today, .W = 936, .H = 420 };
			shot(&s, VOICES[vi], &w, "widget.agenda.small");
			store_choose(&s, d, d.start, "day-agenda");
			n++;
		}
		struct view v = { .per = d, .today = today, .W = 702, .H = 896, .ov = OV_HIDDEN, .hidden_kind = 0 };
		shot(&s, VOICES[vi], &v, "hidden.list");
		/* an entry of the hidden list opened, and moved (no boards: Open and Move) */
		{
			struct hidden_group g[16];
			struct view w = v;
			shot(&s, VOICES[vi], &w, "tmp");
			int ng = view_hidden(&s, w.t, w.per, g, 16);
			struct entry *he[8];
			int nh = ng ? store_list(&s, g[0].kind, w.per, g[0].kind == E_NOTE ? g[0].slot : NULL, he, 8) : 0;
			if (nh) {
				w.ov = OV_TITLE, w.back = OV_HIDDEN, w.title = he[0]->id;
				shot(&s, VOICES[vi], &w, "hidden.open");
				w.ov = OV_MOVE, w.move = he[0]->id, w.move_at = he[0]->per.start;
				shot(&s, VOICES[vi], &w, "hidden.move");
				n += 2;
			}
		}
		/* the week's picker with where each template is used, and the year planned ahead
		 * (boards templates.picker, templates.year): a range, from a date on, a single week */
		{
			int yr, m, dd;
			day_to_ymd(today, &yr, &m, &dd);
			int nc0 = s.nc;
			store_choose(&s, period_of(P_WEEK, day_from_ymd(yr, 1, 4)), period_end(period_of(P_WEEK, day_from_ymd(yr, 3, 29))),
				     "week-columns");
			store_choose(&s, period_of(P_WEEK, day_from_ymd(yr, 4, 5)), -1, "week-spread");
			struct period w20 = period_of(P_WEEK, day_from_ymd(yr, 5, 17));
			store_choose(&s, w20, w20.start, "week-lists");
			struct period wk = period_of(P_WEEK, today);
			struct view w = { .per = wk, .today = today, .W = 702, .H = 896, .ov = OV_PICKER };
			shot(&s, VOICES[vi], &w, "templates.picker.week");
			w.year = true, w.scope = 1;
			shot(&s, VOICES[vi], &w, "templates.year");
			/* the next year (board templates.year.nav): the from-on choice runs on into it */
			w.year_off = 1;
			shot(&s, VOICES[vi], &w, "templates.year.next");
			/* turned (board templates.year.landscape): two columns of six months; the next year,
			 * then a range being picked for Spread */
			{
				struct view z = w;
				z.W = 936, z.H = 662;
				shot(&s, VOICES[vi], &z, "templates.year.landscape.next");
				z.year_off = 0;
				shot(&s, VOICES[vi], &z, "templates.year.landscape");
				z.rg_n = 1, z.rg0 = day_from_ymd(yr, 3, 22);
				snprintf(z.rg_tmpl, sizeof z.rg_tmpl, "week-spread");
				shot(&s, VOICES[vi], &z, "templates.year.landscape.picking");
				z.rg_n = 0, z.rg_tmpl[0] = 0, z.per = period_of(P_MONTH, today);
				shot(&s, VOICES[vi], &z, "templates.year.months.landscape");
				n += 4;
			}
			while (s.nc > nc0)
				store_unchoose(&s, s.nc - 1);
			/* the days of the year as a wall calendar (board templates.year.days): a range of
			 * days, a single day's own choice; then a range being picked for Diary (today's own
			 * choice set aside meanwhile, as on the board) */
			char dt[40] = "";
			for (int i = 0; i < s.nc; i++)
				if (s.c[i].from.kind == P_DAY && s.c[i].from.start == d.start) {
					snprintf(dt, sizeof dt, "%s", s.c[i].tmpl);
					store_unchoose(&s, i);
					nc0--;
					break;
				}
			store_choose(&s, period_of(P_DAY, day_from_ymd(yr, 4, 12)), day_from_ymd(yr, 4, 23), "day-diary");
			struct period d26 = period_of(P_DAY, day_from_ymd(yr, 3, 26));
			store_choose(&s, d26, d26.start, "day-agenda");
			struct view y = { .per = d, .today = today, .W = 702, .H = 896, .ov = OV_PICKER, .year = true, .scope = 1 };
			shot(&s, VOICES[vi], &y, "templates.year.days");
			y.rg_n = 1, y.rg0 = day_from_ymd(yr, 5, 3);
			snprintf(y.rg_tmpl, sizeof y.rg_tmpl, "day-diary");
			shot(&s, VOICES[vi], &y, "templates.year.days.picking");
			/* turned (board templates.year.days.landscape): four months to a row */
			y.W = 936, y.H = 662;
			shot(&s, VOICES[vi], &y, "templates.year.days.landscape.picking");
			y.rg_n = 0, y.rg_tmpl[0] = 0;
			shot(&s, VOICES[vi], &y, "templates.year.days.landscape");
			while (s.nc > nc0)
				store_unchoose(&s, s.nc - 1);
			if (*dt)
				store_choose(&s, d, d.start, dt);
			n += 6;
		}
		/* Neaten's strength, the row's last word (board cog.strength) */
		{
			bool ne = s.neaten;
			float st = s.strength;
			static const struct { float v; const char *name; } ST[] = {
				{ 0.35f, "cog.strength.light" }, { 0.65f, "cog.strength.medium" }, { 1.0f, "cog.strength.strong" } };
			s.neaten = true;
			for (int k = 0; k < 3; k++) {
				s.strength = ST[k].v;
				struct view w = { .per = d, .today = today, .W = 702, .H = 896, .ov = OV_SETTINGS };
				shot(&s, VOICES[vi], &w, ST[k].name);
				n++;
			}
			s.neaten = ne, s.strength = st;
		}
		struct look L;
		look_init(&L, VOICES[vi]);
		cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, SC ? ui_device_px(702, SC) : 702,
								 SC ? ui_device_px(896, SC) : 896);
		cairo_t *cr = cairo_create(sf);
		if (SC)
			cairo_scale(cr, SC, SC);
		view_paint_refused(&L, cr, 702, 896, NULL);
		char p[128];
		snprintf(p, sizeof p, "%s/start.refused.%s.png", DIR, VOICES[vi]);
		cairo_surface_write_to_png(sf, p);
		cairo_destroy(cr);
		cairo_surface_destroy(sf);
		n += 2;
	}
	/* outside entries (planner spec 002, board sync.outside): "team call" from a phone and the
	 * all-day "Spring holiday" typed beside the handwritten ones, then words written after the
	 * typed title with the pen */
	for (int vi = 0; vi < 4; vi++)
		for (int inked = 0; inked < 2; inked++)
			for (int land = 0; land < 2; land++) {
				struct store o;
				store_init(&o, NULL);
				sample_fill(&o);
				for (int i = 0; i < o.n; i++) /* the board drops the sample's own team call that day */
					if (o.e[i]->f.value && !strcmp(o.e[i]->f.value, "team call") && o.e[i]->per.start == today) {
						store_delete(&o, o.e[i]->id);
						break;
					}
				store_parse_ics(&o, OUTSIDE_DAY11);
				struct period d = period_of(P_DAY, today);
				store_choose(&o, d, d.start, "day-agenda");
				struct view v = { .per = d, .today = today, .W = land ? 936 : 702, .H = land ? 662 : 896 };
				if (inked) {
					struct look L;
					look_init(&L, VOICES[vi]);
					cairo_surface_t *ms = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1, 1);
					cairo_t *mc = cairo_create(ms);
					view_layout(&v, &o, &L, mc); /* the typed words laid out */
					cairo_destroy(mc);
					cairo_surface_destroy(ms);
					for (int i = 0; i < o.n; i++) {
						struct field *f = &o.e[i]->f;
						if (!f->nout || !f->nw || strcmp(f->value, "team call"))
							continue;
						const struct pl_word *w = &f->w[f->nw - 1];
						sample_ink(f, "bring notes", w->box[0] + w->box[2] + 5, 20, 77);
						field_set_value(f, "team call bring notes", NULL, 0);
					}
				}
				char name[64];
				snprintf(name, sizeof name, "sync.outside%s%s", inked ? ".inked" : "", land ? ".landscape" : "");
				shot(&o, VOICES[vi], &v, name);
				n++;
				store_free(&o);
			}
	/* the scope card (spec 002 FR-032; boards sync.scope.drag, .write, .delete): the team call
	 * repeating every Thursday; moved to 11:00 (on the series' first: two choices), written
	 * into, struck through */
	static const char *const SC_N[] = { "sync.scope.drag", "sync.scope.first", "sync.scope.write", "sync.scope.delete",
					    "sync.scope.delete-first" };
	static const char T11[] = "DTSTART:20270311T100000\r\nDTEND:20270311T110000\r\n";
	for (int vi = 0; vi < 4; vi++)
		for (int k = 0; k < 5; k++)
			for (int land = 0; land < 2; land++) {
				bool first = k == 1 || k == 4;
				char ics[2048];
				const char *src = OUTSIDE_DAY11, *at = strstr(src, T11);
				snprintf(ics, sizeof ics, "%.*s%s%s", (int)(at - src), src,
					 first ? T11 : "DTSTART:20270304T100000\r\nDTEND:20270304T110000\r\n", at + strlen(T11));
				char *rr = strstr(ics, "SUMMARY:team call");
				memmove(rr + 28, rr, strlen(rr) + 1);
				memcpy(rr, "RRULE:FREQ=WEEKLY;BYDAY=TH\r\n", 28);
				struct store o;
				store_init(&o, NULL);
				sample_fill(&o);
				for (int i = 0; i < o.n; i++)
					if (o.e[i]->f.value && !strcmp(o.e[i]->f.value, "team call") && o.e[i]->per.start == today) {
						store_delete(&o, o.e[i]->id);
						break;
					}
				store_parse_ics(&o, ics);
				struct period d = period_of(P_DAY, today);
				store_choose(&o, d, d.start, "day-agenda");
				struct view v = { .per = d, .today = today, .W = land ? 936 : 702, .H = land ? 662 : 896 };
				struct look L;
				look_init(&L, VOICES[vi]);
				cairo_surface_t *ms = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1, 1);
				cairo_t *mc = cairo_create(ms);
				view_layout(&v, &o, &L, mc);
				struct entry *tc = NULL;
				for (int i = 0; i < v.nev; i++) {
					struct entry *e = store_get(&o, v.ev[i].id);
					if (e && e->f.value && !strcmp(e->f.value, "team call"))
						tc = e;
				}
				if (tc) {
					v.ov = OV_SCOPE, v.title = tc->id, v.sc_was = tc->start;
					if (k < 2) {
						v.sc_kind = SC_TIME;
						v.drag = tc->id, v.drag_s0 = tc->start, v.drag_e0 = tc->end;
						tc->start += 60, tc->end += 60;
					} else if (k % 6 == 2) {
						v.sc_kind = SC_TEXT;
						const struct pl_word *w = tc->f.nw ? &tc->f.w[tc->f.nw - 1] : NULL;
						sample_ink(&tc->f, "room 3", w ? w->box[0] + w->box[2] + 5 : 60, 20, 78);
						field_set_value(&tc->f, "team call room 3", NULL, 0);
					} else
						v.sc_kind = SC_DELETE;
				}
				cairo_destroy(mc);
				cairo_surface_destroy(ms);
				char name[64];
				snprintf(name, sizeof name, "%s%s", SC_N[k], land ? ".landscape" : "");
				shot(&o, VOICES[vi], &v, name);
				n++;
				store_free(&o);
			}
	/* the store's calendars (planner spec 002 FR-001 to FR-004, FR-011, FR-020, FR-042; boards
	 * sync.settings, sync.page, sync.readonly): Personal on this device, Team and Family from a
	 * server, Holidays read-only; the Thursday holds Team's weekly call, its planning call made
	 * in New York time, and the holiday. The device is in Berlin */
	static const struct pl_cal CALS[] = {
		{ "/me/calendar/", "Personal", "on this device", CK_EVENT | CK_TODO | CK_JOURNAL, false, true, false },
		{ "/me/team-1/", "Team", "cloud.example.org", CK_EVENT | CK_TODO, false, false, false },
		{ "/me/family-2/", "Family", "cloud.example.org", CK_EVENT, false, false, false },
		{ "/me/holidays-3/", "Holidays", "example.org", CK_EVENT, true, false, false },
	};
	static const char TEAM_DAY11[] =
		"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Calendar Server//EN\r\n"
		"BEGIN:VEVENT\r\nUID:team-call-1@cloud.example.org\r\nDTSTAMP:20270301T080000Z\r\n"
		"DTSTART;TZID=Europe/Berlin:20270304T100000\r\nDTEND;TZID=Europe/Berlin:20270304T110000\r\n"
		"RRULE:FREQ=WEEKLY;BYDAY=TH\r\nSUMMARY:team call\r\nEND:VEVENT\r\n"
		"BEGIN:VEVENT\r\nUID:planning-7@cloud.example.org\r\nDTSTAMP:20270301T080000Z\r\n"
		"DTSTART;TZID=America/New_York:20270311T090000\r\nDTEND;TZID=America/New_York:20270311T100000\r\n"
		"SUMMARY:planning call\r\nLOCATION:online\\, link under Also\r\nDESCRIPTION:Agenda in the shared folder.\r\n"
		"ATTENDEE;CN=Robin:mailto:robin@example.org\r\nATTENDEE;CN=Kai:mailto:kai@example.org\r\n"
		"ATTENDEE;CN=Noor:mailto:noor@example.org\r\n"
		"URL:https://meet.example.org/planning\r\nATTACH:https://files.example.org/plan.pdf\r\nSTATUS:CONFIRMED\r\n"
		"BEGIN:VALARM\r\nACTION:DISPLAY\r\nTRIGGER:-PT15M\r\nEND:VALARM\r\n"
		"BEGIN:VALARM\r\nACTION:DISPLAY\r\nTRIGGER:-PT1H\r\nEND:VALARM\r\n"
		"BEGIN:VALARM\r\nACTION:DISPLAY\r\nTRIGGER:-P1D\r\nEND:VALARM\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
	static const char HOLIDAYS[] =
		"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Holidays//EN\r\n"
		"BEGIN:VEVENT\r\nUID:spring@holidays.example.org\r\nDTSTAMP:20270101T000000Z\r\n"
		"DTSTART;VALUE=DATE:20250311\r\nDTEND;VALUE=DATE:20250312\r\nRRULE:FREQ=YEARLY\r\n"
		"SUMMARY:Spring holiday\r\nDESCRIPTION:Public holiday in the region.\r\nURL:https://holidays.example.org/spring\r\n"
		"TRANSP:TRANSPARENT\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
	const char *tz0 = getenv("GLASSINE_PLANNER_TZ");
	char tzk[128] = "";
	if (tz0)
		snprintf(tzk, sizeof tzk, "%s", tz0);
	setenv("GLASSINE_PLANNER_TZ", "Europe/Berlin", 1);
	/* and (boards sync.defaults, sync.hand.settings, sync.hand.entry, sync.hand): the settings'
	 * two pages, where new entries go (events Personal, to-dos Team), how outside words are
	 * shown (the sample "duck parade", or "pancake review" on the sheet), and the day and the
	 * planning call's page in Patrick Hand */
	static const char *const CN[] = { "sync.settings", "sync.settings.hidden", "sync.page", "sync.readonly.card", "sync.readonly",
					      "sync.deleted", "sync.defaults", "sync.defaults.more", "sync.defaults.pick",
					      "sync.hand.settings.typed", "sync.hand.settings.font", "sync.hand.entry.page", "sync.hand" };
	for (int vi = 0; vi < 4; vi++)
		for (int k = 0; k < 13; k++)
			for (int land = 0; land < 2; land++) {
				struct store o;
				store_init(&o, NULL);
				for (size_t c = 0; c < sizeof CALS / sizeof *CALS; c++)
					store_cal_set(&o, &CALS[c]);
				store_cal_defaults(&o, "/me/calendar/", "/me/calendar/", "/me/calendar/");
				sample_fill(&o);
				for (int i = 0; i < o.n; i++)
					if (o.e[i]->f.value && !strcmp(o.e[i]->f.value, "team call") && o.e[i]->per.start == today) {
						store_delete(&o, o.e[i]->id);
						break;
					}
				int n0 = o.n;
				store_parse_ics(&o, TEAM_DAY11);
				for (int i = n0; i < o.n; i++)
					snprintf(o.e[i]->cal, sizeof o.e[i]->cal, "%s", "/me/team-1/");
				n0 = o.n;
				store_parse_ics(&o, HOLIDAYS);
				for (int i = n0; i < o.n; i++)
					snprintf(o.e[i]->cal, sizeof o.e[i]->cal, "%s", "/me/holidays-3/");
				struct period d = period_of(P_DAY, today);
				store_choose(&o, d, d.start, "day-agenda");
				struct view v = { .per = d, .today = today, .W = land ? 936 : 702, .H = land ? 662 : 896 };
				struct entry *ev[64], *pc = NULL, *ho = NULL;
				int ne = store_events(&o, today, ev, 64);
				for (int i = 0; i < ne; i++)
					if (ev[i]->f.value && !strcmp(ev[i]->f.value, "planning call"))
						pc = ev[i];
					else if (ev[i]->f.value && !strcmp(ev[i]->f.value, "Spring holiday"))
						ho = ev[i];
				if (k <= 1)
					v.ov = OV_SETTINGS;
				if (k == 1)
					store_cal_show(&o, "/me/team-1/", false);
				if (k == 2 && pc)
					v.ov = OV_PAGE, v.title = pc->id;
				if ((k == 3 || k == 4) && ho)
					v.ov = k == 3 ? OV_CARD : OV_PAGE, v.title = ho->id;
				if (k == 5 && pc) /* its page open when its deletion arrives (FR-015) */
					v.ov = OV_PAGE, v.title = pc->id, v.pg_gone = true;
				if (k >= 6) {
					store_cal_defaults(&o, NULL, "/me/team-1/", NULL);
					o.outside_hand = k == 9 ? OUT_TYPED : OUT_PATRICK;
				}
				if (k >= 6 && k <= 10)
					v.ov = OV_SETTINGS, v.sample = k >= 9 ? 0 : 3;
				if (k == 7)
					v.set_page = 1;
				if (k == 8)
					v.set_sheet = 2;
				if (k == 9 || k == 10)
					v.set_sheet = 1;
				if (k == 11 && pc)
					v.ov = OV_PAGE, v.title = pc->id;
				if (k == 7 && land) { /* turned, one page holds them all */
					store_free(&o);
					continue;
				}
				char name[64];
				snprintf(name, sizeof name, "%s%s", CN[k], land ? ".landscape" : "");
				shot(&o, VOICES[vi], &v, name);
				n++;
				store_free(&o);
			}
	if (tz0)
		setenv("GLASSINE_PLANNER_TZ", tzk, 1);
	else
		unsetenv("GLASSINE_PLANNER_TZ");
	/* a long outside title beside another event: its typed words wrapped to its lane (spec 001
	 * FR-018 as board event.wrap shows it for ink) */
	for (int vi = 0; vi < 4; vi++) {
		struct store o;
		store_init(&o, NULL);
		sample_fill(&o);
		store_parse_ics(&o, OUTSIDE_DAY11);
		store_parse_ics(&o, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Calendar Server//EN\r\n"
				    "BEGIN:VEVENT\r\nUID:long-1@cloud.example.org\r\nDTSTAMP:20270301T080000Z\r\n"
				    "DTSTART:20270311T100000\r\nDTEND:20270311T113000\r\n"
				    "SUMMARY:quarterly planning review with the whole team\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n");
		struct period d = period_of(P_DAY, today);
		store_choose(&o, d, d.start, "day-agenda");
		struct view v = { .per = d, .today = today, .W = 702, .H = 896 };
		shot(&o, VOICES[vi], &v, "sync.outside.lane");
		n++;
		store_free(&o);
	}
	for (int vi = 0; vi < 4; vi++) {
		struct store j;
		store_init(&j, NULL);
		sample_fill(&j);
		journal_shots(&j, VOICES[vi], &n);
		store_free(&j);
	}
	for (int vi = 0; vi < 4; vi++) {
		char p[128];
		snprintf(p, sizeof p, "%s/tmp.%s.png", DIR, VOICES[vi]);
		remove(p);
	}
	store_free(&s);
	printf("render: %d images in %s\n", n, DIR);
	return 0;
}
