// SPDX-License-Identifier: GPL-2.0-or-later
/* What a layout costs and what keeps it cheap: the outside words measured once, not on every layout; the
 * store's occurrence and exception lookups; and, on a synthetic store of thousands of entries, that a
 * layout stays inside a generous bound of CPU time (the bound is far above what it takes and far below what
 * it took when every field was measured again). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/trace.h"
#include "../src/view.h"
#include "outside.h"
#include "sample.h"
#include "synth.h"
#include "t.h"

static void lay_at(struct store *s, struct view *v, const struct look *L, double scale)
{
	pl_tr_out_n = pl_tr_out_kept = 0;
	view_layout_at(v, s, L, scale);
}

static struct entry *by_text(struct store *s, const char *v)
{
	for (int i = 0; i < s->n; i++)
		if (s->e[i]->f.value && !strcmp(s->e[i]->f.value, v))
			return s->e[i];
	return NULL;
}

/* ---- the outside words are measured when they or their face changed, not on every layout ---- */
static void test_outside_cache(void)
{
	struct store s;
	store_init(&s, NULL);
	CHECK(store_parse_ics(&s, OUTSIDE_DAY11));
	int today = day_today();
	struct period d = period_of(P_DAY, today);
	struct look L;
	look_init(&L, "white");
	struct view v = { .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1 };
	struct entry *x = by_text(&s, "team call");
	CHECK(x && x->f.nout == 2);

	lay_at(&s, &v, &L, 2);
	CHECK(pl_tr_out_n >= 2); /* the title and the holiday's, measured */
	CHECK(x && x->f.nw == 2);
	float box[2][4];
	for (int i = 0; x && i < 2; i++)
		memcpy(box[i], x->f.w[i].box, sizeof box[i]);

	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 0); /* nothing changed: nothing measured */
	CHECK(pl_tr_out_kept >= 2);

	/* the words moved by a region (or anything else that sets them): put back where the typed face has them */
	struct pl_word w[2] = { { .start = 0, .len = 4, .set = true, .box = { 0, 9, 50, 18 } },
				{ .start = 5, .len = 4, .set = true, .box = { 90, 9, 50, 18 } } };
	field_set_words(&x->f, w, 2);
	lay_at(&s, &v, &L, 2);
	CHECK(pl_tr_out_n >= 1);
	CHECK(x && x->f.nw == 2 && fabsf(x->f.w[1].box[0] - box[1][0]) < 0.01f && fabsf(x->f.w[0].box[2] - box[0][2]) < 0.01f);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 0);

	/* the same words again at another scale: measured for it */
	lay_at(&s, &v, &L, 1);
	CHECK(pl_tr_out_n >= 2);
	lay_at(&s, &v, &L, 1);
	CHECK_INT(pl_tr_out_n, 0);

	/* the text changed (an edit, or another app's change taken in): measured, the words follow */
	lay_at(&s, &v, &L, 2);
	field_set_value(&x->f, "team call today", NULL, 0);
	field_mark_outside(&x->f);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 1);
	CHECK(x->f.nw == 3 && x->f.w[2].start == 10);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 0);

	/* the store's object replaced by another app's version of it: its fields are new, measured once */
	char uid[PL_UID];
	CHECK(store_take_item(&s, "", "/x/1.ics", OUTSIDE_DAY11, uid, sizeof uid));
	lay_at(&s, &v, &L, 2);
	CHECK(pl_tr_out_n >= 1);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 0);

	/* the same object taken in again (a sync that changed nothing here): its words stay, nothing measured */
	x = by_text(&s, "team call");
	CHECK(x && x->f.nw == 2);
	float box1[2][4];
	for (int i = 0; x && i < 2; i++)
		memcpy(box1[i], x->f.w[i].box, sizeof box1[i]);
	CHECK(store_take_item(&s, "", "/x/1.ics", OUTSIDE_DAY11, uid, sizeof uid));
	x = by_text(&s, "team call");
	CHECK(x && x->f.nw == 2 && x->f.w[1].box[0] == box1[1][0] && x->f.w[0].box[2] == box1[0][2]);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 0);
	/* only the entry another app changed is measured; the other of the object keeps its layout */
	char *chg = strdup(OUTSIDE_DAY11);
	char *at = chg ? strstr(chg, "SUMMARY:team call") : NULL;
	CHECK(at != NULL);
	if (at)
		memcpy(at + 8, "team lunch", 10);
	CHECK(store_take_item(&s, "", "/x/1.ics", chg, uid, sizeof uid));
	free(chg);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 1);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 0);
	store_free(&s);
}


/* ---- the store's lookups: with the caches and without, the same answers, after every kind of change ---- */

#define DAYS 100

static unsigned long long mix(unsigned long long h, unsigned long long v)
{
	return (h ^ v) * 1099511628211ULL;
}

static unsigned long long mixs(unsigned long long h, const char *t)
{
	for (; t && *t; t++)
		h = mix(h, (unsigned char)*t);
	return mix(h, 0xff);
}

/* everything the views ask the store for over a stretch of days and periods, as one number (no ids: a phantom's
 * id depends on when it was made); *n: how many entries it came to */
static unsigned long long digest(struct store *s, int day0, int *n)
{
	unsigned long long h = 1469598103934665603ULL;
	struct entry *e[256];
	int total = 0;
	for (int d = day0; d < day0 + DAYS; d++) {
		int k = store_events(s, d, e, 256);
		total += k;
		h = mix(h, k);
		for (int i = 0; i < k; i++) {
			h = mix(h, e[i]->series ? 1 : 2), h = mix(h, e[i]->has_rid ? (unsigned long long)e[i]->rid : 0);
			h = mix(h, e[i]->per.start), h = mix(h, e[i]->start), h = mix(h, e[i]->end), h = mix(h, e[i]->allday);
			h = mixs(h, e[i]->f.value), h = mixs(h, e[i]->uid);
		}
	}
	for (int kind = P_DAY; kind <= P_MONTH; kind++)
		for (int d = day0; d < day0 + DAYS; d += kind == P_DAY ? 1 : kind == P_WEEK ? 7 : 30)
			for (enum ekind ek = E_TODO; ek <= E_PRIO; ek++) {
				int k = store_list(s, ek, period_of((enum pkind)kind, d), NULL, e, 256);
				total += k;
				h = mix(h, k);
				for (int i = 0; i < k; i++)
					h = mixs(h, e[i]->f.value), h = mix(h, e[i]->done), h = mix(h, e[i]->per.start);
			}
	*n = total;
	return h;
}

/* the answers with the caches, and again without them */
static bool same_both_ways(struct store *s, int day0, const char *what, int *n)
{
	int n1, n2;
	pl_caches_off = false;
	unsigned long long a = digest(s, day0, &n1);
	unsigned long long a2 = digest(s, day0, &n2); /* (asked again: from the caches) */
	pl_caches_off = true;
	unsigned long long b = digest(s, day0, &n2);
	pl_caches_off = false;
	if (a != b || a != a2)
		fprintf(stderr, "  differs after: %s\n", what);
	if (n)
		*n = n1;
	return a == b && a == a2;
}

/* the idx'th series of kind k with an occurrence shown in the stretch (events: on a day; to-dos: on its day) */
static struct entry *series_shown(struct store *s, enum ekind k, int day0, int idx)
{
	struct entry *e[256];
	uint32_t seen[64];
	int ns = 0;
	for (int d = day0; d < day0 + DAYS; d++) {
		int n = k == E_EVENT ? store_events(s, d, e, 256) : store_list(s, k, period_of(P_DAY, d), NULL, e, 256);
		for (int i = 0; i < n; i++) {
			bool dup = false;
			for (int j = 0; j < ns; j++)
				dup |= seen[j] == e[i]->series;
			if (e[i]->series && !dup && ns < 64) {
				if (ns++ == idx)
					return store_get(s, e[i]->series);
				seen[ns - 1] = e[i]->series;
			}
		}
	}
	return NULL;
}

static void test_lookups(void)
{
	struct store s;
	store_init(&s, NULL);
	int made = synth_fill(&s, 1500, 3);
	CHECK(made == 1500 && s.n > 1500); /* (and exceptions) */
	int today = day_today(), day0 = today - 40, n = 0;

	CHECK(same_both_ways(&s, day0, "the store as it was read", &n));
	CHECK(n > 500); /* (it is not empty both ways) */
	int exc = 0;
	for (int i = 0; i < s.n; i++)
		exc += s.e[i]->has_rid;
	CHECK(exc > 5);

	/* an edit: Repeat chosen on the page of a series, and a series dragged to another day */
	struct entry *x = series_shown(&s, E_EVENT, day0, 2);
	CHECK(x != NULL);
	x->repeat = REP_DAILY;
	CHECK(same_both_ways(&s, day0, "a series' Repeat changed", NULL));
	struct entry *y = series_shown(&s, E_EVENT, day0, 5);
	for (int i = 6; y && y->allday; i++)
		y = series_shown(&s, E_EVENT, day0, i);
	CHECK(y != NULL);
	y->per.start += 3;
	CHECK(same_both_ways(&s, day0, "a series moved by three days", NULL));

	/* one occurrence deleted (an EXDATE), one series deleted */
	struct entry *e[64];
	int found = 0;
	for (int d = today - 30; d < today + 60 && !found; d++) {
		int k = store_events(&s, d, e, 64);
		for (int i = 0; i < k && !found; i++)
			if (e[i]->series) {
				store_scope_delete(&s, e[i]->id, SCOPE_THIS);
				found = 1;
			}
	}
	CHECK(found);
	CHECK(same_both_ways(&s, day0, "an occurrence deleted", NULL));
	struct entry *z = series_shown(&s, E_EVENT, day0, 7);
	CHECK(z != NULL);
	store_delete(&s, z->id);
	CHECK(same_both_ways(&s, day0, "a series deleted", NULL));

	/* a series changed by another app and taken in (a sync from the store) */
	struct entry *w = series_shown(&s, E_EVENT, day0, 9);
	CHECK(w != NULL);
	char uid[PL_UID];
	char *text = store_item_ics(&s, w->uid, w->item);
	CHECK(text != NULL);
	char *at = text ? strstr(text, "RRULE:FREQ=") : NULL;
	CHECK(at != NULL);
	if (at) { /* its rule is another one: the object as another app wrote it back, in its own place in the store */
		char *eol = strchr(at, '\n');
		char *nt = malloc(strlen(text) + 64);
		memcpy(nt, text, at - text);
		strcpy(nt + (at - text), "RRULE:FREQ=DAILY;COUNT=6\r\n");
		strcat(nt, eol + 1);
		CHECK(store_take_item(&s, "/c/", "/c/w.ics", nt, uid, sizeof uid));
		free(nt);
	}
	free(text);
	CHECK(same_both_ways(&s, day0, "a series taken in from the store with another rule", NULL));

	/* another time zone for the device */
	setenv("GLASSINE_PLANNER_TZ", "EST5EDT,M3.2.0,M11.1.0", 1);
	store_tz_check(&s);
	CHECK(same_both_ways(&s, day0, "the device's zone changed", NULL));
	setenv("GLASSINE_PLANNER_TZ", "UTC0", 1);
	store_tz_check(&s);
	CHECK(same_both_ways(&s, day0, "the device's zone changed back", NULL));

	/* to-dos: one done in a series (an exception), one repeat changed */
	struct entry *td = series_shown(&s, E_TODO, day0, 1);
	CHECK(td != NULL);
	if (td) {
		free(td->rule);
		td->rule = strdup("FREQ=DAILY;COUNT=9");
	}
	CHECK(same_both_ways(&s, day0, "a to-do series' rule changed", NULL));

	/* the day changes: the views' layout of another day on the same store */
	CHECK(same_both_ways(&s, day0 + 45, "another stretch of days", NULL));
	store_free(&s);
}

/* ---- the same picture, with the caches and without them ---- */
static cairo_surface_t *shot(struct store *s, struct view *v, const struct look *L, bool off, int *nf, int *nh, double *geo)
{
	pl_caches_off = off;
	cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 702 * 2, 884 * 2);
	cairo_t *cr = cairo_create(sf);
	cairo_scale(cr, 2, 2);
	view_layout(v, s, L, cr);
	view_paint(v, s, L, cr);
	cairo_destroy(cr);
	cairo_surface_flush(sf);
	*nf = v->nf, *nh = v->nh;
	double g = 0;
	for (int i = 0; i < v->nf; i++)
		g = g * 1.0000001 + v->f[i].x + 3 * v->f[i].y + 5 * v->f[i].w + 7 * v->f[i].h + v->f[i].entry;
	for (int i = 0; i < v->nh; i++)
		g = g * 1.0000001 + v->hit[i].x + 3 * v->hit[i].y + 5 * v->hit[i].w + 7 * v->hit[i].h + v->hit[i].arg;
	*geo = g;
	pl_caches_off = false;
	return sf;
}

static void test_same_picture(void)
{
	struct store s;
	store_init(&s, NULL);
	sample_fill(&s);
	CHECK(store_parse_ics(&s, OUTSIDE_DAY11));
	synth_fill(&s, 400, 5);
	struct look L;
	look_init(&L, "white");
	int today = day_today();
	static const enum pkind KIND[] = { P_DAY, P_WEEK, P_MONTH };
	for (int i = 0; i < 3; i++) {
		struct view v = { .per = period_of(KIND[i], today), .today = today, .W = 702, .H = 884, .hidden_kind = -1 };
		int nf1, nh1, nf2, nh2;
		double g1, g2;
		cairo_surface_t *a = shot(&s, &v, &L, false, &nf1, &nh1, &g1);
		cairo_surface_t *a2 = shot(&s, &v, &L, false, &nf1, &nh1, &g1); /* (again: from the caches) */
		cairo_surface_t *b = shot(&s, &v, &L, true, &nf2, &nh2, &g2);
		size_t n = (size_t)cairo_image_surface_get_stride(a) * cairo_image_surface_get_height(a);
		CHECK(nf1 > 0 && nh1 > 0);
		CHECK_INT(nf1, nf2);
		CHECK_INT(nh1, nh2);
		CHECK(g1 == g2);
		CHECK(!memcmp(cairo_image_surface_get_data(a), cairo_image_surface_get_data(b), n));
		CHECK(!memcmp(cairo_image_surface_get_data(a2), cairo_image_surface_get_data(b), n));
		cairo_surface_destroy(a), cairo_surface_destroy(a2), cairo_surface_destroy(b);
	}
	store_free(&s);
}

/* ---- a layout of a store of thousands of entries stays inside a bound of CPU time ----
 * The bounds are generous (a slow CI machine, a different libc): a layout takes about a tenth of them, and took
 * more than twice the warm bound when every outside field was measured again on every layout */
#define WARM_MS 100.0
#define COLD_MS 500.0
#define SYNC_MS 3000.0

static double cpu_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static void test_perf(void)
{
	struct store s;
	store_init(&s, NULL);
	synth_fill(&s, 4500, 7);
	CHECK(s.n > 4500);
	struct look L;
	look_init(&L, "white");
	int today = day_today();
	struct view v = { .per = period_of(P_DAY, today), .today = today, .W = 702, .H = 884, .hidden_kind = -1 };

	double t0 = cpu_ms();
	lay_at(&s, &v, &L, 2);
	double cold = cpu_ms() - t0;
	/* (a store of other apps' entries: the first layout measures the ones the page shows, not the thousands) */
	CHECK(pl_tr_out_n > 0 && pl_tr_out_n < 600);
	fprintf(stderr, "  cold layout: %.1f ms of CPU (bound %.0f)\n", cold, COLD_MS);
	CHECK(cold < COLD_MS);

	static const struct { const char *name; enum pkind k; } VIEW[] = { { "day", P_DAY }, { "week", P_WEEK }, { "month", P_MONTH } };
	for (int i = 0; i < 3; i++) {
		v.per = period_of(VIEW[i].k, today);
		double best = 1e9;
		for (int r = 0; r < 5; r++) {
			t0 = cpu_ms();
			lay_at(&s, &v, &L, 2);
			double d = cpu_ms() - t0;
			best = d < best ? d : best;
		}
		CHECK_INT(pl_tr_out_n, 0); /* nothing measured again */
		fprintf(stderr, "  %s layout: %.1f ms of CPU (bound %.0f)\n", VIEW[i].name, best, WARM_MS);
		if (best >= WARM_MS)
			fprintf(stderr, "  too slow: %s layout %.1f ms\n", VIEW[i].name, best);
		CHECK(best < WARM_MS);
	}
	/* the day moves on (a tap on next): the entries it brings are measured, no more */
	v.per = period_step(period_of(P_DAY, today), 1);
	lay_at(&s, &v, &L, 2);
	CHECK(pl_tr_out_n < 100);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 0);
	store_free(&s);
}

/* ---- a full sync: every object of the store taken in, one by one (the store's list of a long-used calendar) ---- */

static char *sync_text(int i, int rev, int *len)
{
	char *b = malloc(1024);
	int y, m, d;
	day_to_ymd(day_today() - 300 + i % 600, &y, &m, &d);
	/* every fifth object is a series with an exception (two components) */
	int n = snprintf(b, 1024,
			 "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Sync//EN\r\n"
			 "BEGIN:VEVENT\r\nUID:sync-%d@example.org\r\nDTSTAMP:20260101T000000Z\r\nSUMMARY:object %d rev %d\r\n"
			 "DTSTART:%04d%02d%02dT100000\r\nDTEND:%04d%02d%02dT110000\r\n%sEND:VEVENT\r\n",
			 i, i, rev, y, m, d, y, m, d, i % 5 ? "" : "RRULE:FREQ=WEEKLY;COUNT=8\r\n");
	if (i % 5 == 0)
		n += snprintf(b + n, 1024 - n,
			      "BEGIN:VEVENT\r\nUID:sync-%d@example.org\r\nDTSTAMP:20260101T000000Z\r\nSUMMARY:object %d moved\r\n"
			      "RECURRENCE-ID:%04d%02d%02dT100000\r\nDTSTART:%04d%02d%02dT120000\r\nDTEND:%04d%02d%02dT130000\r\nEND:VEVENT\r\n",
			      i, i, y, m, d, y, m, d, y, m, d);
	n += snprintf(b + n, 1024 - n, "END:VCALENDAR\r\n");
	*len = n;
	return b;
}

/* the CPU time of taking in n objects (all new), then all of them again (a resync, 1 in 10 changed) */
static void sync_run(int n, double *first, double *again)
{
	struct store s;
	store_init(&s, NULL);
	char (*href)[32] = malloc((size_t)n * sizeof *href);
	char uid[PL_UID];
	int len;
	double t0 = cpu_ms();
	for (int i = 0; i < n; i++) {
		snprintf(href[i], sizeof href[i], "/c/%d.ics", i);
		char *t = sync_text(i, 0, &len);
		CHECK(store_take_item(&s, "/c/", href[i], t, uid, sizeof uid));
		free(t);
	}
	*first = cpu_ms() - t0;
	CHECK(s.n >= n);
	t0 = cpu_ms();
	for (int i = 0; i < n; i++) {
		char *t = sync_text(i, i % 10 == 3, &len);
		CHECK(store_take_item(&s, "/c/", href[i], t, uid, sizeof uid));
		free(t);
	}
	*again = cpu_ms() - t0;
	CHECK(s.n >= n && s.n <= n + n / 4 + 1); /* (the changed ones are the same entries, not new) */
	struct entry *x = by_text(&s, "object 3 rev 1");
	CHECK(x != NULL);
	free(href);
	store_free(&s);
}

/* the same takes with the lookups indexed and with the walk (caches off): the same entries, the same objects */
static unsigned long long sync_fingerprint(bool off)
{
	pl_caches_off = off;
	struct store s;
	store_init(&s, NULL);
	char uid[PL_UID];
	int len;
	for (int i = 0; i < 120; i++) {
		char href[32];
		snprintf(href, sizeof href, "/c/%d.ics", i);
		char *t = sync_text(i, 0, &len);
		CHECK(store_take_item(&s, "/c/", href, t, uid, sizeof uid));
		free(t);
	}
	/* a series taken again without its exception (removed elsewhere): the exception goes */
	char href[32];
	snprintf(href, sizeof href, "/c/%d.ics", 10);
	char *t = sync_text(10, 0, &len);
	char *first = strstr(t, "BEGIN:VEVENT"), *ex = first ? strstr(first + 5, "BEGIN:VEVENT") : NULL;
	CHECK(ex != NULL);
	if (ex)
		strcpy(ex, "END:VCALENDAR\r\n");
	int before = s.n;
	CHECK(store_take_item(&s, "/c/", href, t, uid, sizeof uid));
	CHECK_INT(s.n, before - 1);
	free(t);
	/* an object that comes back with another uid: the entries of the old one go */
	snprintf(href, sizeof href, "/c/%d.ics", 11);
	t = sync_text(12, 0, &len); /* (12's text under 11's place) */
	CHECK(store_take_item(&s, "/c/", href, t, uid, sizeof uid));
	free(t);
	/* one that moved to another object, and a deleted one */
	snprintf(href, sizeof href, "/c/%d.ics", 30);
	store_drop_item(&s, href);
	unsigned long long h = 1469598103934665603ULL;
	h = (h ^ (unsigned)s.n) * 1099511628211ULL;
	for (int i = 0; i < s.n; i++) {
		char *x = store_item_ics(&s, s.e[i]->uid, s.e[i]->item);
		for (const char *p = x ? x : ""; *p; p++)
			h = (h ^ (unsigned char)*p) * 1099511628211ULL;
		h = (h ^ s.e[i]->id) * 1099511628211ULL;
		for (const char *p = s.e[i]->item; *p; p++)
			h = (h ^ (unsigned char)*p) * 1099511628211ULL;
		free(x);
	}
	store_free(&s);
	pl_caches_off = false;
	return h;
}

static void test_sync(void)
{
	CHECK(sync_fingerprint(false) == sync_fingerprint(true));
	double f1, a1, f2, a2;
	sync_run(1500, &f1, &a1);
	sync_run(6000, &f2, &a2);
	fprintf(stderr, "  sync 1500 objects: %.1f ms new, %.1f ms again; 6000: %.1f ms new, %.1f ms again\n", f1, a1, f2, a2);
	/* four times the objects: about four times the time (a quadratic one takes sixteen); the bound is loose
	 * for a noisy machine, and far under what a quadratic take costs */
	CHECK(f2 < 8 * (f1 < 5 ? 5 : f1));
	CHECK(a2 < 8 * (a1 < 5 ? 5 : a1));
	CHECK(f2 + a2 < SYNC_MS);
}

int main(void)
{
	setenv("GLASSINE_PLANNER_TODAY", SAMPLE_TODAY, 1);
	setenv("GLASSINE_PLANNER_TZ", "UTC0", 1);
	setenv("GLASSINE_PLANNER_NOW", "860", 1);
	test_outside_cache();
	test_lookups();
	test_same_picture();
	test_perf();
	test_sync();
	return t_done("speed");
}
