// SPDX-License-Identifier: GPL-2.0-or-later
/* The planner's data (store.h). */
#include <ctype.h>
#include <math.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <limits.h>

#include "rrule.h"
#include "store.h"
#include "journal.h"
#include "ics.h"
#include "tz.h"
#include "i18n.h"

struct tzc {
	char id[128];
	const struct tz *z; /* NULL: none of that name */
	struct tz *own;
};

/* ---- dates (H. Hinnant's public-domain civil-day algorithms) ---- */

int day_from_ymd(int y, int m, int d)
{
	y -= m <= 2;
	int era = (y >= 0 ? y : y - 399) / 400;
	int yoe = y - era * 400;
	int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

void day_to_ymd(int z, int *y, int *m, int *d)
{
	z += 719468;
	int era = (z >= 0 ? z : z - 146096) / 146097;
	int doe = z - era * 146097;
	int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	int yy = yoe + era * 400;
	int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	int mp = (5 * doy + 2) / 153;
	*d = doy - (153 * mp + 2) / 5 + 1;
	*m = mp + (mp < 10 ? 3 : -9);
	*y = yy + (*m <= 2);
}

int day_weekday(int day)
{
	int w = (day + 3) % 7; /* 1970-01-01 was a Thursday */
	return w < 0 ? w + 7 : w;
}

int days_in_month(int y, int m)
{
	static const int n[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
		return 29;
	return n[m - 1];
}

int day_today(void)
{
	const char *e = getenv("GLASSINE_PLANNER_TODAY"); /* tests and renders: YYYY-MM-DD */
	int y, m, d;
	if (e && sscanf(e, "%d-%d-%d", &y, &m, &d) == 3)
		return day_from_ymd(y, m, d);
	time_t t = time(NULL);
	struct tm tm;
	localtime_r(&t, &tm);
	return day_from_ymd(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

int week_number(int day)
{
	int thu = day - day_weekday(day) + 3, y, m, d;
	day_to_ymd(thu, &y, &m, &d);
	return (thu - day_from_ymd(y, 1, 1)) / 7 + 1;
}

struct period period_of(enum pkind k, int day)
{
	struct period p = { k, day };
	if (k == P_WEEK)
		p.start = day - day_weekday(day);
	else if (k == P_MONTH) {
		int y, m, d;
		day_to_ymd(day, &y, &m, &d);
		p.start = day_from_ymd(y, m, 1);
	}
	return p;
}

int period_end(struct period p)
{
	if (p.kind == P_DAY)
		return p.start;
	if (p.kind == P_WEEK)
		return p.start + 6;
	int y, m, d;
	day_to_ymd(p.start, &y, &m, &d);
	return p.start + days_in_month(y, m) - 1;
}

struct period period_step(struct period p, int n)
{
	if (p.kind == P_DAY)
		return (struct period){ P_DAY, p.start + n };
	if (p.kind == P_WEEK)
		return (struct period){ P_WEEK, p.start + 7 * n };
	int y, m, d;
	day_to_ymd(p.start, &y, &m, &d);
	int mm = (y * 12 + m - 1) + n;
	return (struct period){ P_MONTH, day_from_ymd(mm / 12, mm % 12 + 1, 1) };
}

bool period_eq(struct period a, struct period b)
{
	return a.kind == b.kind && a.start == b.start;
}

void day_text(char *out, size_t n, const char *fmt, int day)
{
	int y, m, d;
	day_to_ymd(day, &y, &m, &d);
	struct tm tm = { .tm_mday = d, .tm_mon = m - 1, .tm_year = y - 1900, .tm_wday = (day_weekday(day) + 1) % 7 };
	i18n_date(out, n, fmt, &tm);
}

const char *pkind_name(enum pkind k)
{
	return k == P_DAY ? "day" : k == P_WEEK ? "week" : "month";
}

int pkind_parse(const char *s)
{
	return !strcmp(s, "day") ? P_DAY : !strcmp(s, "week") ? P_WEEK : !strcmp(s, "month") ? P_MONTH : -1;
}

/* ---- fields ---- */

/* a new version of a field's ink: unique among all fields, so painted ink is kept by it alone */
static uint32_t field_gen;
static void field_changed(struct field *f)
{
	f->gen = ++field_gen ? field_gen : ++field_gen;
}

static void words_free(struct field *f)
{
	for (int i = 0; i < f->nw; i++) {
		free(f->w[i].ks);
		free(f->w[i].path);
	}
	free(f->w);
	f->w = NULL;
	f->nw = 0;
}

void field_free(struct field *f)
{
	for (int i = 0; i < f->ns; i++)
		free(f->s[i].pt);
	free(f->s);
	for (int i = 0; i < f->nneat; i++)
		free(f->neat[i].pt);
	free(f->neat);
	words_free(f);
	free(f->value);
	free(f->state);
	free(f->out);
	memset(f, 0, sizeof *f);
}

struct field *entry_sub(struct entry *e, int sub)
{
	if (!e || sub < 0 || sub >= EF_N || (sub && e->kind != E_EVENT))
		return NULL;
	return sub ? &e->xf[sub - 1] : &e->f;
}

static void keep_free(struct keep *k);
void entry_fields_free(struct entry *e)
{
	field_free(&e->f);
	for (int i = 0; i < EF_N - 1; i++)
		field_free(&e->xf[i]);
	keep_free(e->keep);
	e->keep = NULL;
	free(e->rule);
	free(e->exd);
	free(e->rdt);
	e->rule = NULL, e->exd = e->rdt = NULL, e->nexd = e->nrdt = 0;
}

/* the fields of x now belong to another entry (a copy of x) */
static void entry_fields_given(struct entry *x)
{
	memset(&x->f, 0, sizeof x->f);
	memset(x->xf, 0, sizeof x->xf);
	x->keep = NULL;
	x->rule = NULL, x->exd = x->rdt = NULL, x->nexd = x->nrdt = 0;
}

static void strokes_remove(struct pl_stroke *s, int *n, uint32_t k)
{
	for (int i = 0; i < *n; i++)
		if (s[i].k == k) {
			free(s[i].pt);
			memmove(&s[i], &s[i + 1], (*n - i - 1) * sizeof *s);
			(*n)--;
			return;
		}
}

bool field_set_neat(struct field *f, uint32_t k, const struct pl_point *p, int n)
{
	const struct pl_stroke *was = field_neat(f, k);
	bool same = was && was->n == n;
	for (int i = 0; same && i < n; i++)
		same = was->pt[i].x == p[i].x && was->pt[i].y == p[i].y && was->pt[i].p == p[i].p && was->pt[i].t == p[i].t;
	if (same)
		return false; /* the same again (the region tells what it restored) */
	field_changed(f);
	strokes_remove(f->neat, &f->nneat, k);
	struct pl_stroke *s = realloc(f->neat, (f->nneat + 1) * sizeof *s);
	if (!s)
		return true;
	f->neat = s;
	struct pl_point *c = malloc((n ? n : 1) * sizeof *c);
	if (!c)
		return true;
	memcpy(c, p, n * sizeof *c);
	f->neat[f->nneat++] = (struct pl_stroke){ k, c, n };
	return true;
}

const struct pl_stroke *field_neat(const struct field *f, uint32_t k)
{
	for (int i = 0; i < f->nneat; i++)
		if (f->neat[i].k == k)
			return &f->neat[i];
	return NULL;
}

void field_set_words(struct field *f, const struct pl_word *w, int n)
{
	field_changed(f);
	words_free(f);
	if (n <= 0)
		return;
	f->w = calloc(n, sizeof *f->w);
	if (!f->w)
		return;
	for (int i = 0; i < n; i++) {
		struct pl_word *d = &f->w[f->nw++];
		*d = w[i];
		d->ks = w[i].nks ? malloc(w[i].nks * sizeof *d->ks) : NULL;
		d->path = w[i].npath ? malloc(w[i].npath * sizeof *d->path) : NULL;
		if (d->ks)
			memcpy(d->ks, w[i].ks, w[i].nks * sizeof *d->ks);
		else
			d->nks = 0;
		if (d->path)
			memcpy(d->path, w[i].path, w[i].npath * sizeof *d->path);
		else
			d->npath = 0;
	}
}

int field_word_of(const struct field *f, uint32_t k)
{
	for (int i = 0; i < f->nw; i++)
		for (int j = 0; j < f->w[i].nks; j++)
			if (f->w[i].ks[j] == k)
				return i;
	return -1;
}

bool field_neaten(const struct store *s, const struct field *f)
{
	return f->neaten == SHOW_FOLLOW ? s->neaten : f->neaten == SHOW_ON;
}

bool field_autograph(const struct store *s, const struct field *f)
{
	return f->autograph == SHOW_FOLLOW ? s->autograph : f->autograph == SHOW_ON;
}

void field_remove_stroke(struct field *f, uint32_t k)
{
	field_changed(f);
	strokes_remove(f->neat, &f->nneat, k);
	for (int i = 0; i < f->ns; i++)
		if (f->s[i].k == k) {
			free(f->s[i].pt);
			memmove(&f->s[i], &f->s[i + 1], (f->ns - i - 1) * sizeof *f->s);
			f->ns--;
			return;
		}
}

uint32_t field_fresh_k(const struct field *f)
{
	uint32_t top = f->ktop;
	for (int i = 0; i < f->ns; i++)
		if (f->s[i].k >= top)
			top = f->s[i].k + 1;
	return top + PL_K_AHEAD;
}

void field_add_stroke(struct field *f, uint32_t k, const struct pl_point *p, int n)
{
	field_changed(f);
	if (k >= f->ktop)
		f->ktop = k + 1;
	field_remove_stroke(f, k);
	struct pl_stroke *s = realloc(f->s, (f->ns + 1) * sizeof *s);
	if (!s)
		return;
	f->s = s;
	struct pl_point *c = malloc((n ? n : 1) * sizeof *c);
	if (!c)
		return;
	memcpy(c, p, n * sizeof *c);
	f->s[f->ns++] = (struct pl_stroke){ k, c, n };
}

void field_set_value(struct field *f, const char *text, const void *state, size_t len)
{
	free(f->value);
	f->value = text && *text ? strdup(text) : NULL;
	free(f->state);
	f->state = NULL;
	f->state_len = 0;
	if (state && len) {
		f->state = malloc(len);
		if (f->state) {
			memcpy(f->state, state, len);
			f->state_len = len;
		}
	}
}

bool field_empty(const struct field *f)
{
	return f->ns == 0 && !(f->value && *f->value);
}

void field_extent(const struct field *f, double *right, double *bottom)
{
	double r = 0, b = 0;
	for (int i = 0; i < f->ns; i++) {
		int wi = field_word_of(f, f->s[i].k);
		double dx = wi >= 0 ? f->w[wi].dx : 0, dy = wi >= 0 ? f->w[wi].dy : 0;
		for (int j = 0; j < f->s[i].n; j++) {
			if (f->s[i].pt[j].x + dx > r)
				r = f->s[i].pt[j].x + dx;
			if (f->s[i].pt[j].y + dy > b)
				b = f->s[i].pt[j].y + dy;
		}
	}
	for (int i = 0; i < f->nw; i++)
		if (f->w[i].set) {
			r = fmax(r, f->w[i].box[0] + f->w[i].box[2]);
			b = fmax(b, f->w[i].box[1] + f->w[i].box[3]);
		}
	*right = r;
	*bottom = b;
}

/* ---- words from elsewhere (spec 002 FR-010, FR-016 to FR-018) ---- */

static bool is_space(char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/* the words of t (runs without white space), at most max */
static int words_of(const char *t, struct pl_span *o, int max)
{
	int n = 0;
	for (uint32_t i = 0; t && t[i] && n < max;) {
		while (t[i] && is_space(t[i]))
			i++;
		if (!t[i])
			break;
		uint32_t a = i;
		while (t[i] && !is_space(t[i]))
			i++;
		o[n++] = (struct pl_span){ a, i - a };
	}
	return n;
}

#define OUT_WORDS 256

void field_mark_outside(struct field *f)
{
	free(f->out);
	f->out = NULL;
	f->nout = 0;
	struct pl_span w[OUT_WORDS];
	int n = words_of(f->value, w, OUT_WORDS);
	if (n && (f->out = malloc(n * sizeof *f->out))) {
		memcpy(f->out, w, n * sizeof *w);
		f->nout = n;
	}
}

bool field_outside(const struct field *f, uint32_t start, uint32_t len)
{
	for (int i = 0; i < f->nout; i++)
		if (start >= f->out[i].start && start + len <= f->out[i].start + f->out[i].len)
			return true;
	return false;
}

/* the field's value becomes text: a word keeps its mark from elsewhere while it stands
 * unchanged in the new text, in the same order (the longest common run of words), and has no
 * ink of its own in the region's layout w; a changed or added word is the person's (FR-017) */
static void outside_follow(struct field *f, const char *text, const struct pl_word *w, int nw)
{
	if (!f->nout)
		return;
	const char *old = f->value ? f->value : "";
	text = text ? text : "";
	struct pl_span a[OUT_WORDS], b[OUT_WORDS];
	int na = words_of(old, a, OUT_WORDS), nb = words_of(text, b, OUT_WORDS);
	bool ma[OUT_WORDS];
	for (int i = 0; i < na; i++)
		ma[i] = field_outside(f, a[i].start, a[i].len);
	/* the longest common subsequence of the two word lists */
	int *t = calloc((size_t)(na + 1) * (nb + 1), sizeof *t);
	struct pl_span *o = nb ? malloc(nb * sizeof *o) : NULL;
	int no = 0;
	if (t && (o || !nb)) {
#define T(i, j) t[(i) * (nb + 1) + (j)]
		for (int i = na - 1; i >= 0; i--)
			for (int j = nb - 1; j >= 0; j--)
				T(i, j) = a[i].len == b[j].len && !memcmp(old + a[i].start, text + b[j].start, a[i].len)
						  ? T(i + 1, j + 1) + 1
						  : (T(i + 1, j) > T(i, j + 1) ? T(i + 1, j) : T(i, j + 1));
		for (int i = 0, j = 0; i < na && j < nb;) {
			if (a[i].len == b[j].len && !memcmp(old + a[i].start, text + b[j].start, a[i].len)) {
				bool ink = false;
				for (int k = 0; k < nw && !ink; k++)
					ink = w[k].nks && w[k].start < b[j].start + b[j].len && w[k].start + w[k].len > b[j].start;
				if (ma[i] && !ink)
					o[no++] = b[j];
				i++, j++;
			} else if (T(i + 1, j) >= T(i, j + 1))
				i++;
			else
				j++;
		}
#undef T
	}
	free(t);
	bool same = no == f->nout && (!no || !memcmp(o, f->out, no * sizeof *o));
	free(f->out);
	f->out = no ? o : NULL;
	f->nout = no;
	if (!no)
		free(o);
	if (!same) /* drawn otherwise: painted ink of it isn't kept */
		field_changed(f);
}

bool store_outside_hand(const struct store *s)
{
	return s->outside_hand == OUT_HAND && s->hand_ready;
}

/* the shipped fonts (data/fonts/NOTICE.md), each at the typed face's height: Patrick Hand's
 * letters are smaller for their size (GlassineOS/ui designs/planner PL.HANDS) */
const char *store_face_font(int c, const char **name, double *k)
{
	static const struct {
		const char *fam, *name;
		double k;
	} F[OUT_N] = { [OUT_TYPED] = { NULL, N_("Typed"), 1 },
		       [OUT_HAND] = { NULL, N_("Another hand"), 1 },
		       [OUT_PATRICK] = { "Patrick Hand", "Patrick Hand", 1.12 },
		       [OUT_ITIM] = { "Itim", "Itim", 1.0 } };
	if (c < 0 || c >= OUT_N)
		c = OUT_TYPED;
	if (name)
		*name = F[c].name;
	if (k)
		*k = F[c].k;
	return F[c].fam;
}

const char *store_outside_font(const struct store *s, double *k)
{
	if (k)
		*k = 1;
	return store_face_font(s->outside_hand, NULL, k);
}

/* ---- entries ---- */

bool pl_caches_off;

void store_init(struct store *s, const char *dir)
{
	memset(s, 0, sizeof *s);
	s->next_id = 1;
	s->strength = 0.65f;
	s->min_lane = 160; /* BK_MIN_LANE */
	s->dir = dir ? strdup(dir) : NULL;
	s->devz = tz_local(NULL);
}

static void occ_memo_free(struct store *s);
static void uidx_free(struct store *s);
static void uidx_dirty(struct store *s);
static void uidx_dirty_orig(struct store *s);

void store_free(struct store *s)
{
	for (int i = 0; i < s->n; i++) {
		entry_fields_free(s->e[i]);
		free(s->e[i]);
	}
	free(s->e);
	free(s->c);
	free(s->dir);
	free(s->deleted);
	free(s->replayed);
	free(s->zones);
	for (int i = 0; i < s->nph; i++) {
		entry_fields_free(s->ph[i]);
		free(s->ph[i]);
	}
	free(s->ph);
	free(s->phx);
	occ_memo_free(s);
	uidx_free(s);
	free(s->cals);
	free(s->hide);
	for (int i = 0; i < s->norig; i++)
		free(s->orig[i].text), free(s->orig[i].base), free(s->orig[i].next);
	free(s->orig);
	free(s->early);
	free(s->earlyj);
	for (int i = 0; i < s->ntzc; i++)
		tz_free(s->tzc[i].own);
	free(s->tzc);
	memset(s, 0, sizeof *s);
}

static struct entry *store_put(struct store *s)
{
	if (s->n == s->cap) {
		int c = s->cap ? s->cap * 2 : 64;
		struct entry **e = realloc(s->e, c * sizeof *e);
		if (!e)
			return NULL;
		s->e = e;
		s->cap = c;
	}
	struct entry *x = calloc(1, sizeof *x);
	if (!x)
		return NULL;
	x->id = s->next_id++;
	s->e[s->n++] = x;
	return x;
}

/* ---- the entries by uid and by the object they are in ----
 * A sync takes in every object of a calendar, one after the other; each take needs the entries of one uid
 * and of one object, which a walk over all entries finds in time that grows with the store (the whole sync
 * with its square). Two hashes find them: kept up for entries added at the end (the common change) and built
 * again after anything that removes an entry or changes a uid; an object set from outside says so
 * (store_item_set). An answer is the entries in the store's order, as the walk gives them, and the walk is
 * what runs with the caches off (a test compares both). */
struct hslot {
	unsigned h;
	void *e; /* an entry; an object's text record (its place + 1) */
};
struct hidx {
	struct hslot *t;
	unsigned cap, used;
};
struct uidx {
	struct hidx uid, item;
	int built; /* s->e[0 .. built) are in (an entry with no uid yet ends it: it is not named) */
	struct hidx orig; /* the objects' texts (s->orig) by their object, or by uid for the ones with none */
	int obuilt;
	bool dirty, odirty, bad; /* bad: out of memory, the walk answers */
};

static unsigned str_hash(const char *p)
{
	unsigned long long h = 1469598103934665603ULL;
	for (; *p; p++)
		h = (h ^ (unsigned char)*p) * 1099511628211ULL;
	return (unsigned)(h >> 24);
}

static bool hidx_add(struct hidx *ix, unsigned h, void *e)
{
	if (ix->used * 2 >= ix->cap) {
		unsigned nc = ix->cap ? ix->cap * 2 : 256;
		struct hslot *nt = calloc(nc, sizeof *nt);
		if (!nt)
			return false;
		for (unsigned i = 0; i < ix->cap; i++)
			if (ix->t[i].e) {
				unsigned j = ix->t[i].h & (nc - 1);
				while (nt[j].e)
					j = (j + 1) & (nc - 1);
				nt[j] = ix->t[i];
			}
		free(ix->t);
		ix->t = nt, ix->cap = nc;
	}
	unsigned j = h & (ix->cap - 1);
	while (ix->t[j].e)
		j = (j + 1) & (ix->cap - 1);
	ix->t[j] = (struct hslot){ h, e };
	ix->used++;
	return true;
}

static void uidx_free(struct store *s)
{
	if (s->ux) {
		free(s->ux->uid.t);
		free(s->ux->item.t);
		free(s->ux->orig.t);
	}
	free(s->ux);
	s->ux = NULL;
}

static void uidx_dirty(struct store *s)
{
	if (s->ux)
		s->ux->dirty = true;
}

static void uidx_dirty_orig(struct store *s)
{
	if (s->ux)
		s->ux->odirty = true;
}

void store_item_set(struct store *s, struct entry *x, const char *item)
{
	snprintf(x->item, sizeof x->item, "%s", item);
	uidx_dirty(s);
}

/* the index, caught up with the entries added since; NULL: the walk */
static struct uidx *uidx_get(struct store *s)
{
	if (pl_caches_off)
		return NULL;
	struct uidx *u = s->ux;
	if (!u && !(u = s->ux = calloc(1, sizeof *u)))
		return NULL;
	if (u->dirty || u->bad) {
		free(u->uid.t);
		free(u->item.t);
		free(u->orig.t);
		*u = (struct uidx){ 0 };
	}
	for (; u->built < s->n && s->e[u->built]->uid[0]; u->built++) {
		struct entry *x = s->e[u->built];
		if (!hidx_add(&u->uid, str_hash(x->uid), x) || (x->item[0] && !hidx_add(&u->item, str_hash(x->item), x)))
			u->bad = true;
	}
	return u->bad ? NULL : u;
}

/* the entries whose uid (or item) is key, in the store's order: ux_begin, then ux_next until NULL.
 * Nothing may add or remove entries between */
struct uxit {
	struct store *s;
	struct uidx *u;
	const char *key;
	bool by_item;
	unsigned h, j;
	int i;
	bool tab; /* the last one came from the hash */
};

static void ux_begin(struct uxit *it, struct store *s, const char *key, bool by_item)
{
	it->s = s, it->key = key, it->by_item = by_item;
	it->u = uidx_get(s);
	it->h = str_hash(key);
	it->j = 0;
	it->i = 0;
	it->tab = false;
	if (it->u) {
		struct hidx *ix = by_item ? &it->u->item : &it->u->uid;
		it->j = ix->cap ? it->h & (ix->cap - 1) : 0;
		it->i = it->u->built;
	}
}

static struct entry *ux_next(struct uxit *it)
{
	struct store *s = it->s;
	if (it->u) {
		struct hidx *ix = it->by_item ? &it->u->item : &it->u->uid;
		while (ix->cap && ix->t[it->j].e) {
			struct hslot *sl = &ix->t[it->j];
			it->j = (it->j + 1) & (ix->cap - 1);
			if (sl->h == it->h && !strcmp(it->by_item ? ((struct entry *)sl->e)->item : ((struct entry *)sl->e)->uid, it->key)) {
				it->tab = true;
				return sl->e;
			}
		}
	}
	it->tab = false;
	while (it->i < s->n) { /* all of them (no index), or the ones added with no uid yet */
		struct entry *x = s->e[it->i++];
		if (!strcmp(it->by_item ? x->item : x->uid, it->key))
			return x;
	}
	return NULL;
}

/* ---- calendars (spec 002 FR-001 to FR-004, FR-020) ---- */

static bool hidden_here(const struct store *s, const char *href)
{
	for (int i = 0; i < s->nhide; i++)
		if (!strcmp(s->hide[i], href))
			return true;
	return false;
}

void store_cal_set(struct store *s, const struct pl_cal *c)
{
	struct pl_cal *d = (struct pl_cal *)store_cal(s, c->href);
	if (!d) {
		struct pl_cal *l = realloc(s->cals, (s->ncal + 1) * sizeof *l);
		if (!l)
			return;
		s->cals = l;
		d = &l[s->ncal++];
	}
	*d = *c;
	d->hidden = hidden_here(s, c->href);
}

void store_cal_clear(struct store *s)
{
	free(s->cals);
	s->cals = NULL;
	s->ncal = 0;
}

void store_cal_defaults(struct store *s, const char *event, const char *todo, const char *journal)
{
	const char *v[3] = { event, todo, journal };
	for (int i = 0; i < 3; i++)
		if (v[i])
			snprintf(s->cdef[i], sizeof s->cdef[i], "%s", v[i]);
}

const struct pl_cal *store_cal(const struct store *s, const char *href)
{
	for (int i = 0; href && i < s->ncal; i++)
		if (!strcmp(s->cals[i].href, href))
			return &s->cals[i];
	return NULL;
}

const struct pl_cal *store_cal_of(const struct store *s, const struct entry *x)
{
	return x && x->cal[0] ? store_cal(s, x->cal) : NULL;
}

int store_cal_kind(enum ekind k)
{
	return k == E_EVENT ? CK_EVENT : k == E_TODO || k == E_PRIO ? CK_TODO : CK_JOURNAL;
}

const char *store_cal_default(const struct store *s, enum ekind k)
{
	int ck = store_cal_kind(k);
	return s->cdef[ck == CK_EVENT ? 0 : ck == CK_TODO ? 1 : 2];
}

const char *store_cal_new(const struct store *s, enum ekind k)
{
	if (k == E_JOURNAL) /* the journal calendar, never the store's journal default (spec 003 FR-024) */
		return jr_cal(s);
	const char *d = store_cal_default(s, k);
	const struct pl_cal *c = store_cal(s, d);
	int ck = store_cal_kind(k);
	if (!s->ncal || (c && !c->ro && !c->hidden && (c->kinds & ck)))
		return d;
	for (int i = 0; i < s->ncal; i++) /* the default hidden here or read-only: the first that takes it */
		if (!s->cals[i].ro && !s->cals[i].hidden && (s->cals[i].kinds & ck))
			return s->cals[i].href;
	return d;
}

bool store_read_only(const struct store *s, const struct entry *x)
{
	const struct pl_cal *c = store_cal_of(s, x);
	return c && c->ro;
}

bool store_shown(const struct store *s, const struct entry *x)
{
	const struct pl_cal *c = store_cal_of(s, x);
	return !c || !c->hidden;
}

void store_cal_show(struct store *s, const char *href, bool on)
{
	for (int i = 0; i < s->nhide; i++)
		if (!strcmp(s->hide[i], href)) {
			memmove(&s->hide[i], &s->hide[i + 1], (s->nhide - i - 1) * sizeof *s->hide);
			s->nhide--, i--;
		}
	if (!on) {
		char (*l)[PL_HREF] = realloc(s->hide, (s->nhide + 1) * sizeof *l);
		if (l) {
			s->hide = l;
			snprintf(l[s->nhide++], PL_HREF, "%s", href);
		}
	}
	for (int i = 0; i < s->ncal; i++)
		s->cals[i].hidden = hidden_here(s, s->cals[i].href);
}

static struct entry *store_series_root(struct store *s, struct entry *x);

bool store_cal_move(struct store *s, uint32_t id, const char *href)
{
	struct entry *x = store_get(s, id);
	const struct pl_cal *to = store_cal(s, href);
	if (!x || !to || to->ro || !CAL_TAKES(to, store_cal_kind(x->kind)) || store_read_only(s, x))
		return false;
	if (!strcmp(x->cal, href))
		return true;
	struct entry *m = store_series_root(s, x); /* a repeating event moves as a whole series */
	if (!m->uid[0]) { /* no UID: it alone */
		snprintf(x->cal, sizeof x->cal, "%s", href);
		x->item[0] = 0;
		return true;
	}
	/* the series in the calendar it is in (the same UID in another calendar is another one) */
	char uid[PL_UID], from[PL_HREF];
	snprintf(uid, sizeof uid, "%s", m->uid);
	snprintf(from, sizeof from, "%s", m->cal);
	for (int i = 0; i < s->n; i++) /* its object's text goes along */
		if (!strcmp(s->e[i]->uid, uid) && !strcmp(s->e[i]->cal, from) && s->e[i]->item[0])
			store_orig_move(s, uid, s->e[i]->item, "");
	for (int i = 0; i < s->n; i++)
		if (!strcmp(s->e[i]->uid, uid) && !strcmp(s->e[i]->cal, from))
			snprintf(s->e[i]->cal, sizeof s->e[i]->cal, "%s", href), s->e[i]->item[0] = 0; /* an object there */
	for (int i = 0; i < s->nph; i++)
		if (!strcmp(s->ph[i]->uid, uid) && !strcmp(s->ph[i]->cal, from))
			snprintf(s->ph[i]->cal, sizeof s->ph[i]->cal, "%s", href), s->ph[i]->item[0] = 0;
	return true;
}

struct entry *store_add(struct store *s, enum ekind k, struct period per)
{
	struct entry *x = store_put(s);
	if (!x)
		return NULL;
	x->kind = k;
	x->per = per;
	x->age = (long long)time(NULL);
	x->remind = -1;
	snprintf(x->cal, sizeof x->cal, "%s", store_cal_new(s, k)); /* FR-002 */
	static unsigned salt;
	snprintf(x->uid, sizeof x->uid, "%llx-%x-%x@planner.glassine", (long long)time(NULL), (unsigned)getpid() & 0xffff,
		 ++salt * 2654435761u ^ x->id);
	return x;
}

struct entry *store_get(struct store *s, uint32_t id)
{
	for (int i = 0; i < s->n; i++)
		if (s->e[i]->id == id)
			return s->e[i];
	for (int i = 0; i < s->nph; i++)
		if (s->ph[i]->id == id)
			return s->ph[i];
	return NULL;
}

static bool is_series(const struct entry *x);
static struct entry *ph_get(struct store *s, const struct entry *m, long long key);
static struct entry *exception_at(struct store *s, const struct entry *m, long long key);
static void ph_keep_changed(struct store *s);
static int ph_index(struct store *s, uint32_t id);
static struct entry *ph_promote(struct store *s, int i);
static bool ph_dirty(const struct entry *p);
static void ph_drop(struct store *s, uint32_t id, bool every);
static void ph_remove(struct store *s, int i);
static void ph_snapshot(struct entry *p);
static long long x_dur(const struct entry *x);
static long long x_start(const struct entry *x);
static int todo_delta(const struct entry *m);
static void base_snapshot(struct entry *x);
static bool exc_own(struct store *s, struct entry *m);
static void rule_sync(struct entry *x);
static void ev_local(struct store *s, struct entry *x);
static void ev_sync(struct store *s, struct entry *x);

static long long fdiv_ll(long long a, long long b);

#define FNV(h, v) ((h) = ((h) ^ (unsigned long long)(v)) * 1099511628211ULL)

/* the exceptions among the store's entries, found once for a run of lookups (a view asks for hundreds):
 * a hash by (uid, key) */
struct xlist {
	struct entry **t;
	int cap;
	bool built;
};

static unsigned xl_hash(const char *uid, long long key)
{
	unsigned long long h = 1469598103934665603ULL;
	for (; *uid; uid++)
		FNV(h, (unsigned char)*uid);
	FNV(h, key);
	return (unsigned)(h >> 20);
}

static void xl_build(struct store *s, struct xlist *xl)
{
	xl->built = true;
	int n = 0;
	for (int i = 0; i < s->n; i++)
		n += s->e[i]->has_rid;
	int cap = 16;
	while (cap < 2 * n + 2)
		cap *= 2;
	xl->t = calloc(cap, sizeof *xl->t);
	xl->cap = xl->t ? cap : 0;
	if (!xl->t)
		return;
	for (int i = 0; i < s->n; i++) {
		struct entry *x = s->e[i];
		if (!x->has_rid)
			continue;
		unsigned j = xl_hash(x->uid, x->rid) & (cap - 1);
		while (xl->t[j])
			j = (j + 1) & (cap - 1);
		xl->t[j] = x;
	}
}

static struct entry *exception_in(struct store *s, struct xlist *xl, const struct entry *m, long long key)
{
	if (!xl->built)
		xl_build(s, xl);
	if (!xl->t || pl_caches_off) /* (no memory: the walk) */
		return exception_at(s, m, key);
	for (unsigned j = xl_hash(m->uid, key) & (xl->cap - 1); xl->t[j]; j = (j + 1) & (xl->cap - 1)) {
		struct entry *x = xl->t[j];
		if (x->rid == key && x->kind == m->kind && !strcmp(x->uid, m->uid))
			return x;
	}
	return NULL;
}

void store_delete(struct store *s, uint32_t id)
{
	/* an occurrence of a series (shown or an exception): this one only (spec 002 FR-033) */
	struct entry *x = store_get(s, id);
	if (store_read_only(s, x))
		return; /* FR-020 */
	if (x && (x->series || x->has_rid || is_series(x))) {
		store_scope_delete(s, id, SCOPE_THIS);
		return;
	}
	for (int i = 0; i < s->n; i++)
		if (s->e[i]->id == id) {
			struct pl_del *d = realloc(s->deleted, (s->ndel + 1) * sizeof *d);
			if (d) {
				s->deleted = d;
				snprintf(d[s->ndel].uid, PL_UID, "%s", s->e[i]->uid);
				d[s->ndel].has_rid = false;
				d[s->ndel++].rid = 0;
			}
			uidx_dirty(s);
			entry_fields_free(s->e[i]);
			free(s->e[i]);
			memmove(&s->e[i], &s->e[i + 1], (s->n - i - 1) * sizeof *s->e);
			s->n--;
			return;
		}
}

static int by_rank(const void *a, const void *b)
{
	const struct entry *x = *(struct entry *const *)a, *y = *(struct entry *const *)b;
	if (x->rank != y->rank)
		return x->rank < y->rank ? -1 : 1;
	if (x->age != y->age)
		return x->age < y->age ? -1 : 1;
	return x->id < y->id ? -1 : x->id > y->id;
}

int store_list(struct store *s, enum ekind k, struct period p, const char *slot, struct entry **out, int max)
{
	int n = 0;
	struct xlist xl = { 0 };
	int pend = period_end(p);
	for (int i = 0; i < s->n && n < max; i++) {
		struct entry *x = s->e[i];
		if (x->kind != k)
			continue;
		/* what most entries fail (another period), before the calendar's lookup */
		if (k == E_MARK ? (x->per.start < p.start || x->per.start > pend)
				: k != E_HABIT && !is_series(x) && !period_eq(x->per, p))
			continue;
		if (!store_shown(s, x)) /* a calendar hidden here: in no view (FR-004) */
			continue;
		if (k == E_HABIT)
			; /* habits belong to no period */
		else if (k == E_MARK) {
			if (x->per.start < p.start || x->per.start > period_end(p))
				continue;
		} else if (is_series(x)) {
			/* a repeating to-do (spec 002 FR-036): its open occurrence, on its day */
			if (x->kind != E_TODO && x->kind != E_PRIO)
				continue;
			long long k[64];
			struct entry *o = NULL;
			bool open_exc = false;
			for (long long from = LLONG_MIN / 4; !o && !open_exc;) {
				int nk = store_occurrences(s, x, from, LLONG_MAX / 4, k, 64);
				for (int j = 0; j < nk && !o && !open_exc; j++) {
					struct entry *e = exception_in(s, &xl, x, k[j]);
					if (!e)
						o = ph_get(s, x, k[j]);
					else if (!e->done)
						open_exc = true; /* an exception that is open: listed as itself */
				}
				if (nk < 64)
					break;
				from = k[nk - 1] + 1;
			}
			if (!o || !period_eq(o->per, p) || (slot && strcmp(o->slot, slot)))
				continue;
			x = o;
		} else if (!period_eq(x->per, p))
			continue;
		if (slot && strcmp(x->slot, slot))
			continue;
		out[n++] = x;
	}
	free(xl.t);
	qsort(out, n, sizeof *out, by_rank);
	return n;
}

static int by_start(const void *a, const void *b)
{
	const struct entry *x = *(struct entry *const *)a, *y = *(struct entry *const *)b;
	if (x->allday != y->allday)
		return x->allday ? -1 : 1;
	long ax = x->per.start * 1440L + x->start, ay = y->per.start * 1440L + y->start;
	return ax < ay ? -1 : ax > ay ? 1 : (x->id < y->id ? -1 : x->id > y->id);
}

static bool event_on(const struct entry *x, int day)
{
	if (x->allday)
		return day >= x->per.start && day < x->per.start + (x->end > x->start ? x->end : 1);
	int last = x->per.start + (x->end - 1) / 1440;
	return day >= x->per.start && day <= (last < x->per.start ? x->per.start : last);
}

/* the keys of series x that may touch day (any zone: a day either side), the longest of them 2048. They come
 * from the keys of a block of 64 days kept by store_occurrences: the layout of a view asks for the days
 * of a month, and the series' rule is walked once for all of them */
#define EV_BLOCK 64
static int day_keys(struct store *s, const struct entry *x, int day, long long *k, int cap)
{
	long long dur = x_dur(x), d0 = (day - 2) * 86400LL - dur, d1 = (day + 2) * 86400LL;
	int b = (int)fdiv_ll(day, EV_BLOCK) * EV_BLOCK;
	static long long blk[4096];
	int nb = pl_caches_off ? 4096 : store_occurrences(s, x, (b - 2) * 86400LL - dur, (b + EV_BLOCK + 2) * 86400LL, blk, 4096);
	if (nb >= 4096 || pl_caches_off) /* a rule as dense as every few minutes: the day alone */
		return store_occurrences(s, x, d0, d1, k, cap);
	int n = 0;
	for (int i = 0; i < nb && n < cap; i++)
		if (blk[i] >= d0 && blk[i] <= d1)
			k[n++] = blk[i];
	return n;
}

int store_events(struct store *s, int day, struct entry **out, int max)
{
	int n = 0;
	struct xlist xl = { 0 };
	for (int i = 0; i < s->n && n < max; i++) {
		struct entry *x = s->e[i];
		if (x->kind != E_EVENT)
			continue;
		/* one that repeats in no way (rule_sync has nothing to do for it, it is no series) is on the day or not:
		 * most are not, and are passed before the calendar's lookup */
		if (!x->rule && !x->nrdt && (x->repeat <= REP_NEVER || x->repeat >= REP_N) && !event_on(x, day))
			continue;
		if (!store_shown(s, x))
			continue;
		rule_sync(x); /* a Repeat chosen on its page: shown at once */
		if (is_series(x)) {
			ev_sync(s, x);
			/* its occurrences that may touch the day (any zone: a day either side), each one
			 * not changed on its own, as a phantom (FR-030) */
			static long long k[2048]; /* five days of a rule as dense as every few minutes */
			int nk = day_keys(s, x, day, k, 2048);
			for (int j = 0; j < nk && n < max; j++) {
				struct entry *p = exception_in(s, &xl, x, k[j]) ? NULL : ph_get(s, x, k[j]);
				if (p && event_on(p, day))
					out[n++] = p;
			}
			continue;
		}
		if (event_on(x, day))
			out[n++] = x;
	}
	free(xl.t);
	qsort(out, n, sizeof *out, by_start);
	return n;
}

/* ---- a field's region ---- */

struct entry *field_stroke(struct store *s, uint32_t *entry, int sub, const struct fmake *mk, uint32_t k,
			   const struct pl_point *p, int n)
{
	struct entry *e = *entry ? store_get(s, *entry) : NULL;
	if (e && store_read_only(s, e))
		return NULL;
	if (!e) {
		if (sub || !mk || mk->kind >= E_NKINDS)
			return NULL;
		e = store_add(s, mk->kind, mk->per);
		if (!e)
			return NULL;
		if (mk->kind == E_JOURNAL) /* a note's row names its event by id (spec 003) */
			jr_link(s, e, mk->rank ? store_get(s, (uint32_t)mk->rank) : NULL);
		else
			e->rank = mk->rank;
		snprintf(e->slot, sizeof e->slot, "%s", mk->slot);
		*entry = e->id;
	}
	struct field *f = entry_sub(e, sub);
	if (!f)
		return NULL;
	field_add_stroke(f, k, p, n);
	return e;
}

static bool words_same(const struct field *f, const struct pl_word *w, int n)
{
	if (f->nw != n)
		return false;
	for (int i = 0; i < n; i++) {
		const struct pl_word *a = &f->w[i], *b = &w[i];
		if (a->start != b->start || a->len != b->len || a->set != b->set || a->nks != b->nks || a->dx != b->dx ||
		    a->dy != b->dy || memcmp(a->box, b->box, sizeof a->box) || a->npath != b->npath ||
		    (a->nks && memcmp(a->ks, b->ks, a->nks * sizeof *a->ks)) ||
		    (a->npath && memcmp(a->path, b->path, a->npath * sizeof *a->path)))
			return false;
	}
	return true;
}

static bool field_only_outside(const struct field *f);

/* The region's layout of a field's words, with the words from elsewhere where the planner
 * laid them out (spec 002 FR-010): typed on one line in its own spacing, never moved by the
 * region, which sets them as it would set the person's words. A word from elsewhere without ink
 * of its own in w takes the box the same word had (in order, by its text); none had one (not
 * laid out yet) and every word is such a word: no layout, the view lays them out. o: nw words */
static int outside_keep(const struct field *f, const char *text, const struct pl_word *w, int nw, struct pl_word *o)
{
	if (!f->nout || !f->value || !text)
		goto as_is;
	size_t tl = strlen(text), vl = strlen(f->value);
	int j = 0, plain = 0;
	for (int i = 0; i < nw; i++) {
		o[i] = w[i];
		if (w[i].nks || w[i].start + w[i].len > tl)
			continue;
		bool kept = false;
		for (int k = j; k < f->nw && !kept; k++) {
			const struct pl_word *a = &f->w[k];
			if (a->nks || a->start + a->len > vl || a->len != w[i].len || !field_outside(f, a->start, a->len) ||
			    memcmp(f->value + a->start, text + w[i].start, a->len))
				continue;
			memcpy(o[i].box, a->box, sizeof a->box);
			o[i].set = a->set, o[i].dx = a->dx, o[i].dy = a->dy, o[i].path = NULL, o[i].npath = 0;
			j = k + 1, kept = true;
		}
		if (!kept && !f->nw) { /* not laid out here yet: one from elsewhere? */
			for (int q = 0; q < f->nout && !kept; q++)
				kept = f->out[q].len == w[i].len && f->out[q].start + f->out[q].len <= vl &&
				       !memcmp(f->value + f->out[q].start, text + w[i].start, w[i].len);
			plain += kept;
		}
	}
	return !f->nw && nw && plain == nw ? 0 : nw;
as_is:
	for (int i = 0; i < nw; i++)
		o[i] = w[i];
	return nw;
}

bool field_value_same(struct store *s, uint32_t entry, int sub, const char *text, const struct pl_word *w, int nw,
		      size_t ngone, const void *state, size_t len)
{
	struct entry *e = entry ? store_get(s, entry) : NULL;
	const struct field *f = entry_sub(e, sub);
	if (!f || ngone)
		return false;
	const char *was = f->value ? f->value : "", *now = text ? text : "";
	if (field_only_outside(f) && !strcmp(was, now)) { /* the region holding text from elsewhere */
		bool ink = false;
		for (int i = 0; i < nw && !ink; i++)
			ink = w[i].nks != 0;
		if (!ink)
			return true; /* its layout and state are the view's: nothing of the entry's changed */
	}
	struct pl_word *o = nw ? calloc(nw, sizeof *o) : NULL;
	int n = o ? outside_keep(f, text, w, nw, o) : 0;
	bool same = !strcmp(was, now) && f->state_len == (state ? len : 0) && (!f->state_len || !memcmp(f->state, state, len)) &&
		    (o || !nw) && words_same(f, o, n);
	free(o);
	return same;
}

bool field_value(struct store *s, uint32_t *entry, int sub, const char *text, const struct pl_word *w, int nw,
		 const uint32_t *gone, size_t ngone, const void *state, size_t len)
{
	struct entry *e = *entry ? store_get(s, *entry) : NULL;
	struct field *f = entry_sub(e, sub);
	if (!f || store_read_only(s, e))
		return false;
	/* a field whose text came from elsewhere, handed to a new region without ink or a saved
	 * state: the region reads nothing until it is given the text (wl.c), and that empty value
	 * isn't the field's */
	if (f->nout && !f->ns && !f->state_len && !ngone && (!text || !*text))
		return false;
	for (size_t i = 0; i < ngone; i++)
		field_remove_stroke(f, gone[i]);
	struct pl_word *o = nw ? calloc(nw, sizeof *o) : NULL;
	int n = o ? outside_keep(f, text, w, nw, o) : 0; /* (against the marks as they were) */
	outside_follow(f, text, w, nw);
	field_set_value(f, text, state, len);
	field_set_words(f, o ? o : w, o ? n : nw);
	free(o);
	if (!sub && e->kind != E_EVENT && field_empty(f)) {
		/* all its ink went (struck out): the row is empty again, not an entry */
		store_delete(s, e->id);
		*entry = 0;
		return true;
	}
	return false;
}

struct entry *field_typed(struct store *s, uint32_t *entry, int sub, const struct fmake *mk, const char *text)
{
	struct entry *e = *entry ? store_get(s, *entry) : NULL;
	if (e && store_read_only(s, e))
		return NULL;
	if (!e) {
		if (sub || !mk || mk->kind >= E_NKINDS || !text || !*text)
			return NULL;
		e = store_add(s, mk->kind, mk->per);
		if (!e)
			return NULL;
		if (mk->kind == E_JOURNAL) /* a note's row names its event by id (spec 003) */
			jr_link(s, e, mk->rank ? store_get(s, (uint32_t)mk->rank) : NULL);
		else
			e->rank = mk->rank;
		snprintf(e->slot, sizeof e->slot, "%s", mk->slot);
		*entry = e->id;
	}
	struct field *f = entry_sub(e, sub);
	if (!f)
		return NULL;
	outside_follow(f, text, NULL, 0);
	free(f->value);
	f->value = *text ? strdup(text) : NULL;
	return e;
}

/* ---- template choices ---- */

const char *store_template(const struct store *s, struct period p, int *how)
{
	const struct choice *range = NULL, *onwards = NULL;
	for (int i = s->nc - 1; i >= 0; i--) {
		const struct choice *c = &s->c[i];
		if (c->from.kind != p.kind)
			continue;
		if (c->to == p.start && c->from.start == p.start) {
			if (how)
				*how = 0;
			return c->tmpl;
		}
		if (c->to >= 0 && p.start >= c->from.start && p.start <= c->to && !range)
			range = c;
		if (c->to < 0 && p.start >= c->from.start && (!onwards || c->from.start > onwards->from.start))
			onwards = c;
	}
	if (range) {
		if (how)
			*how = 1;
		return range->tmpl;
	}
	if (onwards) {
		if (how)
			*how = 2;
		return onwards->tmpl;
	}
	if (how)
		*how = 3;
	return s->def[p.kind];
}

void store_choose(struct store *s, struct period from, int to, const char *tmpl)
{
	for (int i = 0; i < s->nc; i++)
		if (period_eq(s->c[i].from, from) && s->c[i].to == to) {
			snprintf(s->c[i].tmpl, sizeof s->c[i].tmpl, "%s", tmpl);
			return;
		}
	struct choice *c = realloc(s->c, (s->nc + 1) * sizeof *c);
	if (!c)
		return;
	s->c = c;
	c[s->nc] = (struct choice){ from, to, "" };
	snprintf(c[s->nc].tmpl, sizeof c[s->nc].tmpl, "%s", tmpl);
	s->nc++;
}

void store_unchoose(struct store *s, int i)
{
	if (i < 0 || i >= s->nc)
		return;
	memmove(&s->c[i], &s->c[i + 1], (s->nc - i - 1) * sizeof *s->c);
	s->nc--;
}

bool store_move(struct store *s, uint32_t id, int day)
{
	struct entry *e = store_get(s, id);
	if (!e || e->kind == E_MARK || store_read_only(s, e))
		return false;
	struct period p = period_of(e->per.kind, day);
	if (period_eq(p, e->per))
		return false;
	e->per = p; /* its ink, reading and edits move with it (FR-021) */
	jr_follow(s, e, false); /* an event's notes go with it (spec 003 FR-019) */
	return true;
}

/* ---- iCalendar ---- */

struct buf {
	char *p;
	size_t n, cap;
};

static void bput(struct buf *b, const char *s, size_t n)
{
	if (b->n + n + 1 > b->cap) {
		size_t c = b->cap ? b->cap : 4096;
		while (c < b->n + n + 1)
			c *= 2;
		char *p = realloc(b->p, c);
		if (!p)
			return;
		b->p = p;
		b->cap = c;
	}
	memcpy(b->p + b->n, s, n);
	b->n += n;
	b->p[b->n] = 0;
}

/* a content line as it is (unfolded), folded at 75 octets (RFC 5545 3.1), never inside a
 * UTF-8 sequence */
static void fold(struct buf *b, const char *p, size_t n)
{
	size_t i = 0, col = 0;
	while (i < n) {
		size_t k = 1;
		while (i + k < n && ((unsigned char)p[i + k] & 0xc0) == 0x80)
			k++;
		if (col + k > 75) {
			bput(b, "\r\n ", 3);
			col = 1;
		}
		bput(b, p + i, k);
		col += k;
		i += k;
	}
	bput(b, "\r\n", 2);
}

/* one content line */
static void line(struct buf *b, const char *name, const char *value)
{
	struct buf l = { 0 };
	bput(&l, name, strlen(name));
	bput(&l, ":", 1);
	bput(&l, value, strlen(value));
	fold(b, l.p ? l.p : "", l.n);
	free(l.p);
}

/* lines kept as they came ('\n' after each, unfolded), folded again */
static void lines_out(struct buf *b, const char *ls)
{
	for (const char *p = ls; p && *p;) {
		const char *e = strchr(p, '\n');
		size_t n = e ? (size_t)(e - p) : strlen(p);
		fold(b, p, n);
		p += n + (e != NULL);
	}
}

static void lines_add(char **ls, const char *l)
{
	size_t a = *ls ? strlen(*ls) : 0, n = strlen(l);
	char *p = realloc(*ls, a + n + 2);
	if (!p)
		return;
	memcpy(p + a, l, n);
	p[a + n] = '\n';
	p[a + n + 1] = 0;
	*ls = p;
}

/* ---- what the planner doesn't model, kept (spec 002 FR-011, SC-003) ----
 * An entry's lines fall into what the planner models and what it doesn't. The second kind
 * (links, attendees, categories, exceptions, a duration, another app's X- properties, any
 * component inside it but a reminder) is written back as it came. Of the first, each group's
 * lines as they came are written back while what the planner read from them is unchanged
 * (a time zone, a repeat rule the planner can't show, a status, a text's language). */
enum { K_DT, K_RRULE, K_EXR, K_RID, K_STATUS, K_ALARM, K_REL, K_TEXT, K_N = K_TEXT + EF_N };
struct keep {
	char *lines;
	char *g[K_N];
	/* what the planner read from the groups */
	struct period per;
	int start, end, repeat, remind;
	bool allday, done;
	char *val[EF_N];
	uint8_t zk;
	char tzid[128];
	long long u0, u1;
	char *rule;
	long long *exd, *rdt, rid;
	int nexd, nrdt;
};

static void keep_free(struct keep *k)
{
	if (!k)
		return;
	free(k->rule);
	free(k->exd);
	free(k->rdt);
	free(k->lines);
	for (int i = 0; i < K_N; i++)
		free(k->g[i]);
	for (int i = 0; i < EF_N; i++)
		free(k->val[i]);
	free(k);
}

static bool same_str(const char *a, const char *b)
{
	return !strcmp(a ? a : "", b ? b : "");
}

static long long *keys_dup(const long long *l, int n)
{
	long long *c = n ? malloc(n * sizeof *c) : NULL;
	if (c)
		memcpy(c, l, n * sizeof *c);
	return c;
}

/* a series' keep for its exception or a new series: its lines and groups, without its
 * repeat and dates */
static struct keep *keep_dup(const struct keep *k)
{
	struct keep *c = calloc(1, sizeof *c);
	if (!c)
		return NULL;
	*c = *k;
	c->lines = k->lines ? strdup(k->lines) : NULL;
	for (int i = 0; i < K_N; i++)
		c->g[i] = k->g[i] && i != K_RRULE && i != K_EXR && i != K_RID ? strdup(k->g[i]) : NULL;
	for (int i = 0; i < EF_N; i++)
		c->val[i] = k->val[i] ? strdup(k->val[i]) : NULL;
	c->rule = NULL, c->exd = c->rdt = NULL, c->nexd = c->nrdt = 0;
	return c;
}

static bool keys_same(const long long *a, int na, const long long *b, int nb)
{
	return na == nb && (!na || !memcmp(a, b, na * sizeof *a));
}

/* group g's lines as they came, when the planner hasn't changed what it read from them */
static const char *kept(const struct entry *x, int g)
{
	const struct keep *k = x->keep;
	if (!k || !k->g[g])
		return NULL;
	switch (g) {
	case K_DT:
		if (x->kind == E_EVENT && !x->allday && !k->allday) /* a timed event: its moments, in its zone */
			return x->u0 == k->u0 && x->u1 == k->u1 && x->zk == k->zk && !strcmp(x->tzid, k->tzid) ? k->g[g] : NULL;
		return period_eq(x->per, k->per) && x->start == k->start && x->end == k->end && x->allday == k->allday ? k->g[g]
															: NULL;
	case K_RRULE: return same_str(x->rule, k->rule) ? k->g[g] : NULL;
	case K_EXR:
		return keys_same(x->exd, x->nexd, k->exd, k->nexd) && keys_same(x->rdt, x->nrdt, k->rdt, k->nrdt) ? k->g[g] : NULL;
	case K_RID: return x->has_rid && x->rid == k->rid ? k->g[g] : NULL;
	case K_STATUS: return x->kind != E_TODO && x->kind != E_PRIO ? k->g[g] : x->done == k->done ? k->g[g] : NULL;
	case K_ALARM: return x->kind != E_EVENT || x->remind == k->remind ? k->g[g] : NULL;
	case K_REL: return x->kind != E_MARK ? k->g[g] : NULL;
	default: {
		const struct field *f = entry_sub((struct entry *)x, g - K_TEXT);
		return f && same_str(f->value, k->val[g - K_TEXT]) ? k->g[g] : NULL;
	}
	}
}

/* the alarm an event's Remind was read from (the first with a relative trigger, as the parser
 * takes it): its lines in the alarms as they came, *end past it; NULL none */
static const char *alarm_read(const struct entry *x, const char **end)
{
	const struct keep *k = x->keep;
	const char *from = NULL, *got = NULL;
	int depth = 0;
	if (!k || !k->g[K_ALARM] || k->remind < 0)
		return NULL;
	for (const char *p = k->g[K_ALARM]; *p;) {
		const char *nl = strchr(p, '\n');
		const char *nx = nl ? nl + 1 : p + strlen(p);
		if (!strncasecmp(p, "BEGIN:", 6) && !depth++)
			from = p;
		else if (!strncasecmp(p, "TRIGGER", 7) && depth == 1 && !got && strchr(":;", p[7])) {
			const char *v = strchr(p, ':');
			bool q = false;
			for (v = p; v < nx && (q || *v != ':'); v++)
				if (*v == '"')
					q = !q;
			v += v < nx;
			v += *v == '-' || *v == '+';
			if (*v == 'P')
				got = from;
		} else if (!strncasecmp(p, "END:", 4) && !--depth && got == from && got) {
			*end = nx;
			return got;
		}
		p = nx;
	}
	return NULL;
}

/* a reminder's trigger, minutes before the start */
static void trigger(char *v, size_t n, int m)
{
	if (m == 0)
		snprintf(v, n, "PT0S");
	else if (m % 1440 == 0)
		snprintf(v, n, "-P%dD", m / 1440);
	else if (m % 60 == 0)
		snprintf(v, n, "-PT%dH", m / 60);
	else
		snprintf(v, n, "-PT%dM", m);
}

/* the alarms with the one Remind was read from changed to it (its trigger, its other lines as
 * they came), or taken out; the others as they came (FR-011) */
static void alarms_out(struct buf *b, const struct entry *x)
{
	const char *g = x->keep ? x->keep->g[K_ALARM] : NULL, *e = NULL;
	const char *a = alarm_read(x, &e);
	char v[64];
	if (!a) {
		if (x->remind >= 0) {
			line(b, "BEGIN", "VALARM");
			line(b, "ACTION", "DISPLAY");
			line(b, "DESCRIPTION", "Reminder");
			trigger(v, sizeof v, x->remind);
			line(b, "TRIGGER", v);
			line(b, "END", "VALARM");
		}
		lines_out(b, g);
		return;
	}
	for (const char *p = g; *p;) {
		const char *nl = strchr(p, '\n');
		const char *nx = nl ? nl + 1 : p + strlen(p);
		bool in = p >= a && p < e;
		if (in && x->remind >= 0 && !strncasecmp(p, "TRIGGER", 7) && strchr(":;", p[7])) {
			trigger(v, sizeof v, x->remind);
			line(b, "TRIGGER", v);
		} else if (!in || x->remind >= 0)
			fold(b, p, (size_t)((nl ? nl : nx) - p));
		p = nx;
	}
}

static int count_lines(const char *t, const char *name)
{
	int n = 0;
	size_t l = strlen(name);
	for (const char *p = t; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL)
		if (!strncmp(p, name, l) && (p[l] == ':' || p[l] == ';'))
			n++;
	return n;
}

void store_also(const struct entry *x, char *o, size_t n)
{
	*o = 0;
	const struct keep *k = x ? x->keep : NULL;
	if (!k || n < 2)
		return;
	static const struct {
		const char *prop, *one, *more;
	} P[] = { { "URL", N_("Link"), N_("Links") },	    { "ATTACH", N_("Attachment"), N_("Attachments") },
		  { "CATEGORIES", N_("Categories"), N_("Categories") },
		  { "GEO", N_("Place on a map"), N_("Place on a map") }, { "CONTACT", N_("Contact"), N_("Contacts") },
		  { "RESOURCES", N_("Resources"), N_("Resources") },
		  { "COMMENT", N_("Comment"), N_("Comments") } };
	/* the entry's own lines: not those inside a component it holds */
	char *own = NULL;
	if (k->lines) {
		own = strdup(k->lines);
		int depth = 0;
		char *w = own;
		for (const char *p = k->lines; own && *p;) {
			const char *e = strchr(p, '\n');
			size_t l = e ? (size_t)(e - p + 1) : strlen(p);
			if (!strncmp(p, "BEGIN:", 6))
				depth++;
			else if (!strncmp(p, "END:", 4))
				depth--;
			else if (!depth) {
				memcpy(w, p, l);
				w += l;
			}
			p += l;
		}
		if (own)
			*w = 0;
	}
	for (size_t i = 0; own && i < sizeof P / sizeof *P; i++) {
		int c = count_lines(own, P[i].prop);
		if (c)
			snprintf(o + strlen(o), n - strlen(o), "%s%s", *o ? " · " : "", tr(c > 1 ? P[i].more : P[i].one));
	}
	free(own);
	/* the ones besides its Remind, as they are written */
	const char *e;
	int al = 0;
	for (const char *q = k->g[K_ALARM]; q && (q = strcasestr(q, "BEGIN:VALARM")); q++)
		al++;
	if (x->kind == E_EVENT && alarm_read(x, &e))
		al--;
	if (al > 0)
		snprintf(o + strlen(o), n - strlen(o), P_(al, "%s%d more reminder", "%s%d more reminders"), *o ? " · " : "", al);
	if (x->kind == E_EVENT && k->g[K_STATUS] && !strstr(k->g[K_STATUS], "CANCELLED"))
		snprintf(o + strlen(o), n - strlen(o), "%s%s", *o ? " · " : "", _("Status"));
}

static char *esc_text(const char *s)
{
	struct buf b = { 0 };
	bput(&b, "", 0);
	for (; s && *s; s++) {
		if (*s == '\\' || *s == ';' || *s == ',') {
			bput(&b, "\\", 1);
			bput(&b, s, 1);
		} else if (*s == '\n')
			bput(&b, "\\n", 2);
		else
			bput(&b, s, 1);
	}
	return b.p;
}

static char *unesc_text(const char *s)
{
	char *o = malloc(strlen(s) + 1), *q = o;
	if (!o)
		return NULL;
	for (; *s; s++) {
		if (*s == '\\' && s[1]) {
			s++;
			*q++ = (*s == 'n' || *s == 'N') ? '\n' : *s;
		} else
			*q++ = *s;
	}
	*q = 0;
	return o;
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static char *b64(const uint8_t *d, size_t n)
{
	char *o = malloc(4 * ((n + 2) / 3) + 1), *q = o;
	if (!o)
		return NULL;
	for (size_t i = 0; i < n; i += 3) {
		uint32_t v = d[i] << 16 | (i + 1 < n ? d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
		*q++ = B64[v >> 18 & 63];
		*q++ = B64[v >> 12 & 63];
		*q++ = i + 1 < n ? B64[v >> 6 & 63] : '=';
		*q++ = i + 2 < n ? B64[v & 63] : '=';
	}
	*q = 0;
	return o;
}

static uint8_t *unb64(const char *s, size_t *len)
{
	size_t n = strlen(s);
	uint8_t *o = malloc(n / 4 * 3 + 3);
	size_t k = 0;
	uint32_t v = 0;
	int bits = 0;
	if (!o)
		return NULL;
	for (; *s; s++) {
		const char *p = strchr(B64, *s);
		if (!p || !*s)
			continue;
		v = v << 6 | (uint32_t)(p - B64);
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			o[k++] = v >> bits & 0xff;
		}
	}
	*len = k;
	return o;
}

/* the ink: per stroke its number and point count, then x, y (1/64 px), pressure (0..255)
 * and time (ms since the stroke's first point), little-endian */
static void put32(struct buf *b, uint32_t v)
{
	uint8_t c[4] = { v, v >> 8, v >> 16, v >> 24 };
	bput(b, (char *)c, 4);
}

static char *ink_b64(const struct pl_stroke *ss, int ns)
{
	struct buf b = { 0 };
	put32(&b, 1); /* format */
	put32(&b, ns);
	for (int i = 0; i < ns; i++) {
		put32(&b, ss[i].k);
		put32(&b, ss[i].n);
		uint32_t t0 = ss[i].n ? ss[i].pt[0].t : 0;
		for (int j = 0; j < ss[i].n; j++) {
			const struct pl_point *p = &ss[i].pt[j];
			put32(&b, (uint32_t)(int32_t)(p->x * 64));
			put32(&b, (uint32_t)(int32_t)(p->y * 64));
			put32(&b, (uint32_t)(p->p * 255 + 0.5) | (p->t - t0) << 8);
		}
	}
	char *s = b64((uint8_t *)b.p, b.n);
	free(b.p);
	return s;
}

static uint32_t get32(const uint8_t *d, size_t len, size_t *o)
{
	if (*o + 4 > len) {
		*o = len + 1;
		return 0;
	}
	uint32_t v = d[*o] | d[*o + 1] << 8 | d[*o + 2] << 16 | (uint32_t)d[*o + 3] << 24;
	*o += 4;
	return v;
}

static void ink_parse(struct field *f, const char *s, bool neat)
{
	size_t len, o = 0;
	uint8_t *d = unb64(s, &len);
	if (!d)
		return;
	if (get32(d, len, &o) == 1) {
		uint32_t ns = get32(d, len, &o);
		for (uint32_t i = 0; i < ns && o <= len; i++) {
			uint32_t k = get32(d, len, &o), n = get32(d, len, &o);
			if (o > len || n > (len - o) / 12)
				break;
			struct pl_point *p = malloc((n ? n : 1) * sizeof *p);
			if (!p)
				break;
			for (uint32_t j = 0; j < n; j++) {
				p[j].x = (int32_t)get32(d, len, &o) / 64.0f;
				p[j].y = (int32_t)get32(d, len, &o) / 64.0f;
				uint32_t pt = get32(d, len, &o);
				p[j].p = (pt & 0xff) / 255.0f;
				p[j].t = pt >> 8;
			}
			if (neat)
				field_set_neat(f, k, p, n);
			else
				field_add_stroke(f, k, p, n);
			free(p);
		}
	}
	free(d);
}

/* the word layout: per word start, length, set, its strokes, dx, dy, box (1/64 px) and path
 * (numbers x 64), little-endian */
static char *words_b64(const struct field *f)
{
	struct buf b = { 0 };
	put32(&b, 1);
	put32(&b, f->nw);
	for (int i = 0; i < f->nw; i++) {
		const struct pl_word *w = &f->w[i];
		put32(&b, w->start);
		put32(&b, w->len);
		put32(&b, w->set);
		put32(&b, w->nks);
		for (int j = 0; j < w->nks; j++)
			put32(&b, w->ks[j]);
		put32(&b, (uint32_t)(int32_t)lroundf(w->dx * 64));
		put32(&b, (uint32_t)(int32_t)lroundf(w->dy * 64));
		for (int j = 0; j < 4; j++)
			put32(&b, (uint32_t)(int32_t)lroundf(w->box[j] * 64));
		put32(&b, w->npath);
		for (int j = 0; j < w->npath; j++)
			put32(&b, (uint32_t)(int32_t)lroundf(w->path[j] * 64));
	}
	char *s = b64((uint8_t *)b.p, b.n);
	free(b.p);
	return s;
}

static void words_parse(struct field *f, const char *s)
{
	size_t len, o = 0;
	uint8_t *d = unb64(s, &len);
	if (!d)
		return;
	if (get32(d, len, &o) == 1) {
		uint32_t n = get32(d, len, &o);
		struct pl_word *w = n && n < len ? calloc(n, sizeof *w) : NULL;
		uint32_t got = 0;
		for (; w && got < n && o <= len; got++) {
			struct pl_word *x = &w[got];
			x->start = get32(d, len, &o);
			x->len = get32(d, len, &o);
			x->set = get32(d, len, &o) != 0;
			uint32_t nk = get32(d, len, &o);
			if (o > len || nk > (len - o) / 4)
				break;
			x->ks = malloc((nk ? nk : 1) * sizeof *x->ks);
			x->nks = nk;
			for (uint32_t j = 0; j < nk; j++)
				x->ks[j] = get32(d, len, &o);
			x->dx = (int32_t)get32(d, len, &o) / 64.0f;
			x->dy = (int32_t)get32(d, len, &o) / 64.0f;
			for (int j = 0; j < 4; j++)
				x->box[j] = (int32_t)get32(d, len, &o) / 64.0f;
			uint32_t np = get32(d, len, &o);
			if (o > len || np > (len - o) / 4) {
				free(x->ks);
				break;
			}
			x->path = malloc((np ? np : 1) * sizeof *x->path);
			x->npath = np;
			for (uint32_t j = 0; j < np; j++)
				x->path[j] = (int32_t)get32(d, len, &o) / 64.0f;
		}
		if (w && got == n)
			field_set_words(f, w, n);
		for (uint32_t i = 0; w && i < got; i++) {
			free(w[i].ks);
			free(w[i].path);
		}
		free(w);
	}
	free(d);
}

static void fmt_date(char *o, size_t n, int day)
{
	int y, m, d;
	day_to_ymd(day, &y, &m, &d);
	snprintf(o, n, "%04d%02d%02d", y, m, d);
}

static const char *KIND[] = { "event", "todo", "note", "priority", "habit", "habit-mark", "journal" };
_Static_assert(sizeof KIND / sizeof *KIND == E_NKINDS, "KIND");
/* a note of a slot, or a journal entry (spec 003): its text is its DESCRIPTION (else its SUMMARY) */
#define NOTELIKE(x) ((x)->kind == E_NOTE || (x)->kind == E_JOURNAL)
static const char *REP_FREQ[] = { "", "DAILY", "WEEKLY", "MONTHLY", "YEARLY" };

/* a handwriting field: its text as txt, its ink, neat ink, words, display and state as
 * X-GLASSINE-<pre>INK and so on (pre "" for an entry's own field) */
static unsigned long long value_sum(const char *v);

/* a field holding only words from elsewhere, no ink: its layout and the region's state are
 * the view's, laid out again at each showing, never written (spec 002 FR-010: showing an entry
 * made elsewhere changes nothing in it) */
static bool field_only_outside(const struct field *f)
{
	if (!f->nout || f->ns || f->nneat)
		return false;
	for (int i = 0; i < f->nw; i++)
		if (f->w[i].nks || !field_outside(f, f->w[i].start, f->w[i].len))
			return false;
	return true;
}

static void field_ics(struct buf *b, const struct field *f, const char *txt, const char *pre, const char *raw)
{
	char n[48], v[64];
	bool view_only = field_only_outside(f);
	if (raw)
		lines_out(b, raw);
	else if (f->value) {
		char *t = esc_text(f->value);
		line(b, txt, t);
		free(t);
	}
	if (f->ns) {
		char *t = ink_b64(f->s, f->ns);
		snprintf(n, sizeof n, "X-GLASSINE-%sINK", pre);
		line(b, n, t);
		free(t);
		snprintf(n, sizeof n, "X-GLASSINE-%sSUM", pre); /* the text written beside the ink */
		snprintf(v, sizeof v, "%016llx", value_sum(f->value));
		line(b, n, v);
	}
	if (f->nneat) {
		char *t = ink_b64(f->neat, f->nneat);
		snprintf(n, sizeof n, "X-GLASSINE-%sNEAT", pre);
		line(b, n, t);
		free(t);
	}
	if (f->nw && !view_only) {
		char *t = words_b64(f);
		snprintf(n, sizeof n, "X-GLASSINE-%sWORDS", pre);
		line(b, n, t);
		free(t);
	}
	if (f->neaten || f->autograph) {
		static const char *SH[] = { "follow", "off", "on" };
		/* a TEXT value (RFC 5545 3.3.11): its ";" escaped */
		snprintf(v, sizeof v, "neaten=%s\\;autograph=%s", SH[f->neaten % 3], SH[f->autograph % 3]);
		snprintf(n, sizeof n, "X-GLASSINE-%sSHOW", pre);
		line(b, n, v);
	}
	if (f->nout) {
		/* the words from elsewhere: start+length of each, in bytes of the value */
		struct buf o = { 0 };
		bput(&o, "", 0);
		for (int i = 0; i < f->nout; i++) {
			snprintf(v, sizeof v, "%s%u+%u", i ? " " : "", f->out[i].start, f->out[i].len);
			bput(&o, v, strlen(v));
		}
		snprintf(n, sizeof n, "X-GLASSINE-%sOUTSIDE", pre);
		line(b, n, o.p ? o.p : "");
		free(o.p);
	}
	if (f->state_len && !view_only) {
		char *t = b64(f->state, f->state_len);
		snprintf(n, sizeof n, "X-GLASSINE-%sSTATE", pre);
		line(b, n, t);
		free(t);
	}
}

/* a field's property (name without the X-GLASSINE- and any prefix) parsed into f; false: none of them */
static unsigned long long value_sum(const char *v)
{
	unsigned long long h = 1469598103934665603ULL;
	for (const char *c = v; c && *c; c++)
		if (*c != '\r') /* a line's CR doesn't come back from the file */
			h = (h ^ (unsigned char)*c) * 1099511628211ULL;
	return h;
}

static bool field_prop(struct field *f, const char *name, const char *val)
{
	if (!strcmp(name, "SUM")) {
		f->hassum = true;
		f->sum = strtoull(val, NULL, 16);
		return true;
	}
	if (!strcmp(name, "INK"))
		ink_parse(f, val, false);
	else if (!strcmp(name, "NEAT"))
		ink_parse(f, val, true);
	else if (!strcmp(name, "WORDS"))
		words_parse(f, val);
	else if (!strcmp(name, "SHOW")) {
		/* "neaten=on\;autograph=off", or the same with a bare ";" as older planners wrote it */
		char *t = unesc_text(val);
		f->neaten = f->autograph = SHOW_FOLLOW;
		for (char *k = t, *e; k && *k; k = e) {
			e = k + strcspn(k, ";");
			if (*e)
				*e++ = 0;
			char *eq = strchr(k, '=');
			if (!eq)
				continue;
			*eq++ = 0;
			uint8_t sh = !strcmp(eq, "on") ? SHOW_ON : !strcmp(eq, "off") ? SHOW_OFF : SHOW_FOLLOW;
			if (!strcmp(k, "neaten"))
				f->neaten = sh;
			else if (!strcmp(k, "autograph"))
				f->autograph = sh;
		}
		free(t);
	} else if (!strcmp(name, "STATE")) {
		free(f->state);
		f->state = unb64(val, &f->state_len);
	} else if (!strcmp(name, "OUTSIDE")) {
		free(f->out);
		f->out = NULL;
		f->nout = 0;
		int n = 1;
		for (const char *p = val; *p; p++)
			n += *p == ' ';
		f->out = calloc(n, sizeof *f->out);
		for (const char *p = val; f->out && *p;) {
			unsigned a, l;
			int used = 0;
			if (sscanf(p, "%u+%u%n", &a, &l, &used) != 2 || !used)
				break;
			f->out[f->nout++] = (struct pl_span){ a, l };
			p += used;
			while (*p == ' ')
				p++;
		}
	} else
		return false;
	return true;
}

static void ev_sync(struct store *s, struct entry *x);
static void fmt_wall(char *o, size_t n, long long w);
static long long fdiv_ll(long long a, long long b);
static void zones_needed(struct store *s, const struct entry *x);
static void dt_line(struct store *s, struct buf *b, const struct entry *x, const char *name, long long u);
static void fmt_key(struct store *s, const struct entry *m, long long key, char *o, size_t n);
static bool by_day(const struct entry *x);
static const struct tz *key_zone(struct store *s, const struct entry *m);
static long long key_wall(struct store *s, const struct entry *m, long long key);

/* a value line of a series' kind (EXDATE, RDATE, RECURRENCE-ID) for key, in m's zone */
static void key_line(struct store *s, struct buf *b, const struct entry *m, const char *name, long long key)
{
	char v[40], n[300];
	if (m->kind != E_EVENT && m->tdk[0] > 0) {
		/* a to-do whose DTSTART has a time: the value its DTSTART would have that day */
		long long w = (fdiv_ll(key, 86400) - todo_delta(m)) * 86400 + (m->tdw[0] - fdiv_ll(m->tdw[0], 86400) * 86400);
		fmt_wall(v, sizeof v, w);
		if (m->tdk[0] == 2)
			strncat(v, "Z", sizeof v - strlen(v) - 1);
		bool q = strpbrk(m->tdz[0], ":;,") != NULL;
		if (m->tdk[0] == 1 && m->tdz[0][0])
			snprintf(n, sizeof n, "%s;TZID=%s%s%s", name, q ? "\"" : "", m->tdz[0], q ? "\"" : "");
		else
			snprintf(n, sizeof n, "%s", name);
	} else if (by_day(m)) {
		fmt_key(s, m, key - todo_delta(m) * 86400LL, v, sizeof v);
		snprintf(n, sizeof n, "%s;VALUE=DATE", name);
	} else if (m->zk == Z_TZ) {
		fmt_wall(v, sizeof v, key_wall(s, m, key));
		bool q = strpbrk(m->tzid, ":;,") != NULL;
		snprintf(n, sizeof n, "%s;TZID=%s%s%s", name, q ? "\"" : "", m->tzid, q ? "\"" : "");
	} else {
		fmt_key(s, m, key, v, sizeof v);
		snprintf(n, sizeof n, "%s", name);
	}
	line(b, n, v);
}

static long long value_key(struct store *s, const struct entry *m, int k, long long w, const char *tz);
static bool param_get(const char *ps, const char *key, char *out, size_t n);
static char *value_at(char *l);

/* a series' EXDATEs and RDATEs after a change: each line that came as it came, without the
 * dates that went (one all of whose dates went goes), then those that came new */
static void dates_out(struct store *s, struct buf *b, const struct entry *x)
{
	const long long *keys[2] = { x->exd, x->rdt };
	const int nk[2] = { x->nexd, x->nrdt };
	static const char *const NAME[2] = { "EXDATE", "RDATE" };
	for (int r = 0; r < 2; r++) {
		bool *put = calloc(nk[r] + 1, 1);
		for (const char *p = x->keep ? x->keep->g[K_EXR] : NULL; put && p && *p;) {
			size_t n = strcspn(p, "\n");
			char *l = strndup(p, n);
			p += n + (p[n] == '\n');
			char *v = l ? value_at(l) : NULL;
			if (!v || strncasecmp(l, NAME[r], strlen(NAME[r]))) {
				free(l);
				continue;
			}
			*v++ = 0;
			const char *semi = strchr(l, ';');
			char tz[128] = "", vt[16] = "";
			param_get(semi ? semi + 1 : "", "TZID", tz, sizeof tz);
			param_get(semi ? semi + 1 : "", "VALUE", vt, sizeof vt);
			struct buf o = { 0 };
			bput(&o, l, strlen(l));
			bool any = false;
			for (const char *q = v; *q;) {
				size_t m = strcspn(q, ",");
				char one[64];
				snprintf(one, sizeof one, "%.*s", (int)(m < 63 ? m : 63), q);
				long long w;
				int k = tz_parse_value(one, &w);
				bool here = k < 0; /* one the planner can't read: as it came */
				long long key = k < 0 ? 0 : value_key(s, x, k > 0 && !strcasecmp(vt, "DATE") ? 0 : k, w, tz);
				for (int i = 0; k >= 0 && i < nk[r]; i++)
					if (keys[r][i] == key)
						here = put[i] = true;
				if (here) {
					bput(&o, any ? "," : ":", 1);
					bput(&o, q, m);
					any = true;
				}
				q += m + (q[m] == ',');
			}
			if (any)
				fold(b, o.p, o.n);
			free(o.p), free(l);
		}
		for (int i = 0; put && i < nk[r]; i++)
			if (!put[i])
				key_line(s, b, x, NAME[r], keys[r][i]);
		free(put);
	}
}

/* a series' rule and dates, an exception's RECURRENCE-ID: as they came while unchanged */
static void series_ics(struct store *s, struct buf *b, const struct entry *x)
{
	if (x->has_rid) {
		if (kept(x, K_RID))
			lines_out(b, kept(x, K_RID));
		else {
			const struct entry *m = store_series_of(s, x, NULL);
			key_line(s, b, m ? m : x, "RECURRENCE-ID", x->rid);
		}
		return;
	}
	if (kept(x, K_RRULE))
		lines_out(b, kept(x, K_RRULE));
	else if (x->rule)
		line(b, "RRULE", x->rule);
	if (kept(x, K_EXR))
		lines_out(b, kept(x, K_EXR));
	else
		dates_out(s, b, x);
}

/* ls's lines of property name, as they came; returns whether there are any */
static bool lines_named(struct buf *b, const char *ls, const char *name)
{
	bool any = false;
	size_t k = strlen(name);
	for (const char *p = ls; p && *p;) {
		size_t n = strcspn(p, "\n");
		if (!strncasecmp(p, name, k) && strchr(":;", p[k])) {
			any = true;
			if (b)
				fold(b, p, n);
		}
		p += n + (p[n] == '\n');
	}
	return any;
}

/* an event made elsewhere with no DTEND, only moved: it gets none */
static bool same_length(const struct entry *x)
{
	const struct keep *k = x->keep;
	if (!k || !k->g[K_DT] || x->kind != E_EVENT || x->allday != k->allday || lines_named(NULL, k->g[K_DT], "DTEND"))
		return false;
	return x->allday ? x->end - x->start == k->end - k->start : x->u1 - x->u0 == k->u1 - k->u0;
}

static void entry_ics(struct store *s, struct buf *b, const struct entry *x)
{
	const char *comp = x->kind == E_EVENT ? "VEVENT" : x->kind == E_TODO || x->kind == E_PRIO ? "VTODO" : "VJOURNAL";
	char v[64], w[64];
	line(b, "BEGIN", comp);
	line(b, "UID", x->uid);
	/* required by RFC 5545: as it came, else when it was made (an unchanged entry is written
	 * the same) */
	if (x->stamp[0])
		line(b, "DTSTAMP", x->stamp);
	else {
		time_t at = (time_t)(x->age > 0 ? x->age : 0);
		struct tm tm;
		gmtime_r(&at, &tm);
		strftime(v, sizeof v, "%Y%m%dT%H%M%SZ", &tm);
		line(b, "DTSTAMP", v);
	}
	snprintf(v, sizeof v, "%lld", x->age);
	line(b, "X-GLASSINE-CREATED", v);
	line(b, "X-GLASSINE-KIND", KIND[x->kind]);
	if (x->outside) /* made elsewhere: its times stay in its own zone (spec 002 FR-041) */
		line(b, "X-GLASSINE-ORIGIN", "elsewhere");
	const char *dt = kept(x, K_DT);
	if (x->kind == E_EVENT) {
		if (dt)
			lines_out(b, dt);
		else if (x->allday) {
			fmt_date(v, sizeof v, x->per.start);
			line(b, "DTSTART;VALUE=DATE", v);
			fmt_date(w, sizeof w, x->per.start + (x->end > x->start ? x->end : 1));
			if (!same_length(x))
				line(b, "DTEND;VALUE=DATE", w);
		} else {
			dt_line(s, b, x, "DTSTART", x->u0);
			if (!same_length(x))
				dt_line(s, b, x, "DTEND", x->u1);
		}
		if (!dt && same_length(x)) /* moved, as long as before: its DURATION as it came */
			lines_named(b, x->keep->g[K_DT], "DURATION");
	} else if (x->kind != E_HABIT) {
		if (dt)
			lines_out(b, dt);
		else if (x->kind == E_TODO && (x->tdk[0] >= 0 || x->tdk[1] >= 0) && x->keep) {
			/* an outside to-do moved: its start and due date shifted by the same days */
			long long dd = (x->per.start - x->keep->per.start) * 86400LL;
			for (int i = 0; i < 2; i++) {
				if (x->tdk[i] < 0)
					continue;
				char nm[120];
				if (x->tdk[i] == 0) {
					fmt_date(v, sizeof v, (int)fdiv_ll(x->tdw[i] + dd, 86400));
					snprintf(nm, sizeof nm, "%s;VALUE=DATE", i ? "DUE" : "DTSTART");
				} else {
					fmt_wall(v, sizeof v, x->tdw[i] + dd);
					if (x->tdk[i] == 2)
						strcat(v, "Z");
					bool q = strpbrk(x->tdz[i], ":;,") != NULL;
					if (x->tdz[i][0] && x->tdk[i] == 1)
						snprintf(nm, sizeof nm, "%s;TZID=%s%s%s", i ? "DUE" : "DTSTART", q ? "\"" : "", x->tdz[i],
							 q ? "\"" : "");
					else
						snprintf(nm, sizeof nm, "%s", i ? "DUE" : "DTSTART");
				}
				line(b, nm, v);
			}
			lines_named(b, x->keep->g[K_DT], "DURATION");
		} else {
			fmt_date(v, sizeof v, x->per.start);
			line(b, "DTSTART;VALUE=DATE", v);
		}
		if (x->kind != E_MARK)
			line(b, "X-GLASSINE-PERIOD", pkind_name(x->per.kind));
	} else if (dt)
		lines_out(b, dt);
	const char *st = kept(x, K_STATUS);
	if (x->kind == E_TODO || x->kind == E_PRIO) {
		if (st)
			lines_out(b, st);
		else
			line(b, "STATUS", x->done ? "COMPLETED" : "NEEDS-ACTION");
		snprintf(v, sizeof v, "%d", x->rank);
		line(b, "X-GLASSINE-RANK", v);
	} else if (st)
		lines_out(b, st);
	if (x->kind == E_NOTE) {
		char *t = esc_text(x->slot); /* a template's name for it: TEXT, any character */
		line(b, "X-GLASSINE-SLOT", t);
		free(t);
	}
	if (x->kind == E_MARK) {
		snprintf(v, sizeof v, "%u", x->habit);
		line(b, "X-GLASSINE-HABIT", v);
	}
	field_ics(b, &x->f, NOTELIKE(x) && !x->sumtext ? "DESCRIPTION" : "SUMMARY", "", kept(x, K_TEXT + EF_TITLE));
	if (x->kind == E_JOURNAL) { /* spec 003 FR-021, FR-022: when it was begun, its event, its heading */
		time_t at = (time_t)(x->age > 0 ? x->age : 0);
		struct tm tm;
		gmtime_r(&at, &tm);
		strftime(v, sizeof v, "%Y%m%dT%H%M%SZ", &tm);
		line(b, "CREATED", v);
		if (x->ev[0]) {
			line(b, "RELATED-TO;RELTYPE=PARENT", x->ev);
			if (x->ev_occ) {
				snprintf(v, sizeof v, "%lld", x->ev_key);
				line(b, "X-GLASSINE-OCC", v);
			}
		}
		if (x->head[0]) {
			char *t = esc_text(x->head);
			line(b, "X-GLASSINE-HEADING", t);
			free(t);
		}
	}
	if (kept(x, K_REL))
		lines_out(b, kept(x, K_REL));
	if (x->kind == E_EVENT) {
		/* its page: where (LOCATION), notes (DESCRIPTION), with (X-GLASSINE-WITH: the
		 * participants as written, no addresses), each with its own ink */
		static const char *TXT[] = { "LOCATION", "DESCRIPTION", "X-GLASSINE-WITH" }, *PRE[] = { "WHERE-", "NOTES-", "WITH-" };
		for (int i = 0; i < EF_N - 1; i++) {
			field_ics(b, &x->xf[i], TXT[i], PRE[i], kept(x, K_TEXT + i + 1));
			/* With cleared by the person while the event has participants: an empty With,
			 * so they aren't read into it again */
			if (i == EF_WITH - 1 && !x->xf[i].value && !x->xf[i].ns && !kept(x, K_TEXT + i + 1) && x->keep &&
			    x->keep->lines && (!strncmp(x->keep->lines, "ATTENDEE", 8) || strstr(x->keep->lines, "\nATTENDEE")))
				line(b, "X-GLASSINE-WITH", "");
		}
		if (kept(x, K_ALARM))
			lines_out(b, kept(x, K_ALARM));
		else
			alarms_out(b, x);
	} else if (kept(x, K_ALARM))
		lines_out(b, kept(x, K_ALARM));
	series_ics(s, b, x);
	if (x->keep)
		lines_out(b, x->keep->lines);
	line(b, "END", comp);
}

char *store_ics(const struct store *s)
{
	struct buf b = { 0 };
	line(&b, "BEGIN", "VCALENDAR");
	line(&b, "VERSION", "2.0");
	line(&b, "PRODID", "-//GlassineOS//Planner//EN");
	ph_keep_changed((struct store *)s); /* occurrences the views changed: their exceptions */
	for (int i = 0; i < s->n; i++) { /* times changed here: into their moments, their zones written */
		ev_sync((struct store *)s, s->e[i]);
		rule_sync(s->e[i]);
		zones_needed((struct store *)s, s->e[i]);
	}
	lines_out(&b, s->zones);
	for (int i = 0; i < s->n; i++) {
		const struct entry *x = s->e[i];
		if (x->kind == E_MARK) /* marks name their habit by its local id: written after it */
			continue;
		entry_ics((struct store *)s, &b, x);
	}
	for (int i = 0; i < s->n; i++)
		if (s->e[i]->kind == E_MARK) {
			const struct entry *x = s->e[i];
			struct entry y = *x;
			struct entry *h = store_get((struct store *)s, x->habit);
			/* the mark names its habit by uid in the file */
			char v[64];
			(void)v;
			y.habit = 0;
			struct buf t = { 0 };
			entry_ics((struct store *)s, &t, &y);
			if (h) {
				/* insert RELATED-TO before END */
				char *end = strstr(t.p, "END:VJOURNAL");
				if (end) {
					struct buf u = { 0 };
					bput(&u, t.p, end - t.p);
					line(&u, "RELATED-TO", h->uid);
					bput(&u, end, strlen(end));
					bput(&b, u.p, u.n);
					free(u.p);
				}
			} else
				bput(&b, t.p, t.n);
			free(t.p);
		}
	line(&b, "END", "VCALENDAR");
	return b.p;
}

static int parse_dt(const char *v, int *day, int *min)
{
	int y, m, d, hh = 0, mm = 0;
	if (sscanf(v, "%4d%2d%2d", &y, &m, &d) != 3)
		return -1;
	*day = day_from_ymd(y, m, d);
	if (v[8] == 'T' && sscanf(v + 9, "%2d%2d", &hh, &mm) == 2) {
		*min = hh * 60 + mm;
		return 1;
	}
	*min = 0;
	return 0;
}

/* a time zone's TZID in its kept lines */
static bool zone_has(const char *zones, const char *tzid)
{
	if (!zones || !*tzid)
		return false;
	size_t n = strlen(tzid);
	for (const char *p = zones; (p = strstr(p, "TZID:")); p += 5)
		if (!strncmp(p + 5, tzid, n) && (p[5 + n] == '\n' || !p[5 + n]))
			return true;
	return false;
}

/* a VTIMEZONE's lines added to s->zones, unless one of its TZID is there already */
static void zone_add(struct store *s, const char *lines)
{
	const char *t = strstr(lines, "\nTZID:");
	char id[256] = "";
	if (t)
		sscanf(t + 6, "%255[^\n]", id);
	if (zone_has(s->zones, id))
		return;
	size_t a = s->zones ? strlen(s->zones) : 0, n = strlen(lines);
	char *p = realloc(s->zones, a + n + 1);
	if (!p)
		return;
	memcpy(p + a, lines, n + 1);
	s->zones = p;
}

/* the time zones of o that s doesn't have */
static void zones_take(struct store *s, const struct store *o)
{
	for (const char *p = o->zones; p && *p;) {
		const char *e = strstr(p, "END:VTIMEZONE\n");
		if (!e)
			break;
		e += sizeof "END:VTIMEZONE\n" - 1;
		char *one = strndup(p, e - p);
		if (one)
			zone_add(s, one);
		free(one);
		p = e;
	}
}

/* ---- the entries' zones (spec 002 FR-040 to FR-044) ---- */

static long long fdiv_ll(long long a, long long b)
{
	return a >= 0 ? a / b : -((-a + b - 1) / b);
}

/* the VTIMEZONE of tzid in zones, its lines; NULL: none */
static char *zone_block(const char *zones, const char *tzid)
{
	size_t n = strlen(tzid);
	for (const char *p = zones; p && (p = strstr(p, "BEGIN:VTIMEZONE\n"));) {
		const char *e = strstr(p, "END:VTIMEZONE\n");
		if (!e)
			return NULL;
		e += sizeof "END:VTIMEZONE\n" - 1;
		for (const char *t = p; (t = strstr(t, "\nTZID")) && t < e; t++) {
			const char *v = strchr(t, ':');
			if (v && v < e && !strncmp(v + 1, tzid, n) && (v[1 + n] == '\n' || v[1 + n] == '\r'))
				return strndup(p, e - p);
			break;
		}
		p = e;
	}
	return NULL;
}

const struct tz *store_zone(struct store *s, const char *tzid)
{
	if (!tzid || !*tzid)
		return NULL;
	for (int i = 0; i < s->ntzc; i++)
		if (!strcmp(s->tzc[i].id, tzid))
			return s->tzc[i].z;
	struct tzc c = { .z = NULL, .own = NULL };
	snprintf(c.id, sizeof c.id, "%s", tzid);
	/* the device's own zone from the system's data (the VTIMEZONE written for it has only
	 * today's rules); any other by the file's VTIMEZONE, else the system's */
	if (s->devz && !strcmp(s->devz->id, tzid))
		c.z = s->devz;
	else {
		char *b = zone_block(s->zones, tzid);
		if (b)
			c.own = tz_from_vtimezone(b);
		free(b);
		if (!c.own)
			c.own = tz_system(tzid);
		c.z = c.own;
	}
	if (!c.z) /* not known (yet: a VTIMEZONE may come with another file) */
		return NULL;
	struct tzc *l = realloc(s->tzc, (s->ntzc + 1) * sizeof *l);
	if (!l) {
		tz_free(c.own);
		return NULL;
	}
	s->tzc = l;
	l[s->ntzc++] = c;
	return c.z;
}

/* the device's zone is UTC: its times are written as UTC */
static bool zone_utc(const struct tz *z)
{
	if (!z)
		return true;
	for (int i = 0; i < z->ntt; i++)
		if (z->toff[i])
			return false;
	return !z->no && !z->off0;
}

/* its times are moments (UTC, or a zone known here); else clock times */
static bool ev_moment(struct store *s, const struct entry *x)
{
	return x->zk == Z_UTC || (x->zk == Z_TZ && store_zone(s, x->tzid));
}

/* a timed event's local times from its moments (or its floating clock times) */
static void ev_local(struct store *s, struct entry *x)
{
	if (x->kind != E_EVENT || x->allday)
		return;
	long long w0 = x->u0, w1 = x->u1;
	if (ev_moment(s, x)) {
		w0 = tz_to_wall(s->devz, x->u0);
		w1 = tz_to_wall(s->devz, x->u1);
	}
	int day = (int)fdiv_ll(w0, 86400);
	x->per = (struct period){ P_DAY, day };
	x->start = (int)fdiv_ll(w0 - day * 86400LL, 60);
	x->end = (int)fdiv_ll(w1 - day * 86400LL, 60);
	if (x->end < x->start)
		x->end = x->start;
	x->lday = day, x->lstart = x->start, x->lend = x->end, x->lset = true;
}

/* local times changed here (a new event, a drag, its page) written into its moments: in its
 * own zone when it came from elsewhere (FR-041), else in the device's */
static void ev_sync(struct store *s, struct entry *x)
{
	if (x->kind != E_EVENT || x->allday)
		return;
	if (x->lset && x->per.start == x->lday && x->start == x->lstart && x->end == x->lend)
		return;
	long long w0 = x->per.start * 86400LL + x->start * 60LL, w1 = x->per.start * 86400LL + x->end * 60LL;
	/* an occurrence stays in its series' zone (the series' keys are in it) */
	if ((!x->outside || !x->lset) && !x->series && !x->has_rid) {
		if (zone_utc(s->devz)) {
			x->zk = Z_UTC;
			x->tzid[0] = 0;
		} else {
			x->zk = Z_TZ;
			snprintf(x->tzid, sizeof x->tzid, "%s", s->devz->id);
		}
	}
	if (!ev_moment(s, x))
		x->u0 = w0, x->u1 = w1;
	else
		x->u0 = tz_to_utc(s->devz, w0), x->u1 = tz_to_utc(s->devz, w1);
	x->lday = x->per.start, x->lstart = x->start, x->lend = x->end, x->lset = true;
}

bool store_tz_check(struct store *s)
{
	const struct tz *z = tz_local(NULL);
	if (z == s->devz)
		return false;
	for (int i = 0; i < s->n; i++)
		ev_sync(s, s->e[i]); /* changes not yet written, in the zone they were made in */
	for (int i = 0; i < s->nph; i++)
		if (!ph_dirty(s->ph[i]))
			ph_remove(s, i--); /* made again in the new zone */
		else
			ev_sync(s, s->ph[i]);
	const struct tz *old = s->devz;
	s->devz = z;
	for (int i = 0; i < s->ntzc; i++)
		if (s->tzc[i].z == old && !s->tzc[i].own) { /* the old device zone by name: looked up again */
			memmove(&s->tzc[i], &s->tzc[i + 1], (s->ntzc - i - 1) * sizeof *s->tzc);
			s->ntzc--, i--;
		}
	for (int i = 0; i < s->n; i++)
		if (s->e[i]->kind == E_EVENT && !s->e[i]->allday && ev_moment(s, s->e[i]))
			ev_local(s, s->e[i]);
	for (int i = 0; i < s->nph; i++)
		if (ev_moment(s, s->ph[i])) {
			ev_local(s, s->ph[i]);
			ph_snapshot(s->ph[i]);
		}
	return true;
}

bool store_event_zone(struct store *s, struct entry *x, char *name, size_t n, int *start, int *end)
{
	if (!x || x->kind != E_EVENT || x->allday || !ev_moment(s, x))
		return false;
	ev_sync(s, x);
	const struct tz *z = x->zk == Z_UTC ? NULL : store_zone(s, x->tzid);
	if (x->zk == Z_TZ && (!z || z == s->devz || !strcmp(x->tzid, s->devz->id)))
		return false;
	if (x->zk == Z_UTC && zone_utc(s->devz))
		return false;
	long long w0 = z ? tz_to_wall(z, x->u0) : x->u0, w1 = z ? tz_to_wall(z, x->u1) : x->u1;
	long long d = fdiv_ll(w0, 86400) * 86400;
	*start = (int)((w0 - d) / 60);
	*end = (int)((w1 - d) / 60);
	/* "America/New_York" is "New York"; a TZID of another shape as it is */
	const char *id = x->zk == Z_UTC ? "UTC" : x->tzid, *sl = strrchr(id, '/');
	snprintf(name, n, "%s", sl && sl[1] ? sl + 1 : id);
	for (char *c = name; *c; c++)
		if (*c == '_')
			*c = ' ';
	return true;
}

/* a date or date-time value in the zone its TZID parameter names: its moment, and what it
 * is in (*zk, tzid); a date (kind 0) or a time of an unknown zone is floating */
static long long dt_moment(struct store *s, int kind, long long wall, const char *tz, uint8_t *zk, char *tzid)
{
	if (kind == 2) {
		*zk = Z_UTC;
		tzid[0] = 0;
		return wall;
	}
	const struct tz *z = kind == 1 && tz && *tz ? store_zone(s, tz) : NULL;
	if (!z) {
		/* a zone nobody here knows: its clock time, its TZID kept for writing */
		*zk = kind == 1 && tz && *tz ? Z_TZ : Z_FLOAT;
		snprintf(tzid, 128, "%s", *zk == Z_TZ ? tz : "");
		return wall;
	}
	*zk = Z_TZ;
	snprintf(tzid, 128, "%s", tz);
	return tz_to_utc(z, wall);
}

/* the zones the entries name that the file has no VTIMEZONE of: written for them (an event
 * made or moved here names the device's zone) */
static void zones_needed(struct store *s, const struct entry *x)
{
	if (x->kind != E_EVENT || x->allday || x->zk != Z_TZ || zone_has(s->zones, x->tzid))
		return;
	const struct tz *z = store_zone(s, x->tzid);
	char *v = z ? tz_vtimezone(z) : NULL;
	if (v)
		zone_add(s, v);
	free(v);
}

/* a parameter of a content line's parameters ("TZID=Europe/Berlin;VALUE=DATE"), unquoted */
static bool param_get(const char *ps, const char *key, char *out, size_t n)
{
	size_t k = strlen(key);
	for (const char *p = ps; p && *p;) {
		const char *e = p;
		bool q = false;
		while (*e && (q || *e != ';')) {
			if (*e == '"')
				q = !q;
			e++;
		}
		if (!strncasecmp(p, key, k) && p[k] == '=') {
			const char *v = p + k + 1;
			size_t l = e - v;
			if (l >= 2 && *v == '"' && v[l - 1] == '"')
				v++, l -= 2;
			snprintf(out, n, "%.*s", (int)l, v);
			return true;
		}
		p = *e ? e + 1 : e;
	}
	return false;
}

/* an iCalendar duration ("-P1W", "PT1H30M"), seconds; *days: it has only days or weeks */
static bool parse_dur(const char *v, long long *out, bool *days)
{
	int sign = 1;
	if (*v == '+' || *v == '-')
		sign = *v++ == '-' ? -1 : 1;
	if (*v++ != 'P')
		return false;
	long long t = 0;
	bool time = false;
	*days = true;
	while (*v) {
		if (*v == 'T') {
			time = true;
			v++;
			continue;
		}
		if (*v < '0' || *v > '9')
			return false;
		long long n = strtoll(v, (char **)&v, 10);
		char u = *v ? *v++ : 0;
		if (u == 'W')
			t += n * 604800;
		else if (u == 'D')
			t += n * 86400;
		else if (time && (u == 'H' || u == 'M' || u == 'S')) {
			t += u == 'H' ? n * 3600 : u == 'M' ? n * 60 : n;
			*days = false;
		} else
			return false;
	}
	*out = sign * t;
	return true;
}

/* a time value as the file writes it: YYYYMMDDTHHMMSS */
static void fmt_wall(char *o, size_t n, long long w)
{
	int day = (int)fdiv_ll(w, 86400), y, m, d;
	long long r = w - day * 86400LL;
	day_to_ymd(day, &y, &m, &d);
	snprintf(o, n, "%04d%02d%02dT%02d%02d%02d", y, m, d, (int)(r / 3600), (int)(r / 60 % 60), (int)(r % 60));
}

/* a timed event's DTSTART or DTEND in its zone */
static void dt_line(struct store *s, struct buf *b, const struct entry *x, const char *name, long long u)
{
	char v[64], n[300];
	if (x->zk == Z_UTC) {
		fmt_wall(v, sizeof v, u);
		strcat(v, "Z");
		line(b, name, v);
		return;
	}
	const struct tz *z = x->zk == Z_TZ ? store_zone(s, x->tzid) : NULL;
	fmt_wall(v, sizeof v, z ? tz_to_wall(z, u) : u);
	if (x->zk != Z_TZ) {
		line(b, name, v);
		return;
	}
	/* a TZID with a character a parameter can't hold bare is quoted (RFC 5545 3.2) */
	bool q = strpbrk(x->tzid, ":;,") != NULL;
	snprintf(n, sizeof n, "%s;TZID=%s%s%s", name, q ? "\"" : "", x->tzid, q ? "\"" : "");
	line(b, n, v);
}

/* ---- repeating events (spec 002 FR-030 to FR-037) ----
 * A series is an entry with a rule or more dates; it is never shown itself. Each occurrence
 * the views ask for is a phantom: an entry of its own (an id the views hold, its fields copied
 * from the series), kept in s->ph and never written. A phantom the views changed becomes an
 * exception (store_note, store_save: This event) or is applied by store_scope_change. An
 * exception is an entry with the series' uid and a RECURRENCE-ID (has_rid, rid). */

static bool is_series(const struct entry *x)
{
	return x && (x->rule || x->nrdt) && !x->has_rid && !x->series &&
	       (x->kind == E_EVENT || x->kind == E_TODO || x->kind == E_PRIO);
}

/* keys: moments for a series in a zone, clock seconds for a floating or all-day one */
static const struct tz *key_zone(struct store *s, const struct entry *m)
{
	return !by_day(m) && m->zk == Z_TZ ? store_zone(s, m->tzid) : NULL;
}

static long long key_wall(struct store *s, const struct entry *m, long long key)
{
	const struct tz *z = key_zone(s, m);
	return z ? tz_to_wall(z, key) : key;
}

static long long wall_key(struct store *s, const struct entry *m, long long wall)
{
	const struct tz *z = key_zone(s, m);
	return z ? tz_to_utc(z, wall) : wall;
}

static bool by_day(const struct entry *x)
{
	return x->allday || x->kind != E_EVENT;
}

static long long x_start(const struct entry *x)
{
	return by_day(x) ? x->per.start * 86400LL : x->u0;
}

static long long x_dur(const struct entry *x)
{
	return x->kind != E_EVENT ? 86400 : x->allday ? (x->end > 0 ? x->end : 1) * 86400LL : x->u1 - x->u0;
}

static long long rr_utc(const void *z, long long w)
{
	return tz_to_utc(z, w);
}

struct occ_walk {
	struct store *s;
	const struct entry *m;
	long long from, to, *out;
	int n, max;
	long long shift; /* a to-do's: from its DTSTART's day to its DUE's */
};

static bool occ_take(void *ud, long long wall)
{
	struct occ_walk *w = ud;
	long long k = wall_key(w->s, w->m, wall) + w->shift;
	if (k >= w->from && k <= w->to && w->n < w->max)
		w->out[w->n++] = k;
	return w->n < w->max;
}

static int cmp_key(const void *a, const void *b)
{
	long long x = *(const long long *)a, y = *(const long long *)b;
	return x < y ? -1 : x > y;
}

static int occ_compute(struct store *s, const struct entry *m, long long from, long long to, long long *out, int max)
{
	if (!is_series(m) || max <= 0)
		return 0;
	/* the rule's walk goes on past max by as many as it removes, its added dates all come in,
	 * and the first max of them are kept */
	int cap = max + m->nexd + m->nrdt;
	long long *buf = malloc(cap * sizeof *buf);
	if (!buf)
		return 0;
	struct occ_walk w = { s, m, from, to, buf, 0, max + m->nexd };
	long long dd = todo_delta(m) * 86400LL, d0 = x_start(m) - dd;
	w.shift = dd;
	struct rrule r;
	if (m->rule && rrule_parse(m->rule, &r)) {
		const struct tz *z = key_zone(s, m);
		/* the walk is in the series' clock time; a day either side covers any zone */
		rrule_each(&r, key_wall(s, m, d0), m->zk == Z_UTC || z ? rr_utc : NULL, z, key_wall(s, m, from - dd) - 86400,
			   key_wall(s, m, to - dd) + 86400, occ_take, &w);
	} else if (d0 + dd >= from && d0 + dd <= to) /* a rule this can't follow: its first one (and its dates) */
		buf[w.n++] = d0 + dd;
	for (int i = 0; i < m->nrdt && w.n < cap; i++)
		if (m->rdt[i] >= from && m->rdt[i] <= to)
			buf[w.n++] = m->rdt[i];
	qsort(buf, w.n, sizeof *buf, cmp_key);
	int n = 0;
	for (int i = 0; i < w.n && n < max; i++) {
		bool ex = n && out[n - 1] == buf[i];
		for (int j = 0; j < m->nexd && !ex; j++)
			ex = m->exd[j] == buf[i];
		if (!ex)
			out[n++] = buf[i];
	}
	free(buf);
	return n;
}

/* ---- the occurrence memo ----
 * What store_occurrences answers depends on the series alone (its rule, dates, zone, start) and the range
 * asked, so the answer is kept by (series id, range) with a hash of those parts of the series: a change
 * of any of them (an edit, a sync from the store, another zone) makes the old answer miss. */
#define OCC_SLOTS 4096
#define OCC_KEEP 2048 /* longer answers are not kept */
struct occ_memo {
	uint32_t id; /* 0: empty */
	unsigned long long sig;
	long long from, to;
	int max, n;
	long long *k;
};

static void occ_memo_free(struct store *s)
{
	if (!s->occ)
		return;
	for (int i = 0; i < OCC_SLOTS; i++)
		free(s->occ[i].k);
	free(s->occ);
	s->occ = NULL;
}

static unsigned long long occ_sig(struct store *s, const struct entry *m)
{
	unsigned long long h = 1469598103934665603ULL;
	FNV(h, m->kind), FNV(h, m->allday), FNV(h, m->zk), FNV(h, m->u0), FNV(h, m->per.start);
	FNV(h, m->tdk[0]), FNV(h, m->tdk[1]), FNV(h, m->tdw[0]), FNV(h, m->tdw[1]);
	FNV(h, m->nexd), FNV(h, m->nrdt);
	for (int i = 0; i < m->nexd; i++)
		FNV(h, m->exd[i]);
	for (int i = 0; i < m->nrdt; i++)
		FNV(h, m->rdt[i]);
	for (const char *p = m->rule; p && *p; p++)
		FNV(h, *p);
	FNV(h, 0xff);
	for (const char *p = m->tzid; *p; p++)
		FNV(h, *p);
	FNV(h, (uintptr_t)key_zone(s, m)); /* the zone its TZID is now (a VTIMEZONE may have come) */
	return h;
}

int store_occurrences(struct store *s, const struct entry *m, long long from, long long to, long long *out, int max)
{
	if (!is_series(m) || max <= 0)
		return 0;
	unsigned long long sig = occ_sig(s, m);
	struct occ_memo *mm = NULL;
	if (!pl_caches_off && (s->occ || (s->occ = calloc(OCC_SLOTS, sizeof *s->occ)))) {
		unsigned long long h = sig * 0x9E3779B97F4A7C15ULL;
		FNV(h, m->id), FNV(h, from), FNV(h, to), FNV(h, max);
		mm = &s->occ[(h >> 24) & (OCC_SLOTS - 1)];
		if (mm->id == m->id && mm->sig == sig && mm->from == from && mm->to == to && mm->max == max) {
			if (mm->n)
				memcpy(out, mm->k, mm->n * sizeof *out);
			return mm->n;
		}
	}
	int n = occ_compute(s, m, from, to, out, max);
	if (mm && n <= OCC_KEEP) {
		long long *k = n ? malloc(n * sizeof *k) : NULL;
		if (!n || k) {
			free(mm->k);
			if (n)
				memcpy(k, out, n * sizeof *k);
			*mm = (struct occ_memo){ m->id, sig, from, to, max, n, k };
		}
	}
	return n;
}

/* the exception of series m at key, among the store's entries */
static struct entry *exception_at(struct store *s, const struct entry *m, long long key)
{
	for (int i = 0; i < s->n; i++) {
		struct entry *x = s->e[i];
		if (x->has_rid && x->rid == key && x->kind == m->kind && !strcmp(x->uid, m->uid))
			return x;
	}
	return NULL;
}

static void field_copy(struct field *d, const struct field *f)
{
	field_free(d);
	for (int i = 0; i < f->ns; i++)
		field_add_stroke(d, f->s[i].k, f->s[i].pt, f->s[i].n);
	for (int i = 0; i < f->nneat; i++)
		field_set_neat(d, f->neat[i].k, f->neat[i].pt, f->neat[i].n);
	field_set_words(d, f->w, f->nw);
	field_set_value(d, f->value, f->state, f->state_len);
	d->neaten = f->neaten, d->autograph = f->autograph;
	d->ktop = f->ktop;
	if (f->nout && (d->out = malloc(f->nout * sizeof *d->out))) {
		memcpy(d->out, f->out, f->nout * sizeof *d->out);
		d->nout = f->nout;
	}
}

static unsigned long long series_sig(const struct entry *m)
{
	unsigned long long h = 1469598103934665603ULL;
#define MIX(v) (h = (h ^ (unsigned long long)(v)) * 1099511628211ULL)
	MIX(m->f.gen);
	for (int i = 0; i < EF_N - 1; i++)
		MIX(m->xf[i].gen);
	MIX(m->u0), MIX(m->u1), MIX(m->per.start), MIX(m->per.kind), MIX(m->end), MIX(m->allday), MIX(m->remind);
	MIX(m->zk), MIX(m->nexd), MIX(m->nrdt);
	for (const char *p = m->rule; p && *p; p++)
		MIX(*p);
	for (const char *p = m->tzid; *p; p++)
		MIX(*p);
#undef MIX
	return h;
}

/* what a person changes in a field: its text and its strokes (not its words' layout, which
 * the views make for an occurrence too) */
static unsigned long long text_hash(const struct field *f)
{
	unsigned long long h = 1469598103934665603ULL;
	for (const char *c = f->value; c && *c; c++)
		h = (h ^ (unsigned char)*c) * 1099511628211ULL;
	for (int i = 0; i < f->ns; i++)
		h = (h ^ f->s[i].k ^ ((unsigned long long)f->s[i].n << 32)) * 1099511628211ULL;
	return h ^ (unsigned long long)f->ns;
}

static void ph_snapshot(struct entry *p)
{
	p->pval[0] = text_hash(&p->f);
	for (int i = 0; i < EF_N - 1; i++)
		p->pval[i + 1] = text_hash(&p->xf[i]);
	p->pdone = p->done;
	p->premind = p->remind;
	p->lday = p->per.start, p->lstart = p->start, p->lend = p->end, p->lset = true;
}

/* phantom p as series m's occurrence at key */
static void ph_fill(struct store *s, struct entry *p, const struct entry *m, long long key)
{
	uint32_t id = p->id;
	entry_fields_free(p);
	*p = *m;
	entry_fields_given(p); /* nothing of m's is p's */
	p->id = id;
	p->series = m->id;
	p->has_rid = true;
	p->rid = key;
	p->done = false;
	field_copy(&p->f, &m->f);
	for (int i = 0; i < EF_N - 1; i++)
		field_copy(&p->xf[i], &m->xf[i]);
	if (by_day(m)) {
		p->per.start = (int)fdiv_ll(key, 86400);
	} else {
		p->u0 = key, p->u1 = key + x_dur(m);
		p->lset = false;
		ev_local(s, p);
	}
	if (m->kind != E_EVENT)
		p->per = period_of(m->per.kind, (int)fdiv_ll(key, 86400));
	p->psig = series_sig(m);
	ph_snapshot(p);
}

static bool ph_dirty(const struct entry *p)
{
	if (p->done != p->pdone || p->remind != p->premind || text_hash(&p->f) != p->pval[0])
		return true;
	for (int i = 0; i < EF_N - 1; i++)
		if (text_hash(&p->xf[i]) != p->pval[i + 1])
			return true;
	return p->per.start != p->lday || p->start != p->lstart || p->end != p->lend;
}

/* the phantom hash: open addressing over (series id, key); rebuilt after any removal */
static unsigned phx_hash(uint32_t series, long long key)
{
	unsigned long long h = (unsigned long long)key * 0x9E3779B97F4A7C15ULL ^ (unsigned long long)series * 0xC2B2AE3D27D4EB4FULL;
	return (unsigned)(h >> 29);
}

static void phx_put(struct entry **t, int cap, struct entry *p)
{
	unsigned i = phx_hash(p->series, p->rid) & (cap - 1);
	while (t[i])
		i = (i + 1) & (cap - 1);
	t[i] = p;
}

static bool phx_build(struct store *s)
{
	int cap = 64;
	while (cap < 2 * (s->nph + 1))
		cap *= 2;
	struct entry **t = calloc(cap, sizeof *t);
	if (!t)
		return false;
	for (int i = 0; i < s->nph; i++)
		phx_put(t, cap, s->ph[i]);
	free(s->phx);
	s->phx = t, s->cphx = cap, s->phx_ok = true;
	return true;
}

static struct entry *ph_find(struct store *s, uint32_t series, long long key)
{
	if (pl_caches_off || (!s->phx_ok && !phx_build(s))) { /* (no memory: the walk) */
		for (int i = 0; i < s->nph; i++)
			if (s->ph[i]->series == series && s->ph[i]->rid == key)
				return s->ph[i];
		return NULL;
	}
	for (unsigned i = phx_hash(series, key) & (s->cphx - 1); s->phx[i]; i = (i + 1) & (s->cphx - 1))
		if (s->phx[i]->series == series && s->phx[i]->rid == key)
			return s->phx[i];
	return NULL;
}

static struct entry *ph_get(struct store *s, const struct entry *m, long long key)
{
	struct entry *p = ph_find(s, m->id, key);
	if (p) {
		if (!ph_dirty(p) && p->psig != series_sig(m))
			ph_fill(s, p, m, key); /* the series changed: shown as it is now */
		return p;
	}
	if (s->nph == s->cph) {
		int c = s->cph ? s->cph * 2 : 32;
		struct entry **l = realloc(s->ph, c * sizeof *l);
		if (!l)
			return NULL;
		s->ph = l, s->cph = c;
	}
	p = calloc(1, sizeof *p);
	if (!p)
		return NULL;
	p->id = s->next_id++;
	ph_fill(s, p, m, key);
	s->ph[s->nph++] = p;
	if (s->phx_ok) {
		if (2 * (s->nph + 1) > s->cphx)
			s->phx_ok = false; /* grown: rebuilt on the next find */
		else
			phx_put(s->phx, s->cphx, p);
	}
	return p;
}

static void ph_remove(struct store *s, int i)
{
	entry_fields_free(s->ph[i]);
	free(s->ph[i]);
	memmove(&s->ph[i], &s->ph[i + 1], (s->nph - i - 1) * sizeof *s->ph);
	s->nph--;
	s->phx_ok = false;
}

/* the phantoms of series id the views haven't changed (all of them: every) go */
static void ph_drop(struct store *s, uint32_t id, bool every)
{
	for (int i = 0; i < s->nph; i++)
		if (s->ph[i]->series == id && (every || !ph_dirty(s->ph[i])))
			ph_remove(s, i--);
}

static struct keep *keep_dup(const struct keep *k);

/* phantom i kept as an exception of its series (This event): a stored entry with the same id */
static struct entry *ph_promote(struct store *s, int i)
{
	struct entry *p = s->ph[i], *m = store_get(s, p->series);
	if (s->n == s->cap) {
		int c = s->cap ? s->cap * 2 : 64;
		struct entry **e = realloc(s->e, c * sizeof *e);
		if (!e)
			return NULL;
		s->e = e, s->cap = c;
	}
	memmove(&s->ph[i], &s->ph[i + 1], (s->nph - i - 1) * sizeof *s->ph);
	s->nph--;
	s->phx_ok = false;
	p->series = 0;
	p->repeat = REP_NEVER;
	/* what the planner doesn't model of the series is the exception's too (its attendees,
	 * its other apps' properties), its repeat and dates not */
	if (m && m->keep)
		p->keep = keep_dup(m->keep);
	s->e[s->n++] = p;
	return p;
}

static int ph_index(struct store *s, uint32_t id)
{
	for (int i = 0; i < s->nph; i++)
		if (s->ph[i]->id == id)
			return i;
	return -1;
}

/* the phantoms the views changed, kept as exceptions */
static void ph_keep_changed(struct store *s)
{
	for (int i = 0; i < s->nph; i++)
		if (ph_dirty(s->ph[i]) && store_get(s, s->ph[i]->series))
			ph_promote(s, i--);
}

/* x's series, or x itself */
static struct entry *store_series_root(struct store *s, struct entry *x)
{
	struct entry *m = store_series_of(s, x, NULL);
	return m ? m : x;
}

struct entry *store_series_of(struct store *s, const struct entry *x, bool *first)
{
	struct entry *m = NULL;
	if (x && x->series)
		m = store_get(s, x->series);
	else if (x && x->has_rid)
		for (int i = 0; i < s->n && !m; i++)
			if (is_series(s->e[i]) && s->e[i]->kind == x->kind && !strcmp(s->e[i]->uid, x->uid))
				m = s->e[i];
	if (first)
		*first = m && x->rid == x_start(m);
	return m;
}

static void add_key(long long **l, int *n, long long k)
{
	for (int i = 0; i < *n; i++)
		if ((*l)[i] == k)
			return;
	long long *p = realloc(*l, (*n + 1) * sizeof *p);
	if (p)
		*l = p, p[(*n)++] = k;
}

/* keys of l at or after from: moved to l2 (shifted by sh in the series' clock time) or gone */
static void keys_split(struct store *s, const struct entry *m, long long **l, int *n, long long from, long long **l2, int *n2,
		       long long sh)
{
	int k = 0;
	for (int i = 0; i < *n; i++) {
		if ((*l)[i] < from)
			(*l)[k++] = (*l)[i];
		else if (l2)
			add_key(l2, n2, wall_key(s, m, key_wall(s, m, (*l)[i]) + sh));
	}
	*n = k;
}

static void keys_shift(struct store *s, const struct entry *m, long long *l, int n, long long sh)
{
	for (int i = 0; i < n; i++)
		l[i] = wall_key(s, m, key_wall(s, m, l[i]) + sh);
}

/* a rule's UNTIL moved with its series (sh seconds in its clock, dd days): its last
 * occurrence stays in */
static void rule_until(struct store *s, const struct entry *m, char **rule, long long sh, int dd)
{
	(void)s, (void)m;
	struct rrule r;
	if (!*rule || !sh || !rrule_parse(*rule, &r) || r.until_kind < 0)
		return;
	char v[24];
	if (r.until_kind == 0) {
		int y, mo, d;
		day_to_ymd((int)fdiv_ll(r.until, 86400) + dd, &y, &mo, &d);
		snprintf(v, sizeof v, "%04d%02d%02d", y, mo, d);
	} else {
		fmt_wall(v, sizeof v, r.until + sh);
		if (r.until_kind == 2)
			strncat(v, "Z", sizeof v - strlen(v) - 1);
	}
	char *nr = rrule_with(*rule, "UNTIL", v);
	if (nr)
		free(*rule), *rule = nr;
}

/* a rule's weekdays turned by dd days (a series moved to another day keeps its pattern) */
static void rule_turn(char **rule, int dd)
{
	dd = ((dd % 7) + 7) % 7;
	const char *b = *rule ? strstr(*rule, "BYDAY=") : NULL;
	if (!dd || !b)
		return;
	static const char *W[] = { "MO", "TU", "WE", "TH", "FR", "SA", "SU" };
	char v[256] = "";
	for (const char *q = b + 6; *q && *q != ';';) {
		size_t n = strcspn(q, ",;");
		char one[16];
		snprintf(one, sizeof one, "%.*s", (int)n, q);
		size_t l = strlen(one);
		for (int i = 0; l >= 2 && i < 7; i++)
			if (!strcmp(one + l - 2, W[i])) {
				strcpy(one + l - 2, W[(i + dd) % 7]);
				break;
			}
		snprintf(v + strlen(v), sizeof v - strlen(v), "%s%s", *v ? "," : "", one);
		q += n + (q[n] == ',');
	}
	char *r = rrule_with(*rule, "BYDAY", v);
	if (r) {
		free(*rule);
		*rule = r;
	}
}

/* a key as an iCalendar value of series m: a date, a UTC time, or a clock time */
static void fmt_key(struct store *s, const struct entry *m, long long key, char *o, size_t n)
{
	if (by_day(m))
		fmt_date(o, n, (int)fdiv_ll(key, 86400));
	else if (m->zk == Z_UTC || key_zone(s, m)) {
		fmt_wall(o, n, key);
		strncat(o, "Z", n - strlen(o) - 1);
	} else
		fmt_wall(o, n, key);
}

/* series m ends before key: its COUNT the occurrences before it, else an UNTIL just before */
static void series_end_before(struct store *s, struct entry *m, long long key)
{
	struct rrule r;
	if (!m->rule || !rrule_parse(m->rule, &r))
		return;
	char v[40], *nr;
	if (r.count) {
		/* the removed ones count too (RFC 5545): the rule's own walk */
		static long long tmp[4096];
		struct entry mm = *m;
		mm.nexd = 0, mm.nrdt = 0;
		int k = store_occurrences(s, &mm, LLONG_MIN / 4, key - 1, tmp, 4096);
		snprintf(v, sizeof v, "%d", k > 0 ? k : 1);
		nr = rrule_with(m->rule, "COUNT", v);
	} else {
		if (m->kind != E_EVENT && m->tdk[0] > 0) { /* a to-do with a timed DTSTART: a time too */
			fmt_wall(v, sizeof v, (fdiv_ll(key, 86400) - todo_delta(m)) * 86400 - 1);
			if (m->tdk[0] == 2 || m->tdz[0][0])
				strncat(v, "Z", sizeof v - strlen(v) - 1);
		} else
			fmt_key(s, m, by_day(m) ? key - 86400 - todo_delta(m) * 86400LL : key - 1, v, sizeof v);
		char *t = rrule_with(m->rule, "COUNT", NULL);
		nr = rrule_with(t, "UNTIL", v);
		free(t);
	}
	if (nr) {
		free(m->rule);
		m->rule = nr;
	}
}

static void del_key(struct store *s, const struct entry *x)
{
	struct pl_del *d = realloc(s->deleted, (s->ndel + 1) * sizeof *d);
	if (!d)
		return;
	s->deleted = d;
	snprintf(d[s->ndel].uid, PL_UID, "%s", x->uid);
	d[s->ndel].has_rid = x->has_rid;
	d[s->ndel++].rid = x->rid;
}

static void entry_remove(struct store *s, struct entry *x)
{
	for (int i = 0; i < s->n; i++)
		if (s->e[i] == x) {
			del_key(s, x);
			uidx_dirty(s);
			entry_fields_free(x);
			free(x);
			memmove(&s->e[i], &s->e[i + 1], (s->n - i - 1) * sizeof *s->e);
			s->n--;
			return;
		}
}

static const char *fval(const struct field *f)
{
	return f->value ? f->value : "";
}

/* the fields of x the views changed (a phantom: since it was made; an exception: unlike its
 * series) */
static void fields_changed(const struct entry *x, const struct entry *m, bool *ch)
{
	for (int i = 0; i < EF_N; i++) {
		const struct field *a = i ? &x->xf[i - 1] : &x->f, *b = i ? &m->xf[i - 1] : &m->f;
		if (x->series || x->bset) /* a phantom, an exception: from what it was */
			ch[i] = text_hash(a) != x->pval[i];
		else
			ch[i] = strcmp(fval(a), fval(b)) || a->ns != b->ns;
		if (x->kind != E_EVENT && i)
			ch[i] = false;
	}
}

/* a new series' uid, as store_add makes them */
static void new_uid(struct entry *x)
{
	static unsigned salt;
	snprintf(x->uid, sizeof x->uid, "%llx-%x-%x@planner.glassine", (long long)time(NULL), (unsigned)getpid() & 0xffff,
		 ++salt * 2654435761u ^ x->id);
}

uint32_t store_scope_change(struct store *s, uint32_t id, int scope)
{
	struct entry *x = store_get(s, id);
	if (store_read_only(s, x))
		return id;
	bool first = false;
	struct entry *m = store_series_of(s, x, &first);
	if (!m)
		return id;
	int pi = ph_index(s, id);
	bool dirty = pi >= 0 && ph_dirty(x); /* before ev_sync takes its new times as its own */
	ev_sync(s, x);
	if (scope == SCOPE_THIS) {
		if (dirty)
			x = ph_promote(s, pi);
		if (x && x->has_rid)
			base_snapshot(x); /* answered: a later change is measured from here */
		return id;
	}
	if (scope == SCOPE_FOLLOWING && first)
		scope = SCOPE_ALL;
	/* the change: its shift in the series' clock time, its new length, its fields */
	/* (an exception: from where it was before this change, not from its series) */
	long long base = x->bset ? x->bu0 : x->rid, bdur = x->bset ? x->bu1 - x->bu0 : x_dur(m);
	long long sh = key_wall(s, m, x_start(x)) - key_wall(s, m, base);
	long long ndur = x_dur(x), odur = x_dur(m);
	int dd = (int)(fdiv_ll(key_wall(s, m, x->rid) + sh, 86400) - fdiv_ll(key_wall(s, m, x->rid), 86400));
	bool ch[EF_N], timed = sh || ndur != bdur;
	fields_changed(x, m, ch);
	char *old[EF_N];
	for (int i = 0; i < EF_N; i++) {
		struct field *f = entry_sub(m, i);
		old[i] = f && f->value ? strdup(f->value) : NULL;
	}
	struct entry *t = m; /* the series that takes the change */
	long long from = LLONG_MIN;
	if (scope == SCOPE_FOLLOWING) {
		/* the series ends before x; a new one starts with it */
		t = store_put(s);
		if (!t)
			goto out;
		uint32_t nid = t->id;
		*t = *m;
		entry_fields_given(t);
		t->id = nid;
		new_uid(t);
		uidx_dirty(s);
		t->item[0] = 0; /* a calendar object of its own */
		t->rule = m->rule ? strdup(m->rule) : NULL;
		rule_until(s, t, &t->rule, sh, dd);
		t->keep = m->keep ? keep_dup(m->keep) : NULL;
		for (int i = 0; i < EF_N; i++)
			if (entry_sub(t, i))
				field_copy(entry_sub(t, i), i ? &x->xf[i - 1] : &x->f);
		struct rrule r;
		if (t->rule && rrule_parse(t->rule, &r) && r.count) {
			struct entry mm = *m;
			mm.nexd = 0, mm.nrdt = 0;
			static long long tmp[4096];
			int before = store_occurrences(s, &mm, LLONG_MIN / 4, x->rid - 1, tmp, 4096);
			char v[16];
			snprintf(v, sizeof v, "%d", r.count - before > 0 ? r.count - before : 1);
			char *nr = rrule_with(t->rule, "COUNT", v);
			if (nr)
				free(t->rule), t->rule = nr;
		}
		from = x->rid;
		series_end_before(s, m, from);
		keys_split(s, m, &m->exd, &m->nexd, from, &t->exd, &t->nexd, sh);
		keys_split(s, m, &m->rdt, &m->nrdt, from, &t->rdt, &t->nrdt, sh);
		/* t starts where x now is */
		if (t->allday)
			t->per.start = x->per.start, t->end = x->end;
		else {
			t->u0 = x->u0, t->u1 = x->u1;
			t->lset = false;
			ev_local(s, t);
		}
		rule_turn(&t->rule, dd);
	} else {
		for (int i = 0; i < EF_N; i++)
			if (ch[i] && entry_sub(m, i))
				field_copy(entry_sub(m, i), i ? &x->xf[i - 1] : &x->f);
		if (timed) {
			if (m->allday) {
				m->per.start += (int)fdiv_ll(sh, 86400);
				m->end = (int)(ndur / 86400);
			} else {
				m->u0 = wall_key(s, m, key_wall(s, m, m->u0) + sh);
				m->u1 = m->u0 + ndur;
				m->lset = false;
				ev_local(s, m);
			}
			keys_shift(s, m, m->exd, m->nexd, sh);
			keys_shift(s, m, m->rdt, m->nrdt, sh);
			rule_turn(&m->rule, dd);
			rule_until(s, m, &m->rule, sh, dd);
		}
	}
	/* its exceptions (from x on, for This and following): moved with it, each keeping what it
	 * changed on its own */
	for (int i = 0; i < s->n; i++) {
		struct entry *e = s->e[i];
		if (e == x || e == t || !e->has_rid || e->kind != m->kind || strcmp(e->uid, m->uid) || e->rid < from)
			continue;
		bool own_time = x_start(e) != e->rid || x_dur(e) != odur;
		long long nrid = wall_key(s, m, key_wall(s, m, e->rid) + sh);
		if (scope == SCOPE_FOLLOWING) { /* the old series' copy of it stays gone */
			del_key(s, e);
			snprintf(e->uid, sizeof e->uid, "%s", t->uid);
			e->item[0] = 0; /* in the new series' object */
			uidx_dirty(s);
		}
		if (timed && !own_time) {
			if (e->allday)
				e->per.start = (int)fdiv_ll(nrid, 86400), e->end = (int)(ndur / 86400);
			else {
				e->u0 = nrid, e->u1 = nrid + ndur;
				e->lset = false;
				ev_local(s, e);
			}
		}
		e->rid = nrid;
		e->ridk = 0; /* its key is the one now */
		for (int k = 0; k < EF_N; k++) {
			struct field *f = entry_sub(e, k);
			if (ch[k] && f && !strcmp(fval(f), old[k] ? old[k] : ""))
				field_copy(f, k ? &x->xf[k - 1] : &x->f);
		}
	}
	/* x itself is the series now: a phantom goes, an exception too unless it keeps changes
	 * of its own from before (its own time, its own place) */
	bool own = false;
	if (pi < 0 && x->has_rid && t == m) {
		long long nrid = wall_key(s, m, key_wall(s, m, x->rid) + sh);
		own = x_start(x) != nrid || x_dur(x) != ndur;
		for (int k = 0; k < EF_N && !own; k++) {
			struct field *a = entry_sub(x, k), *b = entry_sub(m, k);
			own = a && b && (strcmp(fval(a), fval(b)) || a->ns != b->ns);
		}
		if (own) {
			x->rid = nrid, x->ridk = 0;
			base_snapshot(x);
		}
	}
	if (pi >= 0)
		ph_remove(s, pi);
	else if (!own)
		entry_remove(s, x);
	ph_drop(s, m->id, true);
out:
	for (int i = 0; i < EF_N; i++)
		free(old[i]);
	return t ? t->id : 0;
}

bool store_scope_revert(struct store *s, uint32_t id)
{
	struct entry *x = store_get(s, id);
	struct entry *m = x && x->has_rid ? store_series_of(s, x, NULL) : NULL;
	if (!m || ph_index(s, id) >= 0)
		return false;
	ev_sync(s, x);
	if (x_start(x) != x->rid || x_dur(x) != x_dur(m) || x->done || exc_own(s, x))
		return false;
	for (int k = 0; k < EF_N; k++) { /* its ink too: only the words were compared */
		struct field *a = entry_sub(x, k), *b = entry_sub(m, k);
		if (a && b && a->ns != b->ns)
			return false;
	}
	entry_remove(s, x);
	ph_drop(s, m->id, true);
	return true;
}

bool store_scope_delete(struct store *s, uint32_t id, int scope)
{
	struct entry *x = store_get(s, id);
	if (store_read_only(s, x))
		return false;
	bool first = false;
	struct entry *m = store_series_of(s, x, &first);
	if (!m) {
		if (is_series(x)) { /* the series itself: all of it */
			for (int i = 0; i < s->n; i++)
				if (s->e[i] != x && s->e[i]->has_rid && !strcmp(s->e[i]->uid, x->uid))
					entry_remove(s, s->e[i--]);
			ph_drop(s, x->id, true);
		}
		if (x)
			entry_remove(s, x);
		return x != NULL;
	}
	if (scope == SCOPE_FOLLOWING && first)
		scope = SCOPE_ALL;
	int pi = ph_index(s, id);
	if (scope == SCOPE_ALL)
		return store_scope_delete(s, m->id, SCOPE_ALL);
	long long rid = x->rid;
	if (scope == SCOPE_THIS)
		add_key(&m->exd, &m->nexd, rid);
	else {
		series_end_before(s, m, rid);
		keys_split(s, m, &m->exd, &m->nexd, rid, NULL, NULL, 0);
		keys_split(s, m, &m->rdt, &m->nrdt, rid, NULL, NULL, 0);
		for (int i = 0; i < s->n; i++)
			if (s->e[i] != x && s->e[i]->has_rid && s->e[i]->rid >= rid && !strcmp(s->e[i]->uid, m->uid))
				entry_remove(s, s->e[i--]);
	}
	if (pi >= 0)
		ph_remove(s, pi);
	else
		entry_remove(s, x);
	ph_drop(s, m->id, scope != SCOPE_THIS);
	return true;
}

/* the page's Repeat (001 FR-018) for an entry that isn't an occurrence: a choice other than
 * the rule's frequency replaces the rule; the rule's own words otherwise stay */
static void rule_sync(struct entry *x)
{
	if (x->has_rid || x->series || x->kind != E_EVENT)
		return;
	struct rrule r;
	int rep = REP_NEVER;
	if (x->rule && rrule_parse(x->rule, &r))
		rep = r.freq == RR_DAILY ? REP_DAILY : r.freq == RR_WEEKLY ? REP_WEEKLY : r.freq == RR_MONTHLY ? REP_MONTHLY
		    : r.freq == RR_YEARLY ? REP_YEARLY : REP_NEVER;
	else if (x->rule)
		return; /* a rule this doesn't read: kept as it is */
	if (x->repeat == rep || x->repeat < 0 || x->repeat >= REP_N)
		return;
	free(x->rule);
	x->rule = NULL;
	if (x->repeat > REP_NEVER) {
		char v[32];
		snprintf(v, sizeof v, "FREQ=%s", REP_FREQ[x->repeat]);
		x->rule = strdup(v);
	}
}

/* a to-do series' DUE after its DTSTART, days: its occurrences are walked from DTSTART (RFC
 * 5545) and keyed on their due days */
static int todo_delta(const struct entry *m)
{
	if (m->kind == E_EVENT || m->tdk[0] < 0 || m->tdk[1] < 0)
		return 0;
	return (int)(fdiv_ll(m->tdw[1], 86400) - fdiv_ll(m->tdw[0], 86400));
}

/* a date value (EXDATE, RDATE, RECURRENCE-ID: kind k, wall w, TZID tz) as a key of series m */
static long long value_key(struct store *s, const struct entry *m, int k, long long w, const char *tz)
{
	bool day = by_day(m), mom = !day && ev_moment(s, m);
	const struct tz *yz = !day && m->zk == Z_TZ ? store_zone(s, m->tzid) : NULL;
	if (day)
		return (fdiv_ll(w, 86400) + todo_delta(m)) * 86400;
	if (k == 0) { /* a date of a timed series: its occurrence that day */
		long long t = (yz ? tz_to_wall(yz, m->u0) : m->u0) - fdiv_ll(yz ? tz_to_wall(yz, m->u0) : m->u0, 86400) * 86400;
		return yz ? tz_to_utc(yz, w + t) : w + t;
	}
	const struct tz *vz = k == 1 && tz && tz[0] ? store_zone(s, tz) : k == 1 ? yz : NULL;
	long long u = k == 2 ? w : vz ? tz_to_utc(vz, w) : w;
	bool umom = k == 2 || vz;
	return mom ? u : umom ? tz_to_wall(s->devz, u) : u;
}

/* exception x as it is now: what a change the views make to it is measured from */
static void base_snapshot(struct entry *x)
{
	x->bset = true;
	x->bu0 = x_start(x), x->bu1 = x->bu0 + x_dur(x);
	x->pval[0] = text_hash(&x->f);
	for (int i = 0; i < EF_N - 1; i++)
		x->pval[i + 1] = text_hash(&x->xf[i]);
}

/* exception x's RECURRENCE-ID as a key of its series, when the store has it: the series'
 * kind of value decides (an all-day exception of a timed series and the like) */
static void rid_resolve(struct store *s, struct entry *x)
{
	if (!x->has_rid || !x->ridk)
		return;
	for (int i = 0; i < s->n; i++) {
		struct entry *m = s->e[i];
		if (m != x && is_series(m) && m->kind == x->kind && !strcmp(m->uid, x->uid)) {
			x->rid = value_key(s, m, x->ridk - 1, x->ridw, x->ridtz);
			return;
		}
	}
}

/* where a content line's value starts: the first ':' outside quotes; NULL none */
static char *value_at(char *l)
{
	bool q = false;
	for (; *l; l++)
		if (*l == '"')
			q = !q;
		else if (*l == ':' && !q)
			return l;
	return NULL;
}

static void up_case(char *t)
{
	for (; *t; t++)
		if (*t >= 'a' && *t <= 'z')
			*t -= 'a' - 'A';
}

bool store_parse_ics(struct store *s, const char *text)
{
	/* unfold */
	struct buf u = { 0 };
	for (const char *p = text; *p; p++) {
		if (*p == '\r')
			continue;
		if (*p == '\n' && (p[1] == ' ' || p[1] == '\t')) {
			p++;
			continue;
		}
		bput(&u, p, 1);
	}
	if (!u.p)
		return true;
	struct entry *x = NULL;
	char rel[PL_UID] = "";
	char *nsum = NULL, *nsum_raw = NULL;
	struct buf att = { 0 }; /* an event's participants' names, for With (spec 002 FR-011) */ /* a journal entry's SUMMARY, until its end says whether it is the text */
	struct mark { struct entry *e; char uid[PL_UID]; } *marks = NULL;
	int nm = 0;
	/* an entry's times as the file has them, resolved in their zones once the whole file
	 * (its VTIMEZONEs, which may come after) is read */
	struct pv {
		char what; /* E an EXDATE, R an RDATE, I the RECURRENCE-ID */
		int8_t k;
		long long w;
		char tz[128];
	};
	struct pend {
		struct pv *pv;
		int npv;
		struct entry *x;
		long long sw, ew, dw, dur;
		int sk, ek, dk; /* tz_parse_value's kinds; -1: none */
		bool hasdur, durdays;
		char stz[128], etz[128], dtz[128];
	} *pd = NULL, P0;
	int npd = 0;
	memset(&P0, 0, sizeof P0);
	bool alarm = false; /* inside an event's VALARM */
	int adepth = 0;	    /* in a component inside it (a VLOCATION) */
	bool planner = false; /* the entry has the planner's data (else it came from elsewhere) */
	int depth = 0;        /* inside a component of the entry the planner doesn't model */
	char *zone = NULL;    /* a VTIMEZONE's lines, while it is read */
	for (char *l = strtok(u.p, "\n"); l; l = strtok(NULL, "\n")) {
		char *c = value_at(l);
		if (!c)
			continue;
		/* the line as it came, for what the planner keeps of it */
		char *raw = (x || zone || !strncasecmp(l, "BEGIN:VTIMEZONE", 15)) ? strdup(l) : NULL;
		*c = 0;
		char *name = l, *val = c + 1, *semi = strchr(name, ';');
		if (semi)
			*semi = 0;
		const char *params = semi ? semi + 1 : "";
		up_case(name); /* names in any case (RFC 5545 2) */
		if (!strcmp(name, "BEGIN") || !strcmp(name, "END"))
			up_case(val);
		if (!x && (zone || (!strcmp(name, "BEGIN") && !strcmp(val, "VTIMEZONE")))) {
			/* a time zone of the file: kept whole, for the entries that name it */
			if (raw)
				lines_add(&zone, raw);
			if (!strcmp(name, "END") && !strcmp(val, "VTIMEZONE")) {
				if (zone)
					zone_add(s, zone);
				free(zone);
				zone = NULL;
			}
			free(raw);
			continue;
		}
		if (!x && !strcmp(name, "BEGIN") && (!strcmp(val, "VEVENT") || !strcmp(val, "VTODO") || !strcmp(val, "VJOURNAL"))) {
			free(raw);
			x = store_put(s);
			if (!x)
				break;
			x->kind = !strcmp(val, "VEVENT") ? E_EVENT : !strcmp(val, "VTODO") ? E_TODO : E_NOTE;
			x->per.kind = P_DAY;
			x->remind = -1;
			x->keep = calloc(1, sizeof *x->keep);
			rel[0] = 0;
			free(att.p), att = (struct buf){ 0 };
			free(nsum), free(nsum_raw);
			nsum = nsum_raw = NULL;
			free(P0.pv); /* only an entry left unfinished still holds one */
			memset(&P0, 0, sizeof P0); /* an entry without a date has none (not the one before's) */
			P0.sk = P0.ek = P0.dk = -1;
			alarm = false;
			planner = false;
			depth = 0;
			continue;
		}
		if (!x) {
			free(raw);
			continue;
		}
		struct keep *K = x->keep;
		/* where the line is kept: with the lines the planner doesn't model (the default), with
		 * a group it does, or nowhere (what the planner writes from its own data) */
		char **to = K ? &K->lines : NULL;
		if (depth) { /* a component inside the entry the planner doesn't know: kept whole */
			if (!strcmp(name, "BEGIN"))
				depth++;
			else if (!strcmp(name, "END"))
				depth--;
			goto keep;
		}
		if (!alarm && !strcmp(name, "BEGIN") && strcmp(val, "VALARM")) {
			depth = 1;
			goto keep;
		}
		if (!alarm && !strcmp(name, "BEGIN") && !strcmp(val, "VALARM")) {
			alarm = true;
			adepth = 0;
			to = K ? &K->g[K_ALARM] : NULL;
			goto keep;
		}
		if (alarm) { /* its reminder: minutes before the start */
			to = K ? &K->g[K_ALARM] : NULL;
			if (!strcmp(name, "BEGIN"))
				adepth++;
			else if (!strcmp(name, "END") && adepth)
				adepth--;
			else if (!strcmp(name, "END"))
				alarm = false;
			else if (!strcmp(name, "TRIGGER") && !adepth) {
				const char *t = val;
				bool before = *t == '-';
				t += *t == '-' || *t == '+';
				int m = 0, nn = 0;
				if (*t == 'P') {
					t++;
					while (*t) {
						if (*t == 'T') {
							t++;
							continue;
						}
						if (*t < '0' || *t > '9')
							break;
						nn = atoi(t);
						while (*t >= '0' && *t <= '9')
							t++;
						m += *t == 'W' ? nn * 10080 : *t == 'D' ? nn * 1440 : *t == 'H' ? nn * 60 : *t == 'M' ? nn : 0;
						if (*t)
							t++;
					}
					if (x->remind < 0) /* the first one; more are kept and named under Also */
						x->remind = before || !m ? m : 0;
				}
			}
			goto keep;
		}
		if (!strcmp(name, "END")) {
			free(raw);
			x->outside = x->outside || !planner;
			for (int f = 0; f < EF_N; f++) {
				struct field *ff = entry_sub(x, f);
				if (!ff)
					continue;
				if (ff->ns && ff->hassum && ff->sum != value_sum(ff->value)) {
					/* its text changed by another app (001 FR-025a): shown typed, its ink gone */
					for (int i = 0; i < ff->ns; i++)
						free(ff->s[i].pt);
					free(ff->s), ff->s = NULL, ff->ns = 0;
					for (int i = 0; i < ff->nneat; i++)
						free(ff->neat[i].pt);
					free(ff->neat), ff->neat = NULL, ff->nneat = 0;
					field_set_words(ff, NULL, 0);
					free(ff->state), ff->state = NULL, ff->state_len = 0;
					field_mark_outside(ff);
				} else if (!planner && !ff->ns) /* an outside entry: its text came from elsewhere (FR-010) */
					field_mark_outside(ff);
				else { /* marks that don't fit the value are none */
					size_t vl = ff->value ? strlen(ff->value) : 0;
					int k = 0;
					for (int i = 0; i < ff->nout; i++)
						if (ff->out[i].len && ff->out[i].start + ff->out[i].len <= vl)
							ff->out[k++] = ff->out[i];
					ff->nout = k;
				}
			}
			/* the fields' texts as their lines gave them, checked against their ink (above); then
			 * what other apps give instead of them, for a field with neither */
			if (x->kind == E_EVENT && att.p && !x->xf[EF_WITH - 1].value && !x->xf[EF_WITH - 1].ns) {
				/* its participants, typed in With; written back only when the person changes them
				 * (the ATTENDEE lines stay as they came) */
				bput(&att, "", 1);
				x->xf[EF_WITH - 1].value = strdup(att.p);
				field_mark_outside(&x->xf[EF_WITH - 1]);
				if (K) {
					free(K->g[K_TEXT + EF_WITH]);
					K->g[K_TEXT + EF_WITH] = strdup("");
				}
			}
			free(att.p), att = (struct buf){ 0 };
			if (nsum_raw) { /* a journal entry's SUMMARY: its text when it has no DESCRIPTION */
				if (NOTELIKE(x) && !x->f.value && !x->f.ns && nsum) {
					x->f.value = nsum, nsum = NULL;
					x->sumtext = true;
					if (!planner)
						field_mark_outside(&x->f);
					if (K)
						lines_add(&K->g[K_TEXT + EF_TITLE], nsum_raw);
				} else if (K)
					lines_add(&K->lines, nsum_raw);
				free(nsum), free(nsum_raw);
				nsum = nsum_raw = NULL;
			}
			struct pend *np = realloc(pd, (npd + 1) * sizeof *np);
			if (np) {
				pd = np;
				P0.x = x;
				pd[npd++] = P0;
			} else
				free(P0.pv);
			P0.pv = NULL, P0.npv = 0;
			if (x->kind == E_MARK && rel[0])
				snprintf(x->rel, sizeof x->rel, "%s", rel);
			if (x->kind == E_MARK && rel[0]) {
				struct mark *m = realloc(marks, (nm + 1) * sizeof *m);
				if (m) {
					marks = m;
					marks[nm].e = x;
					snprintf(marks[nm].uid, sizeof marks[nm].uid, "%s", rel);
					nm++;
				}
			}

			if (K) { /* what the planner read from the lines it keeps */
				K->done = x->done, K->repeat = x->repeat, K->remind = x->remind;
				for (int f = 0; f < EF_N; f++) {
					struct field *ff = entry_sub(x, f);
					K->val[f] = ff && ff->value ? strdup(ff->value) : NULL;
				}
			}
			x = NULL;
			continue;
		}
		if (!strcmp(name, "ATTENDEE") && x->kind == E_EVENT) {
			char cn[128] = "";
			if (!param_get(params, "CN", cn, sizeof cn) || !*cn) {
				const char *a = !strncasecmp(val, "mailto:", 7) ? val + 7 : val;
				snprintf(cn, sizeof cn, "%.*s", (int)strcspn(a, "@"), a);
			}
			if (*cn) {
				if (att.p)
					bput(&att, " · ", strlen(" · "));
				bput(&att, cn, strlen(cn));
			}
		}
		if (!strcmp(name, "UID")) {
			snprintf(x->uid, sizeof x->uid, "%s", val);
			to = NULL;
		} else if (!strcmp(name, "X-GLASSINE-KIND")) {
			for (int k = 0; k < E_NKINDS; k++)
				if (!strcmp(val, KIND[k]))
					x->kind = k;
			planner = true;
			to = NULL;
		} else if (!strcmp(name, "X-GLASSINE-ORIGIN")) {
			x->outside = !strcmp(val, "elsewhere");
			to = NULL;
		} else if (!strcmp(name, "X-GLASSINE-CREATED")) {
			x->age = atoll(val);
			to = NULL;
		} else if (!strcmp(name, "DTSTAMP") && strlen(val) < sizeof x->stamp) {
			snprintf(x->stamp, sizeof x->stamp, "%s", val);
			to = NULL;
		} else if (!strcmp(name, "DTSTART") || !strcmp(name, "DTEND") || !strcmp(name, "DURATION") || !strcmp(name, "DUE")) {
			char vt[16] = "";
			param_get(params, "VALUE", vt, sizeof vt);
			if (!strcmp(name, "DTSTART")) {
				P0.sk = tz_parse_value(val, &P0.sw);
				if (P0.sk > 0 && !strcasecmp(vt, "DATE"))
					P0.sk = 0;
				if (!param_get(params, "TZID", P0.stz, sizeof P0.stz))
					P0.stz[0] = 0;
			} else if (!strcmp(name, "DTEND")) {
				P0.ek = tz_parse_value(val, &P0.ew);
				if (!param_get(params, "TZID", P0.etz, sizeof P0.etz))
					P0.etz[0] = 0;
			} else if (!strcmp(name, "DUE")) {
				P0.dk = tz_parse_value(val, &P0.dw);
				if (!param_get(params, "TZID", P0.dtz, sizeof P0.dtz))
					P0.dtz[0] = 0;
			} else
				P0.hasdur = parse_dur(val, &P0.dur, &P0.durdays);
			to = K ? &K->g[K_DT] : NULL;
		} else if (!strcmp(name, "X-GLASSINE-PERIOD")) {
			int k = pkind_parse(val);
			if (k >= 0)
				x->per.kind = k;
			to = NULL;
		} else if (!strcmp(name, "STATUS")) {
			x->done = !strcmp(val, "COMPLETED");
			to = K ? &K->g[K_STATUS] : NULL;
		} else if (!strcmp(name, "X-GLASSINE-RANK")) {
			x->rank = atoi(val);
			to = NULL;
		} else if (!strcmp(name, "X-GLASSINE-SLOT")) {
			char *t = unesc_text(val);
			snprintf(x->slot, sizeof x->slot, "%s", t ? t : "");
			free(t);
			to = NULL;
		} else if (!strcmp(name, "X-GLASSINE-HABIT"))
			to = NULL; /* a mark's habit: its RELATED-TO names it */
		else if (!strcmp(name, "RELATED-TO") && x->kind == E_JOURNAL && planner && !x->ev[0]) {
			snprintf(x->ev, sizeof x->ev, "%s", val); /* an event note's event (spec 003 FR-022) */
			to = NULL;
		} else if (!strcmp(name, "X-GLASSINE-OCC") && x->kind == E_JOURNAL) {
			x->ev_occ = true, x->ev_key = atoll(val);
			to = NULL;
		} else if (!strcmp(name, "X-GLASSINE-HEADING") && x->kind == E_JOURNAL) {
			char *t = unesc_text(val);
			snprintf(x->head, sizeof x->head, "%s", t ? t : "");
			free(t);
			to = NULL;
		} else if (!strcmp(name, "CREATED") && NOTELIKE(x)) {
			long long w;
			if (tz_parse_value(val, &w) >= 1 && !x->age)
				x->age = w; /* an outside entry's creation time orders it among the day's */
			if (x->kind == E_JOURNAL)
				to = NULL;
		} else if (!strcmp(name, "RELATED-TO")) {
			snprintf(rel, sizeof rel, "%s", val);
			to = K ? &K->g[K_REL] : NULL;
		} else if (!strcmp(name, "SUMMARY") || !strcmp(name, "DESCRIPTION") || !strcmp(name, "LOCATION") ||
			   !strcmp(name, "X-GLASSINE-WITH")) {
			/* an event's DESCRIPTION is its page's notes; a note's is its text, the others'
			 * SUMMARY (as the planner writes them); the rest is kept as it came */
			int sub = EF_TITLE;
			if (x->kind == E_EVENT)
				sub = !strcmp(name, "SUMMARY") ? EF_TITLE : !strcmp(name, "LOCATION") ? EF_WHERE
				      : !strcmp(name, "DESCRIPTION")                            ? EF_NOTES
										: EF_WITH;
			else if (NOTELIKE(x) && !strcmp(name, "SUMMARY")) {
				free(nsum), free(nsum_raw);
				nsum = unesc_text(val), nsum_raw = strdup(raw);
				free(raw);
				continue;
			} else if (strcmp(name, NOTELIKE(x) ? "DESCRIPTION" : "SUMMARY"))
				sub = -1;
			struct field *f = entry_sub(x, sub);
			if (f) {
				free(f->value);
				f->value = unesc_text(val);
				if (K) {
					free(K->g[K_TEXT + sub]);
					K->g[K_TEXT + sub] = NULL;
					to = &K->g[K_TEXT + sub];
				}
			}
		} else if (!strcmp(name, "RRULE")) {
			const char *fq = strstr(val, "FREQ=");
			for (int r = REP_DAILY; fq && r < REP_N; r++)
				if (!strncmp(fq + 5, REP_FREQ[r], strlen(REP_FREQ[r])))
					x->repeat = r;
			if (!x->rule)
				x->rule = strdup(val);
			to = K ? &K->g[K_RRULE] : NULL;
		} else if (!strcmp(name, "EXDATE") || !strcmp(name, "RDATE") || !strcmp(name, "RECURRENCE-ID")) {
			/* its removed and added dates, an exception's occurrence: resolved with the zones */
			char tz[128] = "", vt[16] = "";
			param_get(params, "TZID", tz, sizeof tz);
			param_get(params, "VALUE", vt, sizeof vt);
			char what = name[0] == 'E' ? 'E' : name[0] == 'R' && name[1] == 'D' ? 'R' : 'I';
			for (const char *q = val; *q;) {
				size_t l = strcspn(q, ",");
				char one[64];
				snprintf(one, sizeof one, "%.*s", (int)(l < 63 ? l : 63), q);
				long long w;
				int k = tz_parse_value(one, &w);
				struct pv *nv = k >= 0 ? realloc(P0.pv, (P0.npv + 1) * sizeof *nv) : NULL;
				if (nv) {
					P0.pv = nv;
					nv[P0.npv].what = what, nv[P0.npv].k = (int8_t)(k > 0 && !strcasecmp(vt, "DATE") ? 0 : k);
					nv[P0.npv].w = w;
					snprintf(nv[P0.npv++].tz, sizeof nv->tz, "%s", tz);
				}
				q += l + (q[l] == ',');
			}
			to = K ? &K->g[what == 'I' ? K_RID : K_EXR] : NULL;
		} else if (!strncmp(name, "X-GLASSINE-", 11)) {
			static const char *PRE[] = { "WHERE-", "NOTES-", "WITH-" };
			const char *rest = name + 11;
			struct field *f = &x->f;
			for (int i = 0; i < EF_N - 1; i++)
				if (!strncmp(rest, PRE[i], strlen(PRE[i]))) {
					f = &x->xf[i];
					rest += strlen(PRE[i]);
				}
			if (field_prop(f, rest, val))
				to = NULL;
		}
	keep:
		if (to && raw)
			lines_add(to, raw);
		free(raw);
	}
	free(zone);
	for (int i = 0; i < npd; i++) {
		struct pend *q = &pd[i];
		struct entry *y = q->x;
		int sday = q->sk >= 0 ? (int)fdiv_ll(q->sw, 86400) : 0;
		if (y->kind == E_EVENT) {
			if (q->sk <= 0) { /* a date, or none: whole days */
				y->allday = true;
				y->per = (struct period){ P_DAY, sday };
				y->start = 0;
				y->end = q->ek >= 0 ? (int)(fdiv_ll(q->ew, 86400) - sday)
					 : q->hasdur ? (int)(q->dur / 86400)
						     : 1;
				if (y->end < 1)
					y->end = 1;
			} else {
				char t2[128];
				uint8_t k2;
				y->u0 = dt_moment(s, q->sk, q->sw, q->stz, &y->zk, y->tzid);
				if (q->ek > 0)
					y->u1 = dt_moment(s, q->ek, q->ew, q->etz[0] ? q->etz : q->stz, &k2, t2);
				else if (q->hasdur && q->durdays && y->zk == Z_TZ) { /* nominal days: the same clock time */
					const struct tz *z = store_zone(s, y->tzid);
					y->u1 = tz_to_utc(z, tz_to_wall(z, y->u0) + q->dur);
				} else if (q->hasdur)
					y->u1 = y->u0 + q->dur;
				else
					y->u1 = y->u0 + 3600; /* no end: shown an hour, its lines as they came */
				if (y->u1 < y->u0)
					y->u1 = y->u0;
				ev_local(s, y);
			}
		} else if (y->kind != E_HABIT) {
			/* a to-do of the day it is due (spec 002 FR-012), as the device's day of that time */
			if (q->dk >= 0 && y->kind == E_TODO) {
				char t2[128];
				uint8_t k2;
				long long u = dt_moment(s, q->dk, q->dw, q->dtz, &k2, t2);
				sday = (int)fdiv_ll(k2 == Z_FLOAT ? u : tz_to_wall(s->devz, u), 86400);
			}
			y->per.start = sday;
		}
		y->tdk[0] = y->tdk[1] = -1;
		if (y->kind == E_TODO) { /* as they came, for a move (entry_ics) */
			y->tdk[0] = (int8_t)q->sk, y->tdw[0] = q->sw;
			y->tdk[1] = (int8_t)q->dk, y->tdw[1] = q->dw;
			snprintf(y->tdz[0], sizeof y->tdz[0], "%s", q->stz);
			snprintf(y->tdz[1], sizeof y->tdz[1], "%s", q->dtz);
		}
		/* its dates and RECURRENCE-ID as keys of its kind (store.h); a RECURRENCE-ID is read
		 * again with its series when that is found (rid_resolve) */
		for (int j = 0; j < q->npv; j++) {
			struct pv *v = &q->pv[j];
			long long key = value_key(s, y, v->k, v->w, v->tz);
			if (v->what == 'I') {
				y->has_rid = true, y->rid = key;
				y->ridk = (int8_t)(v->k + 1), y->ridw = v->w; /* 0: none */
				snprintf(y->ridtz, sizeof y->ridtz, "%s", v->tz);
			} else {
				long long **l = v->what == 'E' ? &y->exd : &y->rdt;
				int *nl = v->what == 'E' ? &y->nexd : &y->nrdt;
				long long *nl2 = realloc(*l, (*nl + 1) * sizeof **l);
				if (nl2)
					*l = nl2, nl2[(*nl)++] = key;
			}
		}
		free(q->pv);
		if (y->has_rid) { /* an exception repeats nothing itself */
			free(y->rule);
			y->rule = NULL;
			y->nrdt = y->nexd = 0;
			y->repeat = REP_NEVER;
		}
		if (y->has_rid)
			base_snapshot(y);
		struct keep *K = y->keep;
		if (K) {
			K->rule = y->rule ? strdup(y->rule) : NULL;
			K->exd = keys_dup(y->exd, y->nexd), K->nexd = y->nexd;
			K->rdt = keys_dup(y->rdt, y->nrdt), K->nrdt = y->nrdt;
			K->rid = y->rid;
			K->per = y->per, K->start = y->start, K->end = y->end, K->allday = y->allday;
			K->u0 = y->u0, K->u1 = y->u1, K->zk = y->zk;
			snprintf(K->tzid, sizeof K->tzid, "%s", y->tzid);
		}
	}
	free(pd);
	free(P0.pv);
	for (int i = 0; i < s->n; i++) /* its RECURRENCE-IDs with their series, in any order */
		rid_resolve(s, s->e[i]);
	for (int i = 0; i < nm; i++)
		for (int j = 0; j < s->n; j++)
			if (s->e[j]->kind == E_HABIT && !strcmp(s->e[j]->uid, marks[i].uid))
				marks[i].e->habit = s->e[j]->id;
	free(marks);
	free(att.p);
	free(nsum), free(nsum_raw);
	free(u.p);
	return true;
}

/* ---- files ---- */

static bool write_atomic(const char *dir, const char *name, const char *data)
{
	char p[4096], t[4200];
	snprintf(p, sizeof p, "%s/%s", dir, name);
	snprintf(t, sizeof t, "%s.new", p);
	int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0)
		return false;
	size_t n = strlen(data), o = 0;
	while (o < n) {
		ssize_t w = write(fd, data + o, n - o);
		if (w < 0) {
			if (errno == EINTR)
				continue;
			close(fd);
			return false;
		}
		o += w;
	}
	bool ok = fsync(fd) == 0;
	close(fd);
	if (!ok || rename(t, p) < 0)
		return false;
	int dfd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dfd >= 0) {
		fsync(dfd);
		close(dfd);
	}
	return true;
}

static char *read_all(const char *dir, const char *name)
{
	char p[4096];
	snprintf(p, sizeof p, "%s/%s", dir, name);
	FILE *f = fopen(p, "re");
	if (!f)
		return NULL;
	struct buf b = { 0 };
	char tmp[8192];
	size_t n;
	while ((n = fread(tmp, 1, sizeof tmp, f)) > 0)
		bput(&b, tmp, n);
	fclose(f);
	if (!b.p)
		bput(&b, "", 0);
	return b.p;
}

static void mkdirs(const char *dir)
{
	char p[4096];
	snprintf(p, sizeof p, "%s", dir);
	for (char *q = p + 1; *q; q++)
		if (*q == '/') {
			*q = 0;
			mkdir(p, 0700);
			*q = '/';
		}
	mkdir(p, 0700);
}

/* an entry by its uid and, for an exception, its RECURRENCE-ID: a series and its exceptions
 * share a uid */
static struct entry *by_key(struct store *s, const char *uid, bool has_rid, long long rid)
{
	struct uxit it;
	ux_begin(&it, s, uid, false);
	for (struct entry *c; (c = ux_next(&it));)
		if (c->has_rid == has_rid && (!has_rid || c->rid == rid))
			return c;
	return NULL;
}

static struct entry *by_uid(struct store *s, const char *uid)
{
	return by_key(s, uid, false, 0);
}

/* x deleted here: itself, or its whole series */
static bool was_deleted(const struct store *s, const struct entry *x)
{
	for (int i = 0; i < s->ndel; i++)
		if (!strcmp(s->deleted[i].uid, x->uid) &&
		    (!s->deleted[i].has_rid || (x->has_rid && s->deleted[i].rid == x->rid)))
			return true;
	return false;
}

/* the entries of o that s doesn't know and didn't delete: moved into s (marks after the
 * habits they name, by uid) */
static void take_foreign(struct store *s, struct store *o)
{
	zones_take(s, o);
	for (int pass = 0; pass < 2; pass++)
		for (int i = 0; i < o->n; i++) {
			struct entry *x = o->e[i];
			if ((x->kind == E_MARK) != (pass == 1) || by_key(s, x->uid, x->has_rid, x->rid) || was_deleted(s, x))
				continue;
			uint32_t habit = 0;
			if (x->kind == E_MARK) {
				struct entry *h = store_get(o, x->habit), *mine = h ? by_uid(s, h->uid) : NULL;
				if (!mine)
					continue; /* its habit was deleted here */
				habit = mine->id;
			}
			struct entry *y = store_put(s);
			if (!y)
				return;
			uint32_t id = y->id;
			*y = *x;
			y->id = id;
			y->habit = habit;
			entry_fields_given(x); /* the fields now belong to y */
		}
}

static void seen_set(struct store *s, const struct stat *st)
{
	s->seen = true;
	s->seen_ino = (long long)st->st_ino;
	s->seen_size = (long long)st->st_size;
	s->seen_mtime = (long long)st->st_mtim.tv_sec * 1000000000LL + st->st_mtim.tv_nsec;
}

static bool seen_same(const struct store *s, const struct stat *st)
{
	return s->seen && s->seen_ino == (long long)st->st_ino && s->seen_size == (long long)st->st_size &&
	       s->seen_mtime == (long long)st->st_mtim.tv_sec * 1000000000LL + st->st_mtim.tv_nsec;
}

static void del_add(struct pl_del **l, int *n, const struct entry *x)
{
	struct pl_del *d = realloc(*l, (*n + 1) * sizeof *d);
	if (!d)
		return;
	*l = d;
	snprintf(d[*n].uid, PL_UID, "%s", x->uid);
	d[*n].has_rid = x->has_rid;
	d[(*n)++].rid = x->rid;
}

static void name_add(char (**l)[64], int *n, const char *name)
{
	char (*r)[64] = realloc(*l, (*n + 1) * sizeof *r);
	if (!r)
		return;
	*l = r;
	snprintf(r[(*n)++], 64, "%s", name);
}

/* the journal over what planner.ics held: each entry as last noted. R_KNOWN: only those there
 * are, remembered (returns whether that was all); R_REST: only those that weren't then */
enum { R_ALL, R_KNOWN, R_REST };
static bool replay(struct store *s, const char *text, int mode)
{
	bool all = true;
	struct store o;
	store_init(&o, NULL);
	o.zones = s->zones ? strdup(s->zones) : NULL; /* the zones its entries name */
	store_parse_ics(&o, text);
	zones_take(s, &o);
	for (int i = 0; i < o.n; i++) {
		/* by uid and RECURRENCE-ID: an exception never takes its series' place (or another's) */
		struct entry *x = o.e[i], *y = by_key(s, x->uid, x->has_rid, x->rid);
		if (x->kind == E_MARK || was_deleted(s, x))
			continue;
		if (mode == R_KNOWN) {
			if (!y || !y->item[0]) {
				all = false;
				continue;
			}
			del_add(&s->early, &s->nearly, x);
		} else if (mode == R_REST) {
			bool was = false;
			for (int j = 0; j < s->nearly && !was; j++)
				was = s->early[j].has_rid == x->has_rid && (!x->has_rid || s->early[j].rid == x->rid) &&
				      !strcmp(s->early[j].uid, x->uid);
			if (was)
				continue;
		}
		if (!y && !(y = store_put(s)))
			break;
		uint32_t id = y->id;
		char cal[PL_HREF], item[PL_HREF];
		memcpy(cal, y->cal, sizeof cal), memcpy(item, y->item, sizeof item);
		ph_drop(s, id, false); /* its occurrences as they are now */
		entry_fields_free(y);
		*y = *x;
		y->id = id;
		y->habit = 0;
		if (!y->cal[0]) /* the journal doesn't say where it is kept */
			memcpy(y->cal, cal, sizeof cal);
		memcpy(y->item, item, sizeof item);
		entry_fields_given(x); /* the fields now belong to y */
	}
	store_free(&o);
	return all;
}

static int jid_of(struct store *s)
{
	if (!s->jid)
		s->jid = (int)getpid();
	return s->jid;
}

static bool has_name(char (*l)[64], int n, const char *name)
{
	for (int i = 0; i < n; i++)
		if (!strcmp(l[i], name))
			return true;
	return false;
}

struct journal {
	char name[64];
	long long mtime;
};

static int by_mtime(const void *a, const void *b)
{
	long long x = ((const struct journal *)a)->mtime, y = ((const struct journal *)b)->mtime;
	return x < y ? -1 : x > y;
}

/* the journals in the data directory, oldest first */
static int journals(struct store *s, struct journal **out)
{
	struct journal *l = NULL;
	int n = 0;
	DIR *d = opendir(s->dir);
	for (struct dirent *e; d && (e = readdir(d));) {
		const char *jp = s->pim ? "pim.journal." : "planner.journal.";
		if (strncmp(e->d_name, jp, strlen(jp)) || strlen(e->d_name) >= 64)
			continue;
		char p[4096];
		struct stat st;
		snprintf(p, sizeof p, "%s/%s", s->dir, e->d_name);
		if (stat(p, &st) < 0)
			continue;
		struct journal *m = realloc(l, (n + 1) * sizeof *l);
		if (!m)
			break;
		l = m;
		snprintf(l[n].name, 64, "%s", e->d_name);
		l[n++].mtime = (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
	}
	if (d)
		closedir(d);
	if (n > 1)
		qsort(l, n, sizeof *l, by_mtime);
	*out = l;
	return n;
}

static bool pim_save(struct store *s);
static struct pl_orig *orig_find(const struct store *s, const char *uid, const char *item);
static bool orig_keep(struct store *s, struct pl_orig *o);

bool store_save(struct store *s)
{
	if (!s->dir)
		return true;
	mkdirs(s->dir);
	if (s->pim)
		return pim_save(s);
	/* one writer at a time: read, merge and write under the lock */
	char p[4096];
	snprintf(p, sizeof p, "%s/.lock", s->dir);
	int lk = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	if (lk >= 0)
		while (flock(lk, LOCK_EX) < 0 && errno == EINTR)
			;
	snprintf(p, sizeof p, "%s/planner.ics", s->dir);
	struct stat st;
	if (stat(p, &st) == 0 && !seen_same(s, &st)) {
		char *t = read_all(s->dir, "planner.ics");
		if (t) {
			struct store o;
			store_init(&o, NULL);
			store_parse_ics(&o, t);
			take_foreign(s, &o);
			store_free(&o);
			free(t);
		}
	}
	/* the other instances' journals: a running one's entries this one doesn't know; an
	 * ended one's whole, unless replayed at load already */
	char (*drop)[64] = NULL;
	int ndrop = 0;
	struct journal *jl = NULL;
	int nj = journals(s, &jl);
	for (int i = 0; i < nj; i++) {
		int pid = atoi(strrchr(jl[i].name, '.') + 1);
		if (pid == jid_of(s))
			continue;
		bool alive = pid > 0 && (kill(pid, 0) == 0 || errno == EPERM);
		bool seen = has_name(s->replayed, s->nrep, jl[i].name);
		if (!alive && !seen) {
			char *j = read_all(s->dir, jl[i].name);
			if (j)
				replay(s, j, R_ALL);
			free(j);
		} else if (alive) {
			char *j = read_all(s->dir, jl[i].name);
			if (j) {
				struct store o;
				store_init(&o, NULL);
				o.zones = s->zones ? strdup(s->zones) : NULL;
				store_parse_ics(&o, j);
				take_foreign(s, &o);
				store_free(&o);
			}
			free(j);
		}
		if (!alive) {
			char (*d)[64] = realloc(drop, (ndrop + 1) * sizeof *drop);
			if (d) {
				drop = d;
				snprintf(drop[ndrop++], 64, "%s", jl[i].name);
			}
		}
	}
	free(jl);
	char *t = store_ics(s);
	bool ok = t && write_atomic(s->dir, "planner.ics", t);
	free(t);
	if (ok && stat(p, &st) == 0)
		seen_set(s, &st);
	if (ok) { /* planner.ics holds them now */
		snprintf(p, sizeof p, "%s/%s.%d", s->dir, s->pim ? "pim.journal" : "planner.journal", jid_of(s));
		unlink(p);
		for (int i = 0; i < ndrop; i++) {
			snprintf(p, sizeof p, "%s/%s", s->dir, drop[i]);
			unlink(p);
		}
		free(s->replayed);
		s->replayed = NULL;
		s->nrep = 0;
	}
	free(drop);
	if (lk >= 0)
		close(lk);
	return ok;
}

bool store_note(struct store *s, uint32_t id)
{
	struct entry *x = store_get(s, id);
	int pi = x && x->series ? ph_index(s, id) : -1;
	if (pi >= 0) { /* an occurrence the views changed: kept as its exception (This event) */
		if (!ph_dirty(x))
			return true;
		x = ph_promote(s, pi);
	}
	if (!s->dir || !x)
		return true;
	if (x->kind == E_MARK)
		return store_save(s);
	if (x->kind == E_EVENT)
		jr_follow(s, x, true); /* its notes follow its title (spec 003 FR-018) */
	mkdirs(s->dir);
	if (s->pim && x->uid[0]) /* what the change is made to, before the change is noted */
		orig_keep(s, orig_find(s, x->uid, x->item));
	struct buf b = { 0 };
	ev_sync(s, x);
	rule_sync(x);
	zones_needed(s, x);
	entry_ics(s, &b, x);
	char p[4096];
	snprintf(p, sizeof p, "%s/.lock", s->dir);
	int lk = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	if (lk >= 0)
		while (flock(lk, LOCK_EX) < 0 && errno == EINTR)
			;
	snprintf(p, sizeof p, "%s/%s.%d", s->dir, s->pim ? "pim.journal" : "planner.journal", jid_of(s));
	int fd = open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
	bool ok = fd >= 0;
	for (size_t o = 0; ok && o < b.n;) {
		ssize_t w = write(fd, b.p + o, b.n - o);
		if (w < 0 && errno == EINTR)
			continue;
		ok = w > 0;
		o += w > 0 ? (size_t)w : 0;
	}
	if (fd >= 0) {
		ok = fdatasync(fd) == 0 && ok;
		close(fd);
	}
	if (lk >= 0)
		close(lk);
	free(b.p);
	return ok;
}

bool store_save_choices(struct store *s)
{
	if (!s->dir)
		return true;
	mkdirs(s->dir);
	struct buf b = { 0 };
	static const char hd[] = "# the template each period uses: KIND FIRST-DAY LAST-DAY|onwards TEMPLATE; default KIND TEMPLATE\n";
	bput(&b, hd, sizeof hd - 1);
	char l[200];
	for (int k = 0; k < 3; k++)
		if (s->def[k][0]) {
			snprintf(l, sizeof l, "default %s %s\n", pkind_name(k), s->def[k]);
			bput(&b, l, strlen(l));
		}
	for (int i = 0; i < s->nc; i++) {
		char a[16], z[16];
		fmt_date(a, sizeof a, s->c[i].from.start);
		if (s->c[i].to >= 0)
			fmt_date(z, sizeof z, s->c[i].to);
		else
			snprintf(z, sizeof z, "onwards");
		snprintf(l, sizeof l, "choose %s %s %s %s\n", pkind_name(s->c[i].from.kind), a, z, s->c[i].tmpl);
		bput(&b, l, strlen(l));
	}
	bool ok = write_atomic(s->dir, "templates.conf", b.p);
	free(b.p);
	return ok;
}

bool store_save_settings(struct store *s)
{
	if (!s->dir)
		return true;
	mkdirs(s->dir);
	struct buf b = { 0 };
	char l[PL_HREF + 16];
	snprintf(l, sizeof l, "# the planner's settings\nneaten %d\nstrength %.2f\nautograph %d\nmin_lane %d\n%s", s->neaten,
		 s->strength, s->autograph, s->min_lane,
		 s->outside_hand == OUT_HAND	  ? "outside hand\n"
		 : s->outside_hand == OUT_PATRICK ? "outside patrick-hand\n"
		 : s->outside_hand == OUT_ITIM	  ? "outside itim\n"
						  : "");
	bput(&b, l, strlen(l));
	for (int i = 0; i < s->nhide; i++) { /* spec 002 FR-004: a calendar hidden here */
		snprintf(l, sizeof l, "hide %s\n", s->hide[i]);
		bput(&b, l, strlen(l));
	}
	if (s->jcal[0]) {
		snprintf(l, sizeof l, "journal %s\n", s->jcal);
		bput(&b, l, strlen(l));
	}
	if (s->jr_blank)
		bput(&b, "journal_paper blank\n", 20);
	if (s->jr_sync || s->jr_index || s->jr_reply) {
		snprintf(l, sizeof l, "journal_sync %d\njournal_index %d\njournal_reply %d\n", s->jr_sync, s->jr_index, s->jr_reply);
		bput(&b, l, strlen(l));
	}
	bool ok = write_atomic(s->dir, "settings.conf", b.p);
	free(b.p);
	return ok;
}

/* the journal and the texts beside it an earlier run under this pid left (a restart): an ended
 * instance's (pid 0), apart from what this run notes */
static void own_aside(struct store *s)
{
	char a[4400], b[4400], own[64];
	snprintf(own, sizeof own, "pim.journal.%d", jid_of(s));
	snprintf(a, sizeof a, "%s/%s", s->dir, own);
	snprintf(b, sizeof b, "%s/pim.journal.0", s->dir);
	if (access(a, F_OK) == 0 && access(b, F_OK) == 0) {
		struct buf j = { 0 };
		char *t = read_all(s->dir, "pim.journal.0"), *u = read_all(s->dir, own);
		if (t && u) {
			bput(&j, t, strlen(t));
			bput(&j, u, strlen(u));
			if (write_atomic(s->dir, "pim.journal.0", j.p))
				unlink(a);
		}
		free(t), free(u), free(j.p);
	} else
		rename(a, b);
	char pre[40];
	snprintf(pre, sizeof pre, "pim.orig.%d.", jid_of(s));
	DIR *d = opendir(s->dir);
	for (struct dirent *e; d && (e = readdir(d));) {
		if (strncmp(e->d_name, pre, strlen(pre)))
			continue;
		snprintf(a, sizeof a, "%s/%s", s->dir, e->d_name);
		snprintf(b, sizeof b, "%s/pim.orig.0.%s", s->dir, e->d_name + strlen(pre));
		if (access(b, F_OK) == 0)
			unlink(a); /* the first text its change was made to */
		else
			rename(a, b);
	}
	if (d)
		closedir(d);
}

bool store_load(struct store *s)
{
	if (!s->dir)
		return true;
	char p[4096];
	struct stat st;
	snprintf(p, sizeof p, "%s/planner.ics", s->dir);
	bool have = !s->pim && stat(p, &st) == 0;
	char *t = s->pim ? NULL : read_all(s->dir, "planner.ics");
	if (t) {
		store_parse_ics(s, t);
		free(t);
		if (have)
			seen_set(s, &st);
	}
	if (s->pim)
		own_aside(s);
	struct journal *jl = NULL;
	int nj = s->pim ? 0 : journals(s, &jl); /* the person's store's: after its first reading */
	for (int i = 0; i < nj; i++) {
		t = read_all(s->dir, jl[i].name);
		if (t)
			replay(s, t, R_ALL);
		free(t);
		char (*r)[64] = realloc(s->replayed, (s->nrep + 1) * sizeof *r);
		if (r) {
			s->replayed = r;
			snprintf(s->replayed[s->nrep++], 64, "%s", jl[i].name);
		}
	}
	free(jl);
	t = read_all(s->dir, "settings.conf");
	if (t) {
		for (char *l = strtok(t, "\n"); l; l = strtok(NULL, "\n")) {
			int v;
			float f;
			if (sscanf(l, "neaten %d", &v) == 1)
				s->neaten = v != 0;
			else if (sscanf(l, "autograph %d", &v) == 1)
				s->autograph = v != 0;
			else if (sscanf(l, "strength %f", &f) == 1 && f >= 0 && f <= 1)
				s->strength = f;
			else if (sscanf(l, "min_lane %d", &v) == 1 && v >= 80 && v <= 800)
				s->min_lane = v; /* the agenda's smallest lane, logical px */
			else if (!strcmp(l, "outside hand"))
				s->outside_hand = OUT_HAND; /* spec 002 FR-016 (else Typed) */
			else if (!strcmp(l, "outside patrick-hand"))
				s->outside_hand = OUT_PATRICK;
			else if (!strcmp(l, "outside itim"))
				s->outside_hand = OUT_ITIM;
			else if (!strncmp(l, "hide ", 5) && l[5])
				store_cal_show(s, l + 5, false);
			else if (!strcmp(l, "journal_paper blank"))
				s->jr_blank = true;
			else if (sscanf(l, "journal_sync %d", &v) == 1 && v >= 0 && v <= 2)
				s->jr_sync = v;
			else if (sscanf(l, "journal_index %d", &v) == 1 && v >= 0 && v <= 3)
				s->jr_index = v;
			else if (sscanf(l, "journal_reply %d", &v) == 1 && v >= 0 && v <= 4)
				s->jr_reply = v;
			else if (!strncmp(l, "journal ", 8) && l[8])
				snprintf(s->jcal, sizeof s->jcal, "%s", l + 8); /* spec 003 FR-024 */
		}
		free(t);
	}
	t = read_all(s->dir, "templates.conf");
	if (t) {
		for (char *l = strtok(t, "\n"); l; l = strtok(NULL, "\n")) {
			char k[16], a[16], z[16], name[40];
			int kind;
			if (sscanf(l, "default %15s %39s", k, name) == 2 && (kind = pkind_parse(k)) >= 0)
				snprintf(s->def[kind], sizeof s->def[kind], "%s", name);
			else if (sscanf(l, "choose %15s %15s %15s %39s", k, a, z, name) == 4 && (kind = pkind_parse(k)) >= 0) {
				int d0, d1, m;
				if (parse_dt(a, &d0, &m) < 0)
					continue;
				int to = strcmp(z, "onwards") ? (parse_dt(z, &d1, &m) < 0 ? d0 : d1) : -1;
				store_choose(s, (struct period){ kind, d0 }, to, name);
			}
		}
		free(t);
	}
	return true;
}

/* ---- search ---- */

static bool contains_ci(const char *h, const char *n, size_t len)
{
	for (; *h; h++) {
		size_t i = 0;
		while (i < len && h[i] && tolower((unsigned char)h[i]) == tolower((unsigned char)n[i]))
			i++;
		if (i == len)
			return true;
	}
	return false;
}

/* exception m has text of its own (not its series'): search lists it as itself */
static bool exc_own(struct store *s, struct entry *m)
{
	struct entry *sr = store_series_of(s, m, NULL);
	bool same = sr != NULL;
	for (int j = 0; same && j < EF_N; j++) {
		struct field *a = entry_sub(m, j), *b = entry_sub(sr, j);
		same = !a || !b || same_str(a->value, b->value);
	}
	return !same;
}

/* what search lists for entry m, a hit: a series once, as its next occurrence from today, else its last
 * (spec 002 FR-037); an exception on its own only when its text differs from its series'. NULL: none */
static struct entry *search_pick(struct store *s, struct entry *m)
{
	if (is_series(m)) {
		/* (an occurrence whose exception has text of its own is listed as that
		 * exception, below: the series by another one) */
		static long long k[4096];
		long long today = day_today() * 86400LL;
		if (!by_day(m) && ev_moment(s, m))
			today = tz_to_utc(s->devz, today);
		struct entry *o = NULL;
		int nk = store_occurrences(s, m, today, LLONG_MAX / 4, k, 64);
		for (int j = 0; j < nk && !o; j++) {
			struct entry *e = exception_at(s, m, k[j]);
			o = !e ? ph_get(s, m, k[j]) : exc_own(s, e) ? NULL : e;
		}
		if (!o) {
			nk = store_occurrences(s, m, LLONG_MIN / 4, today - 1, k, 4096);
			for (int j = nk - 1; j >= 0 && !o; j--) {
				struct entry *e = exception_at(s, m, k[j]);
				o = !e ? ph_get(s, m, k[j]) : exc_own(s, e) ? NULL : e;
			}
		}
		return o;
	}
	if (m->has_rid && !exc_own(s, m))
		return NULL;
	return m;
}

/* the text search looks in: an entry's reading, or an event's title, where, notes and with together
 * (freed by the caller when *own is set) */
static const char *search_text(const struct entry *x, char **own)
{
	const char *v = x->f.value;
	*own = NULL;
	if (x->kind == E_EVENT && (x->xf[0].value || x->xf[1].value || x->xf[2].value)) {
		size_t len = 4;
		for (int j = 0; j < EF_N; j++) {
			const struct field *f = j ? &x->xf[j - 1] : &x->f;
			len += f->value ? strlen(f->value) + 1 : 0;
		}
		if ((*own = calloc(1, len))) {
			for (int j = 0; j < EF_N; j++) {
				const struct field *f = j ? &x->xf[j - 1] : &x->f;
				if (f->value)
					strcat(strcat(*own, f->value), " ");
			}
			v = *own;
		}
	}
	return v;
}

int store_search(struct store *s, const char *q, struct entry **out, int max)
{
	int n = 0;
	for (int i = s->n - 1; i >= 0 && n < max; i--) {
		const struct entry *x = s->e[i];
		if (!store_shown(s, x))
			continue;
		/* an event's page counts too: its words found in its title, where, notes or with */
		char *all_;
		const char *v = search_text(x, &all_);
		if (!v || !*q) {
			free(all_);
			continue;
		}
		bool all = true;
		const char *w = q;
		while (*w) {
			while (*w == ' ')
				w++;
			size_t len = strcspn(w, " ");
			if (len && !contains_ci(v, w, len)) {
				all = false;
				break;
			}
			w += len;
		}
		free(all_);
		if (!all)
			continue;
		struct entry *o = search_pick(s, s->e[i]);
		if (o)
			out[n++] = o;
	}
	return n;
}

/* ---- search by any word (the keyword fallback of Ask, spec 003 FR-048) ---- */

/* the words a long question is searched by: its distinct words of three letters or more that are not among
 * the most common ones (a question is full of them: they would match every entry). Letters: ASCII
 * letters and digits and every byte of a UTF-8 sequence */
static const char *const COMMON[] = {
	"the", "and", "for", "are", "was", "were", "has", "had", "have", "that", "this", "with", "from", "what", "when",
	"where", "which", "who", "whom", "why", "how", "did", "does", "not", "but", "you", "your", "its", "can", "could", "would",
	"should", "will", "about", "last", "been", "there", "their", "them", "then", "than", "into", "out", "any", "all", "some",
	"der", "die", "das", "den", "dem", "des", "ein", "eine", "einen", "einem", "einer", "und", "oder", "aber", "ist", "sind",
	"war", "waren", "hat", "hatte", "habe", "haben", "nicht", "mit", "von", "vom", "zum", "zur", "fuer", "für", "auf", "aus",
	"bei", "nach", "wann", "wie", "was", "wer", "wo", "warum", "wurde", "wurden", "mir", "mich", "ich", "wir", "sie", "auch",
	"noch", "nur", "dass", "letzte", "letzten", "letztes", "zuletzt",
};

static bool common_word(const char *w, size_t len)
{
	for (size_t i = 0; i < sizeof COMMON / sizeof *COMMON; i++)
		if (strlen(COMMON[i]) == len && !strncasecmp(COMMON[i], w, len))
			return true;
	return false;
}

#define ANY_WORDS 32
static int any_words(const char *q, const char *w[ANY_WORDS], size_t len[ANY_WORDS])
{
	int n = 0;
	while (*q && n < ANY_WORDS) {
		while (*q && !(isalnum((unsigned char)*q) || (unsigned char)*q >= 0x80))
			q++;
		const char *b = q;
		int chars = 0;
		while (*q && (isalnum((unsigned char)*q) || (unsigned char)*q >= 0x80)) {
			if (((unsigned char)*q & 0xC0) != 0x80)
				chars++;
			q++;
		}
		size_t l = (size_t)(q - b);
		if (chars < 3 || common_word(b, l))
			continue;
		bool seen = false;
		for (int i = 0; i < n && !seen; i++)
			seen = len[i] == l && !strncasecmp(w[i], b, l);
		if (!seen)
			w[n] = b, len[n++] = l;
	}
	return n;
}

int store_search_any(struct store *s, const char *q, struct entry **out, int max)
{
	const char *w[ANY_WORDS];
	size_t wl[ANY_WORDS];
	int nw = any_words(q, w, wl), n = 0;
	if (!nw || max <= 0)
		return 0;
	/* the matches in order of listing (the newest first), each with the number of words it has; the
	 * best first, the newest first among equals: an insertion into out, kept sorted */
	int *score = calloc(max, sizeof *score);
	if (!score)
		return 0;
	for (int i = s->n - 1; i >= 0; i--) {
		const struct entry *x = s->e[i];
		if (!store_shown(s, x))
			continue;
		char *own;
		const char *v = search_text(x, &own);
		int sc = 0;
		for (int j = 0; v && j < nw; j++)
			sc += contains_ci(v, w[j], wl[j]);
		free(own);
		if (!sc || (n == max && sc <= score[n - 1]))
			continue;
		struct entry *o = search_pick(s, s->e[i]);
		if (!o)
			continue;
		int at = n < max ? n++ : n - 1; /* a full list drops its last */
		while (at > 0 && score[at - 1] < sc)
			out[at] = out[at - 1], score[at] = score[at - 1], at--;
		out[at] = o, score[at] = sc;
	}
	free(score);
	return n;
}

/* ---- the person's store (pim client) ---- */

/* the habit a mark names, found by uid */
static void mark_link(struct store *s, struct entry *m)
{
	if (m->kind != E_MARK || m->habit || !m->rel[0])
		return;
	struct uxit it;
	ux_begin(&it, s, m->rel, false);
	for (struct entry *h; (h = ux_next(&it));)
		if (h->kind == E_HABIT) {
			m->habit = h->id;
			return;
		}
}

static void marks_link(struct store *s)
{
	for (int i = 0; i < s->n; i++) {
		struct entry *m = s->e[i];
		if (m->kind != E_MARK || m->habit || !m->rel[0])
			continue;
		for (int j = 0; j < s->n; j++)
			if (s->e[j]->kind == E_HABIT && !strcmp(s->e[j]->uid, m->rel)) {
				m->habit = s->e[j]->id;
				break;
			}
	}
}

/* one component's lines with its entry's tag after its BEGIN */
static void tag_put(struct buf *b, const char *t, uint32_t id)
{
	const char *e = t ? strchr(t, '\n') : NULL;
	if (!e)
		return;
	char v[16];
	snprintf(v, sizeof v, "%u", id);
	bput(b, t, (size_t)(e + 1 - t));
	line(b, ICS_TAG, v);
	bput(b, e + 1, strlen(e + 1));
}

/* tags: each component names its entry (ICS_TAG), so a rendering is matched with a later one */
static char *item_render(struct store *s, const char *uid, const char *item, bool tags)
{
	ph_keep_changed(s);
	struct buf body = { 0 };
	bput(&body, "", 0);
	bool any = false;
	for (int pass = 0; pass < 2; pass++) { /* the series first, then its exceptions */
		struct uxit it;
		ux_begin(&it, s, uid, false);
		for (struct entry *x; (x = ux_next(&it));) {
			if (strcmp(x->item, item) || x->has_rid != (pass == 1))
				continue;
			any = true;
			ev_sync(s, x);
			rule_sync(x);
			zones_needed(s, x);
			if (x->kind != E_MARK) {
				struct buf t = { 0 };
				entry_ics(s, tags ? &t : &body, x);
				if (tags)
					tag_put(&body, t.p, x->id);
				free(t.p);
				continue;
			}
			struct entry y = *x;
			struct entry *h = store_get(s, x->habit);
			y.habit = 0;
			struct buf t = { 0 };
			entry_ics(s, &t, &y);
			const char *hu = h ? h->uid : x->rel; /* its habit not read (yet): as it came */
			char *end = hu && *hu && t.p ? strstr(t.p, "END:VJOURNAL") : NULL;
			struct buf m = { 0 };
			if (end) { /* the mark names its habit by uid */
				bput(&m, t.p, end - t.p);
				line(&m, "RELATED-TO", hu);
				bput(&m, end, strlen(end));
			} else if (t.p)
				bput(&m, t.p, t.n);
			if (tags)
				tag_put(&body, m.p, x->id);
			else if (m.p)
				bput(&body, m.p, m.n);
			free(m.p), free(t.p);
		}
	}
	if (!any) {
		free(body.p);
		return NULL;
	}
	struct buf b = { 0 };
	line(&b, "BEGIN", "VCALENDAR");
	line(&b, "VERSION", "2.0");
	line(&b, "PRODID", "-//GlassineOS//Planner//EN");
	/* the zones its lines name, each once */
	char seen[16][128];
	int ns = 0;
	for (const char *p = body.p; (p = strstr(p, "TZID=")); p += 5) {
		const char *v = p + 5;
		bool q = *v == '"';
		v += q;
		size_t l = strcspn(v, q ? "\"" : ":;");
		char id[128];
		snprintf(id, sizeof id, "%.*s", (int)(l < 127 ? l : 127), v);
		bool dup = false;
		for (int i = 0; i < ns && !dup; i++)
			dup = !strcmp(seen[i], id);
		if (dup || ns == 16)
			continue;
		snprintf(seen[ns++], sizeof seen[0], "%s", id);
		char *z = zone_block(s->zones, id);
		lines_out(&b, z);
		free(z);
	}
	bput(&b, body.p, body.n);
	free(body.p);
	line(&b, "END", "VCALENDAR");
	return b.p;
}

char *store_item_ics(struct store *s, const char *uid, const char *item)
{
	return item_render(s, uid, item, false);
}

/* ---- the objects' own texts (ics.h) ---- */

static bool orig_is(const struct pl_orig *o, const char *uid, const char *item)
{
	return !strcmp(o->item, item) && (item[0] || !strcmp(o->uid, uid));
}

static struct pl_orig *orig_find(const struct store *s_, const char *uid, const char *item)
{
	struct store *s = (struct store *)s_; /* (the index is a cache) */
	struct uidx *u = uidx_get(s);
	if (!u) {
	walk:
		for (int i = 0; i < s->norig; i++)
			if (orig_is(&s->orig[i], uid, item))
				return &s->orig[i];
		return NULL;
	}
	if (u->odirty) {
		free(u->orig.t);
		u->orig = (struct hidx){ 0 };
		u->obuilt = 0, u->odirty = false;
	}
	for (; u->obuilt < s->norig; u->obuilt++) {
		const struct pl_orig *o = &s->orig[u->obuilt];
		if (!hidx_add(&u->orig, str_hash(o->item[0] ? o->item : o->uid), (void *)(uintptr_t)(u->obuilt + 1))) {
			u->bad = true;
			goto walk; /* (the next call builds the index again) */
		}
	}
	unsigned h = str_hash(item[0] ? item : uid);
	struct hidx *ix = &u->orig;
	for (unsigned j = ix->cap ? h & (ix->cap - 1) : 0; ix->cap && ix->t[j].e; j = (j + 1) & (ix->cap - 1))
		if (ix->t[j].h == h) {
			struct pl_orig *o = &s->orig[(uintptr_t)ix->t[j].e - 1];
			if (orig_is(o, uid, item))
				return o;
		}
	return NULL;
}

static struct pl_orig *orig_put(struct store *s, const char *uid, const char *item)
{
	struct pl_orig *o = orig_find(s, uid, item);
	if (!o) {
		struct pl_orig *n = realloc(s->orig, (s->norig + 1) * sizeof *n);
		if (!n)
			return NULL;
		s->orig = n;
		o = &n[s->norig++];
		memset(o, 0, sizeof *o);
		snprintf(o->item, sizeof o->item, "%s", item);
	}
	snprintf(o->uid, sizeof o->uid, "%s", uid);
	return o;
}

static void orig_drop(struct store *s, struct pl_orig *o)
{
	if (!o)
		return;
	free(o->text), free(o->base), free(o->next);
	*o = s->orig[--s->norig];
	uidx_dirty_orig(s);
}

static void str_set(char **p, const char *v)
{
	char *c = v ? strdup(v) : NULL;
	free(*p);
	*p = c;
}

const char *store_orig(const struct store *s, const char *item)
{
	const struct pl_orig *o = item[0] ? orig_find(s, "", item) : NULL;
	return o ? o->text : NULL;
}

void store_orig_drop(struct store *s, const char *item)
{
	if (item[0])
		orig_drop(s, orig_find(s, "", item));
}

void store_orig_text(struct store *s, const char *item, const char *text)
{
	struct pl_orig *o = orig_find(s, "", item);
	if (o && o->text && text && strcasestr(text, "END:VCALENDAR"))
		str_set(&o->text, text);
}

void store_orig_move(struct store *s, const char *uid, const char *from, const char *to)
{
	struct pl_orig *o = orig_find(s, uid ? uid : "", from);
	if (!o || !strcmp(from, to))
		return;
	char u[PL_UID];
	snprintf(u, sizeof u, "%s", o->uid);
	struct pl_orig m = *o;
	*o = s->orig[--s->norig];
	uidx_dirty_orig(s);
	orig_drop(s, orig_find(s, u, to)); /* (one left from before) */
	struct pl_orig *n = orig_put(s, u, to);
	if (!n) {
		free(m.text), free(m.base), free(m.next);
		return;
	}
	n->text = m.text, n->base = m.base, n->next = m.next;
}

char *store_item_body(struct store *s, const char *uid, const char *item, bool sending)
{
	char *r = item_render(s, uid, item, true);
	if (!r)
		return NULL;
	struct pl_orig *o = orig_find(s, uid, item);
	char *t;
	if (o && o->text) {
		char at[24];
		time_t now = time(NULL);
		struct tm tm;
		gmtime_r(&now, &tm);
		strftime(at, sizeof at, "%Y%m%dT%H%M%SZ", &tm);
		t = ics_patch(o->text, o->base, r, at);
	} else {
		o = sending ? orig_put(s, uid, item) : NULL;
		t = item_render(s, uid, item, false);
	}
	if (sending && o && t) {
		free(o->next);
		o->next = r;
	} else
		free(r);
	return t;
}

void store_item_sent(struct store *s, const char *item, const char *text)
{
	struct pl_orig *o = orig_find(s, "", item);
	if (!o || !o->next)
		return;
	if (text) {
		str_set(&o->text, text);
		free(o->base);
		o->base = o->next, o->next = NULL;
	} else { /* not known what was sent: changes go on into what is known */
		free(o->next);
		o->next = NULL;
		if (!o->text)
			orig_drop(s, o);
	}
}

static struct entry *by_key_item(struct store *s, const struct entry *x, const char *item)
{
	struct uxit it;
	ux_begin(&it, s, x->uid, false);
	for (struct entry *c; (c = ux_next(&it));)
		if (c->has_rid == x->has_rid && (!x->has_rid || c->rid == x->rid) && !strcmp(c->item, item))
			return c;
	return NULL;
}

/* text as uid's object of the entries in item, for an object the store doesn't have now: what
 * the planner reads from it rendered, each component with the entry it is now */
static void orig_attach(struct store *s, const char *uid, const char *item, const char *text)
{
	struct store o;
	store_init(&o, NULL);
	o.zones = s->zones ? strdup(s->zones) : NULL;
	store_parse_ics(&o, text);
	zones_take(s, &o);
	char *base = NULL;
	if (o.n) {
		for (int i = 0; i < o.n; i++)
			o.e[i]->id = 0x80000000u + (uint32_t)i;
		for (int i = 0; i < o.n; i++) {
			struct entry *y = by_key_item(s, o.e[i], item);
			if (y)
				o.e[i]->id = y->id;
		}
		base = item_render(&o, o.e[0]->uid, "", true);
	}
	store_free(&o);
	struct pl_orig *g = base ? orig_put(s, uid, item) : NULL;
	if (g) {
		str_set(&g->text, text);
		free(g->base);
		g->base = base;
	} else
		free(base);
}

/* the view's outside-words layout of old still holds for nw, the same field as it comes back from the store:
 * the same text and spans, no ink, and the words where they were (within what the file's 1/64 px keeps), or
 * none given (another app's object does not carry them: the old ones go on to it) */
static bool layout_holds(const struct field *old, const struct field *nw)
{
	if (!old->ol_sig || old->ol_gen != old->gen || !old->nout || old->ns || old->nneat || nw->ns || nw->nneat)
		return false;
	if (!old->value || !nw->value || strcmp(old->value, nw->value) || old->nout != nw->nout || (nw->nw && old->nw != nw->nw))
		return false;
	for (int i = 0; i < old->nout; i++)
		if (old->out[i].start != nw->out[i].start || old->out[i].len != nw->out[i].len)
			return false;
	for (int i = 0; nw->nw && i < old->nw; i++) {
		const struct pl_word *a = &old->w[i], *b = &nw->w[i];
		if (a->start != b->start || a->len != b->len || a->set != b->set || a->nks || b->nks || a->npath || b->npath)
			return false;
		for (int j = 0; j < 4; j++)
			if (fabsf(a->box[j] - b->box[j]) > 0.02f)
				return false;
	}
	return true;
}

/* orig: text is the store's version */
static bool take_item(struct store *s, const char *coll, const char *href, const char *text, char *uid, size_t n, bool orig)
{
	char first[PL_UID] = "";
	struct store o;
	store_init(&o, NULL);
	o.zones = s->zones ? strdup(s->zones) : NULL;
	store_parse_ics(&o, text);
	if (uid && n)
		*uid = 0;
	if (o.n)
		snprintf(first, sizeof first, "%s", o.e[0]->uid);
	if (!o.n || !text || !strcasestr(text, "END:VCALENDAR")) {
		/* nothing the planner reads (cut off, empty, only what it doesn't show): what
		 * it held stays as it is, and the object is never deleted for it */
		store_free(&o);
		return false;
	}
	zones_take(s, &o);
	struct entry **mine = calloc(o.n + 1, sizeof *mine); /* the store's entries it holds now */
	int nmine = 0;
	bool habits = false;
	for (int i = 0; i < o.n; i++) {
		struct entry *x = o.e[i], *y = NULL;
		bool pass1 = false, tab = false;
		/* the one of this object (the same UID in another calendar is another entry), else
		 * one made here and not sent yet */
		for (int pass = 0; pass < 2 && !y; pass++) {
			struct uxit it;
			ux_begin(&it, s, x->uid, false);
			for (struct entry *c; !y && (c = ux_next(&it));)
				if (c->has_rid == x->has_rid && (!x->has_rid || c->rid == x->rid) && (pass ? !c->item[0] : !strcmp(c->item, href)))
					y = c, pass1 = pass, tab = it.tab;
		}
		if (!y && !(y = store_put(s)))
			break;
		if (uid && n && !*uid)
			snprintf(uid, n, "%s", x->uid);
		uint32_t id = y->id;
		ph_drop(s, id, false); /* its occurrences as they are now (ones changed here stay) */
		unsigned long long lsig[EF_N] = { 0 }; /* the view's layout of fields that came back the same stays */
		struct pl_word *lw[EF_N] = { 0 };
		int lnw[EF_N] = { 0 };
		for (int sub = 0; sub < EF_N; sub++) {
			struct field *of = entry_sub(y, sub), *nf = entry_sub(x, sub);
			if (of && nf && layout_holds(of, nf)) {
				lsig[sub] = of->ol_sig;
				if (!nf->nw) /* its words go on to the new field */
					lw[sub] = of->w, lnw[sub] = of->nw, of->w = NULL, of->nw = 0;
			}
		}
		entry_fields_free(y);
		*y = *x;
		for (int sub = 0; sub < EF_N; sub++)
			if (lsig[sub]) {
				struct field *nf = entry_sub(y, sub);
				if (lw[sub])
					nf->w = lw[sub], nf->nw = lnw[sub];
				nf->ol_sig = lsig[sub], nf->ol_gen = nf->gen;
			}
		y->id = id;
		y->habit = 0;
		snprintf(y->cal, sizeof y->cal, "%s", coll);
		snprintf(y->item, sizeof y->item, "%s", href);
		if (pass1 && tab && href[0] && s->ux && !s->ux->dirty && !hidx_add(&s->ux->item, str_hash(href), y))
			s->ux->bad = true; /* (it was in the hash with no object: now it has one) */
		entry_fields_given(x);
		habits = habits || y->kind == E_HABIT;
		if (mine)
			mine[nmine++] = y;
	}
	/* what it held before and doesn't now (an exception removed elsewhere) */
	if (mine) {
		int ng = 0, gcap = 0;
		struct entry **gone = NULL;
		if (href[0]) {
			struct uxit it;
			ux_begin(&it, s, href, true);
			for (struct entry *c; (c = ux_next(&it));) {
				bool m = false;
				for (int j = 0; j < nmine && !m; j++)
					m = mine[j] == c;
				if (m)
					continue;
				if (ng == gcap) {
					struct entry **g = realloc(gone, (gcap = gcap ? gcap * 2 : 8) * sizeof *g);
					if (!g)
						break;
					gone = g;
				}
				gone[ng++] = c;
			}
		} else { /* (no object to name: the entries with none, as before) */
			for (int j = s->n - 1; j >= 0; j--) {
				bool m = false;
				for (int k = 0; k < nmine && !m; k++)
					m = mine[k] == s->e[j];
				if (!m && !s->e[j]->item[0]) {
					ph_drop(s, s->e[j]->id, true);
					entry_remove(s, s->e[j]);
				}
			}
		}
		for (int j = ng - 1; j >= 0; j--) {
			ph_drop(s, gone[j]->id, true);
			entry_remove(s, gone[j]);
		}
		free(gone);
	}
	bool any = o.n > 0;
	store_free(&o);
	if (habits || !mine) /* a habit taken may name marks held already */
		marks_link(s);
	else
		for (int j = 0; j < nmine; j++)
			mark_link(s, mine[j]);
	free(mine);
	if (orig) {
		struct pl_orig *g = orig_put(s, first, href);
		char *base = g ? item_render(s, first, href, true) : NULL;
		if (base) {
			str_set(&g->text, text);
			free(g->base), free(g->next);
			g->base = base, g->next = NULL;
		}
	}
	return any;
}

bool store_take_item(struct store *s, const char *coll, const char *href, const char *text, char *uid, size_t n)
{
	return take_item(s, coll, href, text, uid, n, true);
}

void store_take_change(struct store *s, const char *coll, const char *href, const char *base, const char *body)
{
	const char *now = store_orig(s, href);
	if (!now) { /* not in the store (any more): as it was to be written */
		take_item(s, coll, href, body, NULL, 0, true);
		return;
	}
	char *m = base && strcmp(base, now) ? ics_patch(now, base, body, NULL) : NULL;
	take_item(s, coll, href, m ? m : body, NULL, 0, false);
	free(m);
}


void store_drop_item(struct store *s, const char *href)
{
	if (href[0])
		orig_drop(s, orig_find(s, "", href));
	for (int j = s->n - 1; j >= 0; j--)
		if (href[0] && !strcmp(s->e[j]->item, href)) {
			ph_drop(s, s->e[j]->id, true);
			entry_remove(s, s->e[j]);
		}
}

/* the texts of the objects changed here and not handed over yet, beside the journal: what a
 * journalled change was made to (pim.orig.<jid>.<hash>: "href\nuid\ntext") */
static void orig_name(struct store *s, const struct pl_orig *o, char *p, size_t n)
{
	snprintf(p, n, "pim.orig.%d.%016llx", jid_of(s), value_sum(o->item[0] ? o->item : o->uid));
}

static bool orig_keep(struct store *s, struct pl_orig *o)
{
	if (!o || !o->text || o->kept)
		return true;
	char name[64];
	orig_name(s, o, name, sizeof name);
	struct buf b = { 0 };
	bput(&b, o->item, strlen(o->item));
	bput(&b, "\n", 1);
	bput(&b, o->uid, strlen(o->uid));
	bput(&b, "\n", 1);
	bput(&b, o->text, strlen(o->text));
	o->kept = write_atomic(s->dir, name, b.p);
	s->origkept = true;
	free(b.p);
	return o->kept;
}

/* an object's text as it was when a journalled change was made to it, and as it is now */
struct was {
	char item[PL_HREF], uid[PL_UID];
	char coll[PL_HREF];
	char *then, *now;
};

/* before the journals are replayed: an object other apps changed since is put back to what its
 * change was made to, so the replay gives that change alone */
static int origs_before(struct store *s, struct was **out, bool early)
{
	struct was *l = NULL;
	int n = 0;
	DIR *d = opendir(s->dir);
	for (struct dirent *e; d && (e = readdir(d));) {
		int pid;
		if (sscanf(e->d_name, "pim.orig.%d.", &pid) != 1 || strstr(e->d_name, ".new"))
			continue;
		if (pid == jid_of(s) || has_name(s->replayed, s->nrep, e->d_name) ||
		    (pid > 0 && (kill(pid, 0) == 0 || errno == EPERM)))
			continue;
		char *t = read_all(s->dir, e->d_name);
		char *a = t ? strchr(t, '\n') : NULL, *b = a ? strchr(a + 1, '\n') : NULL;
		if (b) {
			*a = *b = 0;
			const char *now = store_orig(s, t);
			if (early && !now) { /* not cached */
				free(t);
				continue;
			}
			struct was *m = !now || strcmp(now, b + 1) ? realloc(l, (n + 1) * sizeof *m) : NULL;
			if (m) {
				l = m;
				m = &l[n++];
				memset(m, 0, sizeof *m);
				snprintf(m->item, sizeof m->item, "%s", t);
				snprintf(m->uid, sizeof m->uid, "%s", a + 1);
				m->then = strdup(b + 1), m->now = now ? strdup(now) : NULL;
				for (int i = 0; i < s->n && !m->coll[0]; i++)
					if (m->item[0] && !strcmp(s->e[i]->item, m->item))
						snprintf(m->coll, sizeof m->coll, "%s", s->e[i]->cal);
				if (m->now)
					take_item(s, m->coll, m->item, m->then, NULL, 0, true);
			}
		}
		free(t);
		/* with its journal: removed by the save that hands it over */
		name_add(&s->replayed, &s->nrep, e->d_name);
	}
	if (d)
		closedir(d);
	*out = l;
	return n;
}

/* after the replay: the changes it made, into those objects as they are now */
static void origs_rebase(struct store *s, struct was *l, int n)
{
	for (int i = 0; i < n; i++) {
		struct was *w = &l[i];
		if (w->now) {
			char *x = store_item_body(s, w->uid, w->item, false);
			if (x) {
				take_item(s, w->coll, w->item, w->now, NULL, 0, true);
				store_take_change(s, w->coll, w->item, w->then, x);
			} else
				store_orig_text(s, w->item, w->now);
			free(x);
		} else /* gone from the store: its entries made again from it */
			orig_attach(s, w->uid, "", w->then);
		free(w->then), free(w->now);
	}
	free(l);
}

/* after a save: a text is kept while the journal has entries of it (in no object, or held) */
static void origs_sweep(struct store *s)
{
	if (!s->origkept)
		return;
	for (int i = 0; i < s->norig; i++) {
		struct pl_orig *o = &s->orig[i];
		if (o->item[0] && strcmp(o->item, s->hold))
			o->kept = false;
	}
	char pre[40], p[4400];
	snprintf(pre, sizeof pre, "pim.orig.%d.", jid_of(s));
	bool left = false;
	DIR *d = opendir(s->dir);
	for (struct dirent *e; d && (e = readdir(d));) {
		if (strncmp(e->d_name, pre, strlen(pre)))
			continue;
		bool need = false;
		for (int i = 0; i < s->norig && !need; i++) {
			char name[64];
			orig_name(s, &s->orig[i], name, sizeof name);
			need = s->orig[i].kept && !strcmp(name, e->d_name);
		}
		snprintf(p, sizeof p, "%s/%s", s->dir, e->d_name);
		if (!need)
			unlink(p);
		left = left || need;
	}
	if (d)
		closedir(d);
	s->origkept = left;
}

static int pim_replay(struct store *s, bool early)
{
	if (!s->dir || !s->pim)
		return 0;
	struct journal *jl = NULL;
	int nj = journals(s, &jl), k = 0;
	struct was *wo = NULL;
	int nwo = origs_before(s, &wo, early);
	for (int i = 0; i < nj; i++) {
		int pid = atoi(strrchr(jl[i].name, '.') + 1);
		if (has_name(s->replayed, s->nrep, jl[i].name))
			continue;
		if (pid == jid_of(s) || (pid > 0 && (kill(pid, 0) == 0 || errno == EPERM)))
			continue; /* this run's changes are here; a running instance sends its own */
		char *t = read_all(s->dir, jl[i].name);
		bool was = has_name(s->earlyj, s->nearlyj, jl[i].name);
		bool all = !t || replay(s, t, early ? R_KNOWN : was ? R_REST : R_ALL);
		free(t);
		if (early && !was)
			name_add(&s->earlyj, &s->nearlyj, jl[i].name);
		if (!early || all) { /* removed by the save that hands it over, kept when it can't */
			name_add(&s->replayed, &s->nrep, jl[i].name);
			k++;
		}
	}
	free(jl);
	marks_link(s);
	origs_rebase(s, wo, nwo);
	return k;
}

void store_pim_replay_early(struct store *s)
{
	pim_replay(s, true);
}

bool store_pim_replay(struct store *s)
{
	return pim_replay(s, false) > 0;
}

static bool pim_save(struct store *s)
{
	ph_keep_changed(s);
	if (!s->push || !s->push(s, s->push_ud))
		return false; /* kept in the journal until a save can hand them over */
	/* handed over; what has no calendar object yet (no calendar takes it, the store refused
	 * it, deleted elsewhere while its page is open) stays in the journal alone */
	struct buf b = { 0 };
	for (int i = 0; i < s->n; i++) {
		struct entry *x = s->e[i];
		if (!x->uid[0] || (x->item[0] && strcmp(x->item, s->hold)))
			continue;
		ev_sync(s, x);
		rule_sync(x);
		zones_needed(s, x);
		orig_keep(s, orig_find(s, x->uid, x->item));
		entry_ics(s, &b, x);
	}
	char name[64], p[4096];
	snprintf(name, sizeof name, "pim.journal.%d", jid_of(s));
	snprintf(p, sizeof p, "%s/%s", s->dir, name);
	bool ok = !b.n ? (unlink(p) == 0 || errno == ENOENT) : write_atomic(s->dir, name, b.p);
	free(b.p);
	if (!ok)
		return false;
	origs_sweep(s);
	for (int i = 0; i < s->nrep; i++) {
		snprintf(p, sizeof p, "%s/%s", s->dir, s->replayed[i]);
		unlink(p);
	}
	free(s->replayed);
	s->replayed = NULL;
	s->nrep = 0;
	return true;
}
