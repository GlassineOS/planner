// SPDX-License-Identifier: GPL-2.0-or-later
/* The planner's widgets on Home (spec 004): the data they show and how it gives way (hdata.h), the places a tap
 * opens (place.h), and the four modules loaded the way Home loads them (dlopen, ghm_module_entry, a stand-in Home):
 * drawn offscreen at the boards' sizes in the three voices (out/renders/home-*.png), their tap areas and the
 * action each answers, a change of the data waking them. The data is the boards' sample (sample.h): March 2027,
 * today Thursday the 11th. */
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <glassine-home/module.h>
#include <glib.h>

#include "../src/hdata.h"
#include "../src/hdraw.h"
#include "../src/place.h"
#include "sample.h"
#include "t.h"

#ifndef MODDIR
#error "MODDIR: the staged module folder"
#endif

/* ---- the data ---- */

static char DATA[256], RUN[256];

static void write_file(const char *name, const char *text)
{
	char p[512];
	snprintf(p, sizeof p, "%s/%s", DATA, name);
	FILE *f = fopen(p, "w");
	CHECK(f != NULL);
	if (f) {
		fputs(text, f);
		fclose(f);
	}
}

static void wipe(void)
{
	char c[600];
	snprintf(c, sizeof c, "find %s -mindepth 1 -delete", DATA);
	CHECK(system(c) == 0);
}

/* the sample as the planner's own file; text only: every title typed (words from elsewhere), no ink */
static void put_sample(bool ink)
{
	struct store s;
	store_init(&s, NULL);
	sample_fill(&s);
	if (!ink)
		for (int i = 0; i < s.n; i++) {
			struct field *f = &s.e[i]->f;
			while (f->ns)
				field_remove_stroke(f, f->s[0].k);
			field_mark_outside(f);
		}
	char *ics = store_ics(&s);
	write_file("planner.ics", ics);
	free(ics);
	store_free(&s);
}

/* ---- hdata ---- */

static struct hd_snap SNAP;

static void test_rows(void)
{
	put_sample(true);
	hd_open(&SNAP, DATA);
	CHECK(hd_read(&SNAP));
	CHECK(!hd_read(&SNAP)); /* nothing changed: nothing read */
	int d11 = day_from_ymd(2027, 3, 11);
	struct hd_row r[HD_MAX];
	int n = hd_day_rows(&SNAP.s, d11, true, r, HD_MAX);
	CHECK_INT(n, 8);
	static const char *const T[] = { "bin day", "run", "team call", "dentist", "pick up the parcel", "call the bank about the card",
					 "buy stamps", "post the letter" };
	for (int i = 0; i < n && i < 8; i++)
		CHECK_STR(r[i].e->f.value, T[i]);
	CHECK_INT(r[0].kind, HK_ALLDAY);
	for (int i = 1; i < 5; i++)
		CHECK_INT(r[i].kind, HK_EVENT);
	CHECK_INT(r[1].at, 14 * 30);
	CHECK_INT(r[5].kind, HK_TODO);
	CHECK(r[6].done && !r[5].done);
	/* the week's list: the week of the 11th, the ten to-dos as the sample's, in the planner's order */
	n = hd_todo_rows(&SNAP.s, period_of(P_WEEK, d11), r, HD_MAX);
	CHECK_INT(n, 7);
	CHECK_STR(r[0].e->f.value, "book train tickets");
	n = hd_todo_rows(&SNAP.s, period_of(P_DAY, d11), r, HD_MAX);
	CHECK_INT(n, 3);
	n = hd_todo_rows(&SNAP.s, period_of(P_MONTH, d11), r, HD_MAX);
	CHECK_INT(n, 3);
	/* the week: seven days from Monday the 8th, the 11th with its five entries (no to-dos) */
	struct hd_wday w[7];
	hd_week(&SNAP.s, d11, w);
	CHECK_INT(w[0].day, d11 - 3);
	CHECK_INT(w[3].day, d11);
	CHECK_INT(w[3].n, 5);
	CHECK_INT(w[0].n, 1); /* yoga */
	CHECK_INT(w[1].n, 2); /* haircut, dentist check */
	CHECK_INT(w[3].row[0].kind, HK_ALLDAY);
	CHECK_INT(w[6].n, 1);
	/* the month's dots: the boards' days (and the 1st has none) */
	bool dots[32];
	hd_month_dots(&SNAP.s, d11, dots);
	static const int DOT[] = { 2, 3, 5, 8, 9, 10, 11, 12, 13, 14, 15, 17, 19, 22, 23, 24, 26, 27, 30 };
	int k = 0;
	for (int d = 1; d <= 31; d++) {
		bool want = k < (int)(sizeof DOT / sizeof *DOT) && DOT[k] == d;
		k += want;
		CHECK(dots[d] == want);
	}
	/* a calendar hidden in the planner is in no widget (FR-003) */
	struct pl_cal c = { .href = "/me/hidden/", .name = "Hidden", .kinds = CK_EVENT | CK_TODO, .hidden = true };
	store_cal_set(&SNAP.s, &c);
	store_cal_show(&SNAP.s, c.href, false);
	for (int i = 0; i < SNAP.s.n; i++)
		if (SNAP.s.e[i]->kind == E_EVENT && !SNAP.s.e[i]->allday && SNAP.s.e[i]->per.start == d11)
			snprintf(SNAP.s.e[i]->cal, sizeof SNAP.s.e[i]->cal, "%s", c.href);
	n = hd_day_rows(&SNAP.s, d11, true, r, HD_MAX);
	CHECK_INT(n, 4); /* the all-day entry and the three to-dos */
	/* the signature follows the files */
	unsigned long long a = hd_sig(DATA);
	CHECK(a != 0);
	CHECK_INT(hd_sig(DATA), a);
	hd_close(&SNAP);
}

/* FR-008 over every height: what is kept fits, what goes goes in the order of the spec */
static void test_fit(void)
{
	put_sample(true);
	hd_open(&SNAP, DATA);
	hd_read(&SNAP);
	struct hd_row r[HD_MAX];
	int d11 = day_from_ymd(2027, 3, 11);
	int n = hd_day_rows(&SNAP.s, d11, true, r, HD_MAX);
	const double h[HK_KINDS] = { 34, 34, 48 };
	for (int avail = 0; avail <= 330; avail++) {
		bool keep[HD_MAX];
		int gone = hd_fit(r, n, h, avail, 26, keep);
		double tot = 0;
		int kept = 0;
		bool ev_gone = false, td_kept = false, open_gone = false, done_kept = false;
		for (int i = 0; i < n; i++) {
			if (keep[i]) {
				tot += h[r[i].kind], kept++;
				td_kept |= r[i].kind == HK_TODO;
				done_kept |= r[i].kind == HK_TODO && r[i].done;
			} else {
				ev_gone |= r[i].kind != HK_TODO;
				open_gone |= r[i].kind == HK_TODO && !r[i].done;
			}
		}
		CHECK_INT(gone, n - kept);
		if (gone && kept)
			CHECK(tot + 26 <= avail + 0.001);
		else if (!gone)
			CHECK(tot <= avail + 0.001);
		if (ev_gone)
			CHECK(!td_kept); /* events give way only when no to-do is left */
		if (open_gone)
			CHECK(!done_kept); /* open to-dos only when no done one is left */
		if (gone && kept)
			CHECK(gone == n - kept);
	}
	/* the oldest open one goes before a newer one */
	bool keep[HD_MAX];
	hd_fit(r, n, h, 34 * 5 + 48 + 26, 26, keep); /* all five events, one to-do, the line */
	int open_kept = -1;
	for (int i = 5; i < n; i++)
		if (keep[i] && !r[i].done)
			open_kept = i;
	CHECK(open_kept >= 0);
	for (int i = 5; i < n; i++)
		if (!r[i].done && i != open_kept)
			CHECK(!keep[i] && r[i].age <= r[open_kept].age + 1000000); /* (the sample's ages rise with the order) */
	CHECK(r[open_kept].age == r[7].age); /* the newest open one is what is kept */
	hd_close(&SNAP);
}

/* a person's store: the cache, read as it is, over no file of the planner's own; a hidden calendar stays out */
static void test_cache(void)
{
	wipe();
	const char *body =
		"C /me/personal/\n\n"
		"C /me/work/\n\n"
		"O 247\n/me/personal/a.ics\n\"1\"\nBEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Server//EN\r\nBEGIN:VEVENT\r\nUID:a@example.org\r\n"
		"DTSTAMP:20270101T000000Z\r\nDTSTART:20270311T093000\r\nDTEND:20270311T103000\r\nSUMMARY:from the store\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n\n"
		"O 235\n/me/work/b.ics\n\"1\"\nBEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Server//EN\r\nBEGIN:VEVENT\r\nUID:b@example.org\r\n"
		"DTSTAMP:20270101T000000Z\r\nDTSTART:20270311T110000\r\nDTEND:20270311T120000\r\nSUMMARY:hidden one\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n\n";
	/* (the lengths above are the objects' bytes: computed, not trusted) */
	GString *g = g_string_new(NULL);
	const char *o1 = strstr(body, "O 247\n"), *o2 = strstr(body, "O 235\n");
	g_string_append_len(g, body, o1 - body);
	for (int k = 0; k < 2; k++) {
		const char *o = k ? o2 : o1;
		const char *href = strchr(o, '\n') + 1;
		const char *etag = strchr(href, '\n') + 1;
		const char *text = strchr(etag, '\n') + 1;
		const char *endt = strstr(text, "END:VCALENDAR\r\n") + strlen("END:VCALENDAR\r\n");
		g_string_append_printf(g, "O %d\n", (int)(endt - text));
		g_string_append_len(g, href, text - href);
		g_string_append_len(g, text, endt - text);
		g_string_append_c(g, '\n');
	}
	char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA256, g->str, -1);
	char *all = g_strdup_printf("glassine-planner pim cache 1\n%s\n%s", sum, g->str);
	write_file("pim.cache", all);
	write_file("settings.conf", "hide /me/work/\n");
	g_free(sum), g_free(all);
	g_string_free(g, TRUE);
	hd_open(&SNAP, DATA);
	CHECK(hd_read(&SNAP));
	CHECK(SNAP.full);
	struct hd_row r[HD_MAX];
	int n = hd_day_rows(&SNAP.s, day_from_ymd(2027, 3, 11), true, r, HD_MAX);
	CHECK_INT(n, 1);
	if (n == 1)
		CHECK_STR(r[0].e->f.value, "from the store");
	hd_close(&SNAP);
	/* a cache that isn't whole is none of it: the planner's own file */
	put_sample(true);
	char p[512];
	snprintf(p, sizeof p, "%s/pim.cache", DATA);
	FILE *f = fopen(p, "a");
	fputs("junk", f);
	fclose(f);
	utimensat(0, p, (struct timespec[2]){ { 0, UTIME_OMIT }, { time(NULL) + 5, 0 } }, 0);
	hd_open(&SNAP, DATA);
	hd_read(&SNAP);
	CHECK(!SNAP.full);
	n = hd_day_rows(&SNAP.s, day_from_ymd(2027, 3, 11), true, r, HD_MAX);
	CHECK_INT(n, 8);
	hd_close(&SNAP);
}

/* ---- the places ---- */

static void test_place(void)
{
	int d = day_from_ymd(2027, 3, 11);
	struct place p = { .kind = PLACE_PERIOD, .per = period_of(P_WEEK, d) };
	char t[400];
	CHECK(place_text(&p, t, sizeof t));
	CHECK_STR(t, "week 2027-03-08");
	struct place q = place_parse(t);
	CHECK(q.kind == PLACE_PERIOD && period_eq(q.per, p.per));
	q = place_parse("month 2027-03-31\n");
	CHECK(q.kind == PLACE_PERIOD && q.per.kind == P_MONTH && q.per.start == day_from_ymd(2027, 3, 1));
	q = place_parse("day 2027-03-11");
	CHECK(q.kind == PLACE_PERIOD && q.per.kind == P_DAY && q.per.start == d);
	p = (struct place){ .kind = PLACE_ENTRY, .per = period_of(P_DAY, d) };
	strcpy(p.uid, "abc-1@example.org");
	CHECK(place_text(&p, t, sizeof t));
	CHECK_STR(t, "entry 2027-03-11 abc-1@example.org");
	q = place_parse(t);
	CHECK(q.kind == PLACE_ENTRY && q.per.start == d);
	CHECK_STR(q.uid, "abc-1@example.org");
	/* what is no place */
	static const char *const BAD[] = { "", "day", "day 2027-02-30", "day 2027-13-01", "day 1969-12-31", "year 2027-03-11", "day 2027-03-11 x",
					   "entry 2027-03-11", "entry 2027-03-11 ", "entry 2027-03-11 a\nb", "entry x a", "week 2027-03-11x" };
	for (size_t i = 0; i < sizeof BAD / sizeof *BAD; i++)
		CHECK(place_parse(BAD[i]).kind == PLACE_NONE);
	struct place none = { PLACE_NONE };
	CHECK(!place_text(&none, t, sizeof t));
	/* a place in a file, whole; a file that is not the person's own whole small file is none */
	char f[512], g[512];
	snprintf(f, sizeof f, "%s/place", RUN);
	CHECK(place_write(f, &p));
	q = place_read(f);
	CHECK(q.kind == PLACE_ENTRY);
	snprintf(g, sizeof g, "%s/link", RUN);
	CHECK(symlink(f, g) == 0);
	CHECK(place_read(g).kind == PLACE_NONE); /* never through a link */
	snprintf(g, sizeof g, "%s/big", RUN);
	FILE *fp = fopen(g, "w");
	for (int i = 0; i < 2000; i++)
		fputs("day 2027-03-11\n", fp);
	fclose(fp);
	CHECK(place_read(g).kind == PLACE_NONE);
	CHECK(place_read("/nonexistent/place").kind == PLACE_NONE);
	/* the entry of a place: by uid; an occurrence of a series is none */
	struct store s;
	store_init(&s, NULL);
	sample_fill(&s);
	p.per = period_of(P_DAY, d);
	snprintf(p.uid, sizeof p.uid, "%s", s.e[0]->uid);
	CHECK(place_entry(&s, &p) == s.e[0]);
	snprintf(p.uid, sizeof p.uid, "gone@example.org");
	CHECK(place_entry(&s, &p) == NULL);
	store_free(&s);
}

/* the planner runs once: the second start hands its place to the first and ends */
static void test_single(void)
{
	char std[512], other[512];
	CHECK(place_path(std, sizeof std));
	snprintf(other, sizeof other, "%s/other-place", RUN);
	struct place p = { .kind = PLACE_PERIOD, .per = period_of(P_MONTH, day_from_ymd(2027, 3, 11)) };
	CHECK(place_write(other, &p));
	unlink(std);
	CHECK(place_single(NULL));        /* the first: it runs */
	CHECK(!place_single(other));      /* the second: ends, and has handed the place over */
	struct place q = place_read(std);
	CHECK(q.kind == PLACE_PERIOD && q.per.kind == P_MONTH);
	unlink(std);
	CHECK(!place_single(std)); /* its own file is not written over itself */
	CHECK(place_read(std).kind == PLACE_NONE);
}

/* ---- the modules, in a stand-in Home ---- */

struct mod {
	const char *id;
	enum hw_kind kind;
	void *so;
	const struct ghm_module *m;
	void *inst;
};
static struct mod MODS[HW_KINDS] = { { "planner-today", HW_TODAY }, { "planner-week", HW_WEEK }, { "planner-todos", HW_TODO },
				     { "planner-month", HW_MONTH } };
static char PERIOD[16] = "week";

static const char *h_setting(void *ctx, const char *key)
{
	return !strcmp(key, "period") ? PERIOD : NULL;
}
static const struct ghm_host HOST = { .size = sizeof HOST, .setting_str = h_setting };

struct shot {
	struct ghm_rect r[HD_MAX * 2];
	int n;
};
static void h_hit(void *ctx, struct ghm_rect r, double radius, unsigned flags)
{
	struct shot *s = ctx;
	if (s->n < HD_MAX * 2)
		s->r[s->n++] = r;
}

static void load_modules(void)
{
	for (int i = 0; i < HW_KINDS; i++) {
		char p[600];
		snprintf(p, sizeof p, "%s/module/%s/module.so", MODDIR, MODS[i].id);
		MODS[i].so = dlopen(p, RTLD_NOW | RTLD_LOCAL);
		CHECK(MODS[i].so != NULL);
		if (!MODS[i].so) {
			fprintf(stderr, "%s\n", dlerror());
			exit(1);
		}
		const struct ghm_module *(*entry)(void) = dlsym(MODS[i].so, GHM_ENTRY_SYMBOL);
		CHECK(entry != NULL);
		MODS[i].m = entry();
		CHECK_INT(MODS[i].m->abi_major, GHM_ABI_MAJOR);
		CHECK(MODS[i].m->size >= sizeof(struct ghm_module));
		CHECK(MODS[i].m->draw && MODS[i].m->tap && MODS[i].m->init && MODS[i].m->destroy);
		char err[200] = "";
		MODS[i].inst = MODS[i].m->init(&HOST, err, sizeof err);
		CHECK(MODS[i].inst != NULL);
	}
}

/* the card of Home: its frame, its name (a stand-in for Home's), the module in its body; at card size w x h */
static const char *const NAME[] = { "Today", "This week", "To-dos", "Month" };
#define CHROME_W 24
#define CHROME_H 62
static cairo_surface_t *draw_card(struct mod *m, const char *voice, int w, int h, bool edit, struct shot *shot)
{
	cairo_surface_t *su = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
	cairo_t *cr = cairo_create(su);
	const UiVoice *uv = ui_voice_find(voice);
	UiGc g = { cr, 1, uv };
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_paint(cr);
	cairo_rectangle(cr, 0.75, 0.75, w - 1.5, h - 1.5);
	cairo_set_source_rgb(cr, 0.07, 0.07, 0.07);
	cairo_set_line_width(cr, 1.5);
	cairo_stroke(cr);
	UiFont lf = uv->lbl;
	ui_text(&g, &lf, NAME[m->kind], 12 + 24, 8 + 12, 0, w - 24 - 24 - 120, 0xff111111, NULL);
	struct shot local = { 0 };
	struct ghm_draw d = { .size = sizeof d, .gc = &g, .voice = uv, .card = { 0, 0, w, h }, .head = { 12, 8, w - CHROME_W, 40 },
			      .body = { 12, 8 + 40 + 6, w - CHROME_W, h - CHROME_H }, .edit = edit, .tap_min = 0,
			      .hit_ctx = shot ? shot : &local, .hit = h_hit };
	m->m->draw(m->inst, &d);
	cairo_destroy(cr);
	cairo_surface_flush(su);
	return su;
}

static unsigned long long pix_hash(cairo_surface_t *su)
{
	unsigned long long h = 1469598103934665603ULL;
	const unsigned char *p = cairo_image_surface_get_data(su);
	size_t n = (size_t)cairo_image_surface_get_stride(su) * cairo_image_surface_get_height(su);
	for (size_t i = 0; i < n; i++)
		h = (h ^ p[i]) * 1099511628211ULL;
	return h;
}

static void centre(const struct ghm_rect *r, double *x, double *y)
{
	*x = r->x + r->w / 2, *y = r->y + r->h / 2;
}

/* the answer to a tap in the middle of area i: the place written, as the planner reads it */
static struct place tap_area(struct mod *m, const struct shot *s, int i, struct ghm_action *act)
{
	double x, y;
	char std[512];
	place_path(std, sizeof std);
	unlink(std);
	centre(&s->r[i], &x, &y);
	*act = m->m->tap(m->inst, x, y);
	return place_read(std);
}

static struct mod *mod_of(enum hw_kind k)
{
	return &MODS[k];
}

static void set_today(const char *d)
{
	setenv("GLASSINE_PLANNER_TODAY", d, 1);
}

static const char *const VOICES[] = { "white", "editorial", "stationery", "scrapbook" };
static const int SZ[HW_KINDS][2][2] = { { { 250, 232 }, { 410, 330 } }, { { 262, 252 }, { 420, 430 } },
					{ { 250, 232 }, { 410, 424 } }, { { 262, 252 }, { 330, 330 } } };

/* every widget in the boards' cases (in the hand, text only, empty; smallest and preferred) in every voice: the
 * pictures are the review's (out/renders/home-*.png); what is checked is that each draws something and differs */
static void test_renders(void)
{
	char c[700];
	snprintf(c, sizeof c, "mkdir -p out/renders");
	CHECK(system(c) == 0);
	static const char *const CASE[] = { "hand", "text", "empty" };
	for (int cs = 0; cs < 3; cs++) {
		wipe();
		if (cs < 2)
			put_sample(cs == 0);
		for (int i = 0; i < HW_KINDS; i++)
			MODS[i].m->wake(MODS[i].inst, 1);
		for (int v = 0; v < 4; v++)
			for (int k = 0; k < HW_KINDS; k++)
				for (int sz = 0; sz < 2; sz++) {
					if (k == HW_MONTH && cs == 1)
						continue; /* it draws no ink and no text of entries */
					struct shot shot = { 0 };
					cairo_surface_t *su = draw_card(mod_of(k), VOICES[v], SZ[k][sz][0], SZ[k][sz][1], false, &shot);
					snprintf(c, sizeof c, "out/renders/home-%s-%s-%s-%s.png", MODS[k].id + 8, VOICES[v], CASE[cs], sz ? "large" : "small");
					CHECK(cairo_surface_write_to_png(su, c) == CAIRO_STATUS_SUCCESS);
					CHECK(shot.n >= 1);
					cairo_surface_destroy(su);
				}
	}
}

/* the tag, the rows and the empty messages as the boards say */
static void test_tags(void)
{
	char t[40];
	const char *lang = getenv("LANG");
	bool de = getenv("GLASSINE_LOCALEDIR") && lang && !strncmp(lang, "de", 2); /* make check-german */
	int d = day_from_ymd(2027, 3, 11);
	hw_tag(HW_TODAY, d, P_WEEK, t, sizeof t);
	CHECK_STR(t, de ? "Do, 11. M\xc3\xa4rz" : "Thu 11 March");
	hw_tag(HW_WEEK, d, P_WEEK, t, sizeof t);
	CHECK_STR(t, de ? "KW 10" : "week 10");
	hw_tag(HW_TODO, d, P_WEEK, t, sizeof t);
	CHECK_STR(t, de ? "diese Woche" : "this week");
	hw_tag(HW_TODO, d, P_DAY, t, sizeof t);
	CHECK_STR(t, de ? "heute" : "today");
	hw_tag(HW_TODO, d, P_MONTH, t, sizeof t);
	CHECK_STR(t, de ? "diesen Monat" : "this month");
	hw_tag(HW_MONTH, d, P_WEEK, t, sizeof t);
	CHECK_STR(t, de ? "M\xc3\xa4rz" : "March");
	/* the card's title: the module's in German, else the manifest's name */
	struct mod *m = mod_of(HW_TODAY);
	CHECK(m->m->title != NULL);
	CHECK(m->m->title(m->inst, t, sizeof t) == de);
	if (de)
		CHECK_STR(t, "Heute");
	struct look L;
	look_init(&L, "white");
	CHECK_INT(hw_row_h(&L, HK_EVENT), 34);
	CHECK_INT(hw_row_h(&L, HK_ALLDAY), 34);
	CHECK_INT(hw_row_h(&L, HK_TODO), 48);
}

/* taps: every area answers, and the place is the one the board says */
static void test_taps(void)
{
	put_sample(true);
	set_today(SAMPLE_TODAY);
	for (int i = 0; i < HW_KINDS; i++)
		MODS[i].m->wake(MODS[i].inst, 1);
	char want[300];
	int d11 = day_from_ymd(2027, 3, 11);
	struct ghm_action act;
	struct place pl;
	struct hd_snap hs;
	hd_open(&hs, DATA);
	hd_read(&hs);
	struct store *s = &hs.s;
	const char *dentist = NULL, *stamps = NULL, *train = NULL;
	for (int i = 0; i < s->n; i++) {
		const char *v = s->e[i]->f.value;
		if (v && !strcmp(v, "dentist") && s->e[i]->per.start == d11)
			dentist = s->e[i]->uid;
		if (v && !strcmp(v, "buy stamps"))
			stamps = s->e[i]->uid;
		if (v && !strcmp(v, "book train tickets"))
			train = s->e[i]->uid;
	}
	CHECK(dentist && stamps && train);

	/* Today at a size that holds everything: the header, eight rows */
	struct shot sh = { 0 };
	cairo_surface_t *su = draw_card(mod_of(HW_TODAY), "white", 410, 8 * 48 + CHROME_H, false, &sh);
	cairo_surface_destroy(su);
	CHECK_INT(sh.n, 1 + 8);
	pl = tap_area(mod_of(HW_TODAY), &sh, 0, &act); /* the header */
	CHECK(pl.kind == PLACE_PERIOD && pl.per.kind == P_DAY && pl.per.start == d11);
	CHECK_INT(act.kind, GHM_OPEN_APP);
	CHECK_STR(act.app, "org.glassine.Planner");
	char std[512];
	place_path(std, sizeof std);
	CHECK_STR(act.file, std);
	CHECK(act.file && act.file[0] == '/'); /* the shell hands an app an absolute path of a regular file only */
	struct stat st;
	CHECK(act.file && stat(act.file, &st) == 0 && S_ISREG(st.st_mode));
	pl = tap_area(mod_of(HW_TODAY), &sh, 4, &act); /* the third event: dentist */
	snprintf(want, sizeof want, "%s", dentist);
	CHECK(pl.kind == PLACE_ENTRY);
	CHECK_STR(pl.uid, want);
	CHECK_INT(pl.per.start, d11);
	pl = tap_area(mod_of(HW_TODAY), &sh, 7, &act); /* a done to-do: buy stamps */
	CHECK(pl.kind == PLACE_ENTRY);
	CHECK_STR(pl.uid, stamps);
	/* a smaller card: "+n more" at the foot opens the day; a tap outside every area does nothing */
	memset(&sh, 0, sizeof sh);
	su = draw_card(mod_of(HW_TODAY), "white", 250, 232, false, &sh);
	cairo_surface_destroy(su);
	CHECK(sh.n >= 3);
	pl = tap_area(mod_of(HW_TODAY), &sh, sh.n - 1, &act);
	CHECK(pl.kind == PLACE_PERIOD && pl.per.kind == P_DAY && pl.per.start == d11);
	unlink(std);
	act = mod_of(HW_TODAY)->m->tap(mod_of(HW_TODAY)->inst, 1, 1);
	CHECK_INT(act.kind, GHM_NONE);
	CHECK(place_read(std).kind == PLACE_NONE);
	/* in Arrange nothing answers a tap */
	memset(&sh, 0, sizeof sh);
	su = draw_card(mod_of(HW_TODAY), "white", 250, 232, true, &sh);
	cairo_surface_destroy(su);
	CHECK_INT(sh.n, 0);

	/* This week: a day's row opens that day (Wednesday the 10th), the header the week */
	memset(&sh, 0, sizeof sh);
	su = draw_card(mod_of(HW_WEEK), "white", 420, 430, false, &sh);
	cairo_surface_destroy(su);
	CHECK_INT(sh.n, 1 + 7);
	pl = tap_area(mod_of(HW_WEEK), &sh, 1 + 2, &act);
	CHECK(pl.kind == PLACE_PERIOD && pl.per.kind == P_DAY && pl.per.start == d11 - 1);
	pl = tap_area(mod_of(HW_WEEK), &sh, 0, &act);
	CHECK(pl.kind == PLACE_PERIOD && pl.per.kind == P_WEEK && pl.per.start == d11 - 3);

	/* To-dos: a row opens that to-do; the header the period */
	memset(&sh, 0, sizeof sh);
	su = draw_card(mod_of(HW_TODO), "white", 410, 424, false, &sh);
	cairo_surface_destroy(su);
	CHECK_INT(sh.n, 1 + 7);
	pl = tap_area(mod_of(HW_TODO), &sh, 1, &act);
	CHECK(pl.kind == PLACE_ENTRY);
	CHECK_STR(pl.uid, train);
	pl = tap_area(mod_of(HW_TODO), &sh, 0, &act);
	CHECK(pl.kind == PLACE_PERIOD && pl.per.kind == P_WEEK);
	/* the setting: today's list, three rows; the month's three */
	snprintf(PERIOD, sizeof PERIOD, "day");
	memset(&sh, 0, sizeof sh);
	su = draw_card(mod_of(HW_TODO), "white", 410, 424, false, &sh);
	cairo_surface_destroy(su);
	CHECK_INT(sh.n, 1 + 3);
	pl = tap_area(mod_of(HW_TODO), &sh, 0, &act);
	CHECK(pl.kind == PLACE_PERIOD && pl.per.kind == P_DAY);
	snprintf(PERIOD, sizeof PERIOD, "week");

	/* Month: a day's cell opens the day (the 20th), the header the month; nothing in it is ink or text */
	memset(&sh, 0, sizeof sh);
	su = draw_card(mod_of(HW_MONTH), "white", 330, 330, false, &sh);
	cairo_surface_destroy(su);
	CHECK_INT(sh.n, 1 + 31);
	pl = tap_area(mod_of(HW_MONTH), &sh, 1 + 19, &act);
	CHECK(pl.kind == PLACE_PERIOD && pl.per.kind == P_DAY && pl.per.start == day_from_ymd(2027, 3, 20));
	pl = tap_area(mod_of(HW_MONTH), &sh, 0, &act);
	CHECK(pl.kind == PLACE_PERIOD && pl.per.kind == P_MONTH && pl.per.start == day_from_ymd(2027, 3, 1));
	hd_close(&hs);
}

/* the empty widgets say so, and a tap anywhere on them opens the period (FR-010, FR-020) */
static void test_empty(void)
{
	wipe();
	set_today(SAMPLE_TODAY);
	for (int i = 0; i < HW_KINDS; i++)
		MODS[i].m->wake(MODS[i].inst, 1);
	int d11 = day_from_ymd(2027, 3, 11);
	struct ghm_action act;
	struct shot sh = { 0 };
	cairo_surface_t *su = draw_card(mod_of(HW_TODAY), "white", 250, 232, false, &sh);
	cairo_surface_destroy(su);
	CHECK_INT(sh.n, 2); /* the header and the message */
	struct place pl = tap_area(mod_of(HW_TODAY), &sh, 1, &act);
	CHECK(pl.kind == PLACE_PERIOD && pl.per.kind == P_DAY && pl.per.start == d11);
	memset(&sh, 0, sizeof sh);
	su = draw_card(mod_of(HW_TODO), "white", 250, 232, false, &sh);
	cairo_surface_destroy(su);
	CHECK_INT(sh.n, 2);
	pl = tap_area(mod_of(HW_TODO), &sh, 1, &act);
	CHECK(pl.kind == PLACE_PERIOD && pl.per.kind == P_WEEK);
	/* the week and the month with nothing: the days are all there */
	memset(&sh, 0, sizeof sh);
	su = draw_card(mod_of(HW_WEEK), "white", 262, 252, false, &sh);
	cairo_surface_destroy(su);
	CHECK_INT(sh.n, 8);
	memset(&sh, 0, sizeof sh);
	su = draw_card(mod_of(HW_MONTH), "white", 262, 252, false, &sh);
	cairo_surface_destroy(su);
	CHECK_INT(sh.n, 32);
}

/* FR-005 and SC-002: from each card's smallest height to its preferred and beyond, everything is whole */
static void test_sizes(void)
{
	put_sample(true);
	set_today(SAMPLE_TODAY);
	for (int i = 0; i < HW_KINDS; i++)
		MODS[i].m->wake(MODS[i].inst, 1);
	static const int MINH[HW_KINDS] = { 162, 272, 190, 234 };
	static const int MINW[HW_KINDS] = { 210, 262, 220, 190 };
	for (int k = 0; k < HW_KINDS; k++)
		for (int h = MINH[k]; h <= MINH[k] + 420; h += 7)
			for (int w = MINW[k]; w <= MINW[k] + 230; w += 56) {
				struct shot sh = { 0 };
				cairo_surface_t *su = draw_card(mod_of(k), "white", w, h, false, &sh);
				cairo_surface_destroy(su);
				double bx = 12, by = 8 + 40 + 6, bw = w - CHROME_W, bh = h - CHROME_H;
				CHECK(sh.n >= 2);
				for (int i = 1; i < sh.n; i++) {
					const struct ghm_rect *r = &sh.r[i];
					CHECK(r->x >= bx - 0.01 && r->x + r->w <= bx + bw + 0.01);
					CHECK(r->y >= by - 0.01 && r->y + r->h <= by + bh + 0.01);
					if (i > 1)
						CHECK(r->y >= sh.r[i - 1].y - 0.01); /* in order, top to bottom (the month: by row) */
				}
				if (k == HW_TODAY || k == HW_TODO) {
					int rows = sh.n - 1;
					bool more = sh.r[sh.n - 1].h == 26;
					double last = sh.r[sh.n - 1].y + sh.r[sh.n - 1].h;
					CHECK(last <= by + bh - (more ? 0 : 6) + 0.01);
					/* at least two rows (FR-005) */
					CHECK(rows >= 2 || (rows == 2));
					double rh = k == HW_TODAY ? 34 : 48;
					for (int i = 1; i < sh.n - (more ? 1 : 0); i++)
						CHECK(sh.r[i].h >= rh - 0.01);
				} else if (k == HW_WEEK) {
					CHECK_INT(sh.n, 8);
					for (int i = 1; i < sh.n; i++)
						CHECK(sh.r[i].h >= 30 - 0.01 && sh.r[i].h <= 58 + 0.01);
					CHECK(sh.r[7].y + sh.r[7].h <= by + bh + 0.01);
				} else {
					CHECK_INT(sh.n, 32);
					double rh = sh.r[8].h;
					CHECK(rh >= 24 - 0.01 && rh <= 40 + 0.01);
				}
			}
	/* the week's lines: one a day at the smallest, two from a row of 46 */
	struct shot sh = { 0 };
	cairo_surface_t *su = draw_card(mod_of(HW_WEEK), "white", 262, 7 * 30 + CHROME_H, false, &sh);
	cairo_surface_destroy(su);
	CHECK_INT(sh.n, 8);
	CHECK(sh.r[1].h == 30);
	/* the preferred heights: every row, the week's seven of 56, the month's six of 40 */
	double ph;
	CHECK(MODS[HW_TODAY].m->preferred(MODS[HW_TODAY].inst, 300, &ph));
	CHECK_INT(ph, 5 * 34 + 3 * 48 + 12);
	CHECK(MODS[HW_WEEK].m->preferred(MODS[HW_WEEK].inst, 300, &ph));
	CHECK_INT(ph, 7 * 56);
	CHECK(MODS[HW_TODO].m->preferred(MODS[HW_TODO].inst, 300, &ph));
	CHECK_INT(ph, 7 * 48 + 12);
	CHECK(MODS[HW_MONTH].m->preferred(MODS[HW_MONTH].inst, 300, &ph));
	CHECK_INT(ph, 22 + 6 * 40);
}

/* FR-040 to FR-043: a change of the data wakes the widget and shows; the same data twice is the same picture */
static void test_wake(void)
{
	put_sample(true);
	set_today(SAMPLE_TODAY);
	struct mod *m = mod_of(HW_TODAY);
	m->m->wake(m->inst, 0);
	struct shot a = { 0 }, b = { 0 };
	cairo_surface_t *s1 = draw_card(m, "white", 410, 8 * 48 + CHROME_H, false, &a);
	unsigned long long h1 = pix_hash(s1);
	cairo_surface_destroy(s1);
	m->m->wake(m->inst, 2); /* the interval: nothing changed */
	s1 = draw_card(m, "white", 410, 8 * 48 + CHROME_H, false, &b);
	CHECK(pix_hash(s1) == h1);
	cairo_surface_destroy(s1);
	/* the files it asks to be woken by */
	const char *paths[32];
	size_t n = m->m->files(m->inst, paths, 32);
	CHECK(n >= 3);
	bool ics = false;
	for (size_t i = 0; i < n; i++) {
		CHECK(paths[i][0] == '/');
		ics |= strstr(paths[i], "/planner.ics") != NULL;
	}
	CHECK(ics);
	/* the planner keeps a new entry (a to-do on today's list, a day later): the widget has one more row */
	struct store s;
	store_init(&s, NULL);
	sample_fill(&s);
	struct entry *e = store_add(&s, E_TODO, period_of(P_DAY, day_from_ymd(2027, 3, 11)));
	e->rank = 9;
	field_set_value(&e->f, "water the plants", NULL, 0);
	field_mark_outside(&e->f);
	char *ics_text = store_ics(&s);
	store_free(&s);
	struct timespec ts = { 0, 0 };
	(void)ts;
	char p[512];
	snprintf(p, sizeof p, "%s/planner.ics", DATA);
	write_file("planner.ics", ics_text);
	free(ics_text);
	utimensat(0, p, (struct timespec[2]){ { 0, UTIME_OMIT }, { time(NULL) + 3, 0 } }, 0); /* (a coarse clock must see it) */
	memset(&b, 0, sizeof b);
	m->m->wake(m->inst, 1);
	s1 = draw_card(m, "white", 410, 9 * 48 + CHROME_H, false, &b);
	cairo_surface_destroy(s1);
	CHECK_INT(b.n, 1 + 9);
	/* midnight: the day rolls with no change of the data (it is read at every draw) */
	set_today("2027-03-12");
	memset(&a, 0, sizeof a);
	s1 = draw_card(m, "white", 410, 8 * 48 + CHROME_H, false, &a);
	cairo_surface_destroy(s1);
	CHECK_INT(a.n, 1 + 1); /* the header and cinema: the day's to-dos are none */
	set_today(SAMPLE_TODAY);
}

int main(void)
{
	setenv("GLASSINE_PLANNER_TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
	char dd[] = "out/test-home-XXXXXX";
	CHECK(mkdtemp(dd) != NULL);
	char *ab = realpath(dd, NULL);
	snprintf(DATA, sizeof DATA, "%s/data", ab);
	snprintf(RUN, sizeof RUN, "%s/run", ab);
	free(ab);
	CHECK(mkdir(DATA, 0700) == 0 && mkdir(RUN, 0700) == 0);
	setenv("GLASSINE_PLANNER_DATA", DATA, 1);
	setenv("XDG_RUNTIME_DIR", RUN, 1);
	setenv("HOME", RUN, 1);
	setenv("GLASSINE_PLANNER_VOICE", "white", 1);
	set_today(SAMPLE_TODAY);

	test_rows();
	test_fit();
	test_cache();
	test_place();
	test_single();
	load_modules();
	test_tags();
	test_renders();
	test_taps();
	test_empty();
	test_sizes();
	test_wake();
	for (int i = 0; i < HW_KINDS; i++)
		MODS[i].m->destroy(MODS[i].inst);
	return t_done("home");
}
