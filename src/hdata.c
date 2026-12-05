// SPDX-License-Identifier: GPL-2.0-or-later
/* What the planner's widgets on Home show (hdata.h). */
#include "hdata.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <glib.h>

/* ---- the snapshot ---- */

void hd_data_dir(char *out, size_t n)
{
	const char *e = getenv("GLASSINE_PLANNER_DATA"), *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
	if (e && *e)
		snprintf(out, n, "%s", e);
	else if (x && *x)
		snprintf(out, n, "%s/glassine-planner", x);
	else
		snprintf(out, n, "%s/.local/share/glassine-planner", h ? h : "");
}

static const char *const FILES[] = { "planner.ics", "pim.cache", "settings.conf" };

static bool journal_name(const char *n)
{
	return !strncmp(n, "planner.journal.", 16) || !strncmp(n, "pim.journal.", 12);
}

unsigned long long hd_sig(const char *dir)
{
	unsigned long long h = 0;
	char p[PATH_MAX + 64];
	struct stat st;
#define MIX(v) (h = (h ^ (unsigned long long)(v)) * 1099511628211ULL)
	for (size_t i = 0; i < sizeof FILES / sizeof *FILES; i++) {
		snprintf(p, sizeof p, "%s/%s", dir, FILES[i]);
		if (stat(p, &st) == 0)
			MIX(i + 1), MIX(st.st_ino), MIX(st.st_size), MIX(st.st_mtim.tv_sec), MIX(st.st_mtim.tv_nsec);
	}
	DIR *d = opendir(dir);
	for (struct dirent *e; d && (e = readdir(d));) {
		if (!journal_name(e->d_name))
			continue;
		snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
		if (stat(p, &st) == 0) {
			for (const char *c = e->d_name; *c; c++)
				MIX((unsigned char)*c);
			MIX(st.st_size), MIX(st.st_mtim.tv_sec), MIX(st.st_mtim.tv_nsec);
		}
	}
	if (d)
		closedir(d);
#undef MIX
	return h ? h | 1 : 0;
}

size_t hd_files(const char *dir, char (*out)[PATH_MAX], size_t max)
{
	size_t n = 0;
	for (size_t i = 0; i < sizeof FILES / sizeof *FILES && n < max; i++)
		snprintf(out[n++], PATH_MAX, "%s/%s", dir, FILES[i]);
	DIR *d = opendir(dir);
	for (struct dirent *e; d && n < max && (e = readdir(d));)
		if (journal_name(e->d_name))
			snprintf(out[n++], PATH_MAX, "%s/%s", dir, e->d_name);
	if (d)
		closedir(d);
	return n;
}

void hd_open(struct hd_snap *h, const char *dir)
{
	memset(h, 0, sizeof *h);
	snprintf(h->dir, sizeof h->dir, "%s", dir);
	store_init(&h->s, dir);
}

void hd_close(struct hd_snap *h)
{
	store_free(&h->s);
}

/* ---- the person's store's cache (pim.cache, as pim.c writes it) ----
 *   glassine-planner pim cache 1
 *   <SHA-256 of the rest>
 *   C <calendar's href>\n<account>\n
 *   O <bytes>\n<href>\n<etag>\n<text>\n
 * Read here without the store's bus: the objects go to the planner's store as pim.c hands them over */
#define CACHE_HEAD "glassine-planner pim cache 1\n"

static char *take_line(char **at, char *end)
{
	char *l = *at, *nl = l < end ? memchr(l, '\n', (size_t)(end - l)) : NULL;
	if (!nl)
		return NULL;
	*nl = 0;
	*at = nl + 1;
	return l;
}

static void coll_of(const char *href, char *out, size_t n)
{
	snprintf(out, n, "%s", href);
	char *sl = strrchr(out, '/');
	if (sl)
		sl[1] = 0;
}

static bool load_cache(struct hd_snap *h)
{
	char p[PATH_MAX + 16];
	snprintf(p, sizeof p, "%s/pim.cache", h->dir);
	char *t = NULL;
	gsize n = 0;
	if (!g_file_get_contents(p, &t, &n, NULL))
		return false;
	size_t hl = strlen(CACHE_HEAD);
	char *at = t + hl, *end = t + n, *sum = n > hl && !memcmp(t, CACHE_HEAD, hl) ? take_line(&at, end) : NULL;
	char *is = sum ? g_compute_checksum_for_data(G_CHECKSUM_SHA256, (guchar *)at, (gsize)(end - at)) : NULL;
	bool ok = is && !strcmp(is, sum);
	g_free(is);
	if (!ok) {
		g_free(t);
		return false; /* not whole: none of it */
	}
	struct store *s = &h->s;
	s->pim = true;
	s->jid = 1 << 30; /* no process has this id: nothing of an instance's own is set aside (store_load) */
	store_load(s); /* the settings (the calendars hidden here); in the person's store: no entries of its own file */
	while (at < end) { /* the calendars, then the objects (the kinds a calendar takes are not read here) */
		char *l = take_line(&at, end);
		if (l && !strncmp(l, "C ", 2)) {
			char *acc = take_line(&at, end);
			if (!acc)
				break;
			struct pl_cal c = { .kinds = CK_EVENT | CK_TODO | CK_JOURNAL };
			snprintf(c.href, sizeof c.href, "%s", l + 2);
			snprintf(c.name, sizeof c.name, "%s", l + 2);
			snprintf(c.account, sizeof c.account, "%s", acc);
			store_cal_set(s, &c);
			continue;
		}
		size_t len = l && !strncmp(l, "O ", 2) ? strtoul(l + 2, NULL, 10) : 0;
		char *href = len ? take_line(&at, end) : NULL, *etag = href ? take_line(&at, end) : NULL;
		if (!etag || (size_t)(end - at) <= len)
			break;
		char coll[PL_HREF], uid[PL_UID];
		coll_of(href, coll, sizeof coll);
		if (store_cal(s, coll)) {
			char *text = g_strndup(at, len);
			store_take_item(s, coll, href, text, uid, sizeof uid);
			g_free(text);
		}
		at += len + 1;
	}
	store_pim_replay_early(s); /* the changes of instances that ended, over what was cached */
	g_free(t);
	return true;
}

static time_t mtime_of(const char *dir, const char *name)
{
	char p[PATH_MAX + 64];
	struct stat st;
	snprintf(p, sizeof p, "%s/%s", dir, name);
	return stat(p, &st) == 0 ? st.st_mtime : 0;
}

bool hd_read(struct hd_snap *h)
{
	unsigned long long sig = hd_sig(h->dir);
	if (h->sig && sig == h->sig)
		return false;
	store_free(&h->s);
	store_init(&h->s, h->dir); /* (the folder is only read: nothing here is saved) */
	h->full = false;
	/* the planner's own file, or the person's store's cache: whichever the planner kept last (it reads
	 * one of them; the other may be an older leftover) */
	time_t ics = mtime_of(h->dir, "planner.ics"), cache = mtime_of(h->dir, "pim.cache");
	if (cache && cache >= ics && load_cache(h)) {
		h->full = true;
	} else {
		store_free(&h->s);
		store_init(&h->s, h->dir);
		store_load(&h->s); /* the file and the journals of the planner's own, the settings */
	}
	h->sig = sig ? sig : 1;
	return true;
}

/* ---- what a widget is made of ---- */

static struct hd_row row_of(const struct entry *e, int kind)
{
	return (struct hd_row){ .kind = kind, .at = e->allday ? 0 : e->start, .done = e->done, .age = e->age, .e = e };
}

int hd_day_rows(struct store *s, int day, bool todos, struct hd_row *out, int max)
{
	struct entry *ev[HD_MAX], *td[HD_MAX];
	int n = 0, ne = store_events(s, day, ev, HD_MAX);
	for (int i = 0; i < ne && n < max; i++)
		out[n++] = row_of(ev[i], ev[i]->allday ? HK_ALLDAY : HK_EVENT);
	int nt = todos ? store_list(s, E_TODO, period_of(P_DAY, day), NULL, td, HD_MAX) : 0;
	for (int i = 0; i < nt && n < max; i++)
		out[n++] = row_of(td[i], HK_TODO);
	return n;
}

int hd_todo_rows(struct store *s, struct period p, struct hd_row *out, int max)
{
	struct entry *td[HD_MAX];
	int nt = store_list(s, E_TODO, p, NULL, td, HD_MAX), n = 0;
	for (int i = 0; i < nt && n < max; i++)
		out[n++] = row_of(td[i], HK_TODO);
	return n;
}

int hd_fit(const struct hd_row *r, int n, const double h[HK_KINDS], double avail, double more_h, bool *keep)
{
	double tot = 0;
	for (int i = 0; i < n; i++)
		keep[i] = true, tot += h[r[i].kind];
	int gone = 0;
	while (tot + (gone ? more_h : 0) > avail + 0.001) {
		int best = -1;
		for (int pass = 0; pass < 2 && best < 0; pass++) /* pass 0: done to-dos, pass 1: open ones; the oldest first */
			for (int i = 0; i < n; i++)
				if (keep[i] && r[i].kind == HK_TODO && r[i].done == (pass == 0) && (best < 0 || r[i].age < r[best].age))
					best = i;
		for (int i = n - 1; best < 0 && i >= 0; i--) /* events from the end of the day */
			if (keep[i])
				best = i;
		if (best < 0)
			break;
		keep[best] = false;
		tot -= h[r[best].kind];
		gone++;
	}
	return gone;
}

void hd_week(struct store *s, int day, struct hd_wday out[7])
{
	int first = period_of(P_WEEK, day).start;
	for (int i = 0; i < 7; i++) {
		struct hd_row rows[HD_MAX];
		int n = hd_day_rows(s, first + i, false, rows, HD_MAX);
		out[i].day = first + i;
		out[i].n = n;
		for (int k = 0; k < n && k < HD_DAY; k++)
			out[i].row[k] = rows[k];
	}
}

void hd_month_dots(struct store *s, int day, bool dots[32])
{
	struct period m = period_of(P_MONTH, day);
	int last = period_end(m);
	memset(dots, 0, 32 * sizeof *dots);
	struct entry *ev[HD_MAX];
	for (int d = m.start; d <= last; d++)
		if (store_events(s, d, ev, 1) > 0)
			dots[d - m.start + 1] = true;
	for (int i = 0; i < s->n; i++) { /* a to-do, note, priority or journal entry of the day itself */
		const struct entry *e = s->e[i];
		if ((e->kind == E_TODO || e->kind == E_NOTE || e->kind == E_PRIO || e->kind == E_JOURNAL) && e->per.kind == P_DAY &&
		    e->per.start >= m.start && e->per.start <= last && store_shown(s, e))
			dots[e->per.start - m.start + 1] = true;
	}
}
