// SPDX-License-Identifier: GPL-2.0-or-later
/* The planner as a client of the person's store (spec 002; GlassineOS/pim spec 001), against a
 * real glassine-pim on the session bus (test/pim.sh starts one). Another app is played by
 * test/pim_peer.py, which reads and writes the store over CalDAV as any client does:
 *   - a new event goes to the store's default collection for events, as one calendar object;
 *   - an event another app puts arrives (the Changed signal) and shows;
 *   - a series and its exception are one object; a move to another calendar moves the object;
 *   - a delete here deletes the object; a delete elsewhere removes the entry, and with its
 *     page open it stays until the person answers (FR-015);
 *   - objects other apps made are written only when changed here (a save leaves their etags);
 *     the same UID in two calendars is two objects; an href with a space and an @ is one entry;
 *   - This and following, All and one deleted occurrence change the series' objects;
 *   - a change journalled by an instance that ended, and one left in the outbox, reach the
 *     store when the planner starts again;
 *   - planner.ics is neither read nor written.
 * test_pim none: no store on the bus: the planner keeps its own file. */
#include <poll.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../src/pim.h"
#include "../src/store.h"
#include "t.h"

static struct store S;
static struct pim *P;
static char dir[64];

static long long ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

/* the planner's loop, until cond holds (or 20 s): what comes is taken, saves happen */
static bool pump(bool (*cond)(void *), void *a)
{
	long long end = ms() + 20000;
	while (ms() < end) {
		struct pollfd f = { pim_fd(P), POLLIN, 0 };
		poll(&f, 1, 50);
		int r = pim_dispatch(P);
		if (r & PIM_SAVE)
			store_save(&S);
		if (cond(a))
			return true;
	}
	return false;
}

static bool is_ready(void *a)
{
	return pim_ready(P);
}

static bool is_idle(void *a)
{
	return pim_idle(P);
}

static struct entry *titled(const char *t)
{
	for (int i = 0; i < S.n; i++)
		if (S.e[i]->f.value && !strcmp(S.e[i]->f.value, t) && !S.e[i]->has_rid)
			return S.e[i];
	return NULL;
}

static bool has_title(void *a)
{
	return titled(a) != NULL;
}

static bool no_title(void *a)
{
	return titled(a) == NULL;
}

static bool has_cal(void *a)
{
	return store_cal(&S, a) != NULL;
}

/* the peer's output (NULL: it failed) */
static char *peer(const char *fmt, const char *a, const char *b)
{
	char cmd[1024];
	snprintf(cmd, sizeof cmd, "python3 test/pim_peer.py %s", fmt);
	char full[1200];
	snprintf(full, sizeof full, cmd, a ? a : "", b ? b : "");
	FILE *f = popen(full, "r");
	if (!f)
		return NULL;
	size_t n = 0, cap = 4096;
	char *o = malloc(cap);
	for (size_t k; (k = fread(o + n, 1, cap - n - 1, f)) > 0;) {
		n += k;
		if (cap - n < 2)
			o = realloc(o, cap *= 2);
	}
	o[n] = 0;
	if (pclose(f) != 0) {
		free(o);
		return NULL;
	}
	return o;
}

static int count(const char *t, const char *what)
{
	int n = 0;
	for (const char *p = t; p && (p = strstr(p, what)); p++)
		n++;
	return n;
}

static char *file(const char *path)
{
	FILE *f = fopen(path, "r");
	if (!f)
		return NULL;
	char *b = calloc(1, 1 << 16);
	fread(b, 1, (1 << 16) - 1, f);
	fclose(f);
	return b;
}

static void put_file(const char *path, const char *text)
{
	FILE *f = fopen(path, "w");
	fputs(text, f);
	fclose(f);
}

#define OLD \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//GlassineOS//Planner//EN\r\nBEGIN:VEVENT\r\n" \
	"UID:own-file-1@planner.glassine\r\nDTSTAMP:20270101T000000Z\r\nDTSTART:20270310T090000\r\n" \
	"DTEND:20270310T100000\r\nSUMMARY:from the own file\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"
#define SERIES \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Server//EN\r\nBEGIN:VEVENT\r\n" \
	"UID:standup-7@cloud.example.org\r\nDTSTAMP:20270101T000000Z\r\nDTSTART:20270301T081500Z\r\n" \
	"DTEND:20270301T083000Z\r\nRRULE:FREQ=DAILY;COUNT=20\r\nSUMMARY:standup\r\n" \
	"ATTENDEE;CN=Kai:mailto:kai@example.org\r\nEND:VEVENT\r\nBEGIN:VEVENT\r\n" \
	"UID:standup-7@cloud.example.org\r\nDTSTAMP:20270101T000000Z\r\nRECURRENCE-ID:20270303T081500Z\r\n" \
	"DTSTART:20270303T090000Z\r\nDTEND:20270303T091500Z\r\nSUMMARY:standup\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"
#define TODO \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Tasks//EN\r\nBEGIN:VTODO\r\n" \
	"UID:todo-1@tasks.example.org\r\nDTSTAMP:20270101T000000Z\r\nDUE;VALUE=DATE:20270310\r\n" \
	"SUMMARY:call the bank\r\nPRIORITY:5\r\nEND:VTODO\r\nEND:VCALENDAR\r\n"
#define SHARED(t) \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Server//EN\r\nBEGIN:VEVENT\r\n" \
	"UID:shared-1@example.org\r\nDTSTAMP:20270101T000000Z\r\nDTSTART:20270311T100000Z\r\n" \
	"DTEND:20270311T110000Z\r\nSUMMARY:" t "\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"
#define AWKWARD \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Desktop//EN\r\nBEGIN:VEVENT\r\n" \
	"UID:awkward@desktop.example.org\r\nDTSTAMP:20270101T000000Z\r\nDTSTART:20270312T100000Z\r\n" \
	"DTEND:20270312T110000Z\r\nSUMMARY:oddly named\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"
#define LEFT \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//GlassineOS//Planner//EN\r\nBEGIN:VEVENT\r\n" \
	"UID:left-1@planner.glassine\r\nDTSTAMP:20270101T000000Z\r\nX-GLASSINE-KIND:event\r\n" \
	"DTSTART:20270313T100000Z\r\nDTEND:20270313T110000Z\r\nSUMMARY:from the outbox\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"

/* an object of another app, put with the peer */
static void seed(const char *href, const char *text)
{
	char tmp[128];
	snprintf(tmp, sizeof tmp, "%s/seed.ics", dir);
	put_file(tmp, text);
	char *o = peer("put '%s' '%s'", href, tmp);
	CHECK(o != NULL);
	free(o);
}

/* the etags of a collection, as the peer reads them */
static char *etags(const char *coll)
{
	return peer("etags '%s'", coll, NULL);
}

/* the etag line of href in an etags listing */
static const char *etag_of(const char *list, const char *href, char *o, size_t n)
{
	*o = 0;
	size_t l = strlen(href);
	for (const char *p = list; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL)
		if (!strncmp(p, href, l) && p[l] == ' ')
			snprintf(o, n, "%.*s", (int)strcspn(p + l + 1, "\n"), p + l + 1);
	return o;
}

static int titled_n(const char *t)
{
	int k = 0;
	for (int i = 0; i < S.n; i++)
		k += S.e[i]->f.value && !strcmp(S.e[i]->f.value, t) && !S.e[i]->has_rid;
	return k;
}

#define PHONE \
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Example//Phone Calendar//EN\r\nBEGIN:VEVENT\r\n" \
	"UID:3F2A9C1E-77B0-4E1D-9A51-2C4D6B8E0F13\r\nDTSTAMP:20270301T080000Z\r\n" \
	"DTSTART;TZID=Europe/Berlin:20270312T143000\r\nDTEND;TZID=Europe/Berlin:20270312T151500\r\n" \
	"SUMMARY:dentist\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"

int main(int argc, char **argv)
{
	setenv("GLASSINE_PLANNER_TZ", "Europe/Berlin", 1);
	snprintf(dir, sizeof dir, "out/test-pim-XXXXXX");
	CHECK(mkdtemp(dir) != NULL);
	char ics[128];
	snprintf(ics, sizeof ics, "%s/planner.ics", dir);
	put_file(ics, OLD);
	store_init(&S, dir);

	if (argc > 1 && !strcmp(argv[1], "none")) {
		/* no store on this session: the planner's own file, as before */
		CHECK((P = pim_open(&S, dir)) == NULL);
		CHECK(!S.pim);
		CHECK(store_load(&S));
		CHECK(titled("from the own file") != NULL);
		store_free(&S);
		return t_done("pim none");
	}

	/* what other apps keep in the store before the planner starts */
	char *defev = peer("default event", NULL, NULL);
	CHECK(defev && *defev);
	if (!defev)
		return t_done("pim");
	defev[strcspn(defev, "\n")] = 0;
	char *o = peer("mkcal /me/team-test/ Team", NULL, NULL);
	CHECK(o != NULL);
	free(o);
	char h1[256], h2[256], h3[256], h4[256], h5[256];
	snprintf(h1, sizeof h1, "%sstandup-7.ics", defev);
	snprintf(h2, sizeof h2, "%stodo-1.ics", defev);
	snprintf(h3, sizeof h3, "%sshared-1.ics", defev);
	snprintf(h4, sizeof h4, "/me/team-test/shared-1.ics");
	snprintf(h5, sizeof h5, "%sa b@c.ics", defev);
	seed(h1, SERIES);
	seed(h2, TODO);
	seed(h3, SHARED("lunch"));
	seed(h4, SHARED("team lunch"));
	seed(h5, AWKWARD);
	/* an instance that journalled a change and ended without saving it */
	pid_t kid = fork();
	if (kid == 0) {
		struct store c;
		store_init(&c, dir);
		struct pim *cp = pim_open(&c, dir);
		store_load(&c);
		S = c, P = cp; /* pump's */
		if (!cp || !pump(is_ready, NULL))
			_exit(2);
		struct entry *x = store_add(&S, E_NOTE, period_of(P_DAY, day_from_ymd(2027, 3, 10)));
		field_set_value(&x->f, "from a run that ended", NULL, 0);
		store_note(&S, x->id);
		_exit(0);
	}
	int st = -1;
	waitpid(kid, &st, 0);
	CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
	store_init(&S, dir);
	/* and a change left in the outbox */
	char ob[160], opf[256];
	snprintf(ob, sizeof ob, "%s/pim-outbox", dir);
	mkdir(ob, 0700);
	snprintf(opf, sizeof opf, "%s/left.op", ob);
	char left[2048];
	snprintf(left, sizeof left, "PUT\n%sleft-1.ics\n0000000000000000\n%s", defev, LEFT);
	put_file(opf, left);

	P = pim_open(&S, dir);
	CHECK(P != NULL);
	if (!P)
		return t_done("pim");
	CHECK(S.pim);
	store_load(&S);
	CHECK(titled("from the own file") == NULL); /* planner.ics isn't read */
	CHECK(pump(is_ready, NULL));
	CHECK(S.ncal >= 2);
	CHECK_STR(store_cal_default(&S, E_EVENT), defev);
	CHECK(pump(is_idle, NULL)); /* what the restart sent */
	char lh[256];
	snprintf(lh, sizeof lh, "%sleft-1.ics", defev);
	o = peer("get '%s'", lh, NULL);
	CHECK(o && strstr(o, "SUMMARY:from the outbox"));
	free(o);
	struct entry *ended = titled("from a run that ended");
	CHECK(ended && ended->item[0]);
	o = ended ? peer("get '%s'", ended->item, NULL) : NULL;
	CHECK(o && strstr(o, "from a run that ended"));
	free(o);
	/* the same UID in two calendars: two entries, each in its object; the awkward href once */
	CHECK_INT(titled_n("lunch"), 1);
	CHECK_INT(titled_n("team lunch"), 1);
	CHECK_INT(titled_n("oddly named"), 1);
	struct entry *aw = titled("oddly named");
	CHECK(aw && !strcmp(aw->item, h5));
	/* a quiet save writes nothing: every etag as it was */
	char *e0 = etags(defev), *t0 = etags("/me/team-test/");
	CHECK(store_save(&S));
	CHECK(pump(is_idle, NULL));
	char *e1 = etags(defev), *t1 = etags("/me/team-test/");
	CHECK(e0 && e1 && !strcmp(e0, e1));
	CHECK(t0 && t1 && !strcmp(t0, t1));
	/* one change: only its object */
	struct entry *td = titled("call the bank");
	CHECK(td != NULL);
	if (td)
		field_set_value(&td->f, "call the bank at 9", NULL, 0);
	CHECK(store_save(&S));
	CHECK(pump(is_idle, NULL));
	char *e2 = etags(defev), *t2 = etags("/me/team-test/");
	char a0[200], a2[200];
	int changed = 0;
	for (const char *p = e0; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
		char hh[256];
		snprintf(hh, sizeof hh, "%.*s", (int)strcspn(p, " "), p);
		if (!*hh)
			continue;
		etag_of(e0, hh, a0, sizeof a0), etag_of(e2, hh, a2, sizeof a2);
		changed += strcmp(a0, a2) != 0;
		if (strcmp(a0, a2))
			CHECK_STR(hh, h2);
	}
	CHECK_INT(changed, 1);
	CHECK(t0 && t2 && !strcmp(t0, t2));
	free(e0), free(e1), free(e2), free(t0), free(t1), free(t2);
	o = peer("get '%s'", h1, NULL); /* another app's series: as it came */
	CHECK(o && strstr(o, "ATTENDEE;CN=Kai") && strstr(o, "RECURRENCE-ID:20270303T081500Z"));
	free(o);
	/* the awkward href deleted elsewhere: the entry goes */
	o = peer("delete '%s'", h5, NULL);
	free(o);
	CHECK(pump(no_title, "oddly named"));

	/* a new event: in the default collection for events, one object */
	int d10 = day_from_ymd(2027, 3, 10);
	struct entry *e = store_add(&S, E_EVENT, period_of(P_DAY, d10));
	e->start = 15 * 60, e->end = 16 * 60;
	field_set_value(&e->f, "planning call", NULL, 0);
	uint32_t pid = e->id;
	CHECK(store_save(&S));
	CHECK(pump(is_idle, NULL));
	e = store_get(&S, pid);
	CHECK(e && !strncmp(e->item, defev ? defev : "-", strlen(defev ? defev : "-")));
	char href[PL_HREF] = "";
	if (e)
		snprintf(href, sizeof href, "%s", e->item);
	char *got = peer("get '%s'", href, NULL);
	CHECK(got && strstr(got, "SUMMARY:planning call"));
	CHECK_INT(count(got, "BEGIN:VEVENT"), 1);
	CHECK(got && strstr(got, "BEGIN:VCALENDAR") && strstr(got, "PRODID:-//GlassineOS//Planner//EN"));
	free(got);

	/* another app's event arrives */
	char tmp[128];
	snprintf(tmp, sizeof tmp, "%s/phone.ics", dir);
	put_file(tmp, PHONE);
	char phref[256];
	snprintf(phref, sizeof phref, "%s3F2A9C1E-77B0-4E1D-9A51-2C4D6B8E0F13.ics", defev ? defev : "/me/calendar/");
	got = peer("put '%s' '%s'", phref, tmp);
	CHECK(got != NULL);
	free(got);
	CHECK(pump(has_title, "dentist"));
	struct entry *dn = titled("dentist");
	CHECK(dn && !strcmp(dn->item, phref) && !strcmp(dn->cal, defev ? defev : ""));
	CHECK(dn && dn->start == 14 * 60 + 30 && dn->end == 15 * 60 + 15);

	/* a series and its exception: one object */
	e = store_get(&S, pid);
	if (e)
		e->repeat = REP_WEEKLY;
	CHECK(store_save(&S));
	CHECK(pump(is_idle, NULL));
	struct entry *ev[16], *oc = NULL;
	int n = store_events(&S, d10 + 7, ev, 16);
	for (int i = 0; i < n; i++)
		if (ev[i]->f.value && !strcmp(ev[i]->f.value, "planning call"))
			oc = ev[i];
	CHECK(oc != NULL);
	if (oc) {
		oc->start = 16 * 60, oc->end = 17 * 60;
		store_scope_change(&S, oc->id, SCOPE_THIS);
	}
	CHECK(store_save(&S));
	CHECK(pump(is_idle, NULL));
	got = peer("get '%s'", href, NULL);
	CHECK_INT(count(got, "BEGIN:VEVENT"), 2);
	CHECK(got && strstr(got, "RRULE:FREQ=WEEKLY") && strstr(got, "RECURRENCE-ID"));
	CHECK(got && strstr(got, "BEGIN:VTIMEZONE") && strstr(got, "TZID:Europe/Berlin"));
	free(got);
	char *list = peer("list '%s'", defev, NULL);
	/* the planning call, the dentist and what was there (standup, to-do, lunch, the outbox's,
	 * the ended run's note goes to the journal default) */
	CHECK(list && strstr(list, href) && strstr(list, phref));
	free(list);

	/* one occurrence deleted: an EXDATE; All: the series; This and following: a new series
	 * with the exceptions after it, in an object of its own */
	n = store_events(&S, d10 + 14, ev, 16), oc = NULL;
	for (int i = 0; i < n; i++)
		if (ev[i]->f.value && !strcmp(ev[i]->f.value, "planning call"))
			oc = ev[i];
	CHECK(oc != NULL);
	if (oc)
		store_delete(&S, oc->id);
	n = store_events(&S, d10 + 35, ev, 16), oc = NULL;
	for (int i = 0; i < n; i++)
		if (ev[i]->f.value && !strcmp(ev[i]->f.value, "planning call"))
			oc = ev[i];
	CHECK(oc != NULL);
	if (oc) { /* an exception after the split below */
		oc->start = 17 * 60, oc->end = 18 * 60;
		store_scope_change(&S, oc->id, SCOPE_THIS);
	}
	n = store_events(&S, d10 + 21, ev, 16), oc = NULL;
	for (int i = 0; i < n; i++)
		if (ev[i]->f.value && !strcmp(ev[i]->f.value, "planning call"))
			oc = ev[i];
	CHECK(oc != NULL);
	if (oc) {
		field_set_value(&oc->xf[0], "room 4", NULL, 0);
		store_scope_change(&S, oc->id, SCOPE_ALL);
	}
	CHECK(store_save(&S));
	CHECK(pump(is_idle, NULL));
	got = peer("get '%s'", href, NULL);
	CHECK(got && strstr(got, "EXDATE") && strstr(got, "LOCATION:room 4"));
	CHECK_INT(count(got, "BEGIN:VEVENT"), 3);
	free(got);
	n = store_events(&S, d10 + 28, ev, 16), oc = NULL;
	for (int i = 0; i < n; i++)
		if (ev[i]->f.value && !strcmp(ev[i]->f.value, "planning call"))
			oc = ev[i];
	CHECK(oc != NULL);
	uint32_t fid = 0;
	if (oc) {
		oc->start = 14 * 60, oc->end = 15 * 60;
		fid = store_scope_change(&S, oc->id, SCOPE_FOLLOWING);
	}
	CHECK(store_save(&S));
	CHECK(pump(is_idle, NULL));
	got = peer("get '%s'", href, NULL);
	CHECK(got && strstr(got, "UNTIL="));
	CHECK_INT(count(got, "BEGIN:VEVENT"), 2); /* the series and its exception before the split */
	free(got);
	struct entry *fs = store_get(&S, fid);
	CHECK(fs && fs->item[0] && strcmp(fs->item, href));
	got = fs ? peer("get '%s'", fs->item, NULL) : NULL;
	CHECK_INT(count(got, "BEGIN:VEVENT"), 2); /* the new series and the exception after it */
	CHECK(got && fs && strstr(got, fs->uid) && strstr(got, "RECURRENCE-ID"));
	free(got);
	/* the new series deleted whole: its object goes */
	char fhref[PL_HREF] = "";
	if (fs) {
		snprintf(fhref, sizeof fhref, "%s", fs->item);
		store_scope_delete(&S, fs->id, SCOPE_ALL);
	}
	CHECK(store_save(&S));
	CHECK(pump(is_idle, NULL));
	got = peer("get '%s'", fhref, NULL);
	CHECK(got == NULL);
	free(got);

	/* a move to another calendar: the object moves (made there, deleted here) */
	got = peer("mkcal /me/work-test/ Work", NULL, NULL);
	CHECK(got != NULL);
	free(got);
	CHECK(pump(has_cal, "/me/work-test/"));
	e = store_get(&S, pid);
	CHECK(e && store_cal_move(&S, e->id, "/me/work-test/"));
	CHECK(store_save(&S));
	CHECK(pump(is_idle, NULL));
	got = peer("get '%s'", href, NULL);
	CHECK(got == NULL); /* gone from where it was */
	free(got);
	list = peer("list /me/work-test/", NULL, NULL);
	CHECK_INT(count(list, "\n"), 1);
	char moved[PL_HREF] = "";
	if (list)
		snprintf(moved, sizeof moved, "%.*s", (int)strcspn(list, "\n"), list);
	free(list);
	got = peer("get '%s'", moved, NULL);
	CHECK_INT(count(got, "BEGIN:VEVENT"), 2);
	free(got);
	e = store_get(&S, pid);
	CHECK(e && !strcmp(e->item, moved));

	/* a delete here: the object goes */
	dn = titled("dentist");
	if (dn)
		store_delete(&S, dn->id);
	CHECK(store_save(&S));
	CHECK(pump(is_idle, NULL));
	got = peer("get '%s'", phref, NULL);
	CHECK(got == NULL);
	free(got);

	/* deleted elsewhere while its page is open: it stays; Keep it writes it again */
	pim_watch(P, pid);
	got = peer("delete '%s'", moved, NULL);
	free(got);
	int seen = 0;
	long long end = ms() + 20000;
	while (!(seen & PIM_GONE) && ms() < end) {
		struct pollfd f = { pim_fd(P), POLLIN, 0 };
		poll(&f, 1, 50);
		seen |= pim_dispatch(P);
	}
	CHECK(seen & PIM_GONE);
	CHECK(titled("planning call") != NULL);
	pim_gone_answer(P, true);
	pim_watch(P, 0);
	CHECK(store_save(&S));
	CHECK(pump(is_idle, NULL));
	list = peer("list /me/work-test/", NULL, NULL);
	CHECK_INT(count(list, "\n"), 1);
	free(list);
	e = store_get(&S, pid);
	CHECK(e && e->item[0]);

	/* deleted elsewhere, no page open: the entry goes */
	if (e)
		snprintf(moved, sizeof moved, "%s", e->item);
	got = peer("delete '%s'", moved, NULL);
	free(got);
	CHECK(pump(no_title, "planning call"));

	/* each object's text is the store's byte for byte */
	for (int i = 0; i < S.norig; i++) {
		if (!S.orig[i].item[0])
			continue;
		char *there = peer("get '%s'", S.orig[i].item, NULL);
		CHECK_STR(S.orig[i].text ? S.orig[i].text : "", there ? there : "");
		free(there);
	}

	/* planner.ics as it was; the outbox empty */
	char *now = file(ics);
	CHECK(now && !strcmp(now, OLD));
	free(now);
	char *ls = NULL;
	snprintf(tmp, sizeof tmp, "ls -A '%s' 2>/dev/null | wc -l", ob);
	FILE *f = popen(tmp, "r");
	int nob = -1;
	if (f && fscanf(f, "%d", &nob) == 1)
		pclose(f);
	CHECK_INT(nob, 0);
	free(ls);

	pim_close(P);
	store_free(&S);
	free(defev);
	char cmd[96];
	snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
	CHECK(system(cmd) == 0);
	return t_done("pim");
}
