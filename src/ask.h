/* SPDX-License-Identifier: GPL-2.0-or-later
 * Ask, and the index behind it (spec 003 FR-039 to FR-048): the planner as a client of the system
 * search service (GlassineOS/search, org.glassine.Search1 on the session bus).
 *
 * The planner keeps one collection of its own in the service. The service keeps no text: it
 * answers with ids, and the planner looks each one up in its own store (FR-045). This module is
 *   - the question an entry asks (FR-040) and the note's contents (FR-041, FR-045, FR-048),
 *   - the documents the planner hands over, their stable ids, and what changed since the last
 *     batch (FR-044, FR-047), kept as ids and hashes only in <data dir>/ask.idx (never text),
 *   - the rules for when a batch may go (never while the person writes, at the set interval),
 *   - the bus client: one thread with its own connection, an eventfd in the planner's poll (as
 *     pim.c); the store is only touched by the planner's thread.
 * No cairo, no Wayland. Without the service on the bus the planner works as before: Ask says so
 * and offers its own search (FR-048). */
#ifndef PL_ASK_H
#define PL_ASK_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "store.h"

#define ASK_COLLECTION "planner"
/* the planner's name on the bus: the service calls it there (Search1.Client.ResubmitRequested), at
 * /org/glassine/Planner. $GLASSINE_PLANNER_APP_ID replaces it (the system's app model decides what an
 * app is called; the service only calls a name whose owner it resolves to the same app id) */
#define ASK_APP_ID "org.glassine.Planner"
#define ASK_QUESTION_CHARS 300 /* FR-040 */
#define ASK_PAGE 8             /* FR-041: results shown, then More */
#define ASK_MAX 40             /* results asked of the service: some are left out afterwards (FR-045) */
#define ASK_EXCERPT 80         /* FR-041: about 80 characters of a result's reading */
#define ASK_KEY 20             /* a document id: 16 hex digits */
#define ASK_TEXT 168           /* a result's excerpt, bytes */

/* ---- the question (FR-040) ---- */
/* the last ASK_QUESTION_CHARS characters of reading (by characters, never cutting a UTF-8 sequence),
 * a trailing question mark (and the space around it) not part of it. Returns its length; "" when the
 * reading is empty or only marks */
size_t ask_question(const char *reading, char *o, size_t n);

/* ---- documents (FR-044) ---- */
struct ask_doc {
	char key[ASK_KEY];  /* its id in the collection: stable, one per entry (series: its master) */
	char *text;         /* its reading, as the service takes it (never stored here) */
	char day[11];       /* "2026-03-14": its date */
	const char *kind;   /* "entry", "note", "event", "todo" */
	char ev[PL_UID];    /* a note's event's uid ("": none) */
	uint64_t hash;      /* of what is handed over: a change shows in it */
	int dayn;           /* its date, a day number */
};
/* the id of x's document */
void ask_key(const struct entry *x, char *o);
/* whether x is handed over, and as what: journal entries, event notes, events (title, place,
 * description) and to-dos with a reading, of calendars the planner shows (not hidden: FR-044).
 * Never ink. NULL when not */
bool ask_doc_of(struct store *s, struct entry *x, struct ask_doc *d);
/* every document the store has now (free with ask_docs_free) */
int ask_docs(struct store *s, struct ask_doc **out);
void ask_docs_free(struct ask_doc *d, int n);

/* ---- what the service has had of us: ids and hashes (FR-047) ---- */
struct ask_ix {
	char key[ASK_KEY];
	uint64_t hash;
	int day;
};
struct ask_idx {
	struct ask_ix *e; /* sorted by key */
	int n, cap;
	bool unsorted;
	long long last;   /* when the index was last brought up to date (unix seconds; 0 never) */
	char path[512];   /* "" in memory only */
};
bool ask_idx_load(struct ask_idx *x, const char *dir);
bool ask_idx_save(struct ask_idx *x);
void ask_idx_free(struct ask_idx *x);
/* forget everything handed over (and when): the next pass hands over all */
void ask_idx_clear(struct ask_idx *x);
const struct ask_ix *ask_idx_find(struct ask_idx *x, const char *key);
void ask_idx_put(struct ask_idx *x, const char *key, uint64_t hash, int day);
void ask_idx_del(struct ask_idx *x, const char *key);
/* the date of the newest entry the service has been handed (0: none): the foot of the note (FR-041, FR-047) */
int ask_idx_newest(struct ask_idx *x);

/* a batch: the documents that are new or changed (chg: indexes into docs) and the ids that must go
 * (gone: handed over earlier, no longer a document). all: every document, whatever it was
 * (a resubmission, FR-047) */
struct ask_plan {
	struct ask_doc *docs;
	int nd;
	int *chg;
	int nchg;
	char (*gone)[ASK_KEY];
	int ngone;
	bool reread;   /* handed over with the option reread, FinishReread follows */
};
void ask_plan_make(struct store *s, struct ask_idx *x, bool all, struct ask_plan *p);
void ask_plan_free(struct ask_plan *p);

/* ---- when (FR-047, SC-006) ---- */
/* the person is writing: the pen down, its pause not over (pause_ms after it lifted), a title or
 * text being written */
bool ask_writing(bool pen_down, bool busy, long long now_ms, long long pen_up_ms, long long pause_ms);
/* the index interval (the setting store.jr_index: 0 once a day, 1 on idle or charging, 2 hourly,
 * 3 only when asked) says a batch is due. Writing is the caller's gate, always first. idle_ms: since
 * the last touch or stroke */
#define ASK_IDLE_MS 120000LL      /* "idle": two minutes without a touch */
#define ASK_SPACING_S 900LL       /* "on idle or charging": at most this often */
bool ask_due(int mode, long long last_s, long long now_s, long long idle_ms, bool charging);
/* a resubmission the service asked for may go: idle or charging */
bool ask_resub_ok(long long idle_ms, bool charging);
/* the reply note's timeout in ms for the setting store.jr_reply (FR-043e) */
long long ask_timeout_ms(int setting);
/* the system was asleep between two readings of the monotonic and the boottime clocks (ms): the note
 * goes with the screen (FR-043e) */
bool ask_slept(long long mono0, long long boot0, long long mono1, long long boot1);
/* some power supply reports Charging ($GLASSINE_PLANNER_CHARGING=1/0 replaces it) */
bool ask_charging(void);

/* ---- the note (FR-041, FR-045, FR-048) ---- */
enum ask_how {
	AH_NONE,    /* no note */
	AH_WAIT,    /* asked, the answer not here yet: nothing is shown */
	AH_RESULTS, /* related things */
	AH_NOTHING, /* the service answered nothing (related) */
	AH_EMPTY,   /* the index is empty */
	AH_MISSING, /* no service (or one that cannot answer a question: no model) */
	AH_FAILED   /* the service is there and did not answer (no answer in time, an error the planner does not know) */
};
struct ask_row {
	uint32_t id;           /* the entry (looked up in the store, FR-045) */
	char kind[24];         /* "Entry", "Note", "Event", "To-do", as shown (i18n.h) */
	int day;
	bool done;             /* a to-do that is done */
	char text[ASK_TEXT];
};
struct ask_note {
	enum ask_how how;
	uint32_t seq;          /* the question this answers */
	uint32_t asked;        /* the entry asked: never among its own results */
	char question[ASK_QUESTION_CHARS * 4 + 4];
	int n;                 /* rows */
	int shown;             /* how many are shown: 8, then more (FR-041) */
	struct ask_row row[ASK_MAX];
	int foot_day;          /* the newest date the index knows (0: none) */
	double scroll;         /* inside the note, once More has made it long */
	double scroll0;        /* the page's scroll when the note was laid down (restored when it goes) */
	int index_mode;        /* the index interval setting, for the empty note's sentence */
	/* where it was laid (page coordinates), for the tests and the refresh */
	double x, y, w, h;
};
/* what the service answered, in the store's terms */
struct ask_hit {
	char key[ASK_KEY];
	double score;
};
struct ask_state {
	long long read, waiting, lost;
	bool resub;           /* resubmit_requested */
	bool ok;              /* the answer came */
};
/* the note from the service's answer: ids resolved in s (one the planner no longer has, one in a
 * hidden calendar and the asked entry itself are left out), kind, date and excerpt from the
 * entry. how says which of the four it is */
void ask_note_build(struct store *s, const struct ask_hit *hit, int nhit, const struct ask_state *st, uint32_t asked,
		    int foot_day, struct ask_note *o);
/* the excerpt of x's reading as a result shows it: about ASK_EXCERPT characters (FR-041) */
void ask_excerpt(struct store *s, struct entry *x, char *o, size_t n);
/* the note's results shown now (a page: ASK_PAGE, then more) and whether More is offered */
int ask_note_shown(const struct ask_note *n);
bool ask_note_more(const struct ask_note *n);
void ask_note_more_tap(struct ask_note *n);

/* ---- the client ---- */
struct ask;
struct ask_env {
	long long now_ms, now_s;
	bool writing;       /* ask_writing's answer: nothing goes while it holds */
	long long idle_ms;
	bool charging;
	int mode;           /* store.jr_index */
};
/* the client, its thread started; the index's state is read from s->dir. The bus is not needed to
 * open it: every call that cannot reach the service says so (never blocks the planner). NULL: out of memory */
struct ask *ask_open(struct store *s);
void ask_close(struct ask *A);
/* readable when something came back */
int ask_fd(const struct ask *A);
/* the planner's loop, every time round: batches, resubmissions, FinishReread (FR-047) */
void ask_tick(struct ask *A, struct store *s, const struct ask_env *env);
/* the person is writing now (the gate the worker looks at between two batches) */
void ask_set_writing(struct ask *A, bool on);
/* Ask on entry id (FR-040): the question is its reading. Returns the question's number, 0 when the
 * entry has none (no reading). The answer comes through ask_dispatch */
uint32_t ask_begin(struct ask *A, struct store *s, uint32_t id, const struct ask_env *env);
/* what came: AE_NOTE when the answer to the latest question is in *note (any older one is dropped);
 * AE_INDEX when the index changed (a batch took) */
enum { AE_NOTE = 1, AE_INDEX = 2 };
int ask_dispatch(struct ask *A, struct store *s, struct ask_note *note);
/* a run without a window: the service asks an app that is not running by calling its bus name, which
 * the bus answers by starting the app from its activation file (search 001 FR-022; data/
 * org.glassine.Planner.service: glassine-planner --resubmit). The run holds the name, takes the
 * request, hands the documents over when the device is idle or charging (nothing of the planner's own
 * touches is there to say so: charging, or env->idle_ms), and is done when the resubmission and its
 * FinishReread are. ask_serve is one step of it, called in a loop with env->mode 3 (no interval batches). */
enum { ASK_SERVE_WAIT, ASK_SERVE_DONE, ASK_SERVE_GAVE_UP };
struct ask_serve {
	long long t0_ms;   /* when the run began (set by the first step) */
	bool seen;         /* the request came */
};
/* first_ms: how long to wait for the request to come; max_ms: how long the whole run may take (the
 * service asks again at its next start) */
int ask_serve(struct ask *A, struct store *s, const struct ask_env *env, struct ask_serve *st, long long first_ms, long long max_ms);
/* the date of the newest entry the service knows */
int ask_foot(const struct ask *A);
/* the latest question's number, the text last asked */
uint32_t ask_seq(const struct ask *A);
const char *ask_last_question(const struct ask *A);
/* tests and the settings: how many batches and resubmissions are on their way or wanted */
bool ask_busy(const struct ask *A);
bool ask_resub_pending(const struct ask *A);
long long ask_last(const struct ask *A);

#endif
