// SPDX-License-Identifier: GPL-2.0-or-later
/* Ask and the index (ask.h). The first half is plain C over the store (the question, the
 * documents, the index's ids and hashes, the note's contents, the rules for when); the second is the
 * bus client: one thread with a connection of its own does every call that waits for the service,
 * and hands what came back to the planner's thread in a queue (an eventfd wakes its poll). The
 * planner's thread alone reads and changes the store. */
#include "ask.h"
#include "i18n.h"
#include "journal.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

/* ---- utf-8 ---- */

static bool cont(unsigned char c)
{
	return (c & 0xC0) == 0x80;
}

/* the byte offset of the code point that starts the last n code points of s (len bytes) */
static size_t tail_start(const char *s, size_t len, int n)
{
	size_t i = len;
	while (i > 0 && n > 0) {
		i--;
		while (i > 0 && cont((unsigned char)s[i]))
			i--;
		n--;
	}
	return i;
}

/* bytes of the first n code points of s */
static size_t head_len(const char *s, size_t len, int n)
{
	size_t i = 0;
	while (i < len && n > 0) {
		i++;
		while (i < len && cont((unsigned char)s[i]))
			i++;
		n--;
	}
	return i;
}

static bool is_space(unsigned char c)
{
	return c == ' ' || c == '\n' || c == '\t' || c == '\r';
}

size_t ask_question(const char *reading, char *o, size_t n)
{
	if (!n)
		return 0;
	o[0] = 0;
	if (!reading)
		return 0;
	size_t len = strlen(reading);
	/* a trailing question mark is not part of it (FR-040): nor the space around it */
	for (;;) {
		while (len && is_space((unsigned char)reading[len - 1]))
			len--;
		if (len && reading[len - 1] == '?')
			len--;
		else
			break;
	}
	size_t b = len > (size_t)ASK_QUESTION_CHARS ? tail_start(reading, len, ASK_QUESTION_CHARS) : 0;
	while (b < len && is_space((unsigned char)reading[b]))
		b++;
	size_t k = len - b;
	if (k >= n) { /* never cut inside a sequence */
		k = n - 1;
		while (k > 0 && cont((unsigned char)reading[b + k]))
			k--;
	}
	memcpy(o, reading + b, k);
	o[k] = 0;
	return k;
}

/* ---- documents ---- */

static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
	const unsigned char *b = p;
	for (size_t i = 0; i < n; i++)
		h = (h ^ b[i]) * 1099511628211ULL;
	return h;
}

void ask_key(const struct entry *x, char *o)
{
	uint64_t h = 14695981039346656037ULL;
	h = fnv(h, x->cal, strlen(x->cal));
	h = fnv(h, "\x1f", 1);
	h = fnv(h, x->uid, strlen(x->uid));
	snprintf(o, ASK_KEY, "%016llx", (unsigned long long)h);
}


/* s with every byte that is not valid UTF-8 replaced by U+FFFD (only valid text goes over the bus) */
static char *utf8_clean(const char *s)
{
	size_t n = strlen(s);
	char *o = malloc(3 * n + 1);
	if (!o)
		return NULL;
	size_t k = 0;
	for (size_t i = 0; i < n;) {
		unsigned char c = (unsigned char)s[i];
		int len = c < 0x80 ? 1 : c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
		bool ok = len && i + len <= n;
		for (int j = 1; ok && j < len; j++)
			ok = cont((unsigned char)s[i + j]);
		if (ok && len == 3 && c == 0xE0)
			ok = (unsigned char)s[i + 1] >= 0xA0;
		if (ok && len == 3 && c == 0xED)
			ok = (unsigned char)s[i + 1] < 0xA0;
		if (ok && len == 4 && c == 0xF0)
			ok = (unsigned char)s[i + 1] >= 0x90;
		if (ok && len == 4 && c == 0xF4)
			ok = (unsigned char)s[i + 1] < 0x90;
		if (ok) {
			memcpy(o + k, s + i, len);
			k += len, i += len;
		} else {
			memcpy(o + k, "\xef\xbf\xbd", 3);
			k += 3, i++;
		}
	}
	o[k] = 0;
	return o;
}

#define DOC_MAX 90000 /* bytes of one document's text (the service takes 100000) */

static char *join_text(const struct entry *x)
{
	const char *p[3] = { x->f.value, NULL, NULL };
	if (x->kind == E_EVENT) /* its title, its notes, its place (FR-044) */
		p[1] = x->xf[EF_NOTES - 1].value, p[2] = x->xf[EF_WHERE - 1].value;
	size_t len = 4;
	for (int i = 0; i < 3; i++)
		len += p[i] ? strlen(p[i]) + 1 : 0;
	char *t = calloc(1, len);
	if (!t)
		return NULL;
	for (int i = 0; i < 3; i++)
		if (p[i] && *p[i]) {
			if (*t)
				strcat(t, "\n");
			strcat(t, p[i]);
		}
	/* only valid UTF-8 goes over the bus, and one document is not endless */
	char *v = utf8_clean(t);
	free(t);
	if (!v)
		return NULL;
	size_t vl = strlen(v);
	if (vl > DOC_MAX) {
		vl = DOC_MAX;
		while (vl > 0 && cont((unsigned char)v[vl]))
			vl--;
		v[vl] = 0;
	}
	return v;
}

static bool blank(const char *t)
{
	for (; t && *t; t++)
		if (!is_space((unsigned char)*t))
			return false;
	return true;
}

bool ask_doc_of(struct store *s, struct entry *x, struct ask_doc *d)
{
	if (x->kind != E_JOURNAL && x->kind != E_EVENT && x->kind != E_TODO)
		return false;
	if (x->has_rid || !store_shown(s, x))
		return false;
	char *t = join_text(x);
	if (!t || blank(t)) {
		free(t);
		return false;
	}
	memset(d, 0, sizeof *d);
	ask_key(x, d->key);
	d->text = t;
	int y, m, dd;
	day_to_ymd(x->per.start, &y, &m, &dd);
	snprintf(d->day, sizeof d->day, "%04d-%02d-%02d", y, m, dd);
	d->dayn = x->per.start;
	d->kind = x->kind == E_EVENT ? "event" : x->kind == E_TODO ? "todo" : x->ev[0] ? "note" : "entry";
	if (x->kind == E_JOURNAL && x->ev[0])
		snprintf(d->ev, sizeof d->ev, "%s", x->ev);
	uint64_t h = 14695981039346656037ULL;
	h = fnv(h, t, strlen(t));
	h = fnv(h, d->day, strlen(d->day));
	h = fnv(h, d->kind, strlen(d->kind));
	h = fnv(h, d->ev, strlen(d->ev));
	d->hash = h;
	return true;
}

int ask_docs(struct store *s, struct ask_doc **out)
{
	int n = 0, cap = 64;
	struct ask_doc *d = malloc(cap * sizeof *d);
	*out = NULL;
	if (!d)
		return 0;
	for (int i = 0; i < s->n; i++) {
		if (n == cap) {
			struct ask_doc *nd = realloc(d, (cap *= 2) * sizeof *d);
			if (!nd) {
				ask_docs_free(d, n);
				return 0;
			}
			d = nd;
		}
		if (ask_doc_of(s, s->e[i], &d[n]))
			n++;
	}
	*out = d;
	return n;
}

void ask_docs_free(struct ask_doc *d, int n)
{
	for (int i = 0; i < n; i++)
		free(d[i].text);
	free(d);
}

/* ---- the index's ids and hashes ---- */

static int ix_cmp(const void *a, const void *b)
{
	return strcmp(((const struct ask_ix *)a)->key, ((const struct ask_ix *)b)->key);
}

static void ix_sort(struct ask_idx *x)
{
	if (!x->unsorted)
		return;
	int k = 0;
	for (int i = 0; i < x->n; i++) /* deleted ones (key "") go */
		if (x->e[i].key[0])
			x->e[k++] = x->e[i];
	x->n = k;
	qsort(x->e, x->n, sizeof *x->e, ix_cmp);
	x->unsorted = false;
}

const struct ask_ix *ask_idx_find(struct ask_idx *x, const char *key)
{
	if (!x->n) /* (bsearch takes no NULL base, and an index that holds nothing has none) */
		return NULL;
	ix_sort(x);
	struct ask_ix k;
	snprintf(k.key, sizeof k.key, "%s", key);
	return bsearch(&k, x->e, x->n, sizeof *x->e, ix_cmp);
}

void ask_idx_put(struct ask_idx *x, const char *key, uint64_t hash, int day)
{
	struct ask_ix *f = (struct ask_ix *)ask_idx_find(x, key);
	if (f) {
		f->hash = hash, f->day = day;
		return;
	}
	if (x->n == x->cap) {
		int cap = x->cap ? 2 * x->cap : 256;
		struct ask_ix *ne = realloc(x->e, cap * sizeof *ne);
		if (!ne)
			return;
		x->e = ne, x->cap = cap;
	}
	struct ask_ix *e = &x->e[x->n++];
	snprintf(e->key, sizeof e->key, "%s", key);
	e->hash = hash, e->day = day;
	x->unsorted = true;
}

void ask_idx_del(struct ask_idx *x, const char *key)
{
	struct ask_ix *f = (struct ask_ix *)ask_idx_find(x, key);
	if (f) {
		f->key[0] = 0;
		x->unsorted = true;
	}
}

int ask_idx_newest(struct ask_idx *x)
{
	ix_sort(x);
	int m = 0;
	for (int i = 0; i < x->n; i++)
		if (x->e[i].day > m)
			m = x->e[i].day;
	return m;
}

void ask_idx_clear(struct ask_idx *x)
{
	x->n = 0;
	x->last = 0;
}

void ask_idx_free(struct ask_idx *x)
{
	free(x->e);
	memset(x, 0, sizeof *x);
}

bool ask_idx_load(struct ask_idx *x, const char *dir)
{
	memset(x, 0, sizeof *x);
	if (!dir || !*dir)
		return true;
	snprintf(x->path, sizeof x->path, "%s/ask.idx", dir);
	FILE *f = fopen(x->path, "r");
	if (!f)
		return true;
	char l[128];
	if (!fgets(l, sizeof l, f) || strncmp(l, "ask-idx 1", 9)) {
		fclose(f);
		return false;
	}
	while (fgets(l, sizeof l, f)) {
		long long last;
		char key[ASK_KEY];
		unsigned long long h;
		int day;
		if (sscanf(l, "last %lld", &last) == 1)
			x->last = last;
		else if (sscanf(l, "%19s %llx %d", key, &h, &day) == 3)
			ask_idx_put(x, key, h, day);
	}
	fclose(f);
	ix_sort(x);
	return true;
}

bool ask_idx_save(struct ask_idx *x)
{
	if (!x->path[0])
		return true;
	ix_sort(x);
	char tmp[sizeof x->path + 8];
	snprintf(tmp, sizeof tmp, "%s.tmp", x->path);
	FILE *f = fopen(tmp, "w");
	if (!f)
		return false;
	fprintf(f, "ask-idx 1\nlast %lld\n", x->last);
	for (int i = 0; i < x->n; i++)
		fprintf(f, "%s %016llx %d\n", x->e[i].key, (unsigned long long)x->e[i].hash, x->e[i].day);
	bool ok = !fflush(f) && !fsync(fileno(f));
	ok = !fclose(f) && ok;
	return ok && !rename(tmp, x->path);
}

static int doc_by_key(const void *a, const void *b)
{
	return strcmp((*(const struct ask_doc *const *)a)->key, (*(const struct ask_doc *const *)b)->key);
}

void ask_plan_make(struct store *s, struct ask_idx *x, bool all, struct ask_plan *p)
{
	memset(p, 0, sizeof *p);
	p->nd = ask_docs(s, &p->docs);
	p->chg = malloc((p->nd + 1) * sizeof *p->chg);
	if (!p->chg)
		return;
	for (int i = 0; i < p->nd; i++) {
		const struct ask_ix *e = all ? NULL : ask_idx_find(x, p->docs[i].key);
		if (all || !e || e->hash != p->docs[i].hash)
			p->chg[p->nchg++] = i;
	}
	if (all)
		return;
	/* handed over earlier, no longer a document (deleted, hidden, emptied) */
	ix_sort(x);
	const struct ask_doc **by = malloc((p->nd + 1) * sizeof *by);
	p->gone = malloc((x->n + 1) * sizeof *p->gone);
	if (!by || !p->gone) {
		free(by);
		return;
	}
	for (int i = 0; i < p->nd; i++)
		by[i] = &p->docs[i];
	qsort(by, p->nd, sizeof *by, doc_by_key);
	for (int i = 0; i < x->n; i++) {
		struct ask_doc k;
		snprintf(k.key, sizeof k.key, "%s", x->e[i].key);
		const struct ask_doc *kp = &k;
		if (!bsearch(&kp, by, p->nd, sizeof *by, doc_by_key))
			snprintf(p->gone[p->ngone++], ASK_KEY, "%s", x->e[i].key);
	}
	free(by);
}

void ask_plan_free(struct ask_plan *p)
{
	if (!p)
		return;
	ask_docs_free(p->docs, p->nd);
	free(p->chg);
	free(p->gone);
	memset(p, 0, sizeof *p);
}

/* ---- when ---- */

bool ask_writing(bool pen_down, bool busy, long long now_ms, long long pen_up_ms, long long pause_ms)
{
	return pen_down || busy || (pen_up_ms > 0 && now_ms - pen_up_ms < pause_ms);
}

bool ask_due(int mode, long long last_s, long long now_s, long long idle_ms, bool charging)
{
	switch (mode) {
	case 0: return now_s - last_s >= 24 * 3600;
	case 1: return (idle_ms >= ASK_IDLE_MS || charging) && now_s - last_s >= ASK_SPACING_S;
	case 2: return now_s - last_s >= 3600;
	default: return false; /* only when the person asks */
	}
}

bool ask_resub_ok(long long idle_ms, bool charging)
{
	return idle_ms >= ASK_IDLE_MS || charging;
}

long long ask_timeout_ms(int setting)
{
	static const int MIN[5] = { 10, 2, 5, 20, 30 };
	return MIN[setting < 0 || setting > 4 ? 0 : setting] * 60000LL;
}

bool ask_slept(long long mono0, long long boot0, long long mono1, long long boot1)
{
	return (boot1 - boot0) - (mono1 - mono0) > 3000;
}

bool ask_charging(void)
{
	const char *e = getenv("GLASSINE_PLANNER_CHARGING");
	if (e && *e)
		return *e == '1';
	DIR *d = opendir("/sys/class/power_supply");
	bool yes = false;
	struct dirent *de;
	while (d && !yes && (de = readdir(d))) {
		if (de->d_name[0] == '.')
			continue;
		char p[300], st[32] = "";
		snprintf(p, sizeof p, "/sys/class/power_supply/%s/status", de->d_name);
		FILE *f = fopen(p, "r");
		if (f) {
			if (fgets(st, sizeof st, f))
				yes = !strncmp(st, "Charging", 8);
			fclose(f);
		}
	}
	if (d)
		closedir(d);
	return yes;
}

/* ---- the note ---- */

static void flat(char *s)
{
	for (; *s; s++)
		if (*s == '\n' || *s == '\t' || *s == '\r')
			*s = ' ';
}

/* x's reading as a result shows it */
void ask_excerpt(struct store *s, struct entry *x, char *o, size_t n)
{
	char t[600] = "";
	const char *r = x->f.value ? x->f.value : "";
	if (x->kind == E_JOURNAL && x->ev[0]) { /* a note: on its event, then its words */
		char hd[160];
		jr_heading(s, x, hd, sizeof hd);
		if (hd[0])
			snprintf(t, sizeof t, _("on %s · %s"), hd, r);
		else
			snprintf(t, sizeof t, "%s", r);
	} else if (x->kind == E_EVENT) {
		if (x->allday)
			snprintf(t, sizeof t, _("%s · all day"), r);
		else
			snprintf(t, sizeof t, "%s · %02d:%02d–%02d:%02d", r, (x->start / 60) % 24, x->start % 60, (x->end / 60) % 24, x->end % 60);
	} else
		snprintf(t, sizeof t, "%s", r);
	flat(t);
	/* about ASK_EXCERPT characters: cut at a word, ... */
	char *v = utf8_clean(t);
	if (v)
		snprintf(t, sizeof t, "%s", v);
	free(v);
	size_t len = strlen(t), hl = head_len(t, len, ASK_EXCERPT);
	if (hl < len) {
		size_t k = hl;
		while (k > hl / 2 && t[k] != ' ')
			k--;
		if (t[k] == ' ' && k > hl / 2)
			hl = k;
		while (hl && is_space((unsigned char)t[hl - 1]))
			hl--;
		t[hl] = 0;
		snprintf(o, n, "%s…", t);
	} else
		snprintf(o, n, "%s", t);
}

static const char *kind_label(const struct entry *x)
{
	return x->kind == E_EVENT ? _("Event") : x->kind == E_TODO ? _("To-do") : x->ev[0] ? _("Note") : _("Entry");
}

void ask_note_build(struct store *s, const struct ask_hit *hit, int nhit, const struct ask_state *st, uint32_t asked, int foot_day,
		    struct ask_note *o)
{
	uint32_t seq = o->seq;
	memset(o, 0, sizeof *o);
	o->seq = seq, o->asked = asked, o->foot_day = foot_day, o->shown = ASK_PAGE;
	struct entry *res[ASK_MAX];
	memset(res, 0, sizeof res);
	if (nhit > ASK_MAX)
		nhit = ASK_MAX;
	/* one pass: each entry's id against the answer's */
	for (int i = 0; i < s->n && nhit; i++) {
		struct entry *x = s->e[i];
		if ((x->kind != E_JOURNAL && x->kind != E_EVENT && x->kind != E_TODO) || x->has_rid)
			continue;
		char k[ASK_KEY];
		ask_key(x, k);
		for (int j = 0; j < nhit; j++)
			if (!res[j] && !strcmp(hit[j].key, k)) {
				res[j] = x;
				break;
			}
	}
	for (int j = 0; j < nhit; j++) {
		struct entry *x = res[j];
		if (!x || x->id == asked || !store_shown(s, x) || !x->f.value || blank(x->f.value))
			continue; /* one the planner no longer has, hides or has no words for is left out (FR-045); never the asked entry */
		struct ask_row *r = &o->row[o->n++];
		r->id = x->id;
		snprintf(r->kind, sizeof r->kind, "%s", kind_label(x));
		r->day = x->per.start;
		r->done = x->kind == E_TODO && x->done;
		ask_excerpt(s, x, r->text, sizeof r->text);
	}
	if (o->n)
		o->how = AH_RESULTS;
	else if (st && st->ok && st->read == 0)
		o->how = AH_EMPTY, o->foot_day = 0;
	else
		o->how = AH_NOTHING;
}

int ask_note_shown(const struct ask_note *n)
{
	return n->n < n->shown ? n->n : n->shown;
}

bool ask_note_more(const struct ask_note *n)
{
	return n->n > n->shown;
}

void ask_note_more_tap(struct ask_note *n)
{
	n->shown += ASK_PAGE;
	if (n->shown > n->n)
		n->shown = n->n;
}

