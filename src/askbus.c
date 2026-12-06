// SPDX-License-Identifier: GPL-2.0-or-later
/* Ask's client of the search service (ask.h): the bus calls, in a thread of their own. One thread with
 * a connection of its own does every call that waits for the service, and hands what came back to the
 * planner's thread in a queue (an eventfd wakes its poll), as pim.c does. The planner's thread alone reads
 * and changes the store. */
#include "ask.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

#include <gio/gio.h>

/* ---- the client: the bus calls, in a thread of their own ---- */

#define BUS_NAME "org.glassine.Search1"
#define BUS_PATH "/org/glassine/Search1"
#define BUS_IFACE "org.glassine.Search1"
#define CLIENT_IFACE "org.glassine.Search1.Client"
#define CHUNK_DOCS 500
#define CHUNK_BYTES 3500000
#define T_QUERY 8000
#define T_SUBMIT 30000
#define T_SHORT 5000
#define T_ACTIVATE 25000 /* the bus's own default: a service that exits when idle is started by the call, and given this long */
#define IDLE_GAP_US (10 * G_USEC_PER_SEC) /* after this long without an answer the service may have exited: the next call may start it */

/* ST_GONE: definitely not there (no bus, no activatable service, no model). ST_FAILED: it is (or may be) there and the
 * call did not work (no answer in time, a refusal the planner does not know): not "gone" (spec 003 FR-048) */
enum { ST_OK, ST_GONE, ST_REFUSED, ST_ABORT, ST_UNKNOWN, ST_FAILED };
enum { R_QUERY, R_JOB, R_FINISH, R_RESUB };
enum { Q_QUERY, Q_JOB, Q_FINISH };

struct res {
	int kind, status;
	uint32_t seq;
	struct ask_plan *plan; /* R_JOB: back to the planner's thread, which owns it */
	int nsent;
	bool removed_ok, finish_needed;
	struct ask_hit hit[ASK_MAX];
	int nhit;
	struct ask_state st;
	char coll[80], reason[16];
	struct res *next;
};

struct req {
	struct ask *A;
	int kind;
	uint32_t seq;
	char question[ASK_QUESTION_CHARS * 4 + 4];
	struct ask_plan *plan;
};

struct ask {
	struct store *s;
	struct ask_idx idx;
	bool off;
	int efd;
	GMutex lock;
	struct res *head, *tail;
	gint writing;
	/* the thread's */
	GThread *th;
	GMainContext *ctx;
	GMainLoop *loop;
	GDBusConnection *bus;
	guint reg;
	guint own;
	bool made;
	gint64 tried;
	gint64 last_ok;            /* when a call last got its answer (0: none since the connection was made) */
	char appid[128], path[160];
	char err[200];             /* the service's last words of refusal (the thread's) */
	/* the planner's thread's */
	uint32_t seq;
	uint32_t asked;
	char question[ASK_QUESTION_CHARS * 4 + 4];
	bool busy;                 /* a batch is on its way */
	struct ask_plan *flight;
	bool resub, resub_model;   /* a resubmission is wanted (the service asked, or its state said so) */
	bool finish;               /* FinishReread follows a reread */
	long long finish_at;
	int finish_tries;
	long long unavail_until;
	long long empty_try_s;     /* when an empty index last looked for documents to hand over */
	long long now_s;           /* the planner's clock at its last tick (what a batch that came back is dated) */
	int retry_s;               /* FinishReread tried again after this many seconds (30; $GLASSINE_PLANNER_ASK_RETRY_S) */
};

static void post(struct ask *A, struct res *r)
{
	g_mutex_lock(&A->lock);
	if (A->tail)
		A->tail->next = r;
	else
		A->head = r;
	A->tail = r;
	g_mutex_unlock(&A->lock);
	uint64_t one = 1;
	ssize_t w = write(A->efd, &one, sizeof one);
	(void)w;
}

static void path_of(const char *app, char *o, size_t n)
{
	size_t k = 0;
	if (n < 2)
		return;
	o[k++] = '/';
	for (; *app && k + 1 < n; app++)
		o[k++] = *app == '.' ? '/' : *app == '-' ? '_' : *app;
	o[k] = 0;
}

static const char CLIENT_XML[] =
	"<node><interface name='" CLIENT_IFACE "'><method name='ResubmitRequested'>"
	"<arg type='s' name='collection' direction='in'/><arg type='s' name='reason' direction='in'/>"
	"</method></interface></node>";

static void on_method(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *method,
		      GVariant *params, GDBusMethodInvocation *inv, gpointer ud)
{
	struct ask *A = ud;
	if (!strcmp(method, "ResubmitRequested")) {
		const char *coll = "", *why = "";
		g_variant_get(params, "(&s&s)", &coll, &why);
		struct res *r = calloc(1, sizeof *r);
		if (r) {
			r->kind = R_RESUB;
			snprintf(r->coll, sizeof r->coll, "%s", coll);
			snprintf(r->reason, sizeof r->reason, "%s", why);
			post(A, r);
		}
	}
	g_dbus_method_invocation_return_value(inv, NULL);
}

static const GDBusInterfaceVTable VT = { on_method, NULL, NULL, { 0 } };

/* the thread's connection, made (again) when there is none: a private one, the session bus's */
static GDBusConnection *wk_bus(struct ask *A)
{
	if (A->off)
		return NULL;
	if (A->bus && !g_dbus_connection_is_closed(A->bus))
		return A->bus;
	if (A->bus) {
		g_object_unref(A->bus);
		A->bus = NULL;
		A->made = false;
		A->reg = A->own = 0;
		A->last_ok = 0;
	}
	gint64 now = g_get_monotonic_time();
	if (A->tried && now - A->tried < 2 * G_USEC_PER_SEC)
		return NULL;
	A->tried = now;
	GError *err = NULL;
	char *addr = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, NULL, &err);
	if (!addr) {
		fprintf(stderr, "glassine-planner: search: no session bus: %s\n", err ? err->message : "?");
		g_clear_error(&err);
		return NULL;
	}
	A->bus = g_dbus_connection_new_for_address_sync(addr, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
								G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL, &err);
	g_free(addr);
	if (!A->bus) {
		fprintf(stderr, "glassine-planner: search: cannot connect to the session bus: %s\n", err ? err->message : "?");
		g_clear_error(&err);
		return NULL;
	}
	g_dbus_connection_set_exit_on_close(A->bus, FALSE);
	/* where the service calls us (Search1.Client); a second planner just doesn't get the name */
	GDBusNodeInfo *ni = g_dbus_node_info_new_for_xml(CLIENT_XML, NULL);
	if (ni) {
		A->reg = g_dbus_connection_register_object(A->bus, A->path, ni->interfaces[0], &VT, A, NULL, NULL);
		g_dbus_node_info_unref(ni);
	}
	A->own = g_bus_own_name_on_connection(A->bus, A->appid, G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE, NULL, NULL, NULL, NULL);
	return A->bus;
}

/* what a failed call means. The bus names GLib knows (ServiceUnknown, NoReply, Spawn*) come as a GDBusError, the
 * service's own (org.glassine.Search1.Error.*) as remote errors. *retry: worth one more try (the service was being
 * started, or went away as it was asked) */
static int classify(GError *e, bool *retry)
{
	*retry = false;
	if (!e)
		return ST_FAILED;
	if (g_error_matches(e, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN)) {
		/* "was not provided by any .service files" / "not activatable": nothing starts it. Anything else (an
		 * activation that failed, the name released as the call went) may pass */
		if (strstr(e->message, "not provided by any .service") || strstr(e->message, "not activatable"))
			return ST_GONE;
		*retry = true;
		return ST_FAILED;
	}
	if (g_error_matches(e, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) || g_error_matches(e, G_DBUS_ERROR, G_DBUS_ERROR_NO_REPLY) ||
	    g_error_matches(e, G_DBUS_ERROR, G_DBUS_ERROR_TIMED_OUT) || g_error_matches(e, G_DBUS_ERROR, G_DBUS_ERROR_TIMEOUT) ||
	    g_error_matches(e, G_IO_ERROR, G_IO_ERROR_CLOSED) || g_error_matches(e, G_DBUS_ERROR, G_DBUS_ERROR_DISCONNECTED) ||
	    (e->domain == G_DBUS_ERROR && e->code >= G_DBUS_ERROR_SPAWN_EXEC_FAILED && e->code <= G_DBUS_ERROR_SPAWN_FAILED)) {
		*retry = true;
		return ST_FAILED;
	}
	if (g_dbus_error_is_remote_error(e)) {
		char *n = g_dbus_error_get_remote_error(e);
		int st = ST_FAILED; /* a refusal the planner does not know is not "the service is not there" */
		if (n && !strcmp(n, "org.glassine.Search1.Error.UnknownCollection"))
			st = ST_UNKNOWN;
		else if (n && (!strcmp(n, "org.glassine.Search1.Error.InvalidArgument") ||
			       !strcmp(n, "org.glassine.Search1.Error.TextTooLarge")))
			st = ST_REFUSED;
		else if (n && !strcmp(n, "org.glassine.Search1.Error.ModelUnavailable"))
			st = ST_GONE; /* a service that cannot answer is as none (FR-048) */
		g_free(n);
		return st;
	}
	return ST_FAILED;
}

static int wk_call(struct ask *A, const char *method, GVariant *params, GVariant **out, int ms)
{
	GDBusConnection *b = wk_bus(A);
	if (!b) {
		g_variant_ref_sink(params);
		g_variant_unref(params);
		return ST_GONE; /* no bus (logged by wk_bus) */
	}
	g_variant_ref_sink(params);
	int st = ST_FAILED;
	/* the service exits when idle and the bus starts it with the call: the first call after the connection was
	 * made, or after a quiet while, is given the time a start takes; and one try more if it went the way of a start */
	for (int attempt = 0; attempt < 2; attempt++) {
		gint64 now = g_get_monotonic_time();
		bool cold = !A->last_ok || now - A->last_ok > IDLE_GAP_US;
		int tmo = cold && ms < T_ACTIVATE ? T_ACTIVATE : ms;
		GError *err = NULL;
		GVariant *r = g_dbus_connection_call_sync(b, BUS_NAME, BUS_PATH, BUS_IFACE, method, params, NULL, G_DBUS_CALL_FLAGS_NONE, tmo,
							  NULL, &err);
		bool retry = false;
		if (r) {
			A->last_ok = g_get_monotonic_time();
			A->err[0] = 0;
			if (out)
				*out = r;
			else
				g_variant_unref(r);
			g_variant_unref(params);
			return ST_OK;
		}
		st = classify(err, &retry);
		snprintf(A->err, sizeof A->err, "%s", err ? err->message : "");
		char *name = !err ? NULL : g_dbus_error_is_remote_error(err) ? g_dbus_error_get_remote_error(err) : g_dbus_error_encode_gerror(err);
		fprintf(stderr, "glassine-planner: search: %s failed after %d ms (try %d, %s): %s: %s\n", method,
			(int)((g_get_monotonic_time() - now) / 1000), attempt + 1, st == ST_GONE ? "gone" : st == ST_FAILED ? "failed" : "refused",
			name ? name : "?", A->err);
		g_free(name);
		bool closed = err && (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CLOSED) || g_dbus_connection_is_closed(b));
		g_clear_error(&err);
		A->last_ok = 0;
		if (!retry || attempt)
			break;
		if (closed && !(b = wk_bus(A))) { /* the bus itself went: a new connection or none */
			st = ST_GONE;
			break;
		}
		if (ms > T_SHORT)
			ms = T_SHORT; /* the first try had its time; the second is for a start that was in the way */
	}
	if (out)
		*out = NULL;
	g_variant_unref(params);
	return st;
}

static int wk_make(struct ask *A)
{
	if (A->made)
		return ST_OK;
	int st = wk_call(A, "MakeCollection", g_variant_new("(ss)", ASK_COLLECTION, ""), NULL, T_SHORT);
	A->made = st == ST_OK;
	return st;
}

static void get_state(GVariant *d, struct ask_state *st)
{
	gint64 v;
	gboolean b;
	memset(st, 0, sizeof *st);
	if (g_variant_lookup(d, "read", "x", &v))
		st->read = v;
	if (g_variant_lookup(d, "waiting", "x", &v))
		st->waiting = v;
	if (g_variant_lookup(d, "lost", "x", &v))
		st->lost = v;
	if (g_variant_lookup(d, "resubmit_requested", "b", &b))
		st->resub = b;
	st->ok = true;
}

static GVariant *meta_of(const struct ask_doc *d)
{
	GVariantBuilder m;
	g_variant_builder_init(&m, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&m, "{sv}", "day", g_variant_new_string(d->day));
	g_variant_builder_add(&m, "{sv}", "kind", g_variant_new_string(d->kind));
	if (d->ev[0])
		g_variant_builder_add(&m, "{sv}", "event", g_variant_new_string(d->ev));
	return g_variant_builder_end(&m);
}

/* the batch, a chunk at a time: the service takes a whole chunk or none of it. Between two chunks
 * the person may have begun to write (FR-047): then it stops, and what is left waits for the next time */
static void wk_job(struct ask *A, struct res *r, struct ask_plan *p)
{
	r->plan = p;
	r->status = ST_OK;
	int mk = wk_make(A);
	if (mk != ST_OK) {
		r->status = mk;
		return;
	}
	int i = 0;
	while (i < p->nchg) {
		if (g_atomic_int_get(&A->writing)) {
			r->status = ST_ABORT;
			return;
		}
		GVariantBuilder docs, opts;
		g_variant_builder_init(&docs, G_VARIANT_TYPE("a(sssa{sv})"));
		g_variant_builder_init(&opts, G_VARIANT_TYPE("a{sv}"));
		if (p->reread)
			g_variant_builder_add(&opts, "{sv}", "reread", g_variant_new_boolean(TRUE));
		int k = 0;
		size_t bytes = 0;
		while (i + k < p->nchg && k < CHUNK_DOCS) {
			const struct ask_doc *d = &p->docs[p->chg[i + k]];
			size_t tl = strlen(d->text);
			if (k && bytes + tl > CHUNK_BYTES)
				break;
			bytes += tl;
			g_variant_builder_add(&docs, "(sss@a{sv})", d->key, d->text, "unknown", meta_of(d));
			k++;
		}
		int st = wk_call(A, "Submit", g_variant_new("(s@a(sssa{sv})@a{sv})", ASK_COLLECTION, g_variant_builder_end(&docs),
							    g_variant_builder_end(&opts)), NULL, T_SUBMIT);
		if (st == ST_UNKNOWN) {
			A->made = false;
			st = ST_GONE;
		}
		if (st != ST_OK) {
			r->status = st;
			return;
		}
		i += k;
		r->nsent = i;
	}
	/* what is no longer a document goes (FR-044) */
	int g = 0;
	r->removed_ok = true;
	while (g < p->ngone) {
		if (g_atomic_int_get(&A->writing)) {
			r->status = ST_ABORT;
			r->removed_ok = false;
			return;
		}
		GVariantBuilder ids;
		g_variant_builder_init(&ids, G_VARIANT_TYPE("as"));
		int k = 0;
		while (g + k < p->ngone && k < CHUNK_DOCS)
			g_variant_builder_add(&ids, "s", p->gone[g + k++]);
		int st = wk_call(A, "RemoveDocuments", g_variant_new("(s@as)", ASK_COLLECTION, g_variant_builder_end(&ids)), NULL, T_SHORT);
		if (st != ST_OK) {
			r->status = st;
			r->removed_ok = false;
			return;
		}
		g += k;
	}
	if (p->reread)
		r->finish_needed = true;
}

static void wk_query(struct ask *A, struct res *r, const struct req *q)
{
	r->seq = q->seq;
	r->status = ST_GONE;
	for (int tries = 0; tries < 2; tries++) {
		int mk = wk_make(A);
		if (mk != ST_OK) {
			r->status = mk;
			return;
		}
		GVariant *out = NULL;
		int st = wk_call(A, "Query", g_variant_new("(ssu@a{sv})", ASK_COLLECTION, q->question, (guint)ASK_MAX,
							   g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0)), &out, T_QUERY);
		if (st == ST_UNKNOWN) {
			A->made = false;
			continue;
		}
		r->status = st;
		if (st != ST_OK)
			return;
		GVariant *rs = g_variant_get_child_value(out, 0), *state = g_variant_get_child_value(out, 1);
		GVariantIter it;
		g_variant_iter_init(&it, rs);
		const char *id;
		double score;
		GVariant *meta;
		while (r->nhit < ASK_MAX && g_variant_iter_next(&it, "(&sd@a{sv})", &id, &score, &meta)) {
			snprintf(r->hit[r->nhit].key, ASK_KEY, "%s", id);
			r->hit[r->nhit++].score = score;
			g_variant_unref(meta);
		}
		get_state(state, &r->st);
		g_variant_unref(rs);
		g_variant_unref(state);
		g_variant_unref(out);
		return;
	}
}

/* FinishReread, once the service has read what was resubmitted (it refuses before) */
static void wk_finish(struct ask *A, struct res *r)
{
	r->status = ST_GONE;
	GVariant *out = NULL;
	int is = wk_call(A, "IndexState", g_variant_new("(s)", ASK_COLLECTION), &out, T_SHORT);
	if (is != ST_OK) {
		r->status = is;
		return;
	}
	GVariant *d = g_variant_get_child_value(out, 0);
	get_state(d, &r->st);
	g_variant_unref(d);
	g_variant_unref(out);
	if (r->st.waiting > 0) {
		r->status = ST_REFUSED; /* still being read: later */
		return;
	}
	int st = wk_call(A, "FinishReread", g_variant_new("(s)", ASK_COLLECTION), NULL, T_SHORT);
	if (st == ST_REFUSED && !strstr(A->err, "waiting"))
		st = ST_OK; /* "no re-read is in progress": there is nothing to finish */
	r->status = st;
}

static gboolean wk_run(gpointer ud)
{
	struct req *q = ud;
	struct ask *A = q->A;
	struct res *r = calloc(1, sizeof *r);
	if (r) {
		if (q->kind == Q_QUERY) {
			if (q->plan) { /* "only when I ask": what changed goes first */
				struct res *j = calloc(1, sizeof *j);
				if (j) {
					j->kind = R_JOB;
					wk_job(A, j, q->plan);
					post(A, j);
				}
				q->plan = NULL;
			}
			r->kind = R_QUERY;
			wk_query(A, r, q);
		} else if (q->kind == Q_JOB) {
			r->kind = R_JOB;
			wk_job(A, r, q->plan);
		} else {
			r->kind = R_FINISH;
			wk_finish(A, r);
		}
		post(A, r);
	} else if (q->plan) {
		ask_plan_free(q->plan);
		free(q->plan);
	}
	free(q);
	return G_SOURCE_REMOVE;
}

static gpointer wk_thread(gpointer ud)
{
	struct ask *A = ud;
	g_main_context_push_thread_default(A->ctx);
	wk_bus(A);
	g_main_loop_run(A->loop);
	if (A->bus) {
		if (A->own)
			g_bus_unown_name(A->own);
		if (A->reg)
			g_dbus_connection_unregister_object(A->bus, A->reg);
		g_dbus_connection_close_sync(A->bus, NULL, NULL);
		g_object_unref(A->bus);
	}
	g_main_context_pop_thread_default(A->ctx);
	return NULL;
}

struct ask *ask_open(struct store *s)
{
	struct ask *A = calloc(1, sizeof *A);
	if (!A)
		return NULL;
	A->s = s;
	A->efd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
	if (A->efd < 0) {
		free(A);
		return NULL;
	}
	const char *id = getenv("GLASSINE_PLANNER_APP_ID"), *off = getenv("GLASSINE_PLANNER_SEARCH");
	snprintf(A->appid, sizeof A->appid, "%s", id && *id ? id : ASK_APP_ID);
	path_of(A->appid, A->path, sizeof A->path);
	A->off = off && !strcmp(off, "off");
	const char *rs = getenv("GLASSINE_PLANNER_ASK_RETRY_S");
	A->retry_s = rs && *rs ? atoi(rs) : 30;
	ask_idx_load(&A->idx, s->dir);
	g_mutex_init(&A->lock);
	A->ctx = g_main_context_new();
	A->loop = g_main_loop_new(A->ctx, FALSE);
	A->th = g_thread_new("planner-ask", wk_thread, A);
	return A;
}

static gboolean wk_quit(gpointer loop)
{
	g_main_loop_quit(loop);
	return G_SOURCE_REMOVE;
}

void ask_close(struct ask *A)
{
	if (!A)
		return;
	/* queued in the thread's context: a quit sent before the loop runs is not lost */
	g_main_context_invoke(A->ctx, wk_quit, A->loop);
	g_thread_join(A->th);
	g_main_loop_unref(A->loop);
	g_main_context_unref(A->ctx);
	for (struct res *r = A->head; r;) {
		struct res *n = r->next;
		if (r->plan) {
			ask_plan_free(r->plan);
			free(r->plan);
		}
		free(r);
		r = n;
	}
	if (A->flight) {
		ask_plan_free(A->flight);
		free(A->flight);
	}
	ask_idx_free(&A->idx);
	g_mutex_clear(&A->lock);
	close(A->efd);
	free(A);
}

int ask_fd(const struct ask *A)
{
	return A->efd;
}

void ask_set_writing(struct ask *A, bool on)
{
	g_atomic_int_set(&A->writing, on ? 1 : 0);
}

/* hand a request to the thread */
static void send_req(struct ask *A, int kind, uint32_t seq, const char *question, struct ask_plan *plan)
{
	struct req *q = calloc(1, sizeof *q);
	if (!q) {
		if (plan) {
			ask_plan_free(plan);
			free(plan);
		}
		return;
	}
	q->A = A, q->kind = kind, q->seq = seq, q->plan = plan;
	if (question)
		snprintf(q->question, sizeof q->question, "%s", question);
	g_main_context_invoke(A->ctx, wk_run, q);
}

/* a batch for the thread: the plan, which it owns until it comes back */
static bool send_plan(struct ask *A, struct store *s, bool all, bool reread)
{
	struct ask_plan *p = calloc(1, sizeof *p);
	if (!p)
		return false;
	ask_plan_make(s, &A->idx, all, p);
	p->reread = reread;
	if (!p->nchg && !p->ngone && !reread) {
		ask_plan_free(p);
		free(p);
		return false;
	}
	A->busy = true;
	send_req(A, Q_JOB, 0, NULL, p);
	return true;
}

void ask_tick(struct ask *A, struct store *s, const struct ask_env *env)
{
	ask_set_writing(A, env->writing);
	A->now_s = env->now_s;
	if (A->off || A->busy || env->writing || env->now_s < A->unavail_until)
		return;
	if (A->finish && env->now_s >= A->finish_at) { /* a resubmission waits to be finished */
		A->busy = true;
		send_req(A, Q_FINISH, 0, NULL, NULL);
		return;
	}
	if (A->resub && ask_resub_ok(env->idle_ms, env->charging)) {
		A->resub = false;
		if (!send_plan(A, s, true, A->resub_model) && A->idx.n > 0) {
			A->idx.last = env->now_s;
			ask_idx_save(&A->idx);
		}
		return;
	}
	/* an index holding nothing is due at once, whatever the interval (not "only when I ask"): the
	 * first documents do not wait a day. Looked for at most once a minute */
	bool empty = env->mode != 3 && A->idx.n == 0 && env->now_s - A->empty_try_s >= 60;
	if (empty || ask_due(env->mode, A->idx.last, env->now_s, env->idle_ms, env->charging)) {
		if (empty)
			A->empty_try_s = env->now_s;
		/* nothing changed: the index is as up to date as it was. An empty index with nothing to
		 * hand over is not "up to date": it keeps looking */
		if (!send_plan(A, s, false, false) && A->idx.n > 0) {
			A->idx.last = env->now_s;
			ask_idx_save(&A->idx);
		}
	}
}

uint32_t ask_begin(struct ask *A, struct store *s, uint32_t id, const struct ask_env *env)
{
	struct entry *e = store_get(s, id);
	char q[ASK_QUESTION_CHARS * 4 + 4];
	if (!e || !e->f.value || !ask_question(e->f.value, q, sizeof q))
		return 0;
	if (env)
		A->now_s = env->now_s;
	A->seq++;
	A->asked = id;
	snprintf(A->question, sizeof A->question, "%s", q);
	struct ask_plan *p = NULL;
	if (env && env->mode == 3 && !A->off && !A->busy) { /* "only when I ask": what changed goes first */
		p = calloc(1, sizeof *p);
		if (p) {
			ask_plan_make(s, &A->idx, false, p);
			if (!p->nchg && !p->ngone) {
				ask_plan_free(p);
				free(p);
				p = NULL;
			} else
				A->busy = true;
		}
	}
	if (A->off) { /* no service, by choice: the answer is at once */
		struct res *r = calloc(1, sizeof *r);
		if (r) {
			r->kind = R_QUERY, r->seq = A->seq, r->status = ST_GONE;
			post(A, r);
		}
		return A->seq;
	}
	send_req(A, Q_QUERY, A->seq, q, p);
	return A->seq;
}

static void apply_job(struct ask *A, struct res *r)
{
	struct ask_plan *p = r->plan;
	if (p) {
		for (int i = 0; i < r->nsent && i < p->nchg; i++) {
			const struct ask_doc *d = &p->docs[p->chg[i]];
			ask_idx_put(&A->idx, d->key, d->hash, d->dayn);
		}
		if (r->status == ST_OK && r->removed_ok)
			for (int i = 0; i < p->ngone; i++)
				ask_idx_del(&A->idx, p->gone[i]);
	}
	if (r->status == ST_OK) {
		A->idx.last = A->now_s ? A->now_s : (long long)time(NULL);
		if (r->finish_needed)
			A->finish = true, A->finish_at = 0, A->finish_tries = 0;
	} else if (r->status != ST_ABORT) { /* no service, or one that refuses: not again for a while */
		A->unavail_until = (A->now_s ? A->now_s : (long long)time(NULL)) + A->retry_s * 20LL; /* 10 minutes */
		if (p && p->reread) /* the resubmission is still wanted */
			A->resub = true, A->resub_model = true;
	}
	ask_idx_save(&A->idx);
	if (p) {
		ask_plan_free(p);
		free(p);
	}
	A->busy = false;
}

int ask_dispatch(struct ask *A, struct store *s, struct ask_note *note)
{
	int ev = 0;
	uint64_t n;
	ssize_t w = read(A->efd, &n, sizeof n);
	(void)w;
	for (;;) {
		g_mutex_lock(&A->lock);
		struct res *r = A->head;
		if (r && !(A->head = r->next))
			A->tail = NULL;
		g_mutex_unlock(&A->lock);
		if (!r)
			break;
		switch (r->kind) {
		case R_JOB:
			apply_job(A, r);
			ev |= AE_INDEX;
			break;
		case R_FINISH:
			if (r->status == ST_OK)
				A->finish = false;
			else if (r->status == ST_REFUSED && ++A->finish_tries < 240)
				A->finish_at = (A->now_s ? A->now_s : (long long)time(NULL)) + A->retry_s; /* still being read: again soon */
			else
				A->finish = false;
			A->busy = false;
			ev |= AE_INDEX;
			break;
		case R_RESUB:
			if (!strcmp(r->coll, ASK_COLLECTION)) { /* FR-047: handed over when the device is idle or charging */
				A->resub = true;
				A->resub_model = !strcmp(r->reason, "model");
			}
			break;
		case R_QUERY:
			if (r->seq == A->seq && note) { /* any older question's answer is dropped */
				uint32_t seq = r->seq;
				if (r->status == ST_OK) {
					note->seq = seq;
					ask_note_build(s, r->hit, r->nhit, &r->st, A->asked, ask_idx_newest(&A->idx), note);
					if (r->st.read == 0 && r->st.waiting == 0 && A->idx.n > 0) {
						/* the service holds no documents though we think it has them (collection
						 * made anew, service reinstalled): start over, due at once */
						ask_idx_clear(&A->idx);
						ask_idx_save(&A->idx);
					}
					if (r->st.resub || r->st.lost > 0) { /* the service says what it needs (FR-047) */
						A->resub = true;
						A->resub_model = r->st.resub;
					}
				} else {
					memset(note, 0, sizeof *note);
					note->seq = seq, note->asked = A->asked, note->how = r->status == ST_FAILED ? AH_FAILED : AH_MISSING,
					note->shown = ASK_PAGE;
					note->foot_day = 0;
				}
				snprintf(note->question, sizeof note->question, "%s", A->question);
				ev |= AE_NOTE;
			}
			break;
		}
		free(r);
	}
	return ev;
}

int ask_serve(struct ask *A, struct store *s, const struct ask_env *env, struct ask_serve *st, long long first_ms, long long max_ms)
{
	if (!st->t0_ms)
		st->t0_ms = env->now_ms;
	ask_dispatch(A, s, NULL);
	ask_tick(A, s, env);
	if (A->resub || A->finish || A->busy)
		st->seen = true;
	else if (st->seen)
		return ASK_SERVE_DONE;
	long long run = env->now_ms - st->t0_ms;
	if (run >= max_ms || (!st->seen && run >= first_ms))
		return ASK_SERVE_GAVE_UP;
	return ASK_SERVE_WAIT;
}

int ask_foot(const struct ask *A)
{
	return ask_idx_newest((struct ask_idx *)&A->idx);
}

uint32_t ask_seq(const struct ask *A)
{
	return A->seq;
}

const char *ask_last_question(const struct ask *A)
{
	return A->question;
}

bool ask_busy(const struct ask *A)
{
	return A->busy;
}

bool ask_resub_pending(const struct ask *A)
{
	return A->resub || A->finish;
}

long long ask_last(const struct ask *A)
{
	return A->idx.last;
}
