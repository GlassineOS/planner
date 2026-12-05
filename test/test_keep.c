/* SPDX-License-Identifier: GPL-2.0-or-later
 * An object another app made, changed here: what is sent differs from it in what the person
 * changed alone (the planner's own X-GLASSINE-* and DTSTAMP, LAST-MODIFIED and SEQUENCE
 * aside), byte for byte: folds, parameters, alarms, time zones, dates, unknown properties and
 * components. Hand-written objects. Also over a restart (the outbox, the journal), with the
 * object changed elsewhere meanwhile, after a refused If-Match, and moved to another calendar;
 * with nothing changed nothing is sent. And the cache: shown at the start, never a
 * reason to send, none of it when it isn't whole or its account is gone. Driven through the queue as test_pimq. */
#include "../src/pim.c"
#include "t.h"

#define E_ "\r\n"
#define HEAD "BEGIN:VCALENDAR" E_ "PRODID:-//Example Corp.//Fancy Calendar 7.1//EN" E_ "VERSION:2.0" E_ "CALSCALE:GREGORIAN" E_ \
	     "X-WR-CALNAME:Team" E_
#define ZONE                                                                                                                   \
	"BEGIN:VTIMEZONE" E_ "TZID:Europe/Berlin" E_ "LAST-MODIFIED:20240422T053450Z" E_                                        \
	"TZURL:https://www.example.org/zoneinfo/Europe/Berlin" E_ "X-LIC-LOCATION:Europe/Berlin" E_ "X-PROLEPTIC-TZNAME;X-NO-BIG-BANG=TRUE:LMT" E_     \
	"BEGIN:DAYLIGHT" E_ "TZNAME:CEST" E_ "TZOFFSETFROM:+0100" E_ "TZOFFSETTO:+0200" E_ "DTSTART:19700329T020000" E_         \
	"RRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU" E_ "END:DAYLIGHT" E_ "BEGIN:STANDARD" E_ "TZNAME:CET" E_                       \
	"TZOFFSETFROM:+0200" E_ "TZOFFSETTO:+0100" E_ "DTSTART:19701025T030000" E_ "RRULE:FREQ=YEARLY;BYMONTH=10;BYDAY=-1SU" E_ \
	"END:STANDARD" E_ "END:VTIMEZONE" E_
#define TAIL "END:VCALENDAR" E_

enum { TITLE = 1, MOVE = 2, REMIND = 4, SKIP = 8, EXC = 16, DONE = 32, NOREMIND = 64, LONGER = 128, NOTES = 256 };

static const struct {
	const char *name, *text;
	int what;
} C[] = {
	{ "meeting",
	  HEAD ZONE "BEGIN:VEVENT" E_ "UID:m-1@example.org" E_ "DTSTAMP:20270101T080000Z" E_ "CREATED:20261201T080000Z" E_
	  "LAST-MODIFIED:20270101T080000Z" E_ "SEQUENCE:3" E_ "SUMMARY;LANGUAGE=de;X-FOO=\"a:b;c\":Planung" E_
	  "DTSTART;TZID=Europe/Berlin;X-ROUND=5:20270304T100000" E_ "DTEND;TZID=\"Europe/Berlin\":20270304T113000" E_
	  "LOCATION;ALTREP=\"https://example.org/room?x=1;y=2\":Room 5" E_
	  "DESCRIPTION;ALTREP=\"cid:part3.msg@example.org\":A long text that is folded in the mid" E_ " dle of a word\\, with\\nlines and th" E_
	  "\tis too" E_ "X-ALT-DESC;FMTTYPE=text/html:<p>A long <b>text</b></p>" E_ "CATEGORIES:WORK,PLANNING" E_
	  "CLASS:CONFIDENTIAL" E_ "TRANSP:OPAQUE" E_ "PRIORITY:5" E_ "GEO:52.5;13.4" E_ "URL;VALUE=URI:https://example.org/m/1" E_
	  "ATTACH;FMTTYPE=application/pdf;FILENAME=a.pdf:https://example.org/a.pdf" E_
	  "IMAGE;VALUE=URI;DISPLAY=BADGE;FMTTYPE=image/png:https://example.org/i.png" E_
	  "CONFERENCE;VALUE=URI;FEATURE=AUDIO,VIDEO;LABEL=\"Join: here\":https://example.org/join" E_
	  "X-EXAMPLE-THING;X-P=\"q;r:s\":v:w;x" E_ "X-EMPTY:" E_ "REQUEST-STATUS:2.0;Success" E_
	  "BEGIN:VALARM" E_ "UID:al-1" E_ "ACTION:AUDIO" E_ "ATTACH;FMTTYPE=audio/basic:https://example.org/s.aud" E_
	  "TRIGGER;RELATED=START:-PT15M" E_ "REPEAT:2" E_ "DURATION:PT5M" E_ "X-WR-ALARMUID:al-1" E_
	  "BEGIN:VLOCATION" E_ "UID:loc-1" E_ "NAME:Near" E_ "END:VLOCATION" E_ "END:VALARM" E_
	  "BEGIN:VALARM" E_ "ACTION:DISPLAY" E_ "DESCRIPTION:Second" E_ "TRIGGER;VALUE=DATE-TIME:20270304T080000Z" E_ "END:VALARM" E_
	  "BEGIN:X-PART" E_ "X-IN:1" E_ "BEGIN:X-DEEP" E_ "SUMMARY:not the title" E_ "END:X-DEEP" E_ "END:X-PART" E_ "END:VEVENT" E_ TAIL,
	  TITLE | MOVE | REMIND | NOREMIND | LONGER | NOTES },
	{ "attendees",
	  HEAD "METHOD:PUBLISH" E_ ZONE "BEGIN:VEVENT" E_ "UID:a-1" E_ "DTSTAMP:20270101T080000Z" E_ "SEQUENCE:1" E_
	  "ORGANIZER;CN=\"Doe, J: Boss\";SENT-BY=\"mailto:s@example.org\":mailto:boss@example.org" E_
	  "ATTENDEE;CUTYPE=INDIVIDUAL;ROLE=REQ-PARTICIPANT;PARTSTAT=NEEDS-ACTION;RSVP=" E_ " TRUE;CN=Ann;X-NUM-GUESTS=0:mailto:ann@example.org" E_
	  "ATTENDEE;CUTYPE=ROOM;PARTSTAT=ACCEPTED;SCHEDULE-STATUS=\"1.2\":mailto:room@example.org" E_ "SUMMARY:Review" E_
	  "DTSTART;TZID=Europe/Berlin:20270304T100000" E_ "DURATION;X-D=1:PT45M" E_ "STATUS:TENTATIVE" E_ "COMMENT:one" E_
	  "COMMENT:two" E_ "CONTACT:Ann\\, tel 1" E_ "RELATED-TO;RELTYPE=SIBLING:x-9" E_ "END:VEVENT" E_ TAIL,
	  TITLE | MOVE | REMIND | LONGER },
	{ "no end", HEAD "BEGIN:VEVENT" E_ "UID:n-1" E_ "DTSTAMP:20270101T080000Z" E_ "DTSTART:20270304T100000Z" E_ "SUMMARY:Point" E_ "END:VEVENT" E_ TAIL,
	  TITLE | MOVE },
	{ "all day", HEAD "BEGIN:VEVENT" E_ "UID:d-1" E_ "DTSTAMP:20270101T080000Z" E_ "DTSTART;VALUE=DATE;X-K=1:20270304" E_ "SUMMARY:Holiday" E_
	  "TRANSP:TRANSPARENT" E_ "X-MICROSOFT-CDO-ALLDAYEVENT:TRUE" E_ "END:VEVENT" E_ TAIL,
	  TITLE | MOVE },
	{ "unknown zone",
	  HEAD "BEGIN:VEVENT" E_ "UID:z-1" E_ "DTSTAMP:20270101T080000Z" E_ "DTSTART;TZID=\"Custom: Zone\":20270304T100000" E_
	  "DTEND;TZID=\"Custom: Zone\":20270304T110000" E_ "SUMMARY:Zoned" E_ "END:VEVENT" E_ TAIL,
	  TITLE | MOVE },
	{ "series",
	  HEAD ZONE "BEGIN:VEVENT" E_ "UID:s-1" E_ "DTSTAMP:20270101T080000Z" E_ "SEQUENCE:2" E_ "SUMMARY:Weekly" E_
	  "DTSTART;TZID=Europe/Berlin:20270304T100000" E_ "DTEND;TZID=Europe/Berlin:20270304T110000" E_
	  "RRULE;X-R=1:WKST=MO;FREQ=WEEKLY;INTERVAL=1;COUNT=20" E_ "EXDATE;TZID=Europe/Berlin;X-WHY=\"a,b\":20270311T100000,20270318T100000" E_
	  "EXDATE:20270325T090000Z" E_ "RDATE;TZID=Europe/Berlin:20270305T100000,20270306T100000" E_
	  "RDATE;VALUE=PERIOD:20270307T090000Z/PT3H,20270308T090000Z/20270308T093000Z" E_ "ATTENDEE;PARTSTAT=DECLINED:mailto:ann@example.org" E_
	  "X-TRA:1" E_ "END:VEVENT" E_
	  "BEGIN:VEVENT" E_ "UID:s-1" E_ "DTSTAMP:20270102T080000Z" E_ "RECURRENCE-ID;TZID=Europe/Berlin:20270401T100000" E_
	  "SUMMARY:Weekly\\, later" E_ "DTSTART;TZID=Europe/Berlin:20270401T140000" E_ "DTEND;TZID=Europe/Berlin:20270401T150000" E_
	  "X-EXC;P=1:own" E_ "END:VEVENT" E_
	  "BEGIN:VEVENT" E_ "UID:s-1" E_ "DTSTAMP:20270102T080000Z" E_ "RECURRENCE-ID;RANGE=THISANDFUTURE;TZID=Europe/Berlin:20270408T100000" E_
	  "SUMMARY:Weekly" E_ "DTSTART;TZID=Europe/Berlin:20270408T103000" E_ "DTEND;TZID=Europe/Berlin:20270408T113000" E_ "END:VEVENT" E_ TAIL,
	  TITLE | SKIP | EXC },
	{ "task",
	  HEAD ZONE "BEGIN:VTODO" E_ "UID:t-1" E_ "DTSTAMP:20270101T080000Z" E_ "LAST-MODIFIED:20270101T080000Z" E_ "SUMMARY:Buy" E_
	  "DTSTART;TZID=Europe/Berlin:20270304T080000" E_ "DUE;TZID=Europe/Berlin;X-D=1:20270304T180000" E_ "STATUS;X-S=1:IN-PROCESS" E_
	  "PERCENT-COMPLETE:40" E_ "PRIORITY:1" E_ "DESCRIPTION:kept" E_ "LOCATION:shop" E_ "X-APPLE-SORT-ORDER:1234" E_
	  "X-OC-HIDESUBTASKS:1" E_ "RELATED-TO;RELTYPE=PARENT:t-0" E_
	  "BEGIN:VALARM" E_ "ACTION:DISPLAY" E_ "DESCRIPTION:x" E_ "TRIGGER;RELATED=END:-PT1H" E_ "END:VALARM" E_ "END:VTODO" E_ TAIL,
	  TITLE | MOVE | DONE },
	{ "journal",
	  HEAD "BEGIN:VJOURNAL" E_ "UID:j-1" E_ "DTSTAMP:20270101T080000Z" E_ "DTSTART;VALUE=DATE:20270304" E_ "SUMMARY;X-A=1:Head" E_
	  "DESCRIPTION;X-B=2:Body" E_ "STATUS:FINAL" E_ "CLASS:PRIVATE" E_ "END:VJOURNAL" E_ TAIL,
	  TITLE | MOVE },
	/* a journal entry and an event note as the planner writes them (spec 003): another app keeps its
	 * own lines, a text or a date changed here changes those lines alone (its link, its creation time) */
	{ "journal note",
	  HEAD "BEGIN:VJOURNAL" E_ "UID:n-1@planner.glassine" E_ "DTSTAMP:20270301T080000Z" E_ "CREATED:20270304T143000Z" E_
	  "X-GLASSINE-CREATED:1804001400" E_ "X-GLASSINE-KIND:journal" E_ "DTSTART;VALUE=DATE:20270304" E_ "X-GLASSINE-PERIOD:day" E_
	  "DESCRIPTION:a quick visit" E_ "RELATED-TO;RELTYPE=PARENT:ev-1@example.org" E_ "X-GLASSINE-OCC:1804000000" E_
	  "X-GLASSINE-HEADING:dentist" E_ "CLASS:PRIVATE" E_ "X-OTHER;P=1:kept" E_ "END:VJOURNAL" E_ TAIL,
	  TITLE | MOVE },
	{ "bare line ends, any case",
	  "BEGIN:VCALENDAR\nVERSION:2.0\nPRODID:x\nbegin:vevent\nuid:l-1\ndtstamp:20270101T080000Z\ndtstart:20270304T100000Z\n"
	  "dtend:20270304T110000Z\nSummary;language=en:Lower\nx-odd;a=\"b:c\":d\nend:vevent\nEND:VCALENDAR\n",
	  TITLE | MOVE },
};

static struct pim *mk(struct store *s, const char *dir)
{
	struct pim *p = g_new0(struct pim, 1);
	p->s = s;
	snprintf(p->outbox, sizeof p->outbox, "%s/pim-outbox", dir);
	p->efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
	g_mutex_init(&p->lock);
	p->ctx = g_main_context_new(); /* never run: the requests stay queued */
	s->pim = true, s->push = push, s->push_ud = p;
	p->ready = true;
	static const struct pl_cal A = { "/u/cal/", "Cal", "", CK_EVENT | CK_TODO | CK_JOURNAL, false, false, false },
				   B = { "/u/two/", "Two", "", CK_EVENT | CK_TODO | CK_JOURNAL, false, false, false };
	store_cal_set(s, &A), store_cal_set(s, &B);
	store_cal_defaults(s, "/u/cal/", "/u/cal/", "/u/cal/");
	return p;
}

static void answer(struct pim *p, int kind, const char *href, unsigned long long hash, const char *etag, const char *text)
{
	struct msg *m = g_new0(struct msg, 1);
	m->kind = kind, m->hash = hash;
	snprintf(m->href, sizeof m->href, "%s", href);
	coll_of(href, m->coll, sizeof m->coll);
	snprintf(m->etag, sizeof m->etag, "\"%s\"", etag);
	m->text = text ? g_strdup(text) : NULL;
	post(p, m);
}

/* what a save wrote for href into the outbox: the object to send; NULL none */
static char *body(struct pim *p, const char *href)
{
	char f[PATH_MAX + 32], *t = NULL;
	box_name(p, href, f, sizeof f);
	if (!g_file_get_contents(f, &t, NULL, NULL))
		return NULL;
	char *l = strchr(t, '\n');
	l = l ? strchr(l + 1, '\n') : NULL;
	char *e = l ? strchr(l + 1, '\n') : NULL;
	char *o = NULL;
	if (e) {
		char *sp = strchr(l + 1, ' ');
		o = g_strdup(e + 1 + (sp && sp < e ? strtoul(sp + 1, NULL, 10) : 0));
	}
	g_free(t);
	return o;
}

/* the raw content lines (folds in them) of t without those of names (|-separated) */
static char *rest(const char *t, const char *names)
{
	GString *o = g_string_new(NULL);
	for (const char *p = t; *p;) {
		const char *a = p;
		for (;;) {
			p = strchr(p, '\n');
			p = p ? p + 1 : a + strlen(a);
			if (!*p || (*p != ' ' && *p != '\t'))
				break;
		}
		char *n = g_ascii_strup(a, (gssize)strcspn(a, ":;\r\n")), *k = g_strdup_printf("|%s|", n);
		if (!strstr(names, k) && strncmp(n, "X-GLASSINE-", 11) && strcmp(n, "X-GLASSINE-TAG"))
			g_string_append_len(o, a, p - a);
		g_free(n), g_free(k);
	}
	return g_string_free(o, FALSE);
}

#define REV "|DTSTAMP|LAST-MODIFIED|SEQUENCE|"

static void same_but(const char *what, const char *a, const char *b, const char *names)
{
	char *all = g_strconcat(REV, names, NULL);
	char *x = rest(a, all), *y = b ? rest(b, all) : g_strdup("(nothing sent)");
	if (strcmp(x, y))
		fprintf(stderr, "--- %s: was\n%s--- sent\n%s\n", what, x, y);
	CHECK(!strcmp(x, y));
	g_free(all), g_free(x), g_free(y);
}

static int count(const char *t, const char *s)
{
	int n = 0;
	for (; t && (t = strstr(t, s)); t++)
		n++;
	return n;
}

static struct entry *first(struct store *s, bool rid)
{
	for (int i = 0; i < s->n; i++)
		if (s->e[i]->has_rid == rid)
			return s->e[i];
	return NULL;
}

#define HREF "/u/cal/o.ics"

static char root[] = "/tmp/pl-keep-XXXXXX";
static char dir[600];
static int ndir;

static struct pim *fresh(struct store *s)
{
	snprintf(dir, sizeof dir, "%s/%d", root, ndir++);
	mkdir(dir, 0700);
	store_init(s, dir);
	return mk(s, dir);
}

/* a small server for w_op: 412 for the first PUT, then taken; GET answers now */
static struct {
	int fd, port, n;
	const char *now;
	char *put;
	bool got; /* asked for it as it is now */
} V;

static gpointer serve(gpointer d)
{
	for (int i = 0; i < V.n; i++) {
		int c = accept(V.fd, NULL, NULL);
		GString *g = g_string_new(NULL);
		char b[4096];
		size_t need = 0;
		for (ssize_t k; (k = recv(c, b, sizeof b, 0)) > 0;) {
			g_string_append_len(g, b, k);
			char *h = strstr(g->str, "\r\n\r\n"), *l = strstr(g->str, "Content-Length: ");
			if (h && l) {
				need = (size_t)(h + 4 - g->str) + strtoul(l + 16, NULL, 10);
				if (g->len >= need)
					break;
			}
		}
		char *o;
		bool get = g_str_has_prefix(g->str, "GET");
		V.got = V.got || get;
		if (get)
			o = g_strdup_printf("HTTP/1.1 200 OK\r\nETag: \"now\"\r\nContent-Length: %zu\r\n\r\n%s", strlen(V.now), V.now);
		else if (!V.put && !strstr(g->str, "If-Match: \"now\""))
			o = g_strdup("HTTP/1.1 412 No\r\nContent-Length: 0\r\n\r\n");
		else {
			V.put = g_strdup(strstr(g->str, "\r\n\r\n") + 4);
			o = g_strdup("HTTP/1.1 204 OK\r\nETag: \"new\"\r\nContent-Length: 0\r\n\r\n");
		}
		send_all(c, o, strlen(o));
		close(c);
		g_free(o);
		g_string_free(g, TRUE);
	}
	return NULL;
}

static void serve_on(struct pim *p, int n, const char *now)
{
	memset(&V, 0, sizeof V);
	V.n = n, V.now = now;
	V.fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t l = sizeof a;
	bind(V.fd, (struct sockaddr *)&a, sizeof a);
	listen(V.fd, 4);
	getsockname(V.fd, (struct sockaddr *)&a, &l);
	snprintf(p->host, sizeof p->host, "127.0.0.1");
	p->port = ntohs(a.sin_port);
	p->auth = g_strdup("eDp5");
	p->access = true;
}

static void clear(const char *d, int deep)
{
	GDir *g = g_dir_open(d, 0, NULL);
	const char *n;
	while (g && (n = g_dir_read_name(g))) {
		char *f = g_build_filename(d, n, NULL);
		if (unlink(f) < 0 && deep)
			clear(f, deep - 1);
		g_free(f);
	}
	if (g)
		g_dir_close(g);
	rmdir(d);
}

/* ---- the cache ---- */

static const struct pl_cal ACC[2] = { { "/u/cal/", "Cal", "", CK_EVENT | CK_TODO | CK_JOURNAL, false, false, false, "a1" },
				      { "/u/two/", "Two", "", CK_EVENT, false, false, false, "a2" } };

/* a start: the calendars there are, and what the cache has of them */
static int start(struct pim *p, const struct pl_cal *c, int n)
{
	struct msg *cm = g_new0(struct msg, 1);
	cm->kind = M_CALS, cm->ncal = n;
	cm->cals = g_new(struct pl_cal, n);
	memcpy(cm->cals, c, n * sizeof *c);
	struct msg *l = cache_load(p, cm);
	post(p, cm);
	if (l)
		post(p, l);
	pim_dispatch(p);
	return p->s->n;
}

static struct pim *again(struct store *s, const char *d, bool load)
{
	store_init(s, d);
	struct pim *p = mk(s, d);
	store_cal_clear(s);
	p->ready = false;
	snprintf(p->cache, sizeof p->cache, "%s/pim.cache", d);
	if (load)
		store_load(s);
	return p;
}

static bool sends(struct pim *p)
{
	for (int i = 0; i < p->nb; i++)
		if (p->b[i].pending)
			return true;
	GDir *d = g_dir_open(p->outbox, 0, NULL);
	bool any = d && g_dir_read_name(d);
	if (d)
		g_dir_close(d);
	return any;
}

static void cache_tests(const char *M, const char *theirs)
{
	struct store s;
	fresh(&s);
	char d[600], f[700];
	memcpy(d, dir, sizeof d);
	store_free(&s);
	/* written once the store has been read, private */
	struct pim *p = again(&s, d, true);
	CHECK_INT(start(p, ACC, 2), 0); /* none yet: a full load */
	answer(p, M_ITEM, HREF, 1, "one", M);
	answer(p, M_ITEM, "/u/two/x.ics", 1, "x one", C[2].text);
	pim_dispatch(p);
	snprintf(f, sizeof f, "%s/pim.cache", d);
	CHECK(access(f, F_OK) != 0);
	answer(p, M_READY, "", 0, "", NULL);
	pim_dispatch(p);
	for (int i = 0; i < 20; i++)
		g_main_context_iteration(p->ctx, FALSE);
	struct stat st;
	CHECK(stat(f, &st) == 0 && (st.st_mode & 0777) == 0600);
	char *whole = NULL;
	gsize wn = 0;
	CHECK(g_file_get_contents(f, &whole, &wn, NULL));
	store_free(&s);

	/* shown at the next start before the store was asked, and nothing is sent for it */
	p = again(&s, d, true);
	CHECK_INT(start(p, ACC, 2), 2);
	CHECK(store_orig(&s, HREF) && !strcmp(store_orig(&s, HREF), M));
	CHECK(known_find(p, HREF) && !strcmp(known_find(p, HREF), "\"one\""));
	CHECK(base_find(p, "/u/two/x.ics") && !strcmp(base_find(p, "/u/two/x.ics")->etag, "\"x one\""));
	CHECK(!store_save(&s) && !sends(p));
	answer(p, M_READY, "", 0, "", NULL);
	pim_dispatch(p);
	CHECK(store_save(&s) && !sends(p) && !p->cdirty);
	/* gone from the store: gone, and nothing is sent */
	answer(p, M_GONE, HREF, 0, "", NULL);
	pim_dispatch(p);
	CHECK(store_save(&s) && s.n == 1 && !sends(p));
	store_free(&s);

	/* its account removed, or the calendar another account's now: not shown, and not kept */
	struct pl_cal other[2] = { ACC[0], ACC[1] };
	snprintf(other[0].account, sizeof other[0].account, "a9");
	p = again(&s, d, true);
	CHECK_INT(start(p, ACC + 1, 1), 1);
	CHECK(store_orig(&s, HREF) == NULL && known_find(p, HREF) == NULL && p->cdirty);
	store_free(&s);
	p = again(&s, d, true);
	CHECK_INT(start(p, other, 2), 1);
	answer(p, M_READY, "", 0, "", NULL);
	pim_dispatch(p);
	CHECK(store_save(&s) && !sends(p));
	for (int i = 0; i < 20; i++)
		g_main_context_iteration(p->ctx, FALSE);
	char *now = NULL;
	CHECK(g_file_get_contents(f, &now, NULL, NULL) && !strstr(now, "Planung") && strstr(now, "Point"));
	g_free(now);
	store_free(&s);

	/* cut off anywhere, changed anywhere, another version, empty: none of it */
	for (int v = 0; v < 60; v++) {
		char *t = g_memdup2(whole, wn);
		gsize n = wn;
		if (v < 25)
			n = wn * v / 25;
		else if (v < 58)
			t[wn * (v - 25) / 33] ^= 1;
		else if (v == 58)
			t[strlen(CACHE_HEAD) - 2] = '0';
		else
			t[n - 2] = 0;
		g_file_set_contents(f, t, (gssize)n, NULL);
		p = again(&s, d, true);
		CHECK_INT(start(p, ACC, 2), 0);
		CHECK(!p->kn || !g_hash_table_size(p->kn));
		store_free(&s);
		g_free(t);
	}

	/* changed here before the store was read, the object changed elsewhere meanwhile (1) or
	 * not (0), deleted elsewhere (2): the change goes into it */
	for (int v = 0; v < 3; v++) {
		fresh(&s);
		memcpy(d, dir, sizeof d);
		store_free(&s);
		snprintf(f, sizeof f, "%s/pim.cache", d);
		g_file_set_contents(f, whole, (gssize)wn, NULL);
		p = again(&s, d, true);
		CHECK_INT(start(p, ACC, 2), 2);
		struct entry *e = first(&s, false);
		for (int i = 0; i < s.n; i++)
			if (!strcmp(s.e[i]->item, HREF))
				e = s.e[i];
		field_set_value(&e->f, "Mine", NULL, 0);
		CHECK(store_note(&s, e->id));
		CHECK(!store_save(&s));
		if (v == 1)
			answer(p, M_ITEM, HREF, 1, "two", theirs);
		else if (v == 2)
			answer(p, M_GONE, HREF, 1, "", NULL);
		answer(p, M_READY, "", 0, "", NULL);
		pim_dispatch(p);
		CHECK(store_save(&s));
		char *b = body(p, e->item); /* (a new object when it was deleted) */
		same_but("changed before the store was read", v == 1 ? theirs : M, b, "|SUMMARY|");
		CHECK(b && strstr(b, ":Mine\r\n"));
		g_free(b);
		store_free(&s);
	}

	/* a change an earlier run left in the journal (0) or the outbox (1) is shown with the
	 * cache, one made since isn't lost to it */
	for (int v = 0; v < 2; v++) {
		fresh(&s);
		memcpy(d, dir, sizeof d);
		store_free(&s);
		snprintf(f, sizeof f, "%s/pim.cache", d);
		g_file_set_contents(f, whole, (gssize)wn, NULL);
		p = again(&s, d, true);
		start(p, ACC, 2);
		p->ready = true;
		struct entry *e = first(&s, false);
		for (int i = 0; i < s.n; i++)
			if (!strcmp(s.e[i]->item, HREF))
				e = s.e[i];
		field_set_value(&e->f, "Earlier", NULL, 0);
		if (v)
			CHECK(store_save(&s));
		else
			CHECK(store_note(&s, e->id));
		store_free(&s);
		p = again(&s, d, true);
		CHECK_INT(start(p, ACC, 2), 2);
		for (int i = 0; i < s.n; i++)
			if (!strcmp(s.e[i]->item, HREF))
				e = s.e[i];
		CHECK_STR(e->f.value, "Earlier");
		field_set_value(&e->xf[EF_WHERE - 1], "Since", NULL, 0);
		CHECK(store_note(&s, e->id));
		answer(p, M_ITEM, HREF, 1, "two", theirs);
		answer(p, M_READY, "", 0, "", NULL);
		pim_dispatch(p);
		CHECK(store_save(&s));
		char *b = body(p, HREF);
		same_but("left and changed since", theirs, b, "|SUMMARY|LOCATION|");
		CHECK(b && strstr(b, ":Earlier\r\n") && strstr(b, ":Since\r\n"));
		g_free(b);
		store_free(&s);
	}
	g_free(whole);
}

int main(void)
{
	CHECK(mkdtemp(root) != NULL);
	setenv("GLASSINE_PLANNER_TZ", "Europe/Berlin", 1);

	for (size_t i = 0; i < sizeof C / sizeof *C; i++)
		for (int w = 0; w < 10; w++) {
			int what = w ? 1 << (w - 1) : 0;
			if (what && !(C[i].what & what))
				continue;
			struct store s;
			struct pim *p = fresh(&s);
			answer(p, M_ITEM, HREF, 1, "one", C[i].text);
			pim_dispatch(p);
			struct entry *e = first(&s, false);
			if (!e) {
				fprintf(stderr, "%s: not read\n", C[i].name);
				CHECK(e);
				continue;
			}
			char nm[80];
			snprintf(nm, sizeof nm, "%s, change %d", C[i].name, what);
			const char *names = "|";
			struct entry *ev[32];
			switch (what) {
			case TITLE: field_set_value(&e->f, "A changed title; with, commas", NULL, 0), names = e->kind == E_NOTE || e->kind == E_JOURNAL ? "|DESCRIPTION|" : "|SUMMARY|"; break;
			case NOTES: field_set_value(&e->xf[EF_NOTES - 1], "New notes", NULL, 0), names = "|DESCRIPTION|"; break;
			case MOVE: store_move(&s, e->id, e->per.start + 2), names = "|DTSTART|DTEND|DUE|"; break;
			case LONGER: e->end += 30, names = "|DTEND|DURATION|"; break;
			case REMIND: e->remind = 60, names = "|TRIGGER|"; break;
			case NOREMIND: e->remind = -1; break;
			case DONE: e->done = true, names = "|STATUS|"; break;
			case SKIP: case EXC: {
				int n = store_events(&s, e->per.start + 35, ev, 32); /* 8 April: an exception of its own */
				n = store_events(&s, e->per.start + 49, ev, 32); /* 22 April: an occurrence */
				CHECK_INT(n, 1);
				if (n && what == SKIP)
					store_delete(&s, ev[0]->id);
				else if (n)
					field_set_value(&ev[0]->f, "Just this one", NULL, 0);
				break;
			}
			}
			CHECK(store_save(&s));
			char *b = body(p, HREF);
			if (!what) { /* nothing changed: nothing sent */
				CHECK(b == NULL);
				CHECK(p->nb == 1 && !p->b[0].pending);
			} else if (what == SKIP) {
				CHECK_INT(count(b, "EXDATE"), 3);
				CHECK_INT(count(b, "EXDATE;TZID=Europe/Berlin:20270422T100000\r\n"), 1);
				char *x = b ? strstr(b, "EXDATE;TZID=Europe/Berlin:20270422T100000\r\n") : NULL;
				if (x)
					memmove(x, x + 43, strlen(x + 43) + 1);
				same_but(nm, C[i].text, b, names);
			} else if (what == EXC) { /* the one new component, the rest as it was */
				CHECK_INT(count(b, "BEGIN:VEVENT"), 4);
				char *x = NULL;
				for (char *q = b; q && (q = strstr(q, "BEGIN:VEVENT")); q++)
					x = q;
				CHECK(x && strstr(x, "Just this one") && strstr(x, "RECURRENCE-ID;TZID=Europe/Berlin:20270422T100000"));
				CHECK(x && strstr(x, "X-TRA:1"));
				char *y = x ? strstr(x, "END:VEVENT\r\n") : NULL;
				if (y)
					memmove(x, y + 12, strlen(y + 12) + 1);
				same_but(nm, C[i].text, b, names);
			} else if (what == NOREMIND) {
				char *a = g_strdup(C[i].text), *x = strstr(a, "BEGIN:VALARM"), *y = strstr(x, "END:VALARM\r\n") + 12;
				memmove(x, y, strlen(y) + 1);
				same_but(nm, a, b, names);
				g_free(a);
			} else if (what == REMIND && !strstr(C[i].text, "VALARM")) {
				char *x = b ? strstr(b, "BEGIN:VALARM") : NULL, *y = x ? strstr(x, "END:VALARM\r\n") : NULL;
				CHECK(y != NULL);
				if (y)
					memmove(x, y + 12, strlen(y + 12) + 1);
				same_but(nm, C[i].text, b, names);
			} else
				same_but(nm, C[i].text, b, names);
			if (b && what && !i) {
				/* its parameters stay with the changed value */
				CHECK(strstr(b, "SUMMARY;LANGUAGE=de;X-FOO=\"a:b;c\":"));
				CHECK(strstr(b, "DTSTART;TZID=Europe/Berlin;X-ROUND=5:"));
				CHECK(what != MOVE || strstr(b, "DTSTART;TZID=Europe/Berlin;X-ROUND=5:20270306T100000"));
				CHECK(what != MOVE || strstr(b, "SEQUENCE:4"));
				CHECK(what != TITLE || strstr(b, "SEQUENCE:3"));
				CHECK(strstr(b, "X-GLASSINE-ORIGIN:elsewhere"));
				CHECK(!strstr(b, "DTSTAMP:20270101T080000Z") && strstr(b, "CREATED:20261201T080000Z"));
				CHECK(!strstr(b, "LAST-MODIFIED:20270101T080000Z") && strstr(b, "LAST-MODIFIED:20240422T053450Z"));
				CHECK(what != REMIND || (strstr(b, "TRIGGER:-PT1H") && strstr(b, "X-WR-ALARMUID:al-1")));
			}
			if (b && what == MOVE && strstr(C[i].text, "ATTENDEE")) {
				CHECK(strstr(b, "DURATION;X-D=1:PT45M") && !strstr(b, "DTEND"));
				CHECK(strstr(b, "SEQUENCE:1")); /* its organizer's to count */
			}
			if (b && what) { /* the store took it, and nothing changed since: nothing again */
				struct base *bs = base_find(p, HREF);
				answer(p, M_SENT, HREF, bs->hash, "two", b);
				pim_dispatch(p);
				g_free(b);
				CHECK(store_save(&s));
				CHECK((b = body(p, HREF)) == NULL);
				/* and read again as the store has it: nothing to write either */
				CHECK(!base_find(p, HREF)->pending);
			}
			g_free(b);
			store_free(&s);
		}

	const char *M = C[0].text;
	/* another app's change of it, while the planner's is on its way or kept */
	char *theirs;
	{
		char **v = g_strsplit(M, "LOCATION;", 2);
		theirs = g_strconcat(v[0], "X-THEIRS;P=1:new\r\nATTENDEE:mailto:new@example.org\r\nLOCATION;", v[1], NULL);
		g_strfreev(v);
		char *c = strstr(theirs, "CATEGORIES:WORK,PLANNING\r\n");
		memmove(c, c + 26, strlen(c + 26) + 1);
	}

	/* a refused If-Match: the change alone goes into the object as it is now, and it is shown */
	for (int again = 0; again < 2; again++) {
		struct store s;
		struct pim *p = fresh(&s);
		answer(p, M_ITEM, HREF, 1, "one", M);
		pim_dispatch(p);
		field_set_value(&first(&s, false)->f, "Mine", NULL, 0);
		CHECK(store_save(&s));
		serve_on(p, 3, theirs);
		GThread *t = g_thread_new("srv", serve, NULL);
		for (int i = 0; i < 500 && p->inflight && !V.got; i++) /* the request the save queued */
			g_main_context_iteration(p->ctx, FALSE), g_usleep(2000);
		if (again) /* changed here again meanwhile */
			field_set_value(&first(&s, false)->f, "Mine, again", NULL, 0);
		for (int i = 0; i < 500 && p->inflight; i++)
			g_main_context_iteration(p->ctx, FALSE), g_usleep(2000);
		CHECK_INT(p->inflight, 0);
		g_thread_join(t);
		same_but("If-Match refused", theirs, V.put, "|SUMMARY|");
		CHECK(V.put && strstr(V.put, "SUMMARY;LANGUAGE=de;X-FOO=\"a:b;c\":Mine\r\n"));
		pim_dispatch(p);
		CHECK(store_save(&s));
		char *b = body(p, HREF);
		if (again) {
			same_but("and again", theirs, b, "|SUMMARY|");
			CHECK(b && strstr(b, ":Mine\\, again\r\n"));
		} else {
			CHECK(b == NULL);
			struct entry *e = first(&s, false);
			CHECK(strstr(e->xf[EF_WITH - 1].value ? e->xf[EF_WITH - 1].value : "", "new"));
		}
		g_free(b);
		close(V.fd);
		store_free(&s);
	}

	/* another object at its place now: never written over */
	{
		struct store s;
		struct pim *p = fresh(&s);
		answer(p, M_ITEM, HREF, 1, "one", M);
		pim_dispatch(p);
		field_set_value(&first(&s, false)->f, "Mine", NULL, 0);
		CHECK(store_save(&s));
		serve_on(p, 2, C[2].text);
		GThread *t = g_thread_new("srv", serve, NULL);
		for (int i = 0; i < 500 && p->inflight; i++)
			g_main_context_iteration(p->ctx, FALSE), g_usleep(2000);
		CHECK_INT(p->inflight, 0);
		g_thread_join(t);
		CHECK(V.put == NULL);
		pim_dispatch(p);
		CHECK(first(&s, false) && !strcmp(first(&s, false)->f.value, "Mine")); /* the person's is here */
		close(V.fd);
		store_free(&s);
	}

	/* changed elsewhere before the planner's change was sent */
	{
		struct store s;
		struct pim *p = fresh(&s);
		answer(p, M_ITEM, HREF, 1, "one", M);
		pim_dispatch(p);
		field_set_value(&first(&s, false)->f, "Mine", NULL, 0);
		answer(p, M_ITEM, HREF, 1, "two", theirs);
		CHECK(pim_dispatch(p) & PIM_SAVE);
		CHECK(store_save(&s));
		char *b = body(p, HREF);
		same_but("changed elsewhere first", theirs, b, "|SUMMARY|");
		CHECK(b && strstr(b, ":Mine\r\n") && !strcmp(base_find(p, HREF)->etag, "\"two\""));
		answer(p, M_SENT, HREF, base_find(p, HREF)->hash, "three", b);
		pim_dispatch(p);
		CHECK(strstr(first(&s, false)->xf[EF_WITH - 1].value ? first(&s, false)->xf[EF_WITH - 1].value : "", "new"));
		g_free(b);
		store_free(&s);
	}

	/* over a restart: the outbox (0, 1), the journal (2, 3), the object changed elsewhere
	 * meanwhile (1, 3), deleted elsewhere with the journal's change (4) */
	for (int v = 0; v < 5; v++) {
		struct store s;
		struct pim *p = fresh(&s);
		s.jid = v == 3 ? 999999 : 0; /* (an earlier run under this pid, or another) */
		answer(p, M_ITEM, HREF, 1, "one", M);
		pim_dispatch(p);
		struct entry *e = first(&s, false);
		field_set_value(&e->f, "Mine", NULL, 0);
		if (v < 2)
			CHECK(store_save(&s));
		else
			CHECK(store_note(&s, e->id));
		char keep[600];
		memcpy(keep, dir, sizeof keep);
		store_free(&s); /* ended here */
		store_init(&s, keep);
		p = mk(&s, keep);
		p->ready = false;
		store_load(&s);
		const char *now = v == 1 || v == 3 ? theirs : M;
		if (v < 4) {
			answer(p, M_ITEM, HREF, 1, "two", now);
		}
		answer(p, M_READY, "", 0, "", NULL);
		pim_dispatch(p);
		CHECK(store_save(&s));
		e = first(&s, false);
		CHECK(e && e->f.value && !strcmp(e->f.value, "Mine"));
		char *b = e ? body(p, e->item) : NULL;
		char nm[40];
		snprintf(nm, sizeof nm, "restart %d", v);
		same_but(nm, now, b, "|SUMMARY|");
		CHECK(b && strstr(b, "SUMMARY;LANGUAGE=de;X-FOO=\"a:b;c\":Mine\r\n"));
		if (v < 4 && b) {
			CHECK_INT(base_find(p, HREF)->pending, 1);
			answer(p, M_SENT, HREF, base_find(p, HREF)->hash, "three", b);
			pim_dispatch(p);
			CHECK(store_save(&s));
			g_free(b);
			CHECK((b = body(p, HREF)) == NULL);
			/* the texts beside the journal are gone with it */
			GDir *d = g_dir_open(keep, 0, NULL);
			const char *n;
			while (d && (n = g_dir_read_name(d)))
				CHECK(strncmp(n, "pim.orig.", 9));
			if (d)
				g_dir_close(d);
		}
		g_free(b);
		store_free(&s);
	}

	/* moved to another calendar: as it was, there */
	{
		struct store s;
		struct pim *p = fresh(&s);
		answer(p, M_ITEM, HREF, 1, "one", C[5].text);
		pim_dispatch(p);
		CHECK(store_cal_move(&s, first(&s, false)->id, "/u/two/"));
		CHECK(store_save(&s));
		char *b = body(p, first(&s, false)->item);
		CHECK(!strncmp(first(&s, false)->item, "/u/two/", 7));
		CHECK(b && !strcmp(b, C[5].text));
		g_free(b);
		store_free(&s);
	}

	/* an exception taken out again, one changed, the series moved: each in its own component */
	{
		struct store s;
		struct pim *p = fresh(&s);
		answer(p, M_ITEM, HREF, 1, "one", C[5].text);
		pim_dispatch(p);
		field_set_value(&first(&s, true)->f, "Changed there", NULL, 0);
		CHECK(store_save(&s));
		char *b = body(p, HREF);
		same_but("an exception", C[5].text, b, "|SUMMARY|");
		CHECK_INT(count(b, "SUMMARY:Weekly\r\n"), 2);
		g_free(b);
		store_free(&s);
	}

	cache_tests(M, theirs);

	clear(root, 3);
	g_free(theirs);
	return t_done("keep");
}
