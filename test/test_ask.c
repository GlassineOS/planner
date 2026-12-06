// SPDX-License-Identifier: GPL-2.0-or-later
/* Ask and the index without a bus (spec 003 FR-039 to FR-048, SC-005, SC-006): the question an
 * entry asks, the documents the planner hands over and what changed since, the note's contents
 * from an answer (8 then More, never the asked entry, ids looked up in the planner's store), the note
 * on the page (below the entry, at the right, never over it), the ways it ends leaving the page as it
 * was, what a result opens, and the rules for when a batch may go. Everything made up. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/ask.h"
#include "../src/journal.h"
#include "../src/view.h"
#include "t.h"

static const struct vhit *find(const struct view *v, enum act a, int arg)
{
	for (int i = 0; i < v->nh; i++)
		if (v->hit[i].a == a && (arg < 0 || v->hit[i].arg == arg))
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

/* a written entry: its stroke came to its field (the day's new row), then its reading */
static struct entry *write_entry(struct store *s, int day, const char *text, long long begun, uint32_t ev)
{
	struct fmake mk = { E_JOURNAL, { P_DAY, day }, "", (int)ev };
	struct pl_point pt[2] = { { 2, 20, 0.5f, 0 }, { 40, 21, 0.5f, 8 } };
	uint32_t id = 0;
	struct entry *x = field_stroke(s, &id, 0, &mk, 1, pt, 2);
	if (!x)
		return NULL;
	x->age = begun;
	field_value(s, &id, 0, text, NULL, 0, NULL, 0, "st", 2);
	return x;
}

static struct entry *event(struct store *s, int day, const char *title, int start, int end)
{
	struct entry *e = store_add(s, E_EVENT, (struct period){ P_DAY, day });
	e->start = start, e->end = end;
	field_set_value(&e->f, title, NULL, 0);
	return e;
}

static struct entry *todo(struct store *s, int day, const char *text)
{
	struct entry *e = store_add(s, E_TODO, (struct period){ P_DAY, day });
	field_set_value(&e->f, text, NULL, 0);
	return e;
}

static bool same(cairo_surface_t *a, cairo_surface_t *b)
{
	cairo_surface_flush(a), cairo_surface_flush(b);
	return cairo_image_surface_get_stride(a) == cairo_image_surface_get_stride(b) &&
	       !memcmp(cairo_image_surface_get_data(a), cairo_image_surface_get_data(b),
		       (size_t)cairo_image_surface_get_stride(a) * cairo_image_surface_get_height(a));
}

static void paint(struct view *v, struct store *s, const struct look *L, cairo_surface_t *sf)
{
	cairo_t *cr = cairo_create(sf);
	view_layout(v, s, L, cr);
	view_paint(v, s, L, cr);
	cairo_destroy(cr);
}

static bool utf8_ok(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;
	while (*p) {
		int n = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : (*p >> 3) == 30 ? 4 : 0;
		if (!n)
			return false;
		for (int i = 1; i < n; i++)
			if ((p[i] & 0xC0) != 0x80)
				return false;
		p += n;
	}
	return true;
}

static int chars(const char *s)
{
	int n = 0;
	for (; *s; s++)
		n += ((unsigned char)*s & 0xC0) != 0x80;
	return n;
}

static void hit_of(struct ask_hit *h, const struct entry *x, double score)
{
	ask_key(x, h->key);
	h->score = score;
}

int main(void)
{
	setenv("GLASSINE_PLANNER_TODAY", "2026-03-11", 1);

	/* ---- the question (FR-040) ---- */
	{
		char q[1300];
		ask_question("when did I last go to the dentist?", q, sizeof q);
		CHECK_STR(q, "when did I last go to the dentist");
		ask_question("  what about the shelf ? ", q, sizeof q);
		CHECK_STR(q, "what about the shelf");
		ask_question("really??", q, sizeof q);
		CHECK_STR(q, "really");
		ask_question("the question mark inside? stays, and the end?", q, sizeof q);
		CHECK_STR(q, "the question mark inside? stays, and the end");
		CHECK_INT(ask_question("?", q, sizeof q), 0);
		CHECK_INT(ask_question("   ", q, sizeof q), 0);
		CHECK_INT(ask_question(NULL, q, sizeof q), 0);
		/* the last 300 characters, never cutting a sequence: 400 characters with umlauts */
		char big[2000] = "", tail[2000] = "";
		for (int i = 0; i < 400; i++)
			strcat(big, i % 7 == 0 ? "ä" : i % 5 == 0 ? "ß" : "x");
		strcat(big, "?");
		size_t n = ask_question(big, q, sizeof q);
		CHECK_INT(chars(q), 300);
		CHECK(utf8_ok(q) && n == strlen(q));
		for (int i = 100; i < 400; i++)
			strcat(tail, i % 7 == 0 ? "ä" : i % 5 == 0 ? "ß" : "x");
		CHECK_STR(q, tail);
		/* a short buffer cuts on a boundary */
		char small[10];
		ask_question("ääääääääää", small, sizeof small);
		CHECK(utf8_ok(small));
		CHECK_INT(chars(small), 4);
	}

	/* ---- the rules (FR-043e, FR-047, SC-006) ---- */
	{
		CHECK(ask_writing(true, false, 5000, 0, 1200));      /* the pen down */
		CHECK(ask_writing(false, true, 5000, 0, 1200));      /* a title or text being written */
		CHECK(ask_writing(false, false, 5000, 4500, 1200));  /* the pause not over */
		CHECK(!ask_writing(false, false, 6000, 4500, 1200));
		CHECK(!ask_writing(false, false, 6000, 0, 1200));
		CHECK(ask_due(0, 0, 100000, 0, false));              /* daily: never done */
		CHECK(!ask_due(0, 100000 - 3600, 100000, 0, false));
		CHECK(ask_due(0, 100000 - 86400, 100000, 0, false));
		CHECK(!ask_due(2, 100000 - 3599, 100000, 0, false)); /* hourly */
		CHECK(ask_due(2, 100000 - 3600, 100000, 0, false));
		CHECK(!ask_due(1, 0, 100000, 1000, false));          /* on idle or charging: not idle, not charging */
		CHECK(ask_due(1, 0, 100000, ASK_IDLE_MS, false));
		CHECK(ask_due(1, 0, 100000, 0, true));
		CHECK(!ask_due(1, 100000 - 60, 100000, ASK_IDLE_MS, true)); /* not more often than the spacing */
		CHECK(!ask_due(3, 0, 1000000000, ASK_IDLE_MS, true)); /* only when asked: never by itself */
		CHECK(ask_resub_ok(ASK_IDLE_MS, false) && ask_resub_ok(0, true) && !ask_resub_ok(0, false));
		CHECK_INT(ask_timeout_ms(0), 600000);
		CHECK_INT(ask_timeout_ms(1), 120000);
		CHECK_INT(ask_timeout_ms(4), 1800000);
		CHECK(ask_slept(1000, 1000, 11000, 71000));          /* the boottime ran on while the monotonic clock stood still */
		CHECK(!ask_slept(1000, 1000, 11000, 11100));
	}

	struct look L;
	look_init(&L, "white");
	int day = day_today();

	/* ---- the documents (FR-044) ---- */
	{
		struct store s;
		store_init(&s, NULL);
		struct entry *ev = event(&s, day, "dentist check", 9 * 60, 10 * 60);
		field_set_value(&ev->xf[EF_WHERE - 1], "Müller Straße 4", NULL, 0);
		field_set_value(&ev->xf[EF_NOTES - 1], "bring the card", NULL, 0);
		struct entry *a = write_entry(&s, day, "light on the kitchen wall", 1000, 0);
		struct entry *nt = write_entry(&s, day, "a quick visit, no new fillings", 2000, ev->id);
		struct entry *td = todo(&s, day, "buy a softer toothbrush");
		struct entry *empty = write_entry(&s, day, "", 3000, 0);
		struct entry *sl = store_add(&s, E_NOTE, (struct period){ P_DAY, day });
		strcpy(sl->slot, "morning");
		field_set_value(&sl->f, "slot note words", NULL, 0);
		CHECK(a && nt && td && ev && sl);
		struct ask_doc *d = NULL;
		int n = ask_docs(&s, &d);
		(void)empty;
		CHECK_INT(n, 4); /* the entry, the note, the event, the to-do: not the slot's note, not an empty one */
		bool seen[4] = { 0 };
		for (int i = 0; i < n; i++) {
			if (!strcmp(d[i].text, "light on the kitchen wall")) {
				seen[0] = true;
				CHECK_STR(d[i].kind, "entry");
				CHECK_STR(d[i].day, "2026-03-11");
				CHECK(!d[i].ev[0]);
			}
			if (!strcmp(d[i].text, "a quick visit, no new fillings")) {
				seen[1] = true;
				CHECK_STR(d[i].kind, "note");
				CHECK_STR(d[i].ev, ev->uid);
			}
			if (strstr(d[i].text, "dentist check")) { /* title, its notes, its place */
				seen[2] = true;
				CHECK_STR(d[i].kind, "event");
				CHECK_STR(d[i].text, "dentist check\nbring the card\nMüller Straße 4");
			}
			if (!strcmp(d[i].text, "buy a softer toothbrush")) {
				seen[3] = true;
				CHECK_STR(d[i].kind, "todo");
			}
			CHECK(strlen(d[i].key) == 16 && utf8_ok(d[i].text));
		}
		CHECK(seen[0] && seen[1] && seen[2] && seen[3]);
		/* the keys are one per entry and stable */
		char k1[ASK_KEY], k2[ASK_KEY];
		ask_key(a, k1), ask_key(a, k2);
		CHECK_STR(k1, k2);
		ask_key(nt, k2);
		CHECK(strcmp(k1, k2));
		ask_docs_free(d, n);

		/* what changed since the last batch (FR-047) */
		struct ask_idx x;
		ask_idx_load(&x, NULL);
		struct ask_plan p;
		ask_plan_make(&s, &x, false, &p);
		CHECK_INT(p.nchg, 4);
		CHECK_INT(p.ngone, 0);
		for (int i = 0; i < p.nchg; i++)
			ask_idx_put(&x, p.docs[p.chg[i]].key, p.docs[p.chg[i]].hash, p.docs[p.chg[i]].dayn);
		ask_plan_free(&p);
		ask_plan_make(&s, &x, false, &p);
		CHECK_INT(p.nchg, 0);
		CHECK_INT(p.ngone, 0);
		ask_plan_free(&p);
		ask_plan_make(&s, &x, true, &p); /* a resubmission: everything */
		CHECK_INT(p.nchg, 4);
		ask_plan_free(&p);
		field_set_value(&a->f, "light on the kitchen wall, again", NULL, 0);
		char tk[ASK_KEY], nk[ASK_KEY];
		ask_key(td, tk); /* before the delete: it frees the entry */
		store_delete(&s, td->id);
		struct pl_cal hid = { "/me/hid/", "Hidden", "x", CK_EVENT | CK_TODO | CK_JOURNAL, false, false, true };
		ask_key(nt, nk);
		store_cal_set(&s, &hid);
		store_cal_show(&s, "/me/hid/", false);
		strcpy(nt->cal, "/me/hid/"); /* in a calendar the person hid: not handed over any more */
		ask_plan_make(&s, &x, false, &p);
		CHECK_INT(p.nchg, 1); /* the changed words */
		CHECK_INT(p.ngone, 2); /* the deleted to-do, the hidden note */
		CHECK((!strcmp(p.gone[0], tk) && !strcmp(p.gone[1], nk)) || (!strcmp(p.gone[1], tk) && !strcmp(p.gone[0], nk)));
		ask_plan_free(&p);
		/* the foot: the date of the newest entry handed over */
		CHECK_INT(ask_idx_newest(&x), day);
		ask_idx_free(&x);
		store_free(&s);
	}

	/* ---- the index's file: ids and hashes, never text ---- */
	{
		char dir[] = "/tmp/plask.XXXXXX";
		CHECK(mkdtemp(dir) != NULL);
		struct ask_idx x;
		ask_idx_load(&x, dir);
		ask_idx_put(&x, "00000000000000aa", 0x1234, 20500);
		ask_idx_put(&x, "00000000000000bb", 0x5678, 20501);
		ask_idx_del(&x, "00000000000000aa");
		x.last = 12345;
		CHECK(ask_idx_save(&x));
		ask_idx_free(&x);
		struct ask_idx y;
		CHECK(ask_idx_load(&y, dir));
		CHECK_INT(y.n, 1);
		CHECK_INT(y.last, 12345);
		const struct ask_ix *f = ask_idx_find(&y, "00000000000000bb");
		CHECK(f && f->hash == 0x5678 && f->day == 20501);
		CHECK(!ask_idx_find(&y, "00000000000000aa"));
		ask_idx_free(&y);
		char p[128];
		snprintf(p, sizeof p, "%s/ask.idx", dir);
		unlink(p);
		snprintf(p, sizeof p, "%s", dir);
		rmdir(p);
	}

	/* ---- the note's contents from an answer (FR-041, FR-045) ---- */
	{
		struct store s;
		store_init(&s, NULL);
		struct entry *asked = write_entry(&s, day, "when did I last go to the dentist?", 9000, 0);
		struct entry *ev = event(&s, day - 2, "dentist check", 8 * 60 + 30, 9 * 60);
		struct entry *many[14];
		struct ask_hit hit[24];
		int nh = 0;
		hit_of(&hit[nh++], asked, 0.99); /* the question itself is the best answer: never its own result (FR-045) */
		for (int i = 0; i < 12; i++) {
			char t[160];
			snprintf(t, sizeof t, "toothache number %d: called for an appointment, they could see me on the ninth, and the brush head was too hard", i);
			many[i] = write_entry(&s, day - 1 - i % 5, t, 1000 + i, 0);
			hit_of(&hit[nh++], many[i], 0.9 - i * 0.01);
		}
		snprintf(hit[nh].key, ASK_KEY, "ffffffffffffffff"); /* one the planner no longer has (FR-045) */
		hit[nh++].score = 0.5;
		hit_of(&hit[nh++], ev, 0.4);
		struct ask_state st = { 40, 0, 0, false, true };
		struct ask_note n;
		memset(&n, 0, sizeof n);
		ask_note_build(&s, hit, nh, &st, asked->id, day, &n);
		CHECK_INT(n.how, AH_RESULTS);
		CHECK_INT(n.n, 13); /* 12 entries and the event: not the asked entry, not the unknown id */
		for (int i = 0; i < n.n; i++)
			CHECK(n.row[i].id != asked->id && store_get(&s, n.row[i].id));
		CHECK(n.row[0].id == many[0]->id && n.row[11].id == many[11]->id); /* the answer's order */
		CHECK_STR(n.row[0].kind, "Entry");
		CHECK_STR(n.row[12].kind, "Event");
		CHECK_STR(n.row[12].text, "dentist check · 08:30–09:00");
		CHECK_INT(n.row[0].day, day - 1);
		CHECK(chars(n.row[0].text) <= ASK_EXCERPT + 1 && strstr(n.row[0].text, "…") && utf8_ok(n.row[0].text)); /* about 80 characters */
		CHECK_INT(ask_note_shown(&n), 8); /* at most 8, then More */
		CHECK(ask_note_more(&n));
		ask_note_more_tap(&n);
		CHECK_INT(ask_note_shown(&n), 13);
		CHECK(!ask_note_more(&n));
		/* nothing found, an empty index */
		ask_note_build(&s, hit, 1, &st, asked->id, day, &n);
		CHECK_INT(n.how, AH_NOTHING);
		CHECK_INT(n.foot_day, day);
		struct ask_state none = { 0, 0, 0, false, true };
		ask_note_build(&s, NULL, 0, &none, asked->id, day, &n);
		CHECK_INT(n.how, AH_EMPTY);
		CHECK_INT(n.foot_day, 0);
		/* an entry in a hidden calendar, or a to-do that is done, and the notes' headings */
		struct entry *td = todo(&s, day - 3, "order floss");
		td->done = true;
		struct entry *nt = write_entry(&s, day - 4, "she said the left side needs more care", 500, ev->id);
		struct ask_hit h2[2];
		hit_of(&h2[0], td, 0.8), hit_of(&h2[1], nt, 0.7);
		ask_note_build(&s, h2, 2, &st, asked->id, day, &n);
		CHECK_INT(n.n, 2);
		CHECK(n.row[0].done && !strcmp(n.row[0].kind, "To-do") && !strcmp(n.row[0].text, "order floss"));
		CHECK_STR(n.row[1].kind, "Note");
		CHECK(!strncmp(n.row[1].text, "on dentist check · she said", 27));
		struct pl_cal hid = { "/me/hid/", "Hidden", "x", CK_EVENT | CK_TODO | CK_JOURNAL, false, false, true };
		store_cal_set(&s, &hid);
		store_cal_show(&s, "/me/hid/", false);
		strcpy(td->cal, "/me/hid/");
		ask_note_build(&s, h2, 2, &st, asked->id, day, &n);
		CHECK_INT(n.n, 1); /* hidden since: left out */
		store_free(&s);
	}

	/* ---- the note on the page, and the ways it ends ---- */
	for (int land = 0; land < 2; land++) {
		struct store s;
		store_init(&s, NULL);
		struct entry *a = write_entry(&s, day, "light on the kitchen wall again, made soup", 1000, 0);
		struct entry *q = write_entry(&s, day, "when did I last go to the dentist?", 2000, 0);
		struct entry *blank = write_entry(&s, day, "", 3000, 0);
		(void)blank;
		struct entry *res[10];
		struct ask_hit hit[10];
		for (int i = 0; i < 10; i++) {
			char t[100];
			snprintf(t, sizeof t, "toothache again, result %d", i);
			res[i] = write_entry(&s, day - 1 - i, t, 100 + i, 0);
			hit_of(&hit[i], res[i], 0.9 - i * 0.01);
		}
		CHECK(a && q);
		double W = land ? 936 : 702, H = land ? 702 : 884;
		cairo_surface_t *before = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)W, (int)H),
				*mid = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)W, (int)H),
				*after = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)W, (int)H);
		struct view v = { .per = period_of(P_DAY, day), .today = day, .W = W, .H = H, .hidden_kind = -1 };
		view_journal_open(&v, day);
		paint(&v, &s, &L, before);
		char *ics0 = store_ics(&s);
		double scroll0 = v.scroll;
		/* the card of the entry asked: Ask only on an entry with a reading (FR-039) */
		v.jr_entry = q->id, v.ov = OV_ENTRY;
		paint(&v, &s, &L, mid);
		CHECK(find(&v, A_JR_ASK, -1) != NULL);
		/* Ask: the card goes, nothing is shown while the answer is on its way */
		view_ask_begin(&v, q->id, 7);
		paint(&v, &s, &L, mid);
		CHECK(v.ov == OV_ASK && v.note.how == AH_WAIT);
		CHECK(!find(&v, A_ASK_RES, -1) && !find(&v, A_ASK_MORE, -1));
		/* an answer to another question is not wanted */
		struct ask_note n;
		memset(&n, 0, sizeof n);
		n.seq = 6;
		ask_note_build(&s, hit, 10, &(struct ask_state){ 20, 0, 0, false, true }, q->id, day, &n);
		CHECK(!view_ask_show(&v, &n));
		n.seq = 7;
		CHECK(view_ask_show(&v, &n));
		paint(&v, &s, &L, mid);
		CHECK(!same(before, mid));
		/* at the right, just below the asked entry, never over it (FR-041) */
		const struct jrow *row = NULL;
		for (int i = 0; i < v.njr; i++)
			if (v.jr[i].id == q->id)
				row = &v.jr[i];
		CHECK(row != NULL);
		CHECK(v.note.y >= row->y1 + 6 - 0.5);
		CHECK(fabs(v.note.x + v.note.w - (W - 10)) < 1);
		CHECK(v.note.w < W * 0.7 && v.note.w > W * 0.45);
		CHECK(v.note.y + v.note.h <= H + v.scroll);
		/* its results: at most 8, then More; each a target that opens it; the page behind it can't be hit */
		CHECK(count(&v, A_ASK_RES) <= 8 && count(&v, A_ASK_RES) >= 1);
		CHECK(find(&v, A_ASK_MORE, -1) != NULL);
		const struct vhit *r0 = find(&v, A_ASK_RES, -1);
		CHECK(r0 && r0->id == res[0]->id);
		CHECK(view_hit(&v, v.note.x + 20, v.note.y + 60) != NULL && view_hit(&v, v.note.x + 20, v.note.y + 60)->a != A_ASK_OUT);
		const struct vhit *out = view_hit(&v, 20, V_BAR + 20); /* under the header bar, which keeps answering */
		CHECK(out && out->a == A_ASK_OUT); /* a tap anywhere else only takes it away */
		/* More: the next 8 */
		view_ask_more(&v);
		paint(&v, &s, &L, mid);
		CHECK_INT(v.note.shown, 10);
		CHECK(!find(&v, A_ASK_MORE, -1));
		CHECK(count(&v, A_ASK_RES) >= 8);
		if (v.note_max > 0) { /* too long for the room: its results scroll inside it */
			CHECK(view_ask_scroll(&v, 40) && v.note.scroll > 0);
			CHECK(view_ask_scroll(&v, -1000) && v.note.scroll == 0);
		}
		/* every way it ends (FR-043): the page is as it was, byte for byte, and the store untouched */
		for (int how = 0; how < 5; how++) {
			view_ask_begin(&v, q->id, 8);
			memset(&n, 0, sizeof n);
			n.seq = 8;
			ask_note_build(&s, hit, 10, &(struct ask_state){ 20, 0, 0, false, true }, q->id, day, &n);
			CHECK(view_ask_show(&v, &n));
			paint(&v, &s, &L, mid);
			CHECK(v.ov == OV_ASK);
			if (how == 0) /* (a) the pen down on the page */
				CHECK(view_journal_pen(&v));
			else if (how == 1) /* (c) a tap outside it (A_ASK_OUT) */
				CHECK(view_ask_close(&v));
			else if (how == 2) { /* (d) asking again on any entry: the new note replaces it */
				view_ask_begin(&v, a->id, 9);
				CHECK(v.ov == OV_ASK && v.note.how == AH_WAIT && v.note.asked == a->id);
				CHECK(view_ask_close(&v));
			} else if (how == 3) { /* (e) its time, or the system's sleep: the same ending */
				CHECK(view_ask_close(&v));
			} else { /* (b) the page turned: the view moves on, the note with it */
				CHECK(view_ask_close(&v));
				v.per = period_of(P_DAY, day);
			}
			CHECK(v.ov == OV_NONE && v.note.how == AH_NONE);
			CHECK(v.scroll == scroll0);
			paint(&v, &s, &L, after);
			CHECK(same(before, after));
			char *ics1 = store_ics(&s);
			CHECK_STR(ics1, ics0);
			free(ics1);
			CHECK(store_get(&s, q->id)->f.ns == 1 && !strcmp(store_get(&s, q->id)->f.value, "when did I last go to the dentist?"));
		}
		/* closing a note that isn't there does nothing */
		CHECK(!view_ask_close(&v));
		free(ics0);
		cairo_surface_destroy(before), cairo_surface_destroy(mid), cairo_surface_destroy(after);
		store_free(&s);
	}

	/* ---- the note lies inside the page and below the asked entry's last line, whatever the entry's place (FR-041) ---- */
	for (int land = 0; land < 2; land++)
		for (int fill = 0; fill < 3; fill++) { /* 0: an entry near the top; 1: in the middle; 2: after a page full of entries */
			struct store s;
			store_init(&s, NULL);
			int nfill = fill == 0 ? 0 : fill == 1 ? 4 : 14;
			for (int i = 0; i < nfill; i++)
				write_entry(&s, day, "an earlier line of the day, long enough to fill two ruled lines of the page here", 100 + i, 0);
			struct entry *q = write_entry(&s, day, "when was the dentist last?", 9000, 0);
			struct entry *res[10];
			struct ask_hit hit[10];
			for (int i = 0; i < 10; i++) {
				char tx[80];
				snprintf(tx, sizeof tx, "check-up number %d at the dentist", i);
				res[i] = write_entry(&s, day - 1 - i, tx, 10 + i, 0);
				hit_of(&hit[i], res[i], 0.9 - i * 0.05);
			}
			double W = land ? 936 : 702, H = land ? 662 : 896; /* the page area: the screen less its status bar */
			cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)W, (int)H);
			struct view v = { .per = period_of(P_DAY, day), .today = day, .W = W, .H = H, .land = land, .hidden_kind = -1 };
			view_journal_open(&v, day);
			for (int more = 0; more < 2; more++) {
				v.jr_entry = q->id, v.jr_to = q->id;
				view_ask_begin(&v, q->id, 1 + more);
				struct ask_note n;
				memset(&n, 0, sizeof n);
				n.seq = 1 + more;
				ask_note_build(&s, hit, 10, &(struct ask_state){ 40, 0, 0, false, true }, q->id, day, &n);
				if (more)
					ask_note_more_tap(&n);
				CHECK(view_ask_show(&v, &n));
				paint(&v, &s, &L, sf);
				const struct jrow *row = NULL;
				for (int i = 0; i < v.njr; i++)
					if (v.jr[i].id == q->id)
						row = &v.jr[i];
				CHECK(row != NULL);
				if (row) {
					CHECK(v.note.y >= row->y1); /* below its last line, never over it */
					CHECK(v.note.y >= v.scroll && v.note.y + v.note.h <= H + v.scroll); /* inside the page */
					CHECK(v.note.x >= 0 && v.note.x + v.note.w <= W);
					CHECK(count(&v, A_ASK_RES) >= 1);
				}
				if (fill == 0 && !more) /* free paper below: eight, then More (portrait) */
					CHECK(land || (count(&v, A_ASK_RES) == 8 && find(&v, A_ASK_MORE, -1)));
				view_ask_close(&v);
			}
			cairo_surface_destroy(sf);
			store_free(&s);
		}

	/* ---- turned, the board's page (journal.ask.landscape, ask-more): an entry of one line, the question below it, the
	 * note's room from there to the page's foot; five results of that board's heights fit, then More. The room is
	 * what the page leaves below the asked entry, so a page with more above it shows fewer: as many as fit, then More ---- */
	for (int above = 0; above < 3; above++) {
		struct store s;
		store_init(&s, NULL);
		for (int i = 0; i < above; i++)
			write_entry(&s, day, "an earlier line of the day", 100 + i, 0);
		struct entry *q = write_entry(&s, day, "when was the dentist last?", 9000, 0);
		struct entry *res[8];
		struct ask_hit hit[8];
		static const char *const T[8] = {
			"on dentist check - she said the left side needs more care. a softer brush head, and floss every evening.",
			"dentist check - 08:30-09:00", "toothache again. called for an appointment, they could see me on the ninth.",
			"buy a softer toothbrush", "too many sweets at the party. my teeth hurt, remember to ask about it.",
			"a sixth thing", "a seventh thing", "an eighth thing"
		};
		for (int i = 0; i < 8; i++) {
			res[i] = write_entry(&s, day - 1 - i, T[i], 10 + i, 0);
			hit_of(&hit[i], res[i], 0.9 - i * 0.05);
		}
		cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 936, 662);
		struct view v = { .per = period_of(P_DAY, day), .today = day, .W = 936, .H = 662, .land = true, .hidden_kind = -1 };
		view_journal_open(&v, day);
		v.jr_entry = q->id, v.jr_to = q->id;
		view_ask_begin(&v, q->id, 1);
		struct ask_note n;
		memset(&n, 0, sizeof n);
		n.seq = 1;
		ask_note_build(&s, hit, 8, &(struct ask_state){ 40, 0, 0, false, true }, q->id, day, &n);
		CHECK(view_ask_show(&v, &n));
		paint(&v, &s, &L, sf);
		const struct jrow *row = NULL;
		for (int i = 0; i < v.njr; i++)
			if (v.jr[i].id == q->id)
				row = &v.jr[i];
		CHECK(row != NULL);
		if (row) {
			double room = v.H + v.scroll - (row->y1 + 6) - 14;
			CHECK(v.note.h <= room + 0.5 || v.note_vis == 1);
			if (above <= 1) /* the board's page: one earlier line at most; the always-shown header bar takes a row's worth of room */
				CHECK(v.note_vis >= 4 && count(&v, A_ASK_RES) == v.note_vis && (v.note_vis == 8 || find(&v, A_ASK_MORE, -1)));
			if (above == 1) /* the board's page: four or five, then More */
				CHECK(v.note_vis == 4 || v.note_vis == 5);
		}
		cairo_surface_destroy(sf);
		store_free(&s);
	}

	/* ---- the card: no Ask without a reading (FR-039) ---- */
	{
		struct store s;
		store_init(&s, NULL);
		struct entry *a = write_entry(&s, day, "a long walk after dinner", 1000, 0);
		struct fmake mk = { E_JOURNAL, { P_DAY, day }, "", 0 };
		struct pl_point pt[2] = { { 2, 20, 0.5f, 0 }, { 40, 21, 0.5f, 8 } };
		uint32_t id = 0;
		struct entry *b = field_stroke(&s, &id, 0, &mk, 1, pt, 2); /* a drawing: a stroke, no reading */
		CHECK(a && b);
		b->age = 2000;
		cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 702, 884);
		cairo_t *cr = cairo_create(sf);
		struct view v = { .per = period_of(P_DAY, day), .today = day, .W = 702, .H = 884, .hidden_kind = -1 };
		view_journal_open(&v, day);
		v.jr_entry = a->id, v.ov = OV_ENTRY;
		view_layout(&v, &s, &L, cr);
		CHECK(find(&v, A_JR_ASK, -1) && find(&v, A_JR_TYPE, -1));
		v.jr_entry = b->id;
		view_layout(&v, &s, &L, cr);
		CHECK(!find(&v, A_JR_ASK, -1) && find(&v, A_JR_TYPE, -1));
		cairo_destroy(cr);
		cairo_surface_destroy(sf);
		store_free(&s);
	}

	/* ---- what a result opens (FR-046) ---- */
	{
		struct store s;
		store_init(&s, NULL);
		struct entry *ev = event(&s, day - 2, "dentist check", 9 * 60, 10 * 60);
		struct entry *je = write_entry(&s, day - 5, "toothache again", 100, 0);
		struct entry *nt = write_entry(&s, day - 3, "she said the left side needs more care", 200, ev->id);
		struct entry *td = todo(&s, day - 1, "order floss");
		struct view v = { .per = period_of(P_DAY, day), .today = day, .W = 702, .H = 884, .hidden_kind = -1 };
		bool ok = false;
		view_journal_open(&v, day);
		view_ask_begin(&v, je->id, 1);
		CHECK_INT(view_ask_open(&v, &s, je->id, &ok), 0); /* a journal entry: on its journal page */
		CHECK(ok && v.journal && v.per.kind == P_DAY && v.per.start == day - 5 && v.jr_to == je->id && v.ov == OV_NONE);
		view_journal_open(&v, day);
		view_ask_begin(&v, je->id, 2);
		view_ask_open(&v, &s, nt->id, &ok); /* an event note: on its page */
		CHECK(ok && v.journal && v.per.start == day - 3 && v.jr_to == nt->id && v.ov == OV_NONE);
		view_journal_open(&v, day);
		view_ask_begin(&v, je->id, 3);
		view_ask_open(&v, &s, ev->id, &ok); /* an event: on its card, on its day */
		CHECK(ok && !v.journal && v.per.kind == P_DAY && v.per.start == day - 2 && v.ov == OV_CARD && v.title == ev->id);
		view_journal_open(&v, day);
		view_ask_begin(&v, je->id, 4);
		CHECK_INT(view_ask_open(&v, &s, td->id, &ok), (int)td->id); /* a to-do: its period's view, shown */
		CHECK(ok && !v.journal && v.per.kind == td->per.kind && v.per.start == td->per.start && v.ov == OV_NONE);
		CHECK(view_ask_open(&v, &s, 99999, &ok) == 0 && !ok); /* one that has gone */
		store_free(&s);
	}

	return t_done("ask");
}
