// SPDX-License-Identifier: GPL-2.0-or-later
/* The journal's data (journal.h, spec 003). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "i18n.h"
#include "journal.h"

bool jr_is(const struct entry *x)
{
	return x->kind == E_JOURNAL || (x->kind == E_NOTE && x->outside && !x->slot[0]);
}

/* ---- the journal calendar ---- */

static bool takes(const struct pl_cal *c)
{
	return c && !c->ro && !c->jr_why[0] && CAL_TAKES(c, CK_JOURNAL);
}

bool jr_cal_takes(const struct pl_cal *c)
{
	return takes(c);
}

const char *jr_cal(const struct store *s)
{
	if (s->jcal[0] && takes(store_cal(s, s->jcal)))
		return s->jcal;
	for (int i = 0; i < s->ncal; i++)
		if (s->cals[i].local && takes(&s->cals[i]))
			return s->cals[i].href;
	return "";
}

void jr_cal_choose(struct store *s, const char *href)
{
	snprintf(s->jcal, sizeof s->jcal, "%s", href ? href : "");
}

int jr_cal_pending(const struct store *s, const char *href)
{
	int n = 0;
	for (int i = 0; i < s->n; i++)
		n += s->e[i]->kind == E_JOURNAL && strcmp(s->e[i]->cal, href ? href : "");
	return n;
}

bool jr_cal_move(struct store *s, const char *href)
{
	if (!href || !*href) {
		href = NULL;
		for (int i = 0; i < s->ncal; i++)
			if (s->cals[i].local && takes(&s->cals[i])) {
				href = s->cals[i].href;
				break;
			}
		if (!href) { /* no store: the planner's own file */
			jr_cal_choose(s, "");
			return true;
		}
	}
	if (!takes(store_cal(s, href)))
		return false;
	for (int i = 0; i < s->n; i++)
		if (s->e[i]->kind == E_JOURNAL && strcmp(s->e[i]->cal, href))
			store_cal_move(s, s->e[i]->id, href);
	jr_cal_choose(s, href);
	return true;
}

/* ---- a date's page ---- */

static int by_begun(const void *a, const void *b)
{
	const struct entry *x = *(struct entry *const *)a, *y = *(struct entry *const *)b;
	if (x->age != y->age)
		return x->age < y->age ? -1 : 1;
	return x->id < y->id ? -1 : x->id > y->id;
}

int jr_day(struct store *s, int day, struct entry **out, int max)
{
	int n = 0;
	for (int i = 0; i < s->n && n < max; i++) {
		struct entry *x = s->e[i];
		if (jr_is(x) && x->per.start == day && store_shown(s, x))
			out[n++] = x;
	}
	qsort(out, n, sizeof *out, by_begun);
	return n;
}

int jr_minute(const struct entry *x)
{
	time_t at = (time_t)x->age;
	struct tm tm;
	localtime_r(&at, &tm);
	return tm.tm_hour * 60 + tm.tm_min;
}

bool jr_day_fixed(const struct entry *x)
{
	return x->kind == E_JOURNAL && x->ev[0];
}

bool jr_move(struct store *s, struct entry *x, int day, int minute)
{
	if (!jr_is(x) || store_read_only(s, x) || minute < 0 || minute > 1439)
		return false;
	if (jr_day_fixed(x))
		day = x->per.start;
	int y, m, d;
	day_to_ymd(day, &y, &m, &d);
	struct tm tm = { .tm_year = y - 1900, .tm_mon = m - 1, .tm_mday = d, .tm_hour = minute / 60, .tm_min = minute % 60, .tm_isdst = -1 };
	long long at = (long long)mktime(&tm), last = at - 1;
	if (at / 60 == x->age / 60 && day == x->per.start)
		return false; /* the same minute of the same day: its seconds stay, and its place */
	for (int i = 0; i < s->n; i++) { /* others begun in that minute: the moved one comes after them */
		const struct entry *o = s->e[i];
		if (o != x && jr_is(o) && o->per.start == day && o->age >= at && o->age < at + 60 && o->age > last && store_shown(s, o))
			last = o->age;
	}
	if (last >= at)
		at = last + 1 > at + 59 ? at + 59 : last + 1;
	x->age = at;
	x->per = (struct period){ P_DAY, day };
	return true;
}

int jr_marks(struct store *s, int from, int to, bool *marks)
{
	int n = 0;
	for (int i = from; i <= to; i++)
		marks[i - from] = false;
	for (int i = 0; i < s->n; i++) {
		const struct entry *x = s->e[i];
		if (!jr_is(x) || x->per.start < from || x->per.start > to || !store_shown(s, x))
			continue;
		if (!marks[x->per.start - from])
			n++;
		marks[x->per.start - from] = true;
	}
	return n;
}

/* ---- event notes ---- */

static bool occ_of(const struct entry *ev)
{
	return ev->series || ev->has_rid;
}

/* x is a note of ev (an occurrence of a repeating event: of that occurrence) */
static bool note_of(const struct entry *x, const struct entry *ev)
{
	if (x->kind != E_JOURNAL || !x->ev[0] || ev->kind != E_EVENT || strcmp(x->ev, ev->uid))
		return false;
	if (x->ev_occ)
		return occ_of(ev) && ev->rid == x->ev_key;
	return !occ_of(ev);
}

static void title_of(const struct entry *ev, char *o, size_t n)
{
	snprintf(o, n, "%s", ev->f.value ? ev->f.value : "");
}

void jr_link(struct store *s, struct entry *x, const struct entry *ev)
{
	x->ev[0] = 0, x->ev_occ = false, x->ev_key = 0;
	if (!ev || ev->kind != E_EVENT)
		return;
	snprintf(x->ev, sizeof x->ev, "%s", ev->uid);
	if (occ_of(ev))
		x->ev_occ = true, x->ev_key = ev->rid;
	title_of(ev, x->head, sizeof x->head);
}

struct entry *jr_add(struct store *s, int day, const struct entry *ev)
{
	struct entry *x = store_add(s, E_JOURNAL, (struct period){ P_DAY, day });
	if (x)
		jr_link(s, x, ev);
	return x;
}

int jr_notes(struct store *s, const struct entry *ev, struct entry **out, int max)
{
	int n = 0;
	for (int i = 0; i < s->n && n < max; i++)
		if (note_of(s->e[i], ev) && store_shown(s, s->e[i]))
			out[n++] = s->e[i];
	qsort(out, n, sizeof *out, by_begun);
	return n;
}

struct entry *jr_note_event(struct store *s, const struct entry *note)
{
	if (note->kind != E_JOURNAL || !note->ev[0])
		return NULL;
	struct entry *e[128];
	int n = store_events(s, note->per.start, e, 128);
	for (int i = 0; i < n; i++)
		if (note_of(note, e[i]))
			return e[i];
	return NULL;
}

void jr_heading(struct store *s, const struct entry *note, char *o, size_t n)
{
	const struct entry *ev = jr_note_event(s, note);
	if (ev && ev->f.value)
		title_of(ev, o, n);
	else
		snprintf(o, n, "%s", note->head);
}

int jr_follow(struct store *s, const struct entry *ev, bool journal)
{
	if (ev->kind != E_EVENT || (!occ_of(ev) && (ev->rule || ev->nrdt)) || !ev->uid[0])
		return 0; /* a series' root: its occurrences' notes stay where they are (FR-020) */
	int n = 0;
	for (int i = 0; i < s->n; i++) {
		struct entry *x = s->e[i];
		if (!note_of(x, ev))
			continue;
		bool ch = false;
		if (x->per.start != ev->per.start && !store_read_only(s, x)) {
			x->per = (struct period){ P_DAY, ev->per.start };
			ch = true;
		}
		if (ev->f.value && strcmp(x->head, ev->f.value)) {
			title_of(ev, x->head, sizeof x->head);
			ch = true;
		}
		if (ch) {
			n++;
			if (journal)
				store_note(s, x->id);
		}
	}
	return n;
}

int jr_release(struct store *s, const struct entry *ev, bool keep, bool all)
{
	int n = 0;
	for (int i = 0; i < s->n; i++) {
		struct entry *x = s->e[i];
		bool mine = all ? x->kind == E_JOURNAL && x->ev[0] && !strcmp(x->ev, ev->uid) : note_of(x, ev);
		if (!mine)
			continue;
		if (!keep && store_read_only(s, x))
			continue;
		n++;
		if (keep) { /* a plain entry of its date, headed "Note on <title>" */
			if (ev->f.value)
				title_of(ev, x->head, sizeof x->head);
			x->ev[0] = 0, x->ev_occ = false, x->ev_key = 0;
		} else {
			store_delete(s, x->id);
			i--;
		}
	}
	return n;
}

static bool following_of(const struct entry *x, const struct entry *ev)
{
	return x->kind == E_JOURNAL && x->ev[0] && x->ev_occ && !strcmp(x->ev, ev->uid) && x->ev_key >= ev->rid;
}

int jr_following(struct store *s, const struct entry *ev)
{
	int n = 0;
	for (int i = 0; i < s->n; i++)
		n += following_of(s->e[i], ev);
	return n;
}

int jr_release_following(struct store *s, const struct entry *ev, bool keep)
{
	int n = 0;
	for (int i = 0; i < s->n; i++) {
		struct entry *x = s->e[i];
		if (!following_of(x, ev) || (!keep && store_read_only(s, x)))
			continue;
		n++;
		if (keep) {
			if (ev->f.value)
				title_of(ev, x->head, sizeof x->head);
			x->ev[0] = 0, x->ev_occ = false, x->ev_key = 0;
		} else {
			store_delete(s, x->id);
			i--;
		}
	}
	return n;
}

/* ---- trying a server once (FR-024) ---- */

int jr_offer(const struct pl_cal *c)
{
	if (!c || c->ro || c->jr_why[0])
		return JR_OFFER_NO;
	if (c->kinds & CK_JOURNAL)
		return JR_OFFER_YES;
	return c->kinds & CK_UNSAID ? JR_OFFER_TRY : JR_OFFER_NO;
}

bool jr_place_pick(struct store *s, const char *href)
{
	if (!href || !*href) /* On this device */
		return jr_cal_move(s, "");
	const struct pl_cal *c = store_cal(s, href);
	int o = jr_offer(c);
	if (o == JR_OFFER_NO)
		return false;
	if (o == JR_OFFER_TRY) {
		snprintf(s->jprev, sizeof s->jprev, "%s", jr_cal(s));
		snprintf(s->jtry, sizeof s->jtry, "%s", href);
	}
	return jr_cal_move(s, href);
}

const struct entry *jr_try_object(const struct store *s)
{
	const struct entry *o = NULL;
	if (!s->jtry[0])
		return NULL;
	for (int i = 0; i < s->n; i++) {
		const struct entry *x = s->e[i];
		if (x->kind == E_JOURNAL && !strcmp(x->cal, s->jtry) && (!o || x->age < o->age))
			o = x;
	}
	return o;
}

void jr_try_result(struct store *s, bool accepted, const char *why)
{
	if (!s->jtry[0])
		return;
	if (!accepted) {
		struct pl_cal *c = (struct pl_cal *)store_cal(s, s->jtry);
		if (c)
			snprintf(c->jr_why, sizeof c->jr_why, "%s", why && *why ? why : N_("This server wouldn’t take a journal entry, so the journal can’t be kept there."));
		char prev[PL_HREF];
		snprintf(prev, sizeof prev, "%s", s->jprev);
		s->jtry[0] = 0;
		jr_cal_move(s, prev); /* its entries go back where they were */
		jr_cal_choose(s, prev);
	}
	s->jtry[0] = s->jprev[0] = 0;
}
