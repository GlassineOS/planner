// SPDX-License-Identifier: GPL-2.0-or-later
/* The planner's client of the search service (spec 003 FR-040 to FR-048, SC-005, SC-006), against
 * a stand-in for org.glassine.Search1 on a private session bus (test/search.sh; the real service,
 * GlassineOS/search, has the same interface: org.glassine.Search1.xml). The stand-in keeps the texts
 * it is handed (the real service keeps none) so it can answer by words, and records every call.
 *   test_askbus bus     the stand-in on the bus (run under dbus-run-session)
 *   test_askbus absent  no service, no bus: Ask says so, everything else carries on
 * Checks: the question asked is the entry's last 300 characters without a trailing question mark;
 * at most 8 results of the answer are shown, never the asked entry, ids looked up in the store; the
 * index goes in batches at the set interval, never while the person writes (also between two chunks),
 * only on Ask when set so; the service's request to resubmit is answered when idle; FinishReread
 * is tried again until the service has read the documents; the note arrives within 3 s. */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <gio/gio.h>

#include "../src/ask.h"
#include "../src/journal.h"
#include "t.h"

static long long ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

/* ---- the stand-in service ---- */

struct sdoc {
	char *id, *text, *lang, *day, *kind, *ev;
};

static struct {
	GMutex lock;
	GThread *th;
	GMainContext *ctx;
	GMainLoop *loop;
	GDBusConnection *bus;
	guint own;
	bool owned;
	GPtrArray *docs; /* struct sdoc * */
	/* the record */
	int nsubmit, nquery, nremove, nfinish, nmake, nstate;
	int chunk[64], nchunk;
	long long chunk_at[64];
	int reread_submits;
	char last_query[2048];
	char removed[64][ASK_KEY];
	int nremoved;
	GPtrArray *meta_seen;
	/* behaviour */
	int finish_refusals;  /* FinishReread: the first n times the documents are still being read */
	int state_waiting;    /* IndexState says so this many times */
	bool kill_on_query;
	bool weird_on_query;  /* an error the planner does not know */
	struct ask *on_first_chunk; /* the person starts to write while the first chunk is accepted */
	long long query_delay_ms;
	long long fake_read;  /* -1: the number of documents */
	bool give_nothing;
	char fixed_hit[ASK_KEY];
} SS;

static const char SEARCH_XML[] =
	"<node><interface name='org.glassine.Search1'>"
	"<method name='MakeCollection'><arg type='s' direction='in'/><arg type='s' direction='in'/></method>"
	"<method name='Submit'><arg type='s' direction='in'/><arg type='a(sssa{sv})' direction='in'/><arg type='a{sv}' direction='in'/><arg type='a{sv}' direction='out'/></method>"
	"<method name='RemoveDocuments'><arg type='s' direction='in'/><arg type='as' direction='in'/><arg type='x' direction='out'/></method>"
	"<method name='Query'><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='u' direction='in'/><arg type='a{sv}' direction='in'/>"
	"<arg type='a(sda{sv})' direction='out'/><arg type='a{sv}' direction='out'/></method>"
	"<method name='IndexState'><arg type='s' direction='in'/><arg type='a{sv}' direction='out'/></method>"
	"<method name='FinishReread'><arg type='s' direction='in'/><arg type='a{sv}' direction='out'/></method>"
	"</interface></node>";

static void sdoc_free(gpointer p)
{
	struct sdoc *d = p;
	free(d->id), free(d->text), free(d->lang), free(d->day), free(d->kind), free(d->ev);
	free(d);
}

static GVariant *state_var(void)
{
	GVariantBuilder b;
	g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&b, "{sv}", "read", g_variant_new_int64(SS.fake_read >= 0 ? SS.fake_read : (gint64)SS.docs->len));
	g_variant_builder_add(&b, "{sv}", "waiting", g_variant_new_int64(SS.state_waiting > 0 ? SS.state_waiting : 0));
	g_variant_builder_add(&b, "{sv}", "lost", g_variant_new_int64(0));
	g_variant_builder_add(&b, "{sv}", "resubmit_requested", g_variant_new_boolean(FALSE));
	return g_variant_builder_end(&b);
}

static double score_of(const char *q, const char *text)
{
	char *lt = g_utf8_strdown(text, -1), *lq = g_utf8_strdown(q, -1);
	char **w = g_strsplit_set(lq, " ,.;:!?\n", -1);
	int n = 0, hit = 0;
	for (int i = 0; w[i]; i++) {
		if (strlen(w[i]) < 3)
			continue;
		n++;
		hit += strstr(lt, w[i]) != NULL;
	}
	g_strfreev(w);
	g_free(lt), g_free(lq);
	return n ? (double)hit / n : 0;
}

static void on_call(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *method, GVariant *params,
		    GDBusMethodInvocation *inv, gpointer ud)
{
	g_mutex_lock(&SS.lock);
	if (!strcmp(method, "MakeCollection")) {
		SS.nmake++;
		g_mutex_unlock(&SS.lock);
		g_dbus_method_invocation_return_value(inv, NULL);
		return;
	}
	if (!strcmp(method, "Submit")) {
		const char *coll;
		GVariant *docs, *opts;
		g_variant_get(params, "(&s@a(sssa{sv})@a{sv})", &coll, &docs, &opts);
		gboolean reread = FALSE;
		g_variant_lookup(opts, "reread", "b", &reread);
		SS.nsubmit++;
		SS.reread_submits += reread;
		GVariantIter it;
		g_variant_iter_init(&it, docs);
		const char *id, *text, *lang;
		GVariant *meta;
		int k = 0;
		while (g_variant_iter_next(&it, "(&s&s&s@a{sv})", &id, &text, &lang, &meta)) {
			struct sdoc *d = calloc(1, sizeof *d);
			const char *day = "", *kind = "", *ev = "";
			g_variant_lookup(meta, "day", "&s", &day);
			g_variant_lookup(meta, "kind", "&s", &kind);
			g_variant_lookup(meta, "event", "&s", &ev);
			d->id = strdup(id), d->text = strdup(text), d->lang = strdup(lang), d->day = strdup(day), d->kind = strdup(kind), d->ev = strdup(ev);
			for (guint i = 0; i < SS.docs->len; i++)
				if (!strcmp(((struct sdoc *)SS.docs->pdata[i])->id, id)) {
					g_ptr_array_remove_index(SS.docs, i);
					break;
				}
			g_ptr_array_add(SS.docs, d);
			g_variant_unref(meta);
			k++;
		}
		if (SS.nchunk < 64)
			SS.chunk[SS.nchunk] = k, SS.chunk_at[SS.nchunk++] = ms();
		g_variant_unref(docs), g_variant_unref(opts);
		struct ask *first = SS.on_first_chunk;
		SS.on_first_chunk = NULL;
		g_mutex_unlock(&SS.lock);
		if (first) /* the pen goes down while the batch is on its way */
			ask_set_writing(first, true);
		GVariantBuilder r;
		g_variant_builder_init(&r, G_VARIANT_TYPE("a{sv}"));
		g_variant_builder_add(&r, "{sv}", "accepted", g_variant_new_int64(k));
		g_variant_builder_add(&r, "{sv}", "skipped", g_variant_new_int64(0));
		g_dbus_method_invocation_return_value(inv, g_variant_new("(@a{sv})", g_variant_builder_end(&r)));
		return;
	}
	if (!strcmp(method, "RemoveDocuments")) {
		GVariant *ids;
		const char *coll;
		g_variant_get(params, "(&s@as)", &coll, &ids);
		SS.nremove++;
		GVariantIter it;
		g_variant_iter_init(&it, ids);
		const char *id;
		gint64 n = 0;
		while (g_variant_iter_next(&it, "&s", &id)) {
			if (SS.nremoved < 64)
				snprintf(SS.removed[SS.nremoved++], ASK_KEY, "%s", id);
			for (guint i = 0; i < SS.docs->len; i++)
				if (!strcmp(((struct sdoc *)SS.docs->pdata[i])->id, id)) {
					g_ptr_array_remove_index(SS.docs, i);
					n++;
					break;
				}
		}
		g_variant_unref(ids);
		g_mutex_unlock(&SS.lock);
		g_dbus_method_invocation_return_value(inv, g_variant_new("(x)", n));
		return;
	}
	if (!strcmp(method, "Query")) {
		const char *coll, *text;
		guint limit;
		GVariant *flt;
		g_variant_get(params, "(&s&su@a{sv})", &coll, &text, &limit, &flt);
		SS.nquery++;
		snprintf(SS.last_query, sizeof SS.last_query, "%s", text);
		long long delay = SS.query_delay_ms;
		bool kill = SS.kill_on_query, weird = SS.weird_on_query;
		GArray *sc = g_array_new(FALSE, FALSE, sizeof(double));
		GPtrArray *ord = g_ptr_array_new();
		/* by words: the best first (the asked entry's own text is the best answer: it is returned too) */
		GPtrArray *tmp = g_ptr_array_new();
		for (guint i = 0; i < SS.docs->len; i++) {
			struct sdoc *d = SS.docs->pdata[i];
			double s = score_of(text, d->text);
			if (s > 0 && !SS.give_nothing)
				g_ptr_array_add(tmp, d), g_array_append_val(sc, s);
		}
		for (guint i = 0; i < tmp->len; i++) /* selection by score, stable */
			g_ptr_array_add(ord, NULL);
		guint done = 0;
		bool *used = calloc(tmp->len + 1, 1);
		while (done < tmp->len) {
			int best = -1;
			for (guint i = 0; i < tmp->len; i++)
				if (!used[i] && (best < 0 || g_array_index(sc, double, i) > g_array_index(sc, double, best)))
					best = (int)i;
			used[best] = true;
			ord->pdata[done++] = tmp->pdata[best];
		}
		GVariantBuilder rs;
		g_variant_builder_init(&rs, G_VARIANT_TYPE("a(sda{sv})"));
		guint put = 0;
		if (SS.fixed_hit[0]) /* an id the planner no longer has */
			g_variant_builder_add(&rs, "(sd@a{sv})", SS.fixed_hit, 0.01, g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0)), put++;
		for (guint i = 0; i < ord->len && put < limit; i++, put++) {
			struct sdoc *d = ord->pdata[i];
			double s = score_of(text, d->text);
			g_variant_builder_add(&rs, "(sd@a{sv})", d->id, s, g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
		}
		GVariant *state = state_var();
		free(used);
		g_ptr_array_free(tmp, TRUE);
		g_ptr_array_free(ord, TRUE);
		g_array_free(sc, TRUE);
		g_mutex_unlock(&SS.lock);
		if (delay)
			g_usleep(delay * 1000);
		if (weird) {
			g_dbus_method_invocation_return_dbus_error(inv, "org.glassine.Search1.Error.SomethingNew", "an error from a newer service");
			return;
		}
		if (kill) {
			g_dbus_method_invocation_return_dbus_error(inv, "org.glassine.Search1.Error.ModelUnavailable", "no model installed");
			return;
		}
		g_dbus_method_invocation_return_value(inv, g_variant_new("(@a(sda{sv})@a{sv})", g_variant_builder_end(&rs), state));
		return;
	}
	if (!strcmp(method, "IndexState")) {
		SS.nstate++;
		GVariant *st = state_var();
		if (SS.state_waiting > 0)
			SS.state_waiting--;
		g_mutex_unlock(&SS.lock);
		g_dbus_method_invocation_return_value(inv, g_variant_new("(@a{sv})", st));
		return;
	}
	if (!strcmp(method, "FinishReread")) {
		SS.nfinish++;
		bool refuse = SS.finish_refusals > 0;
		if (refuse)
			SS.finish_refusals--;
		g_mutex_unlock(&SS.lock);
		if (refuse)
			g_dbus_method_invocation_return_dbus_error(inv, "org.glassine.Search1.Error.InvalidArgument",
								   "resubmitted documents are still waiting to be read");
		else
			g_dbus_method_invocation_return_value(inv, g_variant_new("(@a{sv})", g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0)));
		return;
	}
	g_mutex_unlock(&SS.lock);
	g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.DBus.Error.UnknownMethod", "no such method");
}

static const GDBusInterfaceVTable SVT = { on_call, NULL, NULL, { 0 } };

static void on_acquired(GDBusConnection *c, const char *name, gpointer ud)
{
	g_mutex_lock(&SS.lock);
	SS.owned = true;
	g_mutex_unlock(&SS.lock);
}

static gpointer ss_thread(gpointer ud)
{
	g_main_context_push_thread_default(SS.ctx);
	char *addr = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	SS.bus = g_dbus_connection_new_for_address_sync(addr, G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
							      G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL, NULL);
	g_free(addr);
	GDBusNodeInfo *ni = g_dbus_node_info_new_for_xml(SEARCH_XML, NULL);
	g_dbus_connection_register_object(SS.bus, "/org/glassine/Search1", ni->interfaces[0], &SVT, NULL, NULL, NULL);
	g_dbus_node_info_unref(ni);
	SS.own = g_bus_own_name_on_connection(SS.bus, "org.glassine.Search1", G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE, on_acquired, NULL, NULL, NULL);
	g_main_loop_run(SS.loop);
	g_bus_unown_name(SS.own);
	g_dbus_connection_close_sync(SS.bus, NULL, NULL);
	g_object_unref(SS.bus);
	SS.bus = NULL;
	g_main_context_pop_thread_default(SS.ctx);
	return NULL;
}

static void ss_start(void)
{
	SS.owned = false;
	SS.ctx = g_main_context_new();
	SS.loop = g_main_loop_new(SS.ctx, FALSE);
	SS.th = g_thread_new("standin", ss_thread, NULL);
	for (int i = 0; i < 500 && !SS.owned; i++)
		g_usleep(10000);
}

static void ss_stop(void)
{
	g_main_loop_quit(SS.loop);
	g_thread_join(SS.th);
	g_main_loop_unref(SS.loop);
	g_main_context_unref(SS.ctx);
	SS.owned = false;
}

static void ss_reset(void)
{
	g_mutex_lock(&SS.lock);
	g_ptr_array_set_size(SS.docs, 0);
	SS.nsubmit = SS.nquery = SS.nremove = SS.nfinish = SS.nmake = SS.nstate = 0;
	SS.nchunk = 0, SS.reread_submits = 0, SS.nremoved = 0;
	SS.last_query[0] = 0;
	SS.finish_refusals = SS.state_waiting = 0;
	SS.kill_on_query = SS.weird_on_query = false, SS.on_first_chunk = NULL, SS.query_delay_ms = 0, SS.fake_read = -1, SS.give_nothing = false;
	SS.fixed_hit[0] = 0;
	g_mutex_unlock(&SS.lock);
}

/* the service calls the planner (Search1.Client): a method call to the app's own bus name */
static void ss_resubmit(const char *coll, const char *why)
{
	GError *err = NULL;
	GVariant *r = g_dbus_connection_call_sync(SS.bus, "org.glassine.PlannerTest", "/org/glassine/PlannerTest", "org.glassine.Search1.Client",
						  "ResubmitRequested", g_variant_new("(ss)", coll, why), NULL, G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &err);
	if (r)
		g_variant_unref(r);
	g_clear_error(&err);
}

/* ---- the planner's side ---- */

static struct store S;
static struct ask *A;
static char dir[64];
static long long clock_s;

static void fresh(void)
{
	snprintf(dir, sizeof dir, "/tmp/plaskb.XXXXXX");
	if (!mkdtemp(dir))
		exit(2);
	store_init(&S, dir);
	A = ask_open(&S);
	clock_s = (long long)time(NULL);
}

static void gone(void)
{
	char p[128];
	ask_close(A);
	A = NULL;
	store_free(&S);
	snprintf(p, sizeof p, "%s/ask.idx", dir);
	unlink(p);
	rmdir(dir);
}

static struct ask_env env(int mode, bool writing, long long idle_ms, bool charging)
{
	return (struct ask_env){ ms(), clock_s, writing, idle_ms, charging, mode };
}

static struct ask_note NOTE;
static bool got_note;

/* the planner's loop for up to wait ms: what comes is dispatched. stop: a note, a batch taken, or nothing */
static int pump(int wait, bool until_note, bool until_idx)
{
	long long end = ms() + wait;
	int all = 0;
	while (ms() < end) {
		struct pollfd f = { ask_fd(A), POLLIN, 0 };
		poll(&f, 1, 20);
		int ev = ask_dispatch(A, &S, &NOTE);
		if (ev & AE_NOTE)
			got_note = true;
		all |= ev;
		if ((until_note && (all & AE_NOTE)) || (until_idx && (all & AE_INDEX)))
			break;
	}
	return all;
}

static struct entry *write_entry(int day, const char *text, long long begun, uint32_t ev)
{
	struct fmake mk = { E_JOURNAL, { P_DAY, day }, "", (int)ev };
	struct pl_point pt[2] = { { 2, 20, 0.5f, 0 }, { 40, 21, 0.5f, 8 } };
	uint32_t id = 0;
	struct entry *x = field_stroke(&S, &id, 0, &mk, 1, pt, 2);
	if (!x)
		return NULL;
	x->age = begun;
	field_value(&S, &id, 0, text, NULL, 0, NULL, 0, "st", 2);
	return x;
}

static void fill(int n, int day)
{
	for (int i = 0; i < n; i++) {
		char t[120];
		snprintf(t, sizeof t, "entry %d about the garden shed number %d and the hinges", i, i * 7);
		write_entry(day - i % 20, t, 1000 + i, 0);
	}
}

static void hand_over(int mode, int *calls)
{
	/* a tick, then the planner's loop until the batch has been taken */
	struct ask_env e = env(mode, false, 0, false);
	ask_tick(A, &S, &e);
	pump(5000, false, true);
	if (calls)
		*calls = SS.nsubmit;
}

int main(int argc, char **argv)
{
	setenv("GLASSINE_PLANNER_TODAY", "2026-03-11", 1);
	setenv("GLASSINE_PLANNER_APP_ID", "org.glassine.PlannerTest", 1);
	setenv("GLASSINE_PLANNER_ASK_RETRY_S", "1", 1);
	setenv("GLASSINE_PLANNER_CHARGING", "0", 1);
	int day = day_today();
	bool absent = argc > 1 && !strcmp(argv[1], "absent");

	if (absent) {
		/* ---- no service (and no bus): Ask says so in the note, everything else keeps working (FR-048, Scenario 7) ---- */
		fresh();
		CHECK(A != NULL);
		struct entry *q = write_entry(day, "when did I last go to the dentist?", 100, 0);
		struct entry *blank = write_entry(day, "", 200, 0);
		fill(3, day);
		struct ask_env e = env(0, false, 0, false);
		CHECK_INT(ask_begin(A, &S, blank ? blank->id : 99999, &e), 0); /* no reading, no question */
		uint32_t seq = ask_begin(A, &S, q->id, &e);
		CHECK(seq != 0);
		long long t0 = ms();
		pump(3000, true, false);
		CHECK(got_note && NOTE.seq == seq && NOTE.how == AH_MISSING);
		CHECK(ms() - t0 < 3000);
		CHECK_STR(NOTE.question, "when did I last go to the dentist");
		/* a batch is tried when due, fails, and the planner goes on */
		ask_tick(A, &S, &e);
		pump(3000, false, true);
		CHECK(!ask_busy(A));
		CHECK_INT(ask_last(A), 0); /* nothing was brought up to date */
		ask_tick(A, &S, &e); /* not again at once: the service is away for a while */
		CHECK(!ask_busy(A));
		/* still alive, still answering */
		got_note = false;
		CHECK(ask_begin(A, &S, q->id, &e) != 0);
		pump(3000, true, false);
		CHECK(got_note && NOTE.how == AH_MISSING);
		gone();
		/* switched off by choice: the answer is at once */
		setenv("GLASSINE_PLANNER_SEARCH", "off", 1);
		fresh();
		q = write_entry(day, "something to ask about?", 100, 0);
		got_note = false;
		CHECK(ask_begin(A, &S, q->id, &e) != 0);
		pump(1000, true, false);
		CHECK(got_note && NOTE.how == AH_MISSING);
		gone();
		unsetenv("GLASSINE_PLANNER_SEARCH");
		/* the activation file the service's call needs when the planner is not running (search 001 FR-022) */
		{
			FILE *f = fopen("data/org.glassine.Planner.service", "r");
			char ln[512], name[128] = "", exec[512] = "";
			CHECK(f != NULL);
			while (f && fgets(ln, sizeof ln, f)) {
				ln[strcspn(ln, "\n")] = 0;
				if (!strncmp(ln, "Name=", 5))
					snprintf(name, sizeof name, "%s", ln + 5);
				if (!strncmp(ln, "Exec=", 5))
					snprintf(exec, sizeof exec, "%s", ln + 5);
			}
			if (f)
				fclose(f);
			CHECK_STR(name, ASK_APP_ID); /* the name the service calls */
			CHECK(strstr(exec, "glassine-planner --resubmit") != NULL);
			/* as the app: through the launch helper under the same id, and without it all the same */
			CHECK(strstr(exec, "glassine-app-run " ASK_APP_ID " /usr/bin/glassine-planner --resubmit") != NULL);
			CHECK(strstr(exec, "fi; exec /usr/bin/glassine-planner --resubmit") != NULL);
			/* the desktop entry is named after the app id: the launcher starts the planner under it */
			CHECK(access("data/" ASK_APP_ID ".desktop", R_OK) == 0);
		}
		return t_done("askbus");
	}

	g_mutex_init(&SS.lock);
	SS.docs = g_ptr_array_new_with_free_func(sdoc_free);
	SS.fake_read = -1;
	if (argc > 2 && !strcmp(argv[1], "serve")) {
		/* what the bus starts when the planner calls a service that is not running: it takes its time to come up
		 * (the model loading), serves for a while and exits, as the real one does when idle */
		g_usleep(atoi(argv[2]) * 1000);
		ss_start();
		g_usleep(10 * G_USEC_PER_SEC);
		ss_stop();
		return 0;
	}
	ss_start();
	CHECK(SS.owned);

	/* ---- the first batch: one collection, every document with its date, kind and (a note) its event ---- */
	{
		ss_reset();
		fresh();
		struct entry *ev = store_add(&S, E_EVENT, (struct period){ P_DAY, day });
		field_set_value(&ev->f, "dentist check", NULL, 0);
		ev->start = 9 * 60, ev->end = 10 * 60;
		struct entry *q = write_entry(day, "when did I last go to the dentist? and the garden shed?", 9000, 0);
		struct entry *nt = write_entry(day - 1, "a quick visit, no new fillings", 8000, ev->id);
		struct entry *td = store_add(&S, E_TODO, (struct period){ P_DAY, day });
		field_set_value(&td->f, "order floss", NULL, 0);
		CHECK(q && nt && td);
		int calls = 0;
		hand_over(0, &calls);
		CHECK_INT(calls, 1);
		CHECK_INT(SS.nmake, 1);
		CHECK_INT((int)SS.docs->len, 4);
		bool note_ok = false, ev_ok = false;
		for (guint i = 0; i < SS.docs->len; i++) {
			struct sdoc *d = SS.docs->pdata[i];
			CHECK_STR(d->lang, "unknown");
			if (!strcmp(d->kind, "note"))
				note_ok = !strcmp(d->ev, ev->uid) && !strcmp(d->day, "2026-03-10");
			if (!strcmp(d->kind, "event"))
				ev_ok = !strcmp(d->text, "dentist check") && !strcmp(d->day, "2026-03-11");
		}
		CHECK(note_ok && ev_ok);
		CHECK(ask_last(A) > 0);
		CHECK_INT(ask_foot(A), day);
		/* nothing changed: at the next interval nothing goes */
		clock_s += 24 * 3600 + 5;
		hand_over(0, &calls);
		CHECK_INT(calls, 1);
		/* the index's file holds ids and hashes, never words */
		char p[128], buf[8192] = "";
		snprintf(p, sizeof p, "%s/ask.idx", dir);
		FILE *f = fopen(p, "r");
		CHECK(f != NULL);
		size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
		buf[n] = 0;
		if (f)
			fclose(f);
		CHECK(!strstr(buf, "dentist") && !strstr(buf, "floss") && !strstr(buf, "fillings"));
		gone();
	}

	/* ---- Ask: the question, at most 8 results, never the asked entry, ids from the store (FR-040 to FR-045, SC-005) ---- */
	{
		ss_reset();
		fresh();
		struct entry *q = write_entry(day, "where did I put the hinges for the garden shed?", 9000, 0);
		fill(14, day - 1);
		struct entry *other = write_entry(day - 30, "xylophone quartz", 10, 0);
		(void)other;
		hand_over(0, NULL);
		CHECK_INT((int)SS.docs->len, 16);
		/* an id the planner doesn't have, in the answer: left out */
		snprintf(SS.fixed_hit, sizeof SS.fixed_hit, "ffffffffffffffff");
		got_note = false;
		long long t0 = ms();
		struct ask_env e = env(0, false, 0, false);
		uint32_t seq = ask_begin(A, &S, q->id, &e);
		CHECK(seq != 0);
		pump(3000, true, false);
		long long took = ms() - t0;
		CHECK(got_note && NOTE.seq == seq);
		CHECK(took < 3000); /* SC-005 */
		CHECK_STR(SS.last_query, "where did I put the hinges for the garden shed"); /* the entry's reading, the mark off */
		CHECK_INT(NOTE.how, AH_RESULTS);
		CHECK_INT(NOTE.n, 14); /* the asked entry (the stand-in's best hit) and the unknown id are not among them */
		CHECK_INT(ask_note_shown(&NOTE), 8);
		CHECK(ask_note_more(&NOTE));
		for (int i = 0; i < NOTE.n; i++) {
			CHECK(NOTE.row[i].id != q->id);
			struct entry *x = store_get(&S, NOTE.row[i].id);
			CHECK(x && x->kind == E_JOURNAL);
			CHECK_STR(NOTE.row[i].kind, "Entry");
		}
		CHECK_INT(NOTE.foot_day, day);
		/* a question over 300 characters: its last 300 */
		char longq[900] = "";
		for (int i = 0; i < 60; i++)
			strcat(longq, i == 59 ? "hinges shed? " : "word0123 ");
		struct entry *lq = write_entry(day, longq, 9100, 0);
		got_note = false;
		ask_begin(A, &S, lq->id, &e);
		pump(3000, true, false);
		CHECK(strlen(SS.last_query) >= 299 && strlen(SS.last_query) <= 300); /* the last 300 (a space at the cut is not kept) */
		CHECK(strstr(longq, SS.last_query) != NULL && SS.last_query[strlen(SS.last_query) - 1] == 'd');
		/* asked again before the answer: the first answer is dropped */
		SS.query_delay_ms = 300;
		got_note = false;
		uint32_t s1 = ask_begin(A, &S, q->id, &e), s2 = ask_begin(A, &S, lq->id, &e);
		CHECK(s2 == s1 + 1);
		pump(3000, true, false);
		pump(800, false, false);
		CHECK(got_note && NOTE.seq == s2 && ask_seq(A) == s2);
		SS.query_delay_ms = 0;
		/* nothing related; the index empty */
		SS.give_nothing = true;
		got_note = false;
		ask_begin(A, &S, q->id, &e);
		pump(3000, true, false);
		CHECK_INT(NOTE.how, AH_NOTHING);
		SS.fake_read = 0;
		got_note = false;
		ask_begin(A, &S, q->id, &e);
		pump(3000, true, false);
		CHECK_INT(NOTE.how, AH_EMPTY);
		SS.fake_read = -1;
		SS.give_nothing = false;
		/* a service that cannot answer (no model): the same as none */
		SS.kill_on_query = true;
		got_note = false;
		ask_begin(A, &S, q->id, &e);
		pump(3000, true, false);
		CHECK_INT(NOTE.how, AH_MISSING);
		SS.kill_on_query = false;
		/* the service goes away: Ask says so; it comes back: Ask answers again, nothing else changed */
		ss_stop();
		got_note = false;
		ask_begin(A, &S, q->id, &e);
		pump(3000, true, false);
		CHECK_INT(NOTE.how, AH_MISSING);
		ss_start();
		got_note = false;
		ask_begin(A, &S, q->id, &e);
		pump(3000, true, false);
		CHECK_INT(NOTE.how, AH_RESULTS);
		/* an error the planner does not know: the service is there, so it is not "isn't there" */
		SS.weird_on_query = true;
		got_note = false;
		ask_begin(A, &S, q->id, &e);
		pump(3000, true, false);
		CHECK_INT(NOTE.how, AH_FAILED);
		SS.weird_on_query = false;
		gone();
	}

	/* ---- a service the bus starts with the call, slower than the old 5 s (it exits when idle): the first call waits for it ---- */
	{
		ss_reset();
		ss_stop();
		const char *xdg = getenv("XDG_DATA_HOME");
		char exe[512], dirp[600], file[700];
		ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
		exe[n > 0 ? n : 0] = 0;
		snprintf(dirp, sizeof dirp, "%s/dbus-1/services", xdg ? xdg : "");
		snprintf(file, sizeof file, "%s/org.glassine.Search1.service", dirp);
		FILE *f = xdg && *xdg && n > 0 ? fopen(file, "w") : NULL;
		if (f) { /* the test's own XDG_DATA_HOME (test/search.sh): the bus watches it */
			fprintf(f, "[D-BUS Service]\nName=org.glassine.Search1\nExec=%s serve 7000\n", exe);
			fclose(f);
			g_usleep(500000);
			fresh();
			struct entry *q = write_entry(day, "where did I put the hinges for the garden shed?", 9000, 0);
			struct ask_env e = env(0, false, 0, false);
			got_note = false;
			long long t0 = ms();
			CHECK(ask_begin(A, &S, q->id, &e) != 0);
			pump(20000, true, false);
			long long took = ms() - t0;
			CHECK(took > 6000); /* it did wait for the start */
			CHECK(got_note && NOTE.how != AH_MISSING && NOTE.how != AH_FAILED);
			gone();
			unlink(file);
			g_usleep(11 * G_USEC_PER_SEC); /* the started one exits */
		} else
			printf("(no XDG_DATA_HOME for the bus: the slow start is not tried)\n");
		/* nothing activatable and nothing running: "isn't there", at once */
		fresh();
		struct entry *q = write_entry(day, "something to ask about?", 100, 0);
		struct ask_env e = env(0, false, 0, false);
		got_note = false;
		long long t0 = ms();
		CHECK(ask_begin(A, &S, q->id, &e) != 0);
		pump(10000, true, false);
		CHECK_INT(NOTE.how, AH_MISSING);
		CHECK(ms() - t0 < 3000);
		gone();
		ss_start();
	}

	/* ---- batches at the interval, never while writing (FR-047, SC-006) ---- */
	{
		ss_reset();
		fresh();
		fill(5, day);
		/* writing: nothing goes, however long it lasts and whatever is due */
		for (int i = 0; i < 20; i++) {
			struct ask_env e = env(0, true, 0, false);
			e.now_s += i * 86400;
			ask_tick(A, &S, &e);
			pump(20, false, false);
		}
		CHECK_INT(SS.nsubmit, 0);
		CHECK_INT(SS.nmake, 0);
		CHECK(!ask_busy(A));
		/* the pen lifts: the batch goes, all in one call */
		hand_over(0, NULL);
		CHECK_INT(SS.nsubmit, 1);
		CHECK_INT(SS.chunk[0], 5);
		/* single strokes between two intervals: one batch at the interval, not one per stroke */
		write_entry(day, "one more about the shed", 5000, 0);
		write_entry(day, "and another about the shed", 5001, 0);
		clock_s += 3600;
		hand_over(0, NULL); /* daily: not yet */
		CHECK_INT(SS.nsubmit, 1);
		clock_s += 24 * 3600;
		hand_over(0, NULL);
		CHECK_INT(SS.nsubmit, 2);
		CHECK_INT(SS.chunk[1], 2);
		/* hourly */
		write_entry(day, "a third about the shed", 5002, 0);
		clock_s += 3599;
		hand_over(2, NULL);
		CHECK_INT(SS.nsubmit, 2);
		clock_s += 2;
		hand_over(2, NULL);
		CHECK_INT(SS.nsubmit, 3);
		/* on idle or charging */
		write_entry(day, "a fourth about the shed", 5003, 0);
		clock_s += 3600;
		struct ask_env e = env(1, false, 1000, false);
		ask_tick(A, &S, &e);
		pump(300, false, false);
		CHECK_INT(SS.nsubmit, 3); /* not idle, not charging */
		e = env(1, false, ASK_IDLE_MS, false);
		ask_tick(A, &S, &e);
		pump(5000, false, true);
		CHECK_INT(SS.nsubmit, 4);
		/* only when asked: never by itself, on Ask what changed goes first */
		struct entry *q = write_entry(day, "where are the hinges for the shed?", 5004, 0);
		clock_s += 100 * 3600;
		e = env(3, false, ASK_IDLE_MS, true);
		ask_tick(A, &S, &e);
		pump(300, false, false);
		CHECK_INT(SS.nsubmit, 4);
		got_note = false;
		CHECK(ask_begin(A, &S, q->id, &e) != 0);
		pump(3000, true, false);
		CHECK_INT(SS.nsubmit, 5);
		CHECK_INT(NOTE.how, AH_RESULTS); /* it found the entry's neighbours: the batch went before the question */
		/* deleted: removed from the service at the next batch */
		struct entry *ge = write_entry(day, "to be deleted about the shed", 5005, 0);
		char gk[ASK_KEY];
		ask_key(ge, gk);
		clock_s += 24 * 3600 + 1;
		hand_over(0, NULL);
		store_delete(&S, ge->id);
		clock_s += 24 * 3600 + 1;
		hand_over(0, NULL);
		CHECK_INT(SS.nremoved, 1);
		CHECK_STR(SS.removed[0], gk);
		gone();
	}

	/* ---- the pen goes down between two chunks: the rest waits (SC-006) ---- */
	{
		ss_reset();
		fresh();
		for (int i = 0; i < 1100; i++) {
			struct entry *x = store_add(&S, E_TODO, (struct period){ P_DAY, day - i % 10 });
			char t[80];
			snprintf(t, sizeof t, "to-do number %d", i);
			field_set_value(&x->f, t, NULL, 0);
		}
		g_mutex_lock(&SS.lock);
		SS.on_first_chunk = A;
		g_mutex_unlock(&SS.lock);
		struct ask_env e = env(0, false, 0, false);
		ask_tick(A, &S, &e);
		pump(5000, false, true);
		CHECK_INT(SS.nsubmit, 1); /* the first chunk of 500 only */
		CHECK_INT(SS.chunk[0], 500);
		CHECK_INT(ask_last(A), 0); /* not brought up to date */
		e = env(0, true, 0, false);
		ask_tick(A, &S, &e);
		pump(200, false, false);
		CHECK_INT(SS.nsubmit, 1);
		hand_over(0, NULL); /* the pen up: what is left goes, only that */
		CHECK_INT(SS.nsubmit, 3);
		CHECK_INT(SS.chunk[1] + SS.chunk[2], 600);
		CHECK_INT((int)SS.docs->len, 1100);
		CHECK(ask_last(A) > 0);
		gone();
	}

	/* ---- an index that holds nothing is due at once; "up to date" needs something to be up to date with (FR-047) ---- */
	{
		ss_reset();
		fresh();
		int calls = 0;
		hand_over(0, &calls); /* no documents yet (nothing written, nothing recognised) */
		CHECK_INT(calls, 0);
		CHECK_INT(ask_last(A), 0); /* nothing was brought up to date */
		/* the index file as an old build left it: a pass done, no document in it */
		ask_close(A);
		char ip[128];
		snprintf(ip, sizeof ip, "%s/ask.idx", dir);
		FILE *f = fopen(ip, "w");
		CHECK(f != NULL);
		if (f) {
			fprintf(f, "ask-idx 1\nlast %lld\n", clock_s);
			fclose(f);
		}
		A = ask_open(&S);
		fill(4, day);
		clock_s += 61; /* "once a day", but the index is empty: at once */
		hand_over(0, &calls);
		CHECK_INT(calls, 1);
		CHECK_INT((int)SS.docs->len, 4);
		CHECK(ask_last(A) > 0);
		gone();

		/* only when I ask: never by itself, even when empty */
		ss_reset();
		fresh();
		fill(4, day);
		hand_over(3, &calls);
		CHECK_INT(calls, 0);
		gone();

		/* the service holds no documents though the index lists some: start over, due at once */
		ss_reset();
		fresh();
		fill(5, day);
		hand_over(0, &calls);
		CHECK_INT(calls, 1);
		struct entry *q = write_entry(day, "which hinges did I buy?", 100, 0);
		CHECK(q != NULL);
		hand_over(0, &calls); /* the question's own entry is new */
		g_mutex_lock(&SS.lock);
		g_ptr_array_set_size(SS.docs, 0); /* the collection made anew */
		SS.fake_read = 0;
		g_mutex_unlock(&SS.lock);
		struct ask_env e = env(0, false, 0, false);
		got_note = false;
		ask_begin(A, &S, q->id, &e);
		pump(3000, true, false);
		CHECK_INT(ask_last(A), 0);
		CHECK_INT(ask_foot(A), 0);
		SS.fake_read = -1;
		clock_s += 61;
		int before = SS.nsubmit;
		hand_over(0, &calls);
		CHECK(calls > before);
		CHECK_INT((int)SS.docs->len, 6);
		gone();
	}

	/* ---- the service asks for a resubmission (FR-047, search 001 FR-022) ---- */
	{
		ss_reset();
		fresh();
		fill(6, day);
		hand_over(0, NULL);
		CHECK_INT(SS.nsubmit, 1);
		g_usleep(300000); /* (the planner has the name by now) */
		ss_resubmit("someone-else", "model"); /* not our collection */
		pump(200, false, false);
		CHECK(!ask_resub_pending(A));
		ss_resubmit(ASK_COLLECTION, "model");
		pump(1000, false, false);
		CHECK(ask_resub_pending(A));
		/* it waits for the device to be idle or charging */
		struct ask_env e = env(3, false, 1000, false);
		ask_tick(A, &S, &e);
		pump(200, false, false);
		CHECK_INT(SS.nsubmit, 1);
		e = env(3, true, ASK_IDLE_MS, true); /* charging, but the person writes */
		ask_tick(A, &S, &e);
		pump(200, false, false);
		CHECK_INT(SS.nsubmit, 1);
		g_mutex_lock(&SS.lock);
		SS.state_waiting = 2; /* the service is still reading what it was given: FinishReread waits */
		SS.finish_refusals = 1;
		g_mutex_unlock(&SS.lock);
		e = env(3, false, ASK_IDLE_MS, false);
		ask_tick(A, &S, &e);
		pump(5000, false, true);
		CHECK_INT(SS.nsubmit, 2);
		CHECK_INT(SS.reread_submits, 1);
		CHECK_INT(SS.chunk[1], 6); /* every document, changed or not */
		/* FinishReread is asked again until the service has read them */
		for (int i = 0; i < 40 && ask_resub_pending(A); i++) {
			clock_s += 2;
			e = env(3, false, ASK_IDLE_MS, false);
			ask_tick(A, &S, &e);
			pump(200, false, false);
			g_usleep(100000);
		}
		CHECK(!ask_resub_pending(A));
		CHECK(SS.nfinish >= 2); /* refused once, then taken */
		/* the same by "restart": a plain resubmission, no reread */
		ss_resubmit(ASK_COLLECTION, "restart");
		pump(1000, false, false);
		e = env(3, false, ASK_IDLE_MS, false);
		ask_tick(A, &S, &e);
		pump(5000, false, true);
		CHECK_INT(SS.nsubmit, 3);
		CHECK_INT(SS.reread_submits, 1);
		gone();
	}

	/* ---- not running when the service asks: the activated run (glassine-planner --resubmit, ask_serve) ---- */
	{
		ss_reset();
		fresh();
		fill(6, day);
		struct ask_serve sv = { 0 };
		struct ask_env e = env(3, false, 0, false);
		CHECK_INT(ask_serve(A, &S, &e, &sv, 60000, 60000), ASK_SERVE_WAIT); /* no request yet */
		g_usleep(300000);
		ss_resubmit(ASK_COLLECTION, "model"); /* the bus would have started the run for this call */
		int r = ASK_SERVE_WAIT, steps = 0;
		/* not charging, nothing says idle: it waits, and hands nothing over */
		for (; steps < 15 && r == ASK_SERVE_WAIT; steps++) {
			g_usleep(40000);
			e = env(3, false, 0, false);
			r = ask_serve(A, &S, &e, &sv, 60000, 60000);
		}
		CHECK_INT(r, ASK_SERVE_WAIT);
		CHECK(sv.seen);
		CHECK_INT(SS.nsubmit, 0);
		/* charging: the documents go, with the reread, and it is done once FinishReread has taken */
		for (steps = 0; steps < 200 && r == ASK_SERVE_WAIT; steps++) {
			g_usleep(40000);
			clock_s += 2;
			e = env(3, false, 0, true);
			r = ask_serve(A, &S, &e, &sv, 60000, 60000);
		}
		CHECK_INT(r, ASK_SERVE_DONE);
		CHECK_INT(SS.nsubmit, 1);
		CHECK_INT(SS.reread_submits, 1);
		CHECK_INT(SS.chunk[0], 6);
		CHECK(SS.nfinish >= 1);
		gone();
		/* no request: it gives up (the bus started it for nothing) */
		ss_reset();
		fresh();
		struct ask_serve s2 = { 0 };
		e = env(3, false, 0, true);
		CHECK_INT(ask_serve(A, &S, &e, &s2, 100, 60000), ASK_SERVE_WAIT);
		g_usleep(150000);
		e = env(3, false, 0, true);
		CHECK_INT(ask_serve(A, &S, &e, &s2, 100, 60000), ASK_SERVE_GAVE_UP);
		CHECK_INT(SS.nsubmit, 0);
		gone();
	}

	ss_stop();
	return t_done("askbus");
}
