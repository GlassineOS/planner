/* SPDX-License-Identifier: GPL-2.0-or-later
 * The pim client's planner-thread side without a store: what a save sends, what the outbox
 * and the journal keep, and what the store's answers do, driven through pim_dispatch with
 * the answers posted by hand (the thread's context is never run, so no request goes out):
 *   - an object read as nothing (cut off, empty) keeps what it held and is never deleted;
 *   - one change of an object at a time; a newer one waits in the outbox, a DELETE after a
 *     PUT is not removed by the PUT's answer;
 *   - occurrences shown before the series' first save are in its object;
 *   - an earlier run's journal under this pid is replayed;
 *   - an entry no calendar takes, one the store refused and one deleted elsewhere while
 *     its page is open stay in the journal, and a refusal isn't sent again;
 *   - a mark read before its habit is written as it came;
 *   - showing entries made elsewhere writes nothing: laid out, their region's answer (before
 *     or after the first drawing), a layout kept with them by an earlier version; the
 *     person's ink in one is written with its layout. */
#include "../src/pim.c"
#include "../src/view.h"
#include "t.h"

static struct pim *mk(struct store *s, const char *dir)
{
	struct pim *p = g_new0(struct pim, 1);
	p->s = s;
	snprintf(p->outbox, sizeof p->outbox, "%s/pim-outbox", dir);
	p->efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
	g_mutex_init(&p->lock);
	p->ctx = g_main_context_new(); /* never run: the requests stay queued */
	s->pim = true, s->push = push, s->push_ud = p;
	p->ready = true;
	return p;
}

static void answer(struct pim *p, int kind, const char *href, bool del, unsigned long long hash, const char *text)
{
	struct msg *m = g_new0(struct msg, 1);
	m->kind = kind, m->del = del, m->hash = hash;
	snprintf(m->href, sizeof m->href, "%s", href);
	coll_of(href, m->coll, sizeof m->coll);
	snprintf(m->etag, sizeof m->etag, "\"e%llx\"", hash ^ 7);
	m->text = text ? g_strdup(text) : NULL;
	post(p, m);
}

static char *box(struct pim *p, const char *href)
{
	char f[PATH_MAX + 32];
	box_name(p, href, f, sizeof f);
	char *t = NULL;
	g_file_get_contents(f, &t, NULL, NULL);
	return t;
}

static int with_text(struct store *s, const char *v)
{
	int n = 0;
	for (int i = 0; i < s->n; i++)
		n += s->e[i]->f.value && !strcmp(s->e[i]->f.value, v);
	return n;
}

static struct entry *add(struct store *s, enum ekind k, const char *v)
{
	struct entry *e = store_add(s, k, period_of(P_DAY, 20000));
	if (e)
		field_set_value(&e->f, v, NULL, 0);
	return e;
}

static const struct pl_cal CAL = { "/u/cal/", "Cal", "", CK_EVENT | CK_TODO, false, false, false };

static const char OBJ[] = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Calendar Server//EN\r\n"
			  "BEGIN:VTODO\r\nUID:other-1@example.org\r\nDTSTAMP:20270301T080000Z\r\n"
			  "SUMMARY:from elsewhere\r\nEND:VTODO\r\nEND:VCALENDAR\r\n";

int main(void)
{
	char root[] = "/tmp/pl-pimq-XXXXXX";
	CHECK(mkdtemp(root) != NULL);
	char dir[600];
	int k = 0;
#define FRESH() (snprintf(dir, sizeof dir, "%s/%d", root, k++), mkdir(dir, 0700))

	/* an object of another app read as nothing: kept, never deleted */
	{
		FRESH();
		struct store s;
		store_init(&s, dir);
		struct pim *p = mk(&s, dir);
		store_cal_set(&s, &CAL);
		answer(p, M_ITEM, "/u/cal/other.ics", false, 1, OBJ);
		pim_dispatch(p);
		CHECK_INT(with_text(&s, "from elsewhere"), 1);
		static const char *const CUT[] = { "BEGIN:VCALENDAR\r\nBEGIN:VTODO\r\nUID:oth", "",
						   "BEGIN:VCALENDAR\r\nBEGIN:VFREEBUSY\r\nUID:f\r\nEND:VFREEBUSY\r\nEND:VCALENDAR\r\n" };
		for (int i = 0; i < 3; i++) {
			answer(p, M_ITEM, "/u/cal/other.ics", false, 2 + i, CUT[i]);
			pim_dispatch(p);
			CHECK_INT(with_text(&s, "from elsewhere"), 1);
			CHECK(store_save(&s));
			struct base *b = base_find(p, "/u/cal/other.ics");
			CHECK(b && !b->deleting && !b->pending);
		}
		store_free(&s);
	}

	/* one change at a time: a DELETE after a PUT waits, and the PUT's answer keeps it */
	{
		FRESH();
		struct store s;
		store_init(&s, dir);
		struct pim *p = mk(&s, dir);
		store_cal_set(&s, &CAL);
		store_cal_defaults(&s, "/u/cal/", "/u/cal/", "");
		struct entry *e = add(&s, E_TODO, "first");
		CHECK(store_save(&s));
		char href[PL_HREF];
		snprintf(href, sizeof href, "%s", e->item);
		struct base *b = base_find(p, href);
		CHECK(*href && b && b->pending == 1);
		unsigned long long h1 = b ? b->hash : 0;
		field_set_value(&e->f, "second", NULL, 0);
		CHECK(store_save(&s));
		b = base_find(p, href);
		CHECK(b && b->pending == 1 && b->again && b->hash == h1); /* not sent: after the first */
		char *t = box(p, href);
		CHECK(t && strstr(t, "second")); /* kept meanwhile */
		g_free(t);
		store_delete(&s, e->id);
		CHECK(store_save(&s));
		t = box(p, href);
		CHECK(t && !strncmp(t, "DELETE\n", 7));
		g_free(t);
		answer(p, M_SENT, href, false, h1, NULL); /* the first PUT arrived */
		CHECK(pim_dispatch(p) & PIM_SAVE);
		t = box(p, href);
		CHECK(t && !strncmp(t, "DELETE\n", 7)); /* the DELETE is still kept */
		g_free(t);
		CHECK(store_save(&s));
		b = base_find(p, href);
		CHECK(b && b->deleting && b->pending == 1);
		answer(p, M_SENT, href, true, b ? b->hash : 0, NULL);
		pim_dispatch(p);
		CHECK(base_find(p, href) == NULL);
		CHECK(box(p, href) == NULL);
		/* a change from elsewhere while one made here is on its way: the one made here decides */
		struct entry *f = add(&s, E_TODO, "mine");
		CHECK(store_save(&s));
		snprintf(href, sizeof href, "%s", f->item);
		char other[256];
		snprintf(other, sizeof other, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VTODO\r\nUID:%s\r\nSUMMARY:theirs\r\nEND:VTODO\r\nEND:VCALENDAR\r\n",
			 f->uid);
		answer(p, M_ITEM, href, false, 99, other);
		pim_dispatch(p);
		CHECK_INT(with_text(&s, "mine"), 1);
		CHECK_INT(with_text(&s, "theirs"), 0);
		store_free(&s);
	}

	/* the occurrences shown before the series' first save are in its object */
	{
		FRESH();
		struct store s;
		store_init(&s, dir);
		mk(&s, dir);
		struct pl_cal c = CAL;
		c.kinds = CK_EVENT;
		store_cal_set(&s, &c);
		store_cal_defaults(&s, "/u/cal/", "", "");
		CHECK(store_parse_ics(&s, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VEVENT\r\nUID:weekly-1\r\nDTSTART:20270304T100000\r\n"
					  "DTEND:20270304T110000\r\nRRULE:FREQ=WEEKLY\r\nSUMMARY:weekly\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"));
		struct entry *ev[16];
		int n = store_events(&s, s.e[s.n - 1]->per.start + 7, ev, 16); /* an occurrence shown */
		CHECK(n == 1 && s.nph > 0);
		CHECK(store_save(&s));
		const char *it = s.e[s.n - 1]->item;
		CHECK(*it);
		for (int i = 0; i < s.nph; i++)
			CHECK(!strcmp(s.ph[i]->item, it));
		store_free(&s);
	}

	/* an earlier run's journal under the same pid (a restart), and what no calendar takes */
	{
		FRESH();
		struct store a;
		store_init(&a, dir);
		a.pim = true;
		struct entry *e = add(&a, E_TODO, "before the reboot");
		store_note(&a, e->id);
		store_free(&a);
		struct store s;
		store_init(&s, dir);
		struct pim *p = mk(&s, dir);
		p->ready = false;
		store_load(&s);
		struct pl_cal c = CAL;
		c.kinds = CK_EVENT; /* takes no to-dos */
		store_cal_set(&s, &c);
		store_cal_defaults(&s, "/u/cal/", "", "");
		answer(p, M_READY, "", false, 0, NULL);
		pim_dispatch(p);
		CHECK_INT(with_text(&s, "before the reboot"), 1);
		CHECK(store_save(&s));
		struct entry *x = NULL;
		for (int i = 0; i < s.n; i++)
			if (s.e[i]->f.value && !strcmp(s.e[i]->f.value, "before the reboot"))
				x = s.e[i];
		CHECK(x && !x->item[0]); /* nowhere to go */
		struct store r;
		store_init(&r, dir);
		r.pim = true;
		store_load(&r);
		store_pim_replay(&r);
		CHECK_INT(with_text(&r, "before the reboot"), 1); /* still in the journal */
		store_free(&r);
		store_free(&s);
	}

	/* the store refused a new object: kept here, not offered again in this run */
	{
		FRESH();
		struct store s;
		store_init(&s, dir);
		struct pim *p = mk(&s, dir);
		store_cal_set(&s, &CAL);
		store_cal_defaults(&s, "/u/cal/", "/u/cal/", "");
		struct entry *e = add(&s, E_TODO, "refused");
		CHECK(store_save(&s));
		char href[PL_HREF];
		snprintf(href, sizeof href, "%s", e->item);
		struct base *b = base_find(p, href);
		answer(p, M_REFUSED, href, false, b ? b->hash : 0, NULL);
		answer(p, M_GONE, href, false, 0, NULL); /* the forced read: not there */
		int r = pim_dispatch(p);
		CHECK(store_save(&s) || !(r & PIM_SAVE));
		CHECK(!e->item[0] && !base_find(p, href)); /* not placed again */
		CHECK_INT(with_text(&s, "refused"), 1);
		struct store q;
		store_init(&q, dir);
		q.pim = true;
		store_load(&q);
		store_pim_replay(&q);
		CHECK_INT(with_text(&q, "refused"), 1); /* in the journal */
		store_free(&q);
		store_free(&s);
	}

	/* deleted elsewhere while its page is open: not written again before the answer */
	{
		FRESH();
		struct store s;
		store_init(&s, dir);
		struct pim *p = mk(&s, dir);
		store_cal_set(&s, &CAL);
		answer(p, M_ITEM, "/u/cal/other.ics", false, 1, OBJ);
		pim_dispatch(p);
		struct entry *e = NULL;
		for (int i = 0; i < s.n; i++)
			if (s.e[i]->f.value && !strcmp(s.e[i]->f.value, "from elsewhere"))
				e = s.e[i];
		CHECK(e != NULL);
		pim_watch(p, e ? e->id : 0);
		answer(p, M_GONE, "/u/cal/other.ics", false, 0, NULL);
		CHECK(pim_dispatch(p) & PIM_GONE);
		CHECK(store_save(&s));
		CHECK(base_find(p, "/u/cal/other.ics") == NULL); /* not written again */
		struct store q;
		store_init(&q, dir);
		q.pim = true;
		store_load(&q);
		store_pim_replay(&q);
		CHECK_INT(with_text(&q, "from elsewhere"), 1); /* kept until the answer */
		store_free(&q);
		pim_gone_answer(p, false); /* Close */
		CHECK(store_save(&s));
		CHECK_INT(with_text(&s, "from elsewhere"), 0);
		CHECK(base_find(p, "/u/cal/other.ics") == NULL);
		store_free(&s);
	}

	/* a mark read before its habit: written as it came */
	{
		FRESH();
		struct store s;
		store_init(&s, dir);
		struct pim *p = mk(&s, dir);
		struct pl_cal c = CAL;
		c.kinds = CK_JOURNAL;
		store_cal_set(&s, &c);
		answer(p, M_ITEM, "/u/cal/mark.ics", false, 1,
		       "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//GlassineOS//Planner//EN\r\nBEGIN:VJOURNAL\r\nUID:mark-1\r\n"
		       "DTSTAMP:20270301T080000Z\r\nDTSTART;VALUE=DATE:20270304\r\nX-GLASSINE-KIND:mark\r\nRELATED-TO:habit-1\r\n"
		       "END:VJOURNAL\r\nEND:VCALENDAR\r\n");
		pim_dispatch(p);
		struct base *b = base_find(p, "/u/cal/mark.ics");
		CHECK(b != NULL);
		char *t = store_item_ics(&s, "mark-1", "/u/cal/mark.ics");
		CHECK(t && strstr(t, "RELATED-TO:habit-1"));
		free(t);
		CHECK(store_save(&s));
		b = base_find(p, "/u/cal/mark.ics");
		CHECK(b && !b->pending); /* nothing sent */
		store_free(&s);
	}

	/* showing entries made elsewhere sends nothing (round 0: the region answers after the
	 * first drawing, 1: before it, 2: as an earlier version wrote it, with the region's spread
	 * layout kept, 3: then the person writes into it, which is sent with its layout) */
	for (int round = 0; round < 4; round++) {
		FRESH();
		struct store s;
		store_init(&s, dir);
		struct pim *p = mk(&s, dir);
		struct pl_cal c = CAL;
		c.kinds = CK_EVENT;
		store_cal_set(&s, &c);
		struct pl_word sp[3] = { { .start = 0, .len = 13, .set = true, .box = { 0, 14, 190, 30 } },
					 { .start = 14, .len = 3, .set = true, .box = { 260, 21, 50, 26 } },
					 { .start = 18, .len = 7, .set = true, .box = { 380, 22, 120, 28 } } };
		char words[512] = "";
		if (round == 2) {
			/* (the layout's property as written for a field of the planner's own) */
			struct store o;
			store_init(&o, NULL);
			struct entry *x = add(&o, E_EVENT, "Theaterkinder mit Omigret");
			if (x)
				field_set_words(&x->f, sp, 3);
			char *all = store_ics(&o), *l = all ? strstr(all, "X-GLASSINE-WORDS:") : NULL, *end = l;
			while (end && (end = strstr(end, "\r\n")) && end[2] == ' ')
				end += 2; /* (folded lines) */
			CHECK(end != NULL);
			if (end)
				snprintf(words, sizeof words, "%.*s\r\nX-GLASSINE-OUTSIDE:0+13 14+3 18+7\r\n", (int)(end - l), l);
			free(all);
			store_free(&o);
		}
		char ev[1200];
		snprintf(ev, sizeof ev,
			 "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Calendar Server//EN\r\nBEGIN:VEVENT\r\n"
			 "UID:theater-1@cloud.example.org\r\nDTSTAMP:20271201T080000Z\r\nDTSTART:20271204T150000\r\n"
			 "DTEND:20271204T170000\r\nSUMMARY:Theaterkinder mit Omigret\r\nLOCATION:Aula der Schule\r\n%s"
			 "END:VEVENT\r\nEND:VCALENDAR\r\n",
			 words);
		answer(p, M_ITEM, "/u/cal/theater.ics", false, 1, ev);
		pim_dispatch(p);
		struct entry *e = NULL;
		for (int i = 0; i < s.n; i++)
			if (s.e[i]->f.value && !strcmp(s.e[i]->f.value, "Theaterkinder mit Omigret"))
				e = s.e[i];
		CHECK(e != NULL);
		struct base *b = base_find(p, "/u/cal/theater.ics");
		CHECK(b && !b->pending);
		if (!e || !b)
			break;
		if (round == 2) /* the kept layout read back: spread */
			CHECK(e->f.nw == 3 && e->f.w[2].box[0] > 300);
		uint32_t id = e->id;
		if (round == 1 && !field_value_same(&s, id, EF_TITLE, e->f.value, sp, 3, 0, "st", 2))
			field_value(&s, &id, EF_TITLE, e->f.value, sp, 3, NULL, 0, "st", 2);
		struct period d = period_of(P_DAY, e->per.start);
		store_choose(&s, d, d.start, "day-agenda");
		struct look L;
		look_init(&L, "white");
		struct view v = { .per = d, .today = e->per.start, .W = 702, .H = 896, .hidden_kind = -1 };
		cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 702, 896);
		cairo_t *cr = cairo_create(sf);
		view_layout(&v, &s, &L, cr);
		view_paint(&v, &s, &L, cr);
		CHECK(e->f.nw == 3 && e->f.w[1].box[1] == e->f.w[0].box[1]); /* drawn typed, one line */
		if (round != 1 && !field_value_same(&s, id, EF_TITLE, e->f.value, sp, 3, 0, "st", 2))
			field_value(&s, &id, EF_TITLE, e->f.value, sp, 3, NULL, 0, "st", 2);
		view_layout(&v, &s, &L, cr);
		view_paint(&v, &s, &L, cr);
		CHECK(e->f.nw == 3 && e->f.w[2].box[1] == e->f.w[0].box[1]);
		CHECK(store_note(&s, id));
		CHECK(store_save(&s));
		b = base_find(p, "/u/cal/theater.ics");
		CHECK(b && b->pending == 0); /* nothing sent */
		CHECK(box(p, "/u/cal/theater.ics") == NULL);
		char *t = store_item_ics(&s, e->uid, "/u/cal/theater.ics");
		CHECK(t && !strstr(t, "X-GLASSINE-WORDS") && !strstr(t, "X-GLASSINE-STATE"));
		free(t);
		if (round == 3) {
			struct pl_point pt[2] = { { 300, 20, 0, 0.5f }, { 320, 22, 10, 0.5f } };
			field_add_stroke(&e->f, 1, pt, 2);
			uint32_t ks = 1;
			struct pl_word iw[4] = { sp[0], sp[1], sp[2], { .start = 26, .len = 3, .box = { 300, 14, 40, 30 } } };
			iw[3].ks = &ks, iw[3].nks = 1;
			id = e->id;
			field_value(&s, &id, EF_TITLE, "Theaterkinder mit Omigret und", iw, 4, NULL, 0, "st", 2);
			CHECK(store_save(&s));
			b = base_find(p, "/u/cal/theater.ics");
			CHECK(b && b->pending == 1); /* sent */
			char *o = box(p, "/u/cal/theater.ics");
			CHECK(o && strstr(o, "X-GLASSINE-INK") && strstr(o, "X-GLASSINE-WORDS"));
			g_free(o);
		}
		cairo_destroy(cr);
		cairo_surface_destroy(sf);
		store_free(&s);
	}

	char cmd[64];
	snprintf(cmd, sizeof cmd, "rm -rf %s", root);
	CHECK(system(cmd) == 0);
	return t_done("pim queue");
}
