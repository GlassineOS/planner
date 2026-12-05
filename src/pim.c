// SPDX-License-Identifier: GPL-2.0-or-later
/* The person's store as the planner's (pim.h). One thread talks to the account service and
 * the store's CalDAV server and hands what came to the planner's thread in a queue (an
 * eventfd wakes its poll); the planner's thread changes the entries, decides what to send and
 * keeps it in an outbox until the store took it. */
#include "pim.h"
#include "ics.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <dirent.h>
#include <unistd.h>

#include <gio/gio.h>

#define NAME "org.glassine.Pim1"
#define OPATH "/org/glassine/Pim1"
#define I_STORE "org.glassine.Pim1.Store"
#define I_ACCOUNTS "org.glassine.Pim1.Accounts"
#define ETAG 192

typedef char hrefs[PL_HREF];

enum { M_ITEM, M_GONE, M_CALS, M_DEFS, M_READY, M_SENT, M_REFUSED, M_CACHED };

struct msg {
	int kind;
	bool del, force;
	bool cached; /* M_ITEM: from the cache, the store not read yet */
	bool merged; /* M_SENT: another app's changes are in what was sent */
	char coll[PL_HREF], href[PL_HREF], etag[ETAG];
	char *text;
	unsigned long long hash;
	struct pl_cal *cals;
	int ncal;
	char defs[3][PL_HREF];
	struct msg *next;
};

/* what the thread knows of the store's objects: their etags */
struct known {
	char href[PL_HREF], etag[ETAG];
};

/* what the planner's thread last had from the store, or sent it, of each object */
struct base {
	char href[PL_HREF], etag[ETAG], uid[PL_UID];
	unsigned long long hash; /* store_item_ics of it then */
	bool deleting;
	/* a change of it on its way (one at a time for an object, so an older one never overtakes
	 * a newer one), and a newer one waiting for it (kept in the outbox meanwhile) */
	int pending;
	bool again;
	/* another app changed it while a change made here wasn't sent: what the planner shows of it
	 * is older than its text */
	bool stale;
};

struct op {
	struct pim *p;
	bool del;
	char href[PL_HREF], etag[ETAG];
	char *text;
	char *base; /* what the store had when the change was made (NULL: a new object) */
	char *body; /* text's change in what the store has now, after a conflict */
	unsigned long long hash;
	int tries;
};

struct pim {
	struct store *s;
	char outbox[PATH_MAX];
	int efd;
	GMutex lock;
	struct msg *head, *tail;
	gint inflight;
	/* the thread's */
	GThread *th;
	GMainContext *ctx;
	GMainLoop *loop;
	GDBusConnection *bus;
	bool access, readied;
	char host[64];
	int port;
	char *auth;
	GHashTable *kn; /* href -> etag */
	char cache[PATH_MAX]; /* the objects as last read ("": none) */
	bool cache_read;
	bool gather; /* what is read is handed over together */
	struct msg *gfirst, *glast;
	gint64 gat;
	char (*colls)[PL_HREF];
	int ncolls;
	/* the planner's thread's */
	struct base *b;
	int nb;
	GHashTable *bi; /* href -> its place in b + 1 */
	gint cwriting;
	bool cdirty;       /* the cache isn't what the store has */
	gint64 cwritten;
	bool ready;
	uint32_t watch;             /* the entry whose page is open */
	hrefs *replayed;            /* objects whose outbox change is an earlier run's, until a save */
	int nreplayed;
	hrefs *refused;             /* UIDs whose new object the store refused: kept in the journal */
	int nrefused;
	char gone[PL_HREF];         /* its object, deleted elsewhere while open: Keep it or Close */
};

static unsigned long long fnv(const char *t)
{
	unsigned long long h = 1469598103934665603ULL;
	for (const char *c = t; c && *c; c++)
		h = (h ^ (unsigned char)*c) * 1099511628211ULL;
	return h;
}

/* ---- the queue ---- */

/* m and those linked to it, at once */
static void post(struct pim *p, struct msg *m)
{
	g_mutex_lock(&p->lock);
	if (p->tail)
		p->tail->next = m;
	else
		p->head = m;
	while (m->next)
		m = m->next;
	p->tail = m;
	g_mutex_unlock(&p->lock);
	uint64_t one = 1;
	if (write(p->efd, &one, sizeof one) < 0) {
		/* the counter is full: it is readable already */
	}
}

static void msg_free(struct msg *m)
{
	g_free(m->text);
	g_free(m->cals);
	g_free(m);
}

/* ---- hrefs: kept as paths (percent-decoded), written percent-encoded in requests ---- */

static void href_decode(char *h)
{
	char *w = h;
	for (const char *r = h; *r; r++)
		if (r[0] == '%' && isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2])) {
			char hx[3] = { r[1], r[2], 0 };
			*w++ = (char)strtol(hx, NULL, 16);
			r += 2;
		} else
			*w++ = *r;
	*w = 0;
}

static char *href_encode(const char *h)
{
	GString *o = g_string_new(NULL);
	for (const unsigned char *c = (const unsigned char *)h; *c; c++)
		if (isalnum(*c) || strchr("-._~/!$&'()*+,;=:@", *c))
			g_string_append_c(o, (char)*c);
		else
			g_string_append_printf(o, "%%%02X", *c);
	return g_string_free(o, FALSE);
}

/* ---- HTTP to the store (127.0.0.1, Basic sign-in, one request per connection) ---- */

struct resp {
	int status; /* 0: no answer */
	char etag[ETAG];
	char *body;
	size_t n;
};

static void resp_free(struct resp *r)
{
	g_free(r->body);
	*r = (struct resp){ 0 };
}

static bool send_all(int fd, const char *b, size_t n)
{
	while (n) {
		ssize_t w = send(fd, b, n, MSG_NOSIGNAL);
		if (w < 0 && errno == EINTR)
			continue;
		if (w <= 0)
			return false;
		b += w, n -= (size_t)w;
	}
	return true;
}

static bool http(struct pim *p, const char *method, const char *path, const char *hdrs, const char *body, struct resp *r)
{
	*r = (struct resp){ 0 };
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return false;
	struct timeval tv = { 30, 0 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)p->port) };
	if (inet_pton(AF_INET, p->host, &a.sin_addr) != 1 || connect(fd, (struct sockaddr *)&a, sizeof a) < 0) {
		close(fd);
		return false;
	}
	size_t bl = body ? strlen(body) : 0;
	char *ep = href_encode(path);
	char *req = g_strdup_printf("%s %s HTTP/1.1\r\nHost: %s:%d\r\nAuthorization: Basic %s\r\nConnection: close\r\n"
				    "Content-Length: %zu\r\n%s\r\n",
				    method, ep, p->host, p->port, p->auth, bl, hdrs ? hdrs : "");
	g_free(ep);
	bool ok = send_all(fd, req, strlen(req)) && (!bl || send_all(fd, body, bl));
	g_free(req);
	GString *in = g_string_new(NULL);
	char buf[16384];
	for (ssize_t k; ok && (k = recv(fd, buf, sizeof buf, 0)) != 0;) {
		if (k < 0) {
			if (errno == EINTR)
				continue;
			ok = false; /* cut off (or no answer in time): never taken as the whole answer */
			break;
		}
		g_string_append_len(in, buf, k);
	}
	close(fd);
	char *he = ok ? strstr(in->str, "\r\n\r\n") : NULL;
	if (!he || sscanf(in->str, "HTTP/%*s %d", &r->status) != 1) {
		g_string_free(in, TRUE);
		r->status = 0;
		return false;
	}
	*he = 0;
	const char *b = he + 4;
	size_t blen = in->len - (size_t)(b - in->str);
	bool chunked = false;
	long long clen = -1;
	for (char *l = strstr(in->str, "\r\n"); l; l = strstr(l + 2, "\r\n")) {
		char *v = l + 2, *c = strchr(v, ':');
		if (!c)
			continue;
		size_t nl = (size_t)(c - v);
		char *e = strstr(c, "\r\n");
		size_t vl = e ? (size_t)(e - c - 1) : strlen(c + 1);
		const char *val = c + 1;
		while (*val == ' ' && vl)
			val++, vl--;
		if (nl == 4 && !strncasecmp(v, "ETag", 4))
			snprintf(r->etag, sizeof r->etag, "%.*s", (int)vl, val);
		else if (nl == 17 && !strncasecmp(v, "Transfer-Encoding", 17) && strstr(val, "chunked") && (size_t)(strstr(val, "chunked") - val) < vl)
			chunked = true;
		else if (nl == 14 && !strncasecmp(v, "Content-Length", 14))
			clen = strtoll(val, NULL, 10);
	}
	bool whole = !chunked && (clen < 0 || (size_t)clen == blen);
	GString *out = g_string_new(NULL);
	if (chunked) {
		const char *q = b, *end = b + blen;
		while (q < end) {
			unsigned long n = strtoul(q, NULL, 16);
			const char *d = strstr(q, "\r\n");
			if (!d)
				break;
			if (!n) { /* the last chunk: the answer is whole */
				whole = true;
				break;
			}
			d += 2;
			if (d + n > end)
				break; /* cut off */
			g_string_append_len(out, d, (gssize)n);
			q = d + n + 2;
		}
	} else
		g_string_append_len(out, b, (gssize)blen);
	if (!whole) {
		g_string_free(out, TRUE);
		g_string_free(in, TRUE);
		r->status = 0;
		return false;
	}
	r->n = out->len;
	r->body = g_string_free(out, FALSE);
	g_string_free(in, TRUE);
	return true;
}

/* ---- a multistatus answer: each response's href and etag ---- */

/* the next element named name (any namespace prefix) from *q: its text (entities resolved),
 * before limit; NULL none */
static char *xml_text(const char **q, const char *limit, const char *name)
{
	size_t n = strlen(name);
	for (const char *t = *q; (t = strchr(t, '<')) && t < limit; t++) {
		const char *nm = t + 1;
		if (*nm == '/' || *nm == '?' || *nm == '!')
			continue;
		const char *e = nm + strcspn(nm, " />");
		const char *colon = memchr(nm, ':', (size_t)(e - nm));
		const char *local = colon ? colon + 1 : nm;
		if ((size_t)(e - local) != n || strncmp(local, name, n))
			continue;
		const char *gt = strchr(e, '>');
		if (!gt || gt >= limit)
			return NULL;
		if (gt[-1] == '/') { /* empty */
			*q = gt + 1;
			return g_strdup("");
		}
		const char *c = strchr(gt + 1, '<');
		if (!c || c > limit)
			return NULL;
		*q = c;
		GString *o = g_string_new(NULL);
		for (const char *x = gt + 1; x < c; x++) {
			if (*x == '&') {
				static const struct { const char *e, *c; } E[] = { { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&quot;", "\"" }, { "&apos;", "'" } };
				bool done = false;
				for (size_t i = 0; i < sizeof E / sizeof *E && !done; i++)
					if (!strncmp(x, E[i].e, strlen(E[i].e))) {
						g_string_append(o, E[i].c);
						x += strlen(E[i].e) - 1;
						done = true;
					}
				if (done)
					continue;
			}
			g_string_append_c(o, *x);
		}
		return g_string_free(o, FALSE);
	}
	return NULL;
}

/* the members of a collection: their hrefs and etags (from PROPFIND Depth 1) */
static int list_members(struct pim *p, const char *coll, struct known **out)
{
	*out = NULL;
	static const char Q[] = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<d:propfind xmlns:d=\"DAV:\"><d:prop><d:getetag/>"
				"<d:resourcetype/></d:prop></d:propfind>\n";
	struct resp r;
	if (!http(p, "PROPFIND", coll, "Depth: 1\r\nContent-Type: application/xml; charset=utf-8\r\n", Q, &r) || r.status != 207) {
		resp_free(&r);
		return -1;
	}
	int n = 0;
	const char *q = r.body, *end = r.body + r.n;
	for (;;) {
		char *h = xml_text(&q, end, "href");
		if (!h)
			break;
		if (!strncmp(h, "http://", 7) || !strncmp(h, "https://", 8)) { /* an absolute one: its path */
			char *sl = strchr(h + 8, '/');
			memmove(h, sl ? sl : "/", strlen(sl ? sl : "/") + 1);
		}
		href_decode(h);
		/* this response's part: up to the next href */
		const char *nx = q;
		char *peek = xml_text(&nx, end, "href");
		const char *lim = peek ? nx : end;
		g_free(peek);
		const char *q2 = q;
		char *et = xml_text(&q2, lim, "getetag");
		const char *q3 = q;
		char *coll_t = xml_text(&q3, lim, "collection");
		bool is_coll = coll_t != NULL || (strlen(h) && h[strlen(h) - 1] == '/');
		if (!is_coll && et) {
			struct known *k = g_renew(struct known, *out, n + 1);
			*out = k;
			snprintf(k[n].href, sizeof k[n].href, "%s", h);
			snprintf(k[n].etag, sizeof k[n].etag, "%s", et);
			n++;
		}
		g_free(coll_t), g_free(et), g_free(h);
	}
	resp_free(&r);
	return n;
}

/* ---- the thread ---- */

static const char *known_find(struct pim *p, const char *href)
{
	return p->kn ? g_hash_table_lookup(p->kn, href) : NULL;
}

static void known_set(struct pim *p, const char *href, const char *etag)
{
	if (!p->kn)
		p->kn = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_hash_table_replace(p->kn, g_strdup(href), g_strdup(etag));
}

static void known_drop(struct pim *p, const char *href)
{
	if (p->kn)
		g_hash_table_remove(p->kn, href);
}

static GVariant *call(struct pim *p, const char *iface, const char *method, const char *type, int ms)
{
	GError *err = NULL;
	GVariant *v = g_dbus_connection_call_sync(p->bus, NAME, OPATH, iface, method, NULL, G_VARIANT_TYPE(type),
						  G_DBUS_CALL_FLAGS_NONE, ms, NULL, &err);
	if (!v) {
		fprintf(stderr, "glassine-planner: the person's store: %s: %s\n", method, err ? err->message : "no answer");
		g_clear_error(&err);
	}
	return v;
}

static void coll_of(const char *href, char *o, size_t n)
{
	snprintf(o, n, "%s", href);
	char *sl = strrchr(o, '/');
	if (sl && sl[1])
		sl[1] = 0;
}

/* what the first reading gathered, at most every half second: the views are drawn once for it,
 * not for each object */
static void gathered(struct pim *p)
{
	if (p->gfirst)
		post(p, p->gfirst);
	p->gfirst = p->glast = NULL;
	p->gat = g_get_monotonic_time();
}

static void give(struct pim *p, struct msg *m)
{
	if (!p->gather) {
		post(p, m);
		return;
	}
	if (p->glast)
		p->glast->next = m;
	else
		p->gfirst = m;
	p->glast = m;
	if (g_get_monotonic_time() - p->gat > G_USEC_PER_SEC / 2)
		gathered(p);
}

/* an object of the store into the planner's thread (force: even over a change made here) */
static bool fetch(struct pim *p, const char *href, bool force)
{
	struct resp r;
	bool ok = http(p, "GET", href, NULL, NULL, &r);
	if (ok && r.status == 404) {
		known_drop(p, href);
		struct msg *m = g_new0(struct msg, 1);
		m->kind = M_GONE;
		snprintf(m->href, sizeof m->href, "%s", href);
		give(p, m);
	} else if (ok && r.status / 100 == 2) {
		const char *k = known_find(p, href);
		if (force || !k || strcmp(k, r.etag)) {
			known_set(p, href, r.etag);
			struct msg *m = g_new0(struct msg, 1);
			m->kind = M_ITEM, m->force = force;
			coll_of(href, m->coll, sizeof m->coll);
			snprintf(m->href, sizeof m->href, "%s", href);
			snprintf(m->etag, sizeof m->etag, "%s", r.etag);
			m->text = r.body, r.body = NULL;
			give(p, m);
		}
	} else
		ok = false;
	if (!ok)
		p->access = false; /* asked again before the next try */
	resp_free(&r);
	return ok;
}

/* ---- the cache: each object as it was last read, shown until the store has been read ----
 *   glassine-planner pim cache 1
 *   <SHA-256 of the rest>
 *   C <calendar's href>\n<account>\n        (the calendars the objects are in)
 *   O <bytes>\n<href>\n<etag>\n<text>\n
 * Private (0600). One that isn't whole and as written is none. Nothing is sent for it: an
 * object's text and etag are the store's, and a change here is put into it as into any other. */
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

/* once, at the start: what it has of the calendars there are now (the same account's) */
static struct msg *cache_load(struct pim *p, const struct msg *cals)
{
	if (p->cache_read || !p->cache[0])
		return NULL;
	p->cache_read = true;
	char *t = NULL;
	gsize n = 0;
	if (!g_file_get_contents(p->cache, &t, &n, NULL))
		return NULL;
	struct msg *first = NULL, *last = NULL;
	size_t hl = strlen(CACHE_HEAD);
	char *at = t + hl, *end = t + n, *sum = n > hl && !memcmp(t, CACHE_HEAD, hl) ? take_line(&at, end) : NULL;
	char *is = sum ? g_compute_checksum_for_data(G_CHECKSUM_SHA256, (guchar *)at, (gsize)(end - at)) : NULL;
	GHashTable *mine = g_hash_table_new(g_str_hash, g_str_equal);
	bool ok = is && !strcmp(is, sum), part = false;
	while (ok && at < end) {
		char *l = take_line(&at, end);
		if (l && !strncmp(l, "C ", 2)) {
			char *acc = take_line(&at, end);
			for (int i = 0; acc && i < cals->ncal; i++)
				if (!strcmp(cals->cals[i].href, l + 2) && !strcmp(cals->cals[i].account, acc))
					g_hash_table_add(mine, l + 2);
			ok = acc != NULL;
			continue;
		}
		size_t len = l && !strncmp(l, "O ", 2) ? strtoul(l + 2, NULL, 10) : 0;
		char *href = len ? take_line(&at, end) : NULL, *etag = href ? take_line(&at, end) : NULL;
		ok = etag && (size_t)(end - at) > len;
		if (!ok)
			break;
		char coll[PL_HREF];
		coll_of(href, coll, sizeof coll);
		if (g_hash_table_contains(mine, coll)) {
			struct msg *m = g_new0(struct msg, 1);
			m->kind = M_ITEM, m->cached = true;
			snprintf(m->coll, sizeof m->coll, "%s", coll);
			snprintf(m->href, sizeof m->href, "%s", href);
			snprintf(m->etag, sizeof m->etag, "%s", etag);
			m->text = g_strndup(at, len);
			if (last)
				last->next = m;
			else
				first = m;
			last = m;
		} else
			part = true;
		at += len + 1;
	}
	if (!ok) /* none of it */
		while (first) {
			struct msg *nx = first->next;
			msg_free(first);
			first = nx;
		}
	for (struct msg *m = first; m; m = m->next)
		known_set(p, m->href, m->etag);
	if (!first)
		last = NULL;
	struct msg *e = g_new0(struct msg, 1);
	e->kind = M_CACHED, e->del = part || !ok;
	if (last)
		last->next = e;
	else
		first = e;
	g_hash_table_destroy(mine);
	g_free(is), g_free(t);
	return first;
}

static bool w_access(struct pim *p)
{
	GVariant *v = call(p, I_STORE, "GetAccess", "(sss)", 60000);
	if (!v)
		return false;
	const char *url, *user, *pw;
	g_variant_get(v, "(&s&s&s)", &url, &user, &pw);
	char host[64] = "";
	int port = 0;
	bool ok = sscanf(url, "http://%63[^:/]:%d", host, &port) == 2;
	if (ok) {
		snprintf(p->host, sizeof p->host, "%s", strcmp(host, "localhost") ? host : "127.0.0.1");
		p->port = port;
		char *up = g_strdup_printf("%s:%s", user, pw);
		g_free(p->auth);
		p->auth = g_base64_encode((const guchar *)up, strlen(up));
		g_free(up);
	}
	g_variant_unref(v);
	return p->access = ok;
}

/* every calendar, the defaults, and each object whose etag the thread doesn't have */
static bool w_sync(struct pim *p)
{
	/* where each account's calendars are: its server's host, else its name */
	GHashTable *where = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	GVariant *acc = call(p, I_ACCOUNTS, "ListAccounts", "(aa{sv})", 30000);
	if (acc) {
		GVariantIter *it;
		GVariant *a;
		g_variant_get(acc, "(aa{sv})", &it);
		while ((a = g_variant_iter_next_value(it))) {
			const char *id = NULL, *host = NULL, *name = NULL;
			g_variant_lookup(a, "id", "&s", &id);
			g_variant_lookup(a, "host", "&s", &host);
			g_variant_lookup(a, "name", "&s", &name);
			if (id)
				g_hash_table_insert(where, g_strdup(id), g_strdup(host && *host ? host : name ? name : ""));
			g_variant_unref(a);
		}
		g_variant_iter_free(it);
		g_variant_unref(acc);
	}
	GVariant *cols = call(p, I_STORE, "ListCollections", "(aa{sv})", 30000);
	if (!cols) {
		g_hash_table_destroy(where);
		p->access = false; /* asked again next time: the port can change */
		return false;
	}
	struct msg *cm = g_new0(struct msg, 1);
	cm->kind = M_CALS;
	g_free(p->colls);
	p->colls = NULL, p->ncolls = 0;
	GVariantIter *it;
	GVariant *c;
	g_variant_get(cols, "(aa{sv})", &it);
	while ((c = g_variant_iter_next_value(it))) {
		const char *href = NULL, *type = NULL, *name = NULL, *account = "";
		gboolean ro = FALSE, local = FALSE;
		g_variant_lookup(c, "href", "&s", &href);
		g_variant_lookup(c, "type", "&s", &type);
		g_variant_lookup(c, "name", "&s", &name);
		g_variant_lookup(c, "account", "&s", &account);
		g_variant_lookup(c, "read_only", "b", &ro);
		g_variant_lookup(c, "on_this_device", "b", &local);
		int kinds = 0;
		bool said = false;
		GVariantIter *ki;
		const char *k;
		if (g_variant_lookup(c, "kinds", "as", &ki)) {
			said = true;
			while (g_variant_iter_next(ki, "&s", &k))
				kinds |= !strcmp(k, "event") ? CK_EVENT : !strcmp(k, "todo") ? CK_TODO : !strcmp(k, "journal") ? CK_JOURNAL : 0;
			g_variant_iter_free(ki);
		}
		if (!said && !local && account && *account) /* a server that says nothing of its calendar's components */
			kinds = CK_EVENT | CK_TODO | CK_UNSAID;
		if (href && type && !strcmp(type, "calendar") && kinds) {
			cm->cals = g_renew(struct pl_cal, cm->cals, cm->ncal + 1);
			struct pl_cal *pc = &cm->cals[cm->ncal++];
			memset(pc, 0, sizeof *pc);
			snprintf(pc->href, sizeof pc->href, "%s", href);
			snprintf(pc->name, sizeof pc->name, "%s", name ? name : href);
			const char *w = account && *account ? g_hash_table_lookup(where, account) : NULL;
			snprintf(pc->where, sizeof pc->where, "%s", !account || !*account ? "on this device" : w ? w : "");
			snprintf(pc->account, sizeof pc->account, "%s", account ? account : "");
			pc->kinds = kinds, pc->ro = ro, pc->local = local || !account || !*account;
			p->colls = g_renew(hrefs, p->colls, p->ncolls + 1);
			snprintf(p->colls[p->ncolls++], PL_HREF, "%s", href);
		}
		g_variant_unref(c);
	}
	g_variant_iter_free(it);
	g_variant_unref(cols);
	g_hash_table_destroy(where);
	struct msg *shown = cache_load(p, cm); /* (cm is the planner's thread's once posted) */
	post(p, cm);
	if (shown)
		post(p, shown);
	GVariant *d = call(p, I_STORE, "GetDefaults", "(a{ss})", 30000);
	if (d) {
		struct msg *dm = g_new0(struct msg, 1);
		dm->kind = M_DEFS;
		GVariant *map = g_variant_get_child_value(d, 0);
		const char *v;
		static const char *const K[] = { "event", "todo", "journal" };
		for (int i = 0; i < 3; i++)
			if (g_variant_lookup(map, K[i], "&s", &v))
				snprintf(dm->defs[i], sizeof dm->defs[i], "%s", v);
		g_variant_unref(map);
		g_variant_unref(d);
		post(p, dm);
	}
	if (!p->access && !w_access(p))
		return false;
	/* the objects: each calendar's, those that changed or are new; those gone */
	bool ok = true;
	GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (int i = 0; i < p->ncolls; i++) {
		struct known *m;
		int n = list_members(p, p->colls[i], &m);
		if (n < 0) {
			ok = false;
			p->access = false;
			continue;
		}
		/* (one GET each: the store's multiget was measured slower, 3.9 against 1 ms an object on
		 * a host, and its server ends every connection, test/pim-bench.sh) */
		p->gather = true;
		for (int j = 0; j < n; j++) {
			g_hash_table_add(seen, g_strdup(m[j].href));
			const char *k = known_find(p, m[j].href);
			if (!k || strcmp(k, m[j].etag))
				ok = fetch(p, m[j].href, false) && ok;
		}
		p->gather = false;
		gathered(p);
		g_free(m);
	}
	if (ok && p->kn) {
		GHashTableIter ki;
		gpointer key;
		g_hash_table_iter_init(&ki, p->kn);
		while (g_hash_table_iter_next(&ki, &key, NULL)) {
			if (g_hash_table_contains(seen, key))
				continue;
			struct msg *m = g_new0(struct msg, 1);
			m->kind = M_GONE;
			snprintf(m->href, sizeof m->href, "%s", (char *)key);
			post(p, m);
			g_hash_table_iter_remove(&ki);
		}
	}
	g_hash_table_destroy(seen);
	if (ok && !p->readied) {
		p->readied = true;
		struct msg *m = g_new0(struct msg, 1);
		m->kind = M_READY;
		post(p, m);
	}
	return ok;
}

static gboolean w_sync_retry(gpointer d);

static void sync_later(struct pim *p, int ms)
{
	GSource *t = g_timeout_source_new(ms);
	g_source_set_callback(t, w_sync_retry, p, NULL);
	g_source_attach(t, p->ctx);
	g_source_unref(t);
}

static gboolean w_sync_retry(gpointer d)
{
	struct pim *p = d;
	if (!w_sync(p))
		sync_later(p, 5000);
	return G_SOURCE_REMOVE;
}

static void on_signal(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *sig,
		      GVariant *args, gpointer d)
{
	(void)c, (void)sender, (void)path, (void)iface;
	struct pim *p = d;
	if (!strcmp(sig, "Changed")) {
		const char *coll0, *item0, *what;
		g_variant_get(args, "(&s&s&s)", &coll0, &item0, &what);
		char coll[PL_HREF], item[PL_HREF];
		snprintf(coll, sizeof coll, "%s", coll0);
		snprintf(item, sizeof item, "%s", item0);
		href_decode(coll), href_decode(item);
		bool ours = false;
		for (int i = 0; i < p->ncolls && !ours; i++)
			ours = !strcmp(p->colls[i], coll);
		if (!p->readied)
			return; /* the first reading has it */
		if (!*item || !strcmp(what, "props") || !strcmp(what, "created") || !ours) {
			if (!w_sync(p))
				sync_later(p, 5000);
		} else if (!strcmp(what, "delete")) {
			if (known_find(p, item)) {
				known_drop(p, item);
				struct msg *m = g_new0(struct msg, 1);
				m->kind = M_GONE;
				snprintf(m->href, sizeof m->href, "%s", item);
				post(p, m);
			}
		} else if (!fetch(p, item, false))
			sync_later(p, 2000);
	} else if (!strcmp(sig, "CollectionsChanged") || !strcmp(sig, "AccountsChanged")) {
		if (!w_sync(p))
			sync_later(p, 5000);
	} else if (!strcmp(sig, "DefaultsChanged")) {
		struct msg *dm = g_new0(struct msg, 1);
		dm->kind = M_DEFS;
		GVariant *map = g_variant_get_child_value(args, 0);
		const char *v;
		static const char *const K[] = { "event", "todo", "journal" };
		for (int i = 0; i < 3; i++)
			if (g_variant_lookup(map, K[i], "&s", &v))
				snprintf(dm->defs[i], sizeof dm->defs[i], "%s", v);
		g_variant_unref(map);
		post(p, dm);
	}
}

static gboolean w_op(gpointer d);

static void op_later(struct op *o, int ms)
{
	GSource *t = g_timeout_source_new(ms);
	g_source_set_callback(t, w_op, o, NULL);
	g_source_attach(t, o->p->ctx);
	g_source_unref(t);
}

static void op_done(struct op *o)
{
	g_atomic_int_add(&o->p->inflight, -1);
	g_free(o->text), g_free(o->base), g_free(o->body);
	g_free(o);
}

/* a change the planner made, to the store: PUT or DELETE, conditional on the etag it had */
static gboolean w_op(gpointer d)
{
	struct op *o = d;
	struct pim *p = o->p;
	if (!p->access && !w_access(p)) {
		op_later(o, 5000);
		return G_SOURCE_REMOVE;
	}
	char h[ETAG + 128];
	if (o->del)
		snprintf(h, sizeof h, "%s%s%s", *o->etag ? "If-Match: " : "", o->etag, *o->etag ? "\r\n" : "");
	else
		snprintf(h, sizeof h, "Content-Type: text/calendar; charset=utf-8\r\n%s%s\r\n", *o->etag ? "If-Match: " : "If-None-Match: *",
			 o->etag);
	struct resp r;
	bool ok = http(p, o->del ? "DELETE" : "PUT", o->href, h, o->del ? NULL : o->body ? o->body : o->text, &r);
	if (!ok || r.status == 0 || r.status == 401 || r.status >= 500) {
		resp_free(&r);
		p->access = false; /* the store may have moved, its sign-in changed: asked again */
		op_later(o, 5000);
		return G_SOURCE_REMOVE;
	}
	if (r.status == 412 && o->tries >= 3) { /* changed again and again meanwhile: later */
		resp_free(&r);
		o->tries = 0;
		op_later(o, 5000);
		return G_SOURCE_REMOVE;
	}
	if (r.status == 412 && ++o->tries) {
		/* changed meanwhile elsewhere: the change made here goes into the object as it is
		 * now (its properties alone), against its etag now */
		struct resp g;
		bool got = http(p, "GET", o->href, NULL, NULL, &g);
		bool gone = got && g.status == 404, have = got && g.status / 100 == 2;
		bool fits = true;
		if (have && !o->del) {
			char at[24];
			time_t now = time(NULL);
			struct tm tm;
			gmtime_r(&now, &tm);
			strftime(at, sizeof at, "%Y%m%dT%H%M%SZ", &tm);
			char *m = ics_patch(g.body, o->base, o->text, at);
			fits = m != NULL;
			g_free(o->body);
			o->body = m ? g_strdup(m) : NULL;
			free(m);
		} else if (gone) /* deleted elsewhere: the edited one stays (pim 001 FR-044) */
			g_clear_pointer(&o->body, g_free);
		if (have || gone)
			snprintf(o->etag, sizeof o->etag, "%s", have ? g.etag : "");
		resp_free(&g);
		resp_free(&r);
		if (!fits) { /* not the same object any more: never written over */
			fprintf(stderr, "glassine-planner: another object is at %s now\n", o->href);
			struct msg *m = g_new0(struct msg, 1);
			m->kind = M_REFUSED, m->hash = o->hash;
			snprintf(m->href, sizeof m->href, "%s", o->href);
			post(p, m);
			m = g_new0(struct msg, 1);
			m->kind = M_GONE;
			snprintf(m->href, sizeof m->href, "%s", o->href);
			known_drop(p, o->href);
			post(p, m);
			op_done(o);
			return G_SOURCE_REMOVE;
		}
		if (!have && !gone) { /* no answer: asked again */
			p->access = false;
			op_later(o, 5000);
			return G_SOURCE_REMOVE;
		}
		if (gone && o->del) {
			known_drop(p, o->href);
			struct msg *m = g_new0(struct msg, 1);
			m->kind = M_SENT, m->del = true, m->hash = o->hash;
			snprintf(m->href, sizeof m->href, "%s", o->href);
			post(p, m);
			op_done(o);
			return G_SOURCE_REMOVE;
		}
		op_later(o, 1);
		return G_SOURCE_REMOVE;
	}
	struct msg *m = g_new0(struct msg, 1);
	snprintf(m->href, sizeof m->href, "%s", o->href);
	coll_of(o->href, m->coll, sizeof m->coll);
	m->del = o->del, m->hash = o->hash;
	if (r.status / 100 == 2 || (o->del && r.status == 404)) {
		m->kind = M_SENT;
		if (o->del)
			known_drop(p, o->href);
		else {
			char et[ETAG];
			snprintf(et, sizeof et, "%s", r.etag);
			if (!*et) { /* not in the answer: read it */
				struct resp g;
				if (http(p, "GET", o->href, NULL, NULL, &g) && g.status / 100 == 2)
					snprintf(et, sizeof et, "%s", g.etag);
				resp_free(&g);
			}
			known_set(p, o->href, et);
			snprintf(m->etag, sizeof m->etag, "%s", et);
			m->merged = o->body != NULL;
			m->text = g_strdup(o->body ? o->body : o->text);
		}
		post(p, m);
	} else {
		/* refused (a read-only calendar, an object the store doesn't take): the store's
		 * version is the one */
		fprintf(stderr, "glassine-planner: the person's store refused %s %s: %d\n", o->del ? "DELETE" : "PUT", o->href, r.status);
		m->kind = M_REFUSED;
		post(p, m);
		fetch(p, o->href, true);
	}
	resp_free(&r);
	op_done(o);
	return G_SOURCE_REMOVE;
}

static gpointer worker(gpointer d)
{
	struct pim *p = d;
	g_main_context_push_thread_default(p->ctx);
	g_dbus_connection_signal_subscribe(p->bus, NAME, I_STORE, NULL, OPATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_signal, p, NULL);
	g_dbus_connection_signal_subscribe(p->bus, NAME, I_ACCOUNTS, "AccountsChanged", OPATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE,
					   on_signal, p, NULL);
	sync_later(p, 0);
	g_main_loop_run(p->loop);
	g_main_context_pop_thread_default(p->ctx);
	return NULL;
}

/* ---- the planner's thread ---- */

static struct base *base_find(struct pim *p, const char *href)
{
	int i = p->bi ? GPOINTER_TO_INT(g_hash_table_lookup(p->bi, href)) : 0;
	return i ? &p->b[i - 1] : NULL;
}

static struct base *base_put(struct pim *p, const char *href)
{
	struct base *b = base_find(p, href);
	if (b)
		return b;
	if (!p->bi)
		p->bi = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	p->b = g_renew(struct base, p->b, p->nb + 1);
	b = &p->b[p->nb++];
	memset(b, 0, sizeof *b);
	snprintf(b->href, sizeof b->href, "%s", href);
	g_hash_table_replace(p->bi, g_strdup(b->href), GINT_TO_POINTER(p->nb));
	return b;
}

static void base_drop(struct pim *p, const char *href)
{
	struct base *b = base_find(p, href);
	if (!b)
		return;
	char h[PL_HREF];
	snprintf(h, sizeof h, "%s", href);
	int i = (int)(b - p->b);
	*b = p->b[--p->nb];
	if (i < p->nb)
		g_hash_table_replace(p->bi, g_strdup(p->b[i].href), GINT_TO_POINTER(i + 1));
	g_hash_table_remove(p->bi, h);
}

static unsigned long long item_hash(struct store *s, const char *uid, const char *href)
{
	char *t = store_item_ics(s, uid, href);
	unsigned long long h = t ? fnv(t) : 0;
	free(t);
	return h;
}

static void box_name(const struct pim *p, const char *href, char *o, size_t n)
{
	snprintf(o, n, "%s/%016llx.op", p->outbox, fnv(href));
}

/* the change kept until the store has it, with the text it was made to (the first bytes after
 * the header, their count on its last line) (FR-024: a crash or a store not answering loses
 * nothing) */
static bool box_write(struct pim *p, const struct op *o)
{
	g_mkdir_with_parents(p->outbox, 0700);
	char f[PATH_MAX + 32], t[PATH_MAX + 40];
	box_name(p, o->href, f, sizeof f);
	snprintf(t, sizeof t, "%s.new", f);
	int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0)
		return false;
	size_t nb = !o->del && o->base ? strlen(o->base) : 0;
	GString *h = g_string_new(NULL);
	g_string_append_printf(h, "%s\n%s\n%016llx %zu\n", o->del ? "DELETE" : "PUT", o->href, o->hash, nb);
	if (!o->del)
		g_string_append_printf(h, "%s%s", nb ? o->base : "", o->text);
	bool ok = true;
	for (size_t k = 0; ok && k < h->len;) {
		ssize_t w = write(fd, h->str + k, h->len - k);
		if (w < 0 && errno == EINTR)
			continue;
		ok = w > 0;
		k += w > 0 ? (size_t)w : 0;
	}
	g_string_free(h, TRUE);
	ok = fsync(fd) == 0 && ok;
	close(fd);
	return ok && rename(t, f) == 0;
}

/* the outbox file of href, when it still holds the change of that hash */
static void box_done(struct pim *p, const char *href, bool del, unsigned long long hash)
{
	char f[PATH_MAX + 32];
	box_name(p, href, f, sizeof f);
	char *t = NULL;
	if (!g_file_get_contents(f, &t, NULL, NULL))
		return;
	char *l2 = strchr(t, '\n'), *l3 = l2 ? strchr(l2 + 1, '\n') : NULL;
	if (l3 && !strncmp(t, del ? "DELETE\n" : "PUT\n", del ? 7 : 4) && strtoull(l3 + 1, NULL, 16) == hash)
		unlink(f);
	g_free(t);
}

static void send_op(struct pim *p, bool del, const char *href, const char *etag, char *text, const char *base,
		    unsigned long long hash)
{
	struct op *o = g_new0(struct op, 1);
	o->p = p, o->del = del, o->text = text, o->hash = hash;
	o->base = base ? g_strdup(base) : NULL;
	snprintf(o->href, sizeof o->href, "%s", href);
	snprintf(o->etag, sizeof o->etag, "%s", etag ? etag : "");
	/* (in the outbox already: push writes it first, and a failure there keeps the journal) */
	g_atomic_int_add(&p->inflight, 1);
	g_main_context_invoke(p->ctx, w_op, o);
}

/* the store's default calendar of a kind (Store.SetDefault), the thread's; the answer comes
 * back as DefaultsChanged, or a refusal as the defaults as they are */
struct defop {
	struct pim *p;
	int kind;
	char href[PL_HREF];
};

static gboolean w_default(gpointer ud)
{
	struct defop *o = ud;
	struct pim *p = o->p;
	static const char *const K[] = { "event", "todo", "journal" };
	GError *err = NULL;
	GVariant *v = p->bus ? g_dbus_connection_call_sync(p->bus, NAME, OPATH, I_STORE, "SetDefault",
							      g_variant_new("(ss)", K[o->kind], o->href), NULL,
							      G_DBUS_CALL_FLAGS_NONE, 30000, NULL, &err)
			     : NULL;
	if (v)
		g_variant_unref(v);
	else {
		fprintf(stderr, "glassine-planner: the person's store: SetDefault: %s\n", err ? err->message : "no bus");
		g_clear_error(&err);
		GVariant *d = p->bus ? call(p, I_STORE, "GetDefaults", "(a{ss})", 30000) : NULL;
		if (d) { /* refused: the defaults as the store keeps them */
			struct msg *dm = g_new0(struct msg, 1);
			dm->kind = M_DEFS;
			GVariant *map = g_variant_get_child_value(d, 0);
			const char *s;
			for (int i = 0; i < 3; i++)
				if (g_variant_lookup(map, K[i], "&s", &s))
					snprintf(dm->defs[i], sizeof dm->defs[i], "%s", s);
			g_variant_unref(map);
			g_variant_unref(d);
			post(p, dm);
		}
	}
	g_atomic_int_add(&p->inflight, -1);
	g_free(o);
	return G_SOURCE_REMOVE;
}

void pim_set_default(struct pim *p, int kind, const char *href)
{
	if (!p || kind < 0 || kind > 2 || !href || !*href)
		return;
	const char *v[3] = { NULL, NULL, NULL };
	v[kind] = href;
	store_cal_defaults(p->s, v[0], v[1], v[2]); /* shown at once; the store's word follows */
	struct defop *o = g_new0(struct defop, 1);
	o->p = p, o->kind = kind;
	snprintf(o->href, sizeof o->href, "%s", href);
	g_atomic_int_add(&p->inflight, 1);
	g_main_context_invoke(p->ctx, w_default, o);
}

/* the change kept in the outbox only (one is on its way for the object): sent after it */
static bool box_keep(struct pim *p, bool del, const char *href, const char *text, const char *base, unsigned long long hash)
{
	struct op o = { .p = p, .del = del, .hash = hash, .text = (char *)text, .base = (char *)base };
	snprintf(o.href, sizeof o.href, "%s", href);
	return box_write(p, &o);
}

bool pim_refused_uid(const struct pim *p, const char *uid);
static bool refused(const struct pim *p, const char *uid)
{
	for (int i = 0; i < p->nrefused; i++)
		if (!strcmp(p->refused[i], uid))
			return true;
	return false;
}

/* the object of entries and occurrences: from (their object, or "" none) to to */
static void items_move(struct store *s, const char *uid, const char *from, const char *to, const char *cal)
{
	for (int i = 0; i < s->n + s->nph; i++) {
		struct entry *x = i < s->n ? s->e[i] : s->ph[i - s->n];
		if (strcmp(x->item, from) || (uid && strcmp(x->uid, uid)))
			continue;
		store_orig_move(s, x->uid, from, to); /* its own text goes along */
		snprintf(x->item, sizeof x->item, "%s", to);
		if (cal)
			snprintf(x->cal, sizeof x->cal, "%s", cal);
	}
}

static int comp_kind(enum ekind k)
{
	return k == E_EVENT ? CK_EVENT : k == E_TODO || k == E_PRIO ? CK_TODO : CK_JOURNAL;
}

static void safe_name(const char *uid, char *o, size_t n)
{
	size_t j = 0;
	for (const char *c = uid; *c && j + 5 < n; c++)
		o[j++] = (isalnum((unsigned char)*c) || *c == '-' || *c == '_' || *c == '.') ? *c : '-';
	o[j] = 0;
	if (!j || strlen(uid) > 120)
		snprintf(o, n, "%016llx", fnv(uid));
	strncat(o, ".ics", n - strlen(o) - 1);
}

/* where entries not in an object yet go: their calendar when it is writable and takes their
 * kind, else the kind's default; one new object for each UID there (a series made here with
 * its exceptions). Entries in an object stay in it: a move clears their object (store_cal_move) */
static void place_new(struct pim *p, struct store *s)
{
	for (int i = 0; i < s->n; i++) {
		struct entry *x = s->e[i];
		if (!x->uid[0] || x->item[0] || refused(p, x->uid))
			continue;
		const struct pl_cal *c = x->cal[0] ? store_cal(s, x->cal) : NULL;
		if (!c || c->ro || !CAL_TAKES(c, comp_kind(x->kind))) {
			const char *d = store_cal_default(s, x->kind);
			c = d && *d ? store_cal(s, d) : NULL;
		}
		if (!c || c->ro)
			continue;
		char nm[PL_HREF], href[PL_HREF];
		safe_name(x->uid, nm, sizeof nm);
		snprintf(href, sizeof href, "%s%s", c->href, nm);
		for (int k = 2; k < 1000; k++) {
			bool used = base_find(p, href) != NULL;
			for (int j = 0; j < s->n && !used; j++)
				used = !strcmp(s->e[j]->item, href);
			if (!used)
				break;
			snprintf(href, sizeof href, "%s%d-%s", c->href, k, nm);
		}
		char uid[PL_UID];
		snprintf(uid, sizeof uid, "%s", x->uid);
		items_move(s, uid, "", href, c->href); /* the series' occurrences shown too */
	}
}

/* the save: each calendar object whose entries changed since the store had them, sent; each
 * one whose entries all went, deleted */
static bool push(struct store *s, void *ud)
{
	struct pim *p = ud;
	if (!p->ready || !s->ncal)
		return false;
	place_new(p, s);
	bool ok = true;
	GHashTable *done = g_hash_table_new(g_str_hash, g_str_equal);
	for (int i = 0; i < s->n; i++) {
		struct entry *x = s->e[i];
		if (!x->uid[0] || !x->item[0] || g_hash_table_contains(done, x->item) || !strcmp(x->item, p->gone))
			continue; /* (deleted elsewhere, its page open: kept in the journal until answered) */
		g_hash_table_add(done, x->item);
		char coll[PL_HREF];
		coll_of(x->item, coll, sizeof coll);
		const struct pl_cal *c = store_cal(s, coll);
		if (!c || c->ro)
			continue; /* a read-only calendar's (or one the store no longer lists): never written */
		unsigned long long h = item_hash(s, x->uid, x->item);
		struct base *b = base_find(p, x->item);
		if (!h || (b && b->hash == h))
			continue;
		bool later = b && b->pending; /* after the one on its way */
		const char *was = b && *b->etag ? store_orig(s, x->item) : NULL;
		/* the object's own text with the change in it (never the model's rendering of it) */
		char *t = store_item_body(s, x->uid, x->item, !later);
		if (!t) {
			fprintf(stderr, "glassine-planner: a change doesn't fit %s\n", x->item);
			ok = false;
			continue;
		}
		if (was && !later && !strcmp(t, was)) { /* nothing the store doesn't have */
			b->hash = h;
			free(t);
			continue;
		}
		char *base = was ? g_strdup(was) : NULL;
		if (!box_keep(p, false, x->item, t, base, h)) {
			ok = false; /* (a full disk): kept in the journal */
			if (later)
				b->again = true;
		} else if (later)
			b->again = true;
		else {
			char et[ETAG] = "";
			if (b)
				snprintf(et, sizeof et, "%s", b->etag);
			b = base_put(p, x->item);
			snprintf(b->uid, sizeof b->uid, "%s", x->uid);
			b->hash = h, b->deleting = false, b->pending++;
			send_op(p, false, x->item, et, g_strdup(t), base, h);
		}
		g_free(base);
		free(t);
	}
	g_hash_table_destroy(done);
	/* objects none of whose entries are here any more */
	for (int i = 0; i < p->nb; i++) {
		struct base *b = &p->b[i];
		if (b->deleting)
			continue;
		bool kept = false;
		for (int j = 0; j < s->n && !kept; j++)
			kept = !strcmp(s->e[j]->item, b->href);
		if (kept)
			continue;
		if (!box_keep(p, true, b->href, NULL, NULL, b->hash)) {
			ok = false;
			continue;
		}
		if (b->pending) { /* after the one on its way */
			b->again = true;
			continue;
		}
		b->deleting = true, b->pending++;
		send_op(p, true, b->href, b->etag, NULL, NULL, b->hash);
	}
	/* an earlier run's changes the store has by now */
	for (int i = 0; ok && i < p->nreplayed; i++) {
		struct base *b = base_find(p, p->replayed[i]);
		if (b && (b->pending || b->deleting))
			continue;
		char f[PATH_MAX + 32];
		box_name(p, p->replayed[i], f, sizeof f);
		unlink(f);
	}
	if (ok)
		p->nreplayed = 0;
	return ok;
}

/* the outbox of an earlier run, over what the store has: its changes the planner's again,
 * sent with the next save (which replaces them in the outbox). early: those of cached objects */
static void box_replay(struct pim *p, bool early)
{
	GDir *d = g_dir_open(p->outbox, 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d))) {
		if (!g_str_has_suffix(n, ".op"))
			continue;
		char *f = g_build_filename(p->outbox, n, NULL), *t = NULL;
		if (g_file_get_contents(f, &t, NULL, NULL)) {
			char *l1 = strchr(t, '\n'), *l2 = l1 ? strchr(l1 + 1, '\n') : NULL, *l3 = l2 ? strchr(l2 + 1, '\n') : NULL;
			if (l3) {
				*l1 = *l2 = 0;
				const char *href = l1 + 1;
				char coll[PL_HREF];
				coll_of(href, coll, sizeof coll);
				bool done = early && !base_find(p, href);
				for (int i = 0; i < p->nreplayed && !done; i++)
					done = !strcmp(p->replayed[i], href);
				if (done) {
					g_free(t), g_free(f);
					continue;
				}
				if (!strncmp(t, "DELETE", 6))
					store_drop_item(p->s, href);
				else {
					/* not the store's version: its etag and text stay the store's (a save sends
					 * the change into it) */
					char *sp = strchr(l2 + 1, ' ');
					size_t nb = sp && sp < l3 ? strtoul(sp + 1, NULL, 10) : 0, all = strlen(l3 + 1);
					char *base = nb && nb <= all ? g_strndup(l3 + 1, nb) : NULL;
					store_take_change(p->s, coll, href, base, l3 + 1 + (nb <= all ? nb : 0));
					g_free(base);
				}
				char own[PATH_MAX + 32];
				box_name(p, href, own, sizeof own);
				if (strcmp(own, f))
					rename(f, own); /* by its object, so the save replaces it */
				p->replayed = g_renew(hrefs, p->replayed, p->nreplayed + 1);
				snprintf(p->replayed[p->nreplayed++], PL_HREF, "%s", href);
			}
		}
		g_free(t);
		g_free(f);
	}
	if (d)
		g_dir_close(d);
}

/* the cache as the store's objects are known now; what is on its way isn't in it */
static GString *cache_text(struct pim *p)
{
	struct store *s = p->s;
	GString *o = g_string_new(NULL);
	for (int i = 0; i < s->ncal; i++)
		if (!strchr(s->cals[i].href, '\n') && !strchr(s->cals[i].account, '\n'))
			g_string_append_printf(o, "C %s\n%s\n", s->cals[i].href, s->cals[i].account);
	for (int i = 0; i < p->nb; i++) {
		struct base *b = &p->b[i];
		char coll[PL_HREF];
		coll_of(b->href, coll, sizeof coll);
		const char *t = store_orig(s, b->href);
		if (!t || !*t || !*b->etag || b->pending || b->deleting || strchr(b->href, '\n') || strchr(b->etag, '\n') ||
		    !store_cal(s, coll))
			continue;
		g_string_append_printf(o, "O %zu\n%s\n%s\n%s\n", strlen(t), b->href, b->etag, t);
	}
	char *sum = g_compute_checksum_for_data(G_CHECKSUM_SHA256, (guchar *)o->str, o->len);
	char *head = g_strdup_printf(CACHE_HEAD "%s\n", sum);
	g_string_prepend(o, head);
	g_free(sum), g_free(head);
	return o;
}

static void cache_put(const char *path, const GString *t)
{
	char n[PATH_MAX + 16];
	snprintf(n, sizeof n, "%s.%d.new", path, (int)getpid());
	unlink(n);
	int fd = open(n, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
	if (fd < 0)
		return;
	bool ok = true;
	for (size_t k = 0; ok && k < t->len;) {
		ssize_t w = write(fd, t->str + k, t->len - k);
		if (w < 0 && errno == EINTR)
			continue;
		ok = w > 0;
		k += w > 0 ? (size_t)w : 0;
	}
	close(fd); /* (not synced: one cut off isn't as written, so it is none) */
	if (!ok || rename(n, path) < 0)
		unlink(n);
}

struct cacheop {
	struct pim *p;
	GString *t;
};

static gboolean w_cache(gpointer d)
{
	struct cacheop *o = d;
	cache_put(o->p->cache, o->t);
	g_atomic_int_set(&o->p->cwriting, 0);
	g_string_free(o->t, TRUE);
	g_free(o);
	return G_SOURCE_REMOVE;
}

int pim_dispatch(struct pim *p)
{
	uint64_t c;
	if (read(p->efd, &c, sizeof c) < 0) {
		/* nothing to clear */
	}
	g_mutex_lock(&p->lock);
	struct msg *m = p->head;
	p->head = p->tail = NULL;
	g_mutex_unlock(&p->lock);
	int ret = 0;
	struct store *s = p->s;
	while (m) {
		struct msg *nx = m->next;
		switch (m->kind) {
		case M_CALS:
			p->cdirty = p->cdirty || p->ready;
			store_cal_clear(s);
			for (int i = 0; i < m->ncal; i++)
				store_cal_set(s, &m->cals[i]);
			ret |= PIM_CALENDARS | PIM_ENTRIES;
			break;
		case M_DEFS:
			store_cal_defaults(s, m->defs[0], m->defs[1], m->defs[2]);
			ret |= PIM_CALENDARS; /* the settings name them */
			break;
		case M_ITEM: {
			struct base *b = base_find(p, m->href);
			p->cdirty = p->cdirty || !m->cached;
			if (b && b->pending && !m->force)
				break; /* a change made here is on its way: the later one, and it decides */
			if (b && !m->force && *b->uid && item_hash(s, b->uid, m->href) != b->hash) {
				/* changed here too, not yet sent: the change made here is the later one;
				 * sent against the store's version now */
				snprintf(b->etag, sizeof b->etag, "%s", m->etag);
				store_orig_text(s, m->href, m->text);
				b->stale = true;
				ret |= PIM_SAVE;
				break;
			}
			char uid[PL_UID];
			if (store_take_item(s, m->coll, m->href, m->text, uid, sizeof uid)) {
				b = base_put(p, m->href);
				snprintf(b->etag, sizeof b->etag, "%s", m->etag);
				snprintf(b->uid, sizeof b->uid, "%s", uid);
				b->hash = item_hash(s, uid, m->href);
				b->deleting = b->stale = false;
			}
			ret |= PIM_ENTRIES;
			break;
		}
		case M_GONE: {
			struct base *b = base_find(p, m->href);
			p->cdirty = true;
			if (b && b->deleting) {
				base_drop(p, m->href);
				store_orig_drop(s, m->href);
				break;
			}
			if (b && b->pending)
				break; /* a change made here is on its way: the later one, and it decides */
			struct entry *w = p->watch ? store_get(s, p->watch) : NULL;
			if (w && !strcmp(w->item, m->href)) {
				/* its page is open: it stays until the person answers (FR-015) */
				base_drop(p, m->href);
				snprintf(p->gone, sizeof p->gone, "%s", m->href);
				snprintf(s->hold, sizeof s->hold, "%s", m->href);
				ret |= PIM_GONE | PIM_SAVE;
				break;
			}
			if (b && *b->uid && item_hash(s, b->uid, m->href) != b->hash) {
				/* deleted elsewhere, changed here since: made again with the next save */
				base_drop(p, m->href);
				items_move(s, NULL, m->href, "", NULL);
				ret |= PIM_SAVE;
				break;
			}
			store_drop_item(s, m->href);
			base_drop(p, m->href);
			ret |= PIM_ENTRIES;
			break;
		}
		case M_READY:
			p->ready = true;
			box_replay(p, false);
			store_pim_replay(s);
			ret |= PIM_ENTRIES | PIM_SAVE;
			break;
		case M_CACHED:
			p->cdirty = p->cdirty || m->del; /* some of it isn't the store's any more */
			/* changes an earlier run left, to what it held: shown with it */
			box_replay(p, true);
			store_pim_replay_early(s);
			ret |= PIM_ENTRIES;
			break;
		case M_SENT: {
			p->cdirty = true;
			struct base *b = base_find(p, m->href);
			box_done(p, m->href, m->del, m->hash);
			if (b && b->pending)
				b->pending--;
			if (m->del) {
				if (b && b->deleting && !b->again) {
					base_drop(p, m->href);
					store_orig_drop(s, m->href);
				} else if (b && b->deleting) /* made again here meanwhile: a new object */
					b->deleting = false, b->again = false, b->etag[0] = 0, b->hash = 0, ret |= PIM_SAVE;
			} else if (b) {
				snprintf(b->etag, sizeof b->etag, "%s", m->etag);
				if (b->hash != m->hash) /* (a hash of 0: refused meanwhile) */
					b->hash = m->hash;
				store_item_sent(s, m->href, m->text);
				b->stale = b->stale || m->merged;
				if (b->stale && m->text && item_hash(s, b->uid, m->href) == b->hash) {
					/* another app's changes with it: shown now */
					char uid[PL_UID];
					if (store_take_item(s, m->coll, m->href, m->text, uid, sizeof uid))
						b->hash = item_hash(s, uid, m->href), b->again = b->stale = false;
					ret |= PIM_ENTRIES;
				}
				if (b->again)
					b->again = false, ret |= PIM_SAVE;
			}
			break;
		}
		case M_REFUSED: {
			struct base *b = base_find(p, m->href);
			box_done(p, m->href, m->del, m->hash);
			if (b) {
				if (b->pending)
					b->pending--;
				if (!m->del && !*b->etag && *b->uid && !refused(p, b->uid)) {
					/* a new object the store doesn't take: its entries stay here, in the
					 * journal, and aren't offered again in this run */
					p->refused = g_renew(hrefs, p->refused, p->nrefused + 1);
					snprintf(p->refused[p->nrefused++], PL_HREF, "%s", b->uid);
				}
				b->hash = 0; /* the store's version comes next and is taken */
				b->deleting = false, b->again = false;
			}
			break;
		}
		}
		msg_free(m);
		m = nx;
	}
	if (p->cdirty && p->ready && p->cache[0] && (!p->cwritten || g_get_monotonic_time() - p->cwritten > 60 * G_USEC_PER_SEC)) {
		struct cacheop *o = g_new0(struct cacheop, 1);
		o->p = p, o->t = cache_text(p);
		p->cdirty = false;
		g_atomic_int_set(&p->cwriting, 1);
		p->cwritten = g_get_monotonic_time();
		g_main_context_invoke(p->ctx, w_cache, o);
	}
	return ret;
}

void pim_watch(struct pim *p, uint32_t id)
{
	if (p)
		p->watch = id;
}

void pim_gone_answer(struct pim *p, bool keep)
{
	if (!p || !p->gone[0])
		return;
	struct store *s = p->s;
	if (keep) /* written again as it is: a new object, sent with the next save */
		items_move(s, NULL, p->gone, "", NULL);
	else
		store_drop_item(s, p->gone);
	p->gone[0] = 0;
	s->hold[0] = 0;
}

int pim_fd(const struct pim *p)
{
	return p->efd;
}

bool pim_ready(const struct pim *p)
{
	return p->ready;
}

bool pim_idle(const struct pim *p)
{
	g_mutex_lock((GMutex *)&p->lock);
	bool q = p->head == NULL;
	g_mutex_unlock((GMutex *)&p->lock);
	return q && g_atomic_int_get((gint *)&p->inflight) == 0;
}

/* the account service is on this session: running, or started when called */
static bool on_bus(GDBusConnection *bus)
{
	GError *err = NULL;
	GVariant *v = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
						  "NameHasOwner", g_variant_new("(s)", NAME), G_VARIANT_TYPE("(b)"),
						  G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &err);
	gboolean has = FALSE;
	if (v) {
		g_variant_get(v, "(b)", &has);
		g_variant_unref(v);
	}
	g_clear_error(&err);
	if (has)
		return true;
	v = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
					"ListActivatableNames", NULL, G_VARIANT_TYPE("(as)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &err);
	g_clear_error(&err);
	if (!v)
		return false;
	GVariantIter *it;
	const char *n;
	g_variant_get(v, "(as)", &it);
	while (!has && g_variant_iter_next(it, "&s", &n))
		has = !strcmp(n, NAME);
	g_variant_iter_free(it);
	g_variant_unref(v);
	return has;
}

struct pim *pim_open(struct store *s, const char *datadir)
{
	const char *off = getenv("GLASSINE_PLANNER_PIM");
	if (off && !strcmp(off, "off"))
		return NULL;
	GError *err = NULL;
	GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &err);
	g_clear_error(&err);
	if (!bus)
		return NULL;
	if (!on_bus(bus)) {
		g_object_unref(bus);
		return NULL;
	}
	struct pim *p = g_new0(struct pim, 1);
	p->s = s;
	p->bus = bus;
	snprintf(p->outbox, sizeof p->outbox, "%s/pim-outbox", datadir);
	snprintf(p->cache, sizeof p->cache, "%s/pim.cache", datadir);
	g_mkdir_with_parents(datadir, 0700);
	p->efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
	g_mutex_init(&p->lock);
	p->ctx = g_main_context_new();
	p->loop = g_main_loop_new(p->ctx, FALSE);
	s->pim = true;
	s->push = push;
	s->push_ud = p;
	p->th = g_thread_new("planner-pim", worker, p);
	return p;
}

void pim_close(struct pim *p)
{
	if (!p)
		return;
	g_main_loop_quit(p->loop);
	g_main_context_wakeup(p->ctx);
	g_thread_join(p->th);
	if (p->ready && (p->cdirty || p->cwriting) && p->cache[0]) {
		GString *t = cache_text(p);
		cache_put(p->cache, t);
		g_string_free(t, TRUE);
	}
	g_main_loop_unref(p->loop);
	g_main_context_unref(p->ctx);
	g_object_unref(p->bus);
	for (struct msg *m = p->head; m;) {
		struct msg *n = m->next;
		msg_free(m);
		m = n;
	}
	g_mutex_clear(&p->lock);
	close(p->efd);
	g_free(p->auth);
	if (p->kn)
		g_hash_table_destroy(p->kn);
	if (p->bi)
		g_hash_table_destroy(p->bi);
	g_free(p->colls);
	g_free(p->b);
	g_free(p->replayed);
	if (p->s->push_ud == p)
		p->s->push = NULL, p->s->push_ud = NULL;
	g_free(p);
}

/* the store refused a new object of this UID (a journal object tried once, FR-024) */
bool pim_refused_uid(const struct pim *p, const char *uid)
{
	return refused(p, uid);
}
