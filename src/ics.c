// SPDX-License-Identifier: GPL-2.0-or-later
/* A change put into an iCalendar object's own text (ics.h): base and cur are compared a
 * property at a time, and only what differs is changed in target's lines. */
#include "ics.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* a content line: its bytes in the text (with its folds and line end), and unfolded */
struct cline {
	const char *a, *e;
	char *u;
	char name[64]; /* upper case */
};

/* a property or a component inside one: lines i to j (j included) */
struct unit {
	int i, j;
	char name[80]; /* "SUMMARY", "BEGIN:VALARM" */
	char *u;       /* its lines unfolded, '\n' between */
	bool used;     /* paired with a change */
	char *repl;    /* written instead ("": nothing), each line '\n' ended */
};

struct comp {
	int i, j;     /* its BEGIN and END lines */
	char *key;    /* kind, UID, RECURRENCE-ID */
	char *kin;    /* kind, UID */
	char tag[24];
	struct unit *n;
	int nn;
	char *add; /* lines added at its end */
	bool gone;
	int mate; /* base: its component in cur; cur: in base; -1 none */
};

struct doc {
	const char *text;
	struct cline *l;
	int nl;
	struct comp *c;
	int nc;
	int cal0, cal1; /* VCALENDAR's BEGIN and END */
	int first;      /* the first component's BEGIN line */
	const char *eol;
};

static char *join(char *a, const char *b, size_t n)
{
	size_t k = a ? strlen(a) : 0;
	char *p = realloc(a, k + n + 1);
	if (!p)
		abort();
	memcpy(p + k, b, n);
	p[k + n] = 0;
	return p;
}

/* the first ':' outside quotes (the value's), the end when there is none */
static const char *colon(const char *l)
{
	bool q = false;
	for (; *l && (q || *l != ':'); l++)
		if (*l == '"')
			q = !q;
	return l;
}

static void lines_of(struct doc *d)
{
	const char *p = d->text;
	while (*p) {
		const char *a = p;
		for (;;) {
			const char *nl = strchr(p, '\n');
			p = nl ? nl + 1 : p + strlen(p);
			if (!nl || (*p != ' ' && *p != '\t'))
				break;
		}
		struct cline *n = realloc(d->l, (d->nl + 1) * sizeof *n);
		if (!n)
			abort();
		d->l = n;
		struct cline *c = &n[d->nl++];
		memset(c, 0, sizeof *c);
		c->a = a, c->e = p;
		char *u = malloc((size_t)(p - a) + 1), *w = u;
		if (!u)
			abort();
		for (const char *r = a; r < p; r++) {
			if (*r == '\r' || (*r == '\n' && r + 1 == p))
				continue;
			if (*r == '\n') { /* a fold */
				r++;
				continue;
			}
			*w++ = *r;
		}
		*w = 0;
		c->u = u;
		size_t k = strcspn(u, ":;");
		for (size_t i = 0; i < k && i + 1 < sizeof c->name; i++)
			c->name[i] = (char)toupper((unsigned char)u[i]);
	}
}

static void key_add(char **k, const char *s)
{
	*k = join(*k, s, strlen(s));
	*k = join(*k, "\n", 1);
}

static bool is_item(const char *v)
{
	return !strcasecmp(v, "VEVENT") || !strcasecmp(v, "VTODO") || !strcasecmp(v, "VJOURNAL");
}

static bool doc_read(struct doc *d, const char *text)
{
	memset(d, 0, sizeof *d);
	d->text = text;
	d->cal0 = d->cal1 = d->first = -1;
	const char *nl = strchr(text, '\n');
	d->eol = nl && nl > text && nl[-1] == '\r' ? "\r\n" : nl ? "\n" : "\r\n";
	lines_of(d);
	int depth = 0;
	struct comp *c = NULL;
	struct unit *un = NULL;
	char uid[512] = "", kind[16] = "";
	char *rid = NULL;
	for (int i = 0; i < d->nl; i++) {
		struct cline *l = &d->l[i];
		const char *v = colon(l->u);
		v = *v ? v + 1 : v;
		bool begin = !strcmp(l->name, "BEGIN"), end = !strcmp(l->name, "END");
		if (begin && !depth) {
			if (strcasecmp(v, "VCALENDAR") || d->cal0 >= 0)
				break; /* not one calendar object */
			d->cal0 = i, depth = 1;
			continue;
		}
		if (!depth)
			continue;
		if (begin && depth == 1) {
			if (d->first < 0)
				d->first = i;
			depth = 2;
			if (!is_item(v))
				continue;
			struct comp *n = realloc(d->c, (d->nc + 1) * sizeof *n);
			if (!n)
				abort();
			d->c = n;
			c = &n[d->nc++];
			memset(c, 0, sizeof *c);
			c->i = i, c->j = -1, c->mate = -1;
			snprintf(kind, sizeof kind, "%s", v);
			for (char *k = kind; *k; k++)
				*k = (char)toupper((unsigned char)*k);
			uid[0] = 0, free(rid), rid = NULL, un = NULL;
			continue;
		}
		if (end && depth == 2) {
			depth = 1;
			if (c) {
				c->j = i;
				key_add(&c->kin, kind), key_add(&c->kin, uid);
				key_add(&c->key, c->kin), key_add(&c->key, rid ? rid : "");
				c = NULL;
			}
			continue;
		}
		if (end && depth == 1) {
			depth = 0;
			d->cal1 = i;
			continue;
		}
		if (depth >= 2 && c) {
			if (depth == 2) {
				struct unit *n = realloc(c->n, (c->nn + 1) * sizeof *n);
				if (!n)
					abort();
				c->n = n;
				un = &n[c->nn++];
				memset(un, 0, sizeof *un);
				un->i = un->j = i;
				if (begin) {
					char up[64];
					snprintf(up, sizeof up, "%s", v);
					for (char *k = up; *k; k++)
						*k = (char)toupper((unsigned char)*k);
					snprintf(un->name, sizeof un->name, "BEGIN:%s", up);
				} else
					snprintf(un->name, sizeof un->name, "%s", l->name);
				un->u = join(NULL, l->u, strlen(l->u));
				if (!strcmp(l->name, "UID"))
					snprintf(uid, sizeof uid, "%s", v);
				else if (!strcmp(l->name, "RECURRENCE-ID"))
					free(rid), rid = join(NULL, l->u, strlen(l->u));
				else if (!strcmp(l->name, ICS_TAG))
					snprintf(c->tag, sizeof c->tag, "%s", v);
			} else if (un) {
				un->j = i;
				un->u = join(un->u, "\n", 1);
				un->u = join(un->u, l->u, strlen(l->u));
			}
		}
		if (begin)
			depth++;
		else if (end)
			depth--;
	}
	free(rid);
	if (d->nc && d->c[d->nc - 1].j < 0) /* cut off */
		return false;
	return d->cal0 >= 0 && d->cal1 >= 0;
}

static void doc_free(struct doc *d)
{
	for (int i = 0; i < d->nl; i++)
		free(d->l[i].u);
	free(d->l);
	for (int i = 0; i < d->nc; i++) {
		struct comp *c = &d->c[i];
		for (int j = 0; j < c->nn; j++)
			free(c->n[j].u), free(c->n[j].repl);
		free(c->n), free(c->key), free(c->kin), free(c->add);
	}
	free(d->c);
	memset(d, 0, sizeof *d);
}

/* ---- one line changed into another ---- */

static const char *OWNED[] = { "TZID", "VALUE" };

static bool dated(const char *name)
{
	return !strcmp(name, "DTSTART") || !strcmp(name, "DTEND") || !strcmp(name, "DUE") || !strcmp(name, "EXDATE") ||
	       !strcmp(name, "RDATE") || !strcmp(name, "RECURRENCE-ID");
}

/* parameter k of a line: its text ("TZID=Europe/Berlin"); NULL none */
static char *param(const char *l, const char *k)
{
	const char *e = colon(l), *p = l + strcspn(l, ":;");
	size_t n = strlen(k);
	while (p < e && *p == ';') {
		const char *q = ++p;
		bool in = false;
		for (; q < e && (in || *q != ';'); q++)
			if (*q == '"')
				in = !in;
		if (!strncasecmp(p, k, n) && p[n] == '=')
			return join(NULL, p, (size_t)(q - p));
		p = q;
	}
	return NULL;
}

/* two parameters say the same (quotes aside; no VALUE is DATE-TIME) */
static bool param_same(const char *a, const char *b, const char *k)
{
	char x[300] = "", y[300] = "";
	const char *in[2] = { a, b };
	char *out[2] = { x, y };
	for (int i = 0; i < 2; i++) {
		const char *v = in[i] ? strchr(in[i], '=') + 1 : "";
		size_t n = 0;
		for (; *v && n + 1 < sizeof x; v++)
			if (*v != '"')
				out[i][n++] = *v;
		out[i][n] = 0;
	}
	if (!strcmp(k, "VALUE"))
		return !strcasecmp(*x ? x : "DATE-TIME", *y ? y : "DATE-TIME");
	return !strcmp(x, y);
}

/* line t with a's value, its own parameters kept but those that say how a value is read */
static char *line_merge(const char *t, const char *a, const char *name)
{
	const char *tc = colon(t), *ac = colon(a);
	bool date = dated(name);
	bool same[2] = { true, true };
	char *pa[2] = { NULL, NULL };
	for (int i = 0; date && i < 2; i++) {
		char *pt = param(t, OWNED[i]);
		pa[i] = param(a, OWNED[i]);
		same[i] = param_same(pt, pa[i], OWNED[i]);
		free(pt);
	}
	char *o;
	if (same[0] && same[1] && !strcmp(tc, ac))
		o = join(NULL, t, strlen(t));
	else {
		size_t nl = strcspn(t, ":;");
		o = join(NULL, t, nl);
		bool put[2] = { false, false };
		for (const char *p = t + nl; p < tc && *p == ';';) {
			const char *q = ++p;
			bool in = false;
			for (; q < tc && (in || *q != ';'); q++)
				if (*q == '"')
					in = !in;
			const char *w = p;
			size_t wn = (size_t)(q - p);
			for (int i = 0; date && i < 2; i++) {
				size_t k = strlen(OWNED[i]);
				if (strncasecmp(p, OWNED[i], k) || p[k] != '=' || same[i])
					continue;
				w = pa[i], wn = pa[i] ? strlen(pa[i]) : 0;
				put[i] = true;
			}
			if (w && wn) {
				o = join(o, ";", 1);
				o = join(o, w, wn);
			}
			p = q;
		}
		for (int i = 0; date && i < 2; i++)
			if (!same[i] && !put[i] && pa[i]) {
				o = join(o, ";", 1);
				o = join(o, pa[i], strlen(pa[i]));
			}
		o = join(o, ac, strlen(ac));
	}
	free(pa[0]), free(pa[1]);
	return o;
}

/* ---- one component ---- */

static void repl_set(struct unit *u, const char *text)
{
	if (!strcmp(u->u, text))
		return; /* as it is */
	free(u->repl);
	u->repl = join(NULL, text, strlen(text));
	if (*text)
		u->repl = join(u->repl, "\n", 1);
}

static void comp_add(struct comp *c, const char *text)
{
	c->add = join(c->add, text, strlen(text));
	c->add = join(c->add, "\n", 1);
}

static int units(struct comp *c, const char *name, struct unit **o, int max)
{
	int n = 0;
	for (int i = 0; c && i < c->nn && n < max; i++)
		if (!strcmp(c->n[i].name, name))
			o[n++] = &c->n[i];
	return n;
}

/* the planner's own: written as it has it */
static bool ours(const char *name)
{
	return !strncmp(name, "X-GLASSINE-", 11);
}

/* never taken from a difference */
static bool apart(const char *name)
{
	return !strcmp(name, ICS_TAG) || !strcmp(name, "DTSTAMP") || !strcmp(name, "UID") || !strcmp(name, "LAST-MODIFIED") ||
	       !strcmp(name, "SEQUENCE");
}

/* at most once in a component: a line of it stands for the one another app changed meanwhile */
static bool single(const char *name)
{
	static const char *const S[] = { "SUMMARY",   "DESCRIPTION", "LOCATION", "DTSTART", "DTEND", "DUE",
					 "DURATION", "RRULE",	     "STATUS",	 "RECURRENCE-ID" };
	for (size_t i = 0; i < sizeof S / sizeof *S; i++)
		if (!strcmp(name, S[i]))
			return true;
	return false;
}

#define MAXU 2048

static bool same_units(struct comp *b, struct comp *c, const char *name)
{
	static _Thread_local struct unit *x[MAXU], *y[MAXU];
	int n = units(b, name, x, MAXU), m = units(c, name, y, MAXU);
	if (n != m)
		return false;
	for (int i = 0; i < n; i++)
		if (strcmp(x[i]->u, y[i]->u))
			return false;
	return true;
}

static bool differs(struct comp *b, struct comp *c)
{
	for (int k = 0; k < 2; k++) {
		struct comp *w = k ? c : b;
		for (int i = 0; i < w->nn; i++)
			if (!apart(w->n[i].name) && !same_units(b, c, w->n[i].name))
				return true;
	}
	return false;
}

/* the ink of the field whose text name is (the reading it was written with goes with it) */
static bool ink_differs(struct comp *b, struct comp *c, const char *name)
{
	bool ev = !strncmp(c->kin, "VEVENT", 6), jo = !strncmp(c->kin, "VJOURNAL", 8);
	const char *pre = !strcmp(name, "SUMMARY")				  ? ""
			  : !strcmp(name, "LOCATION") && ev			  ? "WHERE-"
			  : !strcmp(name, "DESCRIPTION") && (ev || jo)		  ? (ev ? "NOTES-" : "")
										  : NULL;
	if (!pre)
		return false;
	char n[48];
	snprintf(n, sizeof n, "X-GLASSINE-%sINK", pre);
	return !same_units(b, c, n);
}

static void patch_name(struct comp *t, struct comp *b, struct comp *c, const char *name)
{
	struct unit **T = calloc(3 * MAXU, sizeof *T);
	if (!T)
		abort();
	struct unit **B = T + MAXU, **C = B + MAXU;
	int nt = units(t, name, T, MAXU), nb = units(b, name, B, MAXU), nc = units(c, name, C, MAXU);
	if (ours(name)) {
		if (!nt || !same_units(b, c, name)) {
			char *all = join(NULL, "", 0);
			for (int i = 0; i < nc; i++) {
				all = join(all, C[i]->u, strlen(C[i]->u));
				if (i + 1 < nc)
					all = join(all, "\n", 1);
			}
			for (int i = 0; i < nt; i++)
				repl_set(T[i], i ? "" : all);
			if (!nt && nc)
				comp_add(t, all);
			free(all);
		}
		free(T);
		return;
	}
	bool force = ink_differs(b, c, name);
	if (same_units(b, c, name) && !force) {
		free(T);
		return;
	}
	/* what went (R) and what came (A) */
	bool *bk = calloc(MAXU, 1), *ck = calloc(MAXU, 1);
	for (int i = 0; i < nb && !force; i++)
		for (int j = 0; j < nc; j++)
			if (!ck[j] && !strcmp(B[i]->u, C[j]->u)) {
				bk[i] = ck[j] = true;
				break;
			}
	/* target's line of each base line that stays isn't one to change */
	for (int i = 0; i < nb; i++)
		for (int k = 0; bk[i] && k < nt; k++)
			if (!T[k]->used && !strcmp(T[k]->u, B[i]->u)) {
				T[k]->used = true;
				break;
			}
	int j = 0;
	for (int i = 0; i < nb; i++) {
		if (bk[i])
			continue;
		struct unit *u = NULL;
		for (int k = 0; k < nt && !u; k++)
			if (!T[k]->used && !strcmp(T[k]->u, B[i]->u))
				u = T[k];
		for (int k = nt - 1; single(name) && k >= 0 && !u; k--)
			if (!T[k]->used)
				u = T[k];
		if (u)
			u->used = true;
		while (j < nc && ck[j])
			j++;
		if (j < nc) { /* changed into */
			struct unit *a = C[j++];
			bool there = false;
			for (int k = 0; k < nt && !there; k++)
				there = !strcmp(T[k]->u, a->u);
			if (u && !strchr(a->u, '\n')) {
				char *m = line_merge(u->u, a->u, name);
				repl_set(u, m);
				free(m);
			} else if (u)
				repl_set(u, a->u);
			else if (!there)
				comp_add(t, a->u);
		} else if (u)
			repl_set(u, "");
	}
	for (; j < nc; j++) { /* new */
		if (ck[j])
			continue;
		struct unit *u = NULL;
		bool there = false;
		for (int k = 0; k < nt; k++) {
			there = there || !strcmp(T[k]->u, C[j]->u);
			if (single(name) && !T[k]->used)
				u = T[k];
		}
		if (there)
			continue;
		if (u) {
			u->used = true;
			char *m = line_merge(u->u, C[j]->u, name);
			repl_set(u, m);
			free(m);
		} else
			comp_add(t, C[j]->u);
	}
	free(bk), free(ck), free(T);
}

static void stamp_set(struct comp *t, const char *name, const char *v, bool add)
{
	bool any = false;
	for (int i = 0; i < t->nn; i++)
		if (!strcmp(t->n[i].name, name)) {
			char *o = join(NULL, t->n[i].u, (size_t)(colon(t->n[i].u) - t->n[i].u));
			o = join(o, ":", 1);
			o = join(o, v, strlen(v));
			repl_set(&t->n[i], o);
			free(o);
			any = true;
		}
	if (!any && add) {
		char l[80];
		snprintf(l, sizeof l, "%s:%s", name, v);
		comp_add(t, l);
	}
}

static bool timed_changed(const struct comp *t)
{
	static const char *const S[] = { "DTSTART", "DTEND", "DURATION", "DUE", "RRULE", "RDATE", "EXDATE", "STATUS" };
	for (int i = 0; i < t->nn; i++)
		for (size_t k = 0; t->n[i].repl && k < sizeof S / sizeof *S; k++)
			if (!strcmp(t->n[i].name, S[k]))
				return true;
	for (const char *p = t->add; p && *p; p = strchr(p, '\n') + 1)
		for (size_t k = 0; k < sizeof S / sizeof *S; k++)
			if (!strncmp(p, S[k], strlen(S[k])) && strchr(":;", p[strlen(S[k])]))
				return true;
	return false;
}

/* what cur names of t, as t has it (base unknown) */
static struct comp over(struct comp *t, struct comp *c)
{
	struct comp o = { .kin = t->kin, .mate = -1 };
	o.n = calloc(t->nn + 1, sizeof *o.n);
	for (int i = 0; o.n && i < t->nn; i++)
		for (int j = 0; j < c->nn; j++)
			if (!strcmp(t->n[i].name, c->n[j].name)) {
				o.n[o.nn++] = t->n[i];
				break;
			}
	return o;
}

static bool comp_patch(struct comp *t, struct comp *b, struct comp *c, const char *stamp)
{
	struct comp o = { 0 };
	if (!b)
		o = over(t, c), b = &o;
	bool ch = differs(b, c);
	for (int k = 0; ch && k < 2; k++) {
		struct comp *w = k ? c : b;
		for (int i = 0; i < w->nn; i++) {
			const char *nm = w->n[i].name;
			bool first = !apart(nm);
			for (int j = 0; j < i && first; j++)
				first = strcmp(w->n[j].name, nm) != 0;
			for (int j = 0; k && j < b->nn && first; j++)
				first = strcmp(b->n[j].name, nm) != 0;
			if (first)
				patch_name(t, b, c, nm);
		}
	}
	free(o.n);
	if (!ch)
		return false;
	bool any = t->add != NULL;
	for (int i = 0; i < t->nn && !any; i++)
		any = t->n[i].repl != NULL;
	if (!any || !stamp)
		return any;
	bool times = timed_changed(t), organizer = false;
	long long seq = -1;
	for (int i = 0; i < t->nn; i++) {
		organizer = organizer || !strcmp(t->n[i].name, "ORGANIZER");
		if (!strcmp(t->n[i].name, "SEQUENCE"))
			seq = atoll(colon(t->n[i].u) + (*colon(t->n[i].u) == ':'));
	}
	stamp_set(t, "DTSTAMP", stamp, true);
	stamp_set(t, "LAST-MODIFIED", stamp, false);
	if (times && seq >= 0 && !organizer) {
		char v[24];
		snprintf(v, sizeof v, "%lld", seq + 1);
		stamp_set(t, "SEQUENCE", v, false);
	}
	return true;
}

/* ---- the object ---- */

struct out {
	char *p;
	size_t n, cap;
};

static void put(struct out *o, const char *s, size_t n)
{
	if (o->n + n + 1 > o->cap) {
		o->cap = (o->n + n + 1) * 2;
		o->p = realloc(o->p, o->cap);
		if (!o->p)
			abort();
	}
	memcpy(o->p + o->n, s, n);
	o->n += n;
	o->p[o->n] = 0;
}

/* a line folded at 75 octets, never inside a UTF-8 sequence */
static void put_line(struct out *o, const char *l, size_t n, const char *eol)
{
	size_t i = 0, col = 0;
	while (i < n) {
		size_t k = 1;
		while (i + k < n && ((unsigned char)l[i + k] & 0xc0) == 0x80)
			k++;
		if (col + k > 75) {
			put(o, eol, strlen(eol));
			put(o, " ", 1);
			col = 1;
		}
		put(o, l + i, k);
		col += k, i += k;
	}
	put(o, eol, strlen(eol));
}

static void put_lines(struct out *o, const char *ls, const char *eol)
{
	for (const char *p = ls; p && *p;) {
		size_t n = strcspn(p, "\n");
		put_line(o, p, n, eol);
		p += n + (p[n] == '\n');
	}
}

/* the VTIMEZONE of id in d, unfolded; NULL none */
static char *zone_of(const struct doc *d, const char *id)
{
	for (int i = d->cal0 + 1; i < d->cal1; i++) {
		if (strcmp(d->l[i].name, "BEGIN") || strcasecmp(colon(d->l[i].u), ":VTIMEZONE"))
			continue;
		char *o = NULL;
		bool is = false;
		for (; i < d->cal1; i++) {
			const char *v = colon(d->l[i].u);
			o = join(o, d->l[i].u, strlen(d->l[i].u));
			o = join(o, "\n", 1);
			if (!strcmp(d->l[i].name, "TZID") && *v && !strcmp(v + 1, id))
				is = true;
			if (!strcmp(d->l[i].name, "END") && !strcasecmp(v, ":VTIMEZONE"))
				break;
		}
		if (is)
			return o;
		free(o);
	}
	return NULL;
}

/* the zones ls newly names, as lines */
static void zones_new(const struct doc *t, const struct doc *c, const char *ls, char **out)
{
	for (const char *p = ls; p && *p;) {
		size_t n = strcspn(p, "\n");
		char *l = join(NULL, p, n);
		char *z = param(l, "TZID");
		if (z) {
			char id[300];
			const char *v = strchr(z, '=') + 1;
			size_t k = 0;
			for (; *v && k + 1 < sizeof id; v++)
				if (*v != '"')
					id[k++] = *v;
			id[k] = 0;
			/* named in the object already: as it has it, with a VTIMEZONE or without */
			bool there = false;
			for (int i = 0; i < t->nl && !there; i++) {
				char *tz = param(t->l[i].u, "TZID");
				there = tz && param_same(tz, z, "TZID");
				free(tz);
				there = there || (!strcmp(t->l[i].name, "TZID") && *colon(t->l[i].u) && !strcmp(colon(t->l[i].u) + 1, id));
			}
			char key[320];
			snprintf(key, sizeof key, "TZID:%s\n", id);
			if (!there && !(*out && strstr(*out, key))) {
				char *b = zone_of(c, id);
				if (b)
					*out = join(*out, b, strlen(b));
				free(b);
			}
		}
		free(z), free(l);
		p += n + (p[n] == '\n');
	}
}

static struct comp *find(struct doc *d, const char *key)
{
	for (int i = d->nc - 1; i >= 0; i--) /* the last of two alike: the one read */
		if (!strcmp(d->c[i].key, key))
			return &d->c[i];
	return NULL;
}

/* base's components and cur's: by tag, by key, then (a whole series moved) in their order */
static void pair(struct doc *b, struct doc *c)
{
	for (int pass = 0; pass < 2; pass++)
		for (int i = 0; i < b->nc; i++)
			for (int j = 0; j < c->nc && b->c[i].mate < 0; j++) {
				if (c->c[j].mate >= 0 || strcmp(b->c[i].kin, c->c[j].kin))
					continue;
				bool tags = b->c[i].tag[0] && c->c[j].tag[0];
				if (pass ? !tags && !strcmp(b->c[i].key, c->c[j].key) : tags && !strcmp(b->c[i].tag, c->c[j].tag))
					b->c[i].mate = j, c->c[j].mate = i;
			}
	int nb = 0, nc = 0;
	for (int i = 0; i < b->nc; i++)
		nb += b->c[i].mate < 0 && !b->c[i].tag[0];
	for (int j = 0; j < c->nc; j++)
		nc += c->c[j].mate < 0 && !c->c[j].tag[0];
	for (int i = 0; nb == nc && i < b->nc; i++)
		for (int j = 0; j < c->nc && b->c[i].mate < 0; j++)
			if (c->c[j].mate < 0 && !b->c[i].tag[0] && !c->c[j].tag[0] && !strcmp(b->c[i].kin, c->c[j].kin))
				b->c[i].mate = j, c->c[j].mate = i;
}

char *ics_patch(const char *target, const char *base, const char *cur, const char *stamp)
{
	struct doc t, b = { 0 }, c = { 0 };
	struct out o = { 0 };
	char *added = NULL, *zones = NULL;
	bool ok = target && cur && doc_read(&t, target) && t.nc > 0;
	if (!target || !cur)
		return NULL;
	ok = doc_read(&c, cur) && ok;
	if (base)
		ok = doc_read(&b, base) && ok;
	if (!ok)
		goto out;
	pair(&b, &c);
	bool kin = false;
	for (int i = 0; i < c.nc && !kin; i++)
		for (int j = 0; j < t.nc && !kin; j++)
			kin = !strcmp(c.c[i].kin, t.c[j].kin);
	if (c.nc && !kin)
		goto out; /* another object */
	for (int i = 0; i < b.nc; i++) {
		if (b.c[i].mate >= 0)
			continue;
		for (int j = 0; j < t.nc; j++) /* gone: every one alike */
			if (!strcmp(t.c[j].key, b.c[i].key))
				t.c[j].gone = true;
	}
	for (int i = 0; i < c.nc; i++) {
		struct comp *k = &c.c[i], *m = k->mate >= 0 ? &b.c[k->mate] : NULL;
		struct comp *x = find(&t, m ? m->key : k->key);
		if (!x && m && strcmp(m->key, k->key))
			x = find(&t, k->key);
		if (x && !x->gone)
			comp_patch(x, m, k, stamp);
		else if (!m || differs(m, k)) { /* new, or changed here and gone elsewhere */
			for (int l = k->i; l <= k->j; l++)
				if (strcmp(c.l[l].name, ICS_TAG)) {
					added = join(added, c.l[l].u, strlen(c.l[l].u));
					added = join(added, "\n", 1);
				}
		}
	}
	zones_new(&t, &c, added, &zones);
	for (int i = 0; i < t.nc; i++) {
		zones_new(&t, &c, t.c[i].add, &zones);
		for (int j = 0; j < t.c[i].nn; j++)
			zones_new(&t, &c, t.c[i].n[j].repl, &zones);
	}
	put(&o, "", 0);
	for (int i = 0; i < t.nl; i++) {
		if (i == t.first)
			put_lines(&o, zones, t.eol);
		if (i == t.cal1)
			put_lines(&o, added, t.eol);
		struct comp *in = NULL;
		for (int j = 0; j < t.nc && !in; j++)
			if (i >= t.c[j].i && i <= t.c[j].j)
				in = &t.c[j];
		if (in && in->gone)
			continue;
		if (in && i == in->j)
			put_lines(&o, in->add, t.eol);
		struct unit *u = NULL;
		for (int j = 0; in && j < in->nn && !u; j++)
			if (i >= in->n[j].i && i <= in->n[j].j)
				u = &in->n[j];
		if (u && u->repl) {
			if (i == u->i)
				put_lines(&o, u->repl, t.eol);
			continue;
		}
		put(&o, t.l[i].a, (size_t)(t.l[i].e - t.l[i].a));
	}
out:
	free(added), free(zones);
	doc_free(&t), doc_free(&b), doc_free(&c);
	return o.p;
}
