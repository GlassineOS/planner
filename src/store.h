/* SPDX-License-Identifier: GPL-2.0-or-later
 * The planner's data (spec 001 FR-020 to FR-028): entries keyed by their date or period,
 * their kind and, for free text, their slot. Each entry's handwriting field holds its ink
 * (strokes in the field's own coordinates, numbered as the writing region numbered them),
 * its value (the reading, the person's text-mode edits applied) and the region's saved state.
 * Entries are kept as iCalendar objects (VEVENT, VTODO, VJOURNAL) in one file; the template
 * choices in another, so no template operation can touch an entry. No cairo, no Wayland. */
#ifndef PL_STORE_H
#define PL_STORE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- dates: days since 1970-01-01, local wall-clock ---- */
int day_from_ymd(int y, int m, int d);
void day_to_ymd(int day, int *y, int *m, int *d);
int day_weekday(int day); /* 0 = Monday */
int days_in_month(int y, int m);
int day_today(void);
int week_number(int day); /* ISO 8601 */

enum pkind { P_DAY, P_WEEK, P_MONTH };
struct period {
	enum pkind kind;
	int start; /* its first day */
};
struct period period_of(enum pkind k, int day);
int period_end(struct period p); /* its last day */
struct period period_step(struct period p, int n);
bool period_eq(struct period a, struct period b);
const char *pkind_name(enum pkind k);
/* strftime for a day, in the interface's words (i18n.h): fmt "%a %-d %b", translated where it is a sentence's */
void day_text(char *out, size_t n, const char *fmt, int day);
int pkind_parse(const char *s);

/* ---- a handwriting field ---- */
struct pl_point {
	float x, y, p; /* field coordinates, pressure 0..1 */
	uint32_t t;
};
struct pl_stroke {
	uint32_t k; /* the region's number for it */
	struct pl_point *pt;
	int n;
};
/* a word of the value, as the region laid it out: an ink word is its strokes moved by dx, dy;
 * a set word (set in Autograph, the person's font: edited or added in text mode) is an outline,
 * path (op codes 0 move, 1 line, 2 quad, 3 cubic, 4 close, each followed by its coordinates),
 * in box. Field coordinates. */
struct pl_word {
	uint32_t start, len; /* bytes of the value */
	bool set;
	uint32_t *ks;
	int nks;
	float dx, dy;
	float box[4];        /* x, y, width, height */
	float *path;
	int npath;
};
/* the person's display opt-ins (FR-011): a field's own choice, else the settings' */
enum { SHOW_FOLLOW, SHOW_OFF, SHOW_ON };
/* bytes start to start + len of a field's value */
struct pl_span {
	uint32_t start, len;
};
struct field {
	struct pl_stroke *s;
	int ns;
	char *value;  /* the field's current text (the reading with edits): what search uses */
	uint8_t *state; /* the region's saved state, opaque */
	size_t state_len;
	struct pl_word *w; /* the value's word layout (none: the strokes as written) */
	int nw;
	struct pl_stroke *neat; /* the neatened strokes, by the raw stroke's number */
	int nneat;
	uint8_t neaten, autograph; /* SHOW_* */
	uint32_t gen; /* its ink's version: new on every change to strokes, neat strokes or words (0: none yet) */
	uint32_t ktop; /* one past the highest stroke number it has held (also of strokes gone since) */
	/* the words of the value that came from elsewhere (spec 002 FR-010, FR-017): an outside
	 * entry's text as it arrived, less each word the person has changed since. Shown typed,
	 * or in another hand (FR-016), never as the person's ink or font */
	struct pl_span *out;
	int nout;
	/* read with it: X-GLASSINE-<field>SUM, the text the planner wrote beside its ink (a hash);
	 * another text means another app changed it (001 FR-025a) */
	bool hassum;
	unsigned long long sum;
	/* the view's outside-words layout (view.c): the ink version (gen) and a hash of the text, the spans and
	 * the face it was measured for, so it is not measured again until one of them changes (0: never) */
	uint32_t ol_gen;
	unsigned long long ol_sig;
};
void field_free(struct field *f);
void field_add_stroke(struct field *f, uint32_t k, const struct pl_point *p, int n);
void field_remove_stroke(struct field *f, uint32_t k);
/* strokes a field's region may have numbered that the planner hasn't had yet (on their way,
 * or not kept): a number taken for ink from elsewhere stays this far past what it has held */
#define PL_K_AHEAD 256
/* a number for a stroke that comes into the field from another region (that region counts
 * apart): past every number the field held and every one its own region may still give
 * before the stroke is handed back to it (a region numbers on above what it is handed) */
uint32_t field_fresh_k(const struct field *f);
void field_set_value(struct field *f, const char *text, const void *state, size_t len);
/* the word layout (copied); n 0 clears it */
void field_set_words(struct field *f, const struct pl_word *w, int n);
/* false: that neat stroke was there already, the same */
bool field_set_neat(struct field *f, uint32_t k, const struct pl_point *p, int n);
const struct pl_stroke *field_neat(const struct field *f, uint32_t k);
/* the word an ink stroke belongs to, or -1 (ink that is no word: a drawing) */
int field_word_of(const struct field *f, uint32_t k);
bool field_empty(const struct field *f);
/* every word of the value is from elsewhere (an outside entry's field as it arrived) */
void field_mark_outside(struct field *f);
/* the bytes start..start+len of the value are one word from elsewhere, or inside one */
bool field_outside(const struct field *f, uint32_t start, uint32_t len);
/* the ink's extent (right, bottom) in field coordinates; 0 when empty */
void field_extent(const struct field *f, double *right, double *bottom);

/* ---- entries ---- */
/* E_JOURNAL: a journal entry or an event note (spec 003): a VJOURNAL of a date with no slot */
enum ekind { E_EVENT, E_TODO, E_NOTE, E_PRIO, E_HABIT, E_MARK, E_JOURNAL, E_NKINDS };

/* an entry's uid as the file has it: other calendar apps write long ones */
#define PL_UID 256
/* what of an entry the planner doesn't model, kept as it came (store.c) */
struct keep;

/* a calendar of the person's store (spec 002 FR-001 to FR-004, pim 001): its collection's
 * href, its name, where it is ("on this device", its account's server), the kinds it takes,
 * whether it is read-only, and whether the person hid it in the planner. Without the store
 * the planner has none: its entries are its own file's */
#define PL_HREF 256
/* CK_UNSAID: the server doesn't say what its calendar holds (spec 003 FR-024): the planner may try it once
 * with a journal object; the kinds then are only a guess (events and to-dos) */
enum { CK_EVENT = 1, CK_TODO = 2, CK_JOURNAL = 4, CK_UNSAID = 8 };
#define CAL_TAKES(c, ck) (((c)->kinds & (ck)) || ((ck) == CK_JOURNAL && ((c)->kinds & CK_UNSAID)))
struct pl_cal {
	char href[PL_HREF];
	char name[64];
	char where[96];
	uint8_t kinds;
	bool ro, local, hidden;
	char account[64]; /* its account's id ("": on this device) */
	char jr_why[160]; /* the planner tried it with a journal object and it was refused: why, in plain words ("": not) */
};

struct entry {
	uint32_t id;     /* local; the file keeps uid */
	char uid[PL_UID];
	enum ekind kind;
	struct period per; /* to-do, note, priority: their period; event, mark: their day (P_DAY) */
	int start, end;    /* timed event: minutes from per.start's midnight, end may pass 24:00 */
	bool allday;       /* event over whole days: start, end in days from per.start (end exclusive) */
	bool done;         /* to-do */
	int rank;          /* priority: 1..; to-do: its order */
	long long age;     /* when it was made (unix seconds): the oldest open gives way first */
	char stamp[24];    /* its DTSTAMP as it came ("": written from age) */
	char slot[32];     /* note: its slot */
	char cal[PL_HREF]; /* its calendar's href ("": the planner's own file) */
	char item[PL_HREF]; /* in the person's store: the calendar object it is in ("": not yet) */
	char rel[PL_UID];   /* mark: its habit's uid as it came (RELATED-TO), until the habit is there */
	uint32_t habit;    /* mark: the habit's id */
	struct field f;    /* its title, its text */
	/* an event's own page (board event.open): where, notes and with (its participants), each
	 * a handwriting field like its title */
	struct field xf[3];
	/* an event's page's choices, kept and written to the file (RRULE, VALARM) for the calendar
	 * backend; the planner itself neither repeats an event nor reminds of it (spec 001, out of
	 * scope): REP_*, and minutes before the start (-1: none) */
	int repeat;
	int remind;
	/* the entry's lines the planner doesn't model (an outside entry's links, attendees,
	 * exceptions, more reminders, time zones), and the lines of those it does as they came:
	 * written back unchanged (spec 002 FR-011, SC-003), each modelled one while the planner
	 * hasn't changed what it read from it. NULL: an entry made here */
	struct keep *keep;
	/* a timed event's zone (spec 002 FR-040 to FR-043): floating (Z_FLOAT), UTC or a TZID,
	 * and its start and end in it, u0 and u1: moments (UTC seconds) when zoned, wall-clock
	 * seconds when floating. per, start and end above are the local times shown, derived
	 * from them with the device's zone; lday, lstart, lend: what they were derived as, so a
	 * change of the local times (a drag, the page) is seen and written back in the zone */
	uint8_t zk;
	char tzid[128];
	long long u0, u1;
	int lday, lstart, lend;
	bool lset;
	bool outside; /* it came from elsewhere (X-GLASSINE-ORIGIN): it keeps its zone */
	/* an event note (spec 003 FR-016, FR-020, FR-022): its event's uid (RELATED-TO;RELTYPE=PARENT),
	 * for a note of one occurrence of a repeating event that occurrence's key (X-GLASSINE-OCC),
	 * and the event's last known title (X-GLASSINE-HEADING, TEXT), shown as a plain "Note on
	 * <title>" when the event is no longer there or the note no longer belongs to it */
	char ev[PL_UID];
	bool ev_occ;
	long long ev_key;
	char head[160];
	bool sumtext; /* a journal entry with a SUMMARY and no DESCRIPTION: its text is its SUMMARY */
	/* an outside to-do's DTSTART (0) and DUE (1) as they came: their kind (tz_parse_value's,
	 * -1 none), wall time and TZID, so a move to another day keeps both, shifted */
	int8_t tdk[2];
	long long tdw[2];
	char tdz[2][64];
	/* a series (spec 002 FR-030 to FR-037): its RRULE's value (NULL: none), its EXDATEs and
	 * RDATEs. An exception (an occurrence changed on its own, RECURRENCE-ID): has_rid, rid.
	 * Starts and occurrences are keys: moments (UTC seconds) for a series in a zone, clock
	 * seconds for a floating or all-day one */
	char *rule;
	long long *exd, *rdt;
	int nexd, nrdt;
	bool has_rid;
	long long rid;
	/* its RECURRENCE-ID as it came (tz_parse_value's kind, -1 none; wall time; TZID), read
	 * again with its series (the series' kind of key) */
	int8_t ridk; /* kind + 1 (0: none) */
	long long ridw;
	char ridtz[128];
	/* an occurrence before the change the views are making to it: its start and end keys and
	 * fields (a phantom as it was made, an exception as it was read or last answered for) */
	bool bset;
	long long bu0, bu1;
	/* an occurrence shown and not stored (a "phantom", store_events): its series' id; what it
	 * was made with, so a change by the views is seen (and kept as an exception) */
	uint32_t series;
	unsigned long long pval[4]; /* EF_N: its fields' text and strokes, hashed */
	unsigned long long psig;
	bool pdone;
	int premind;
};
enum { Z_FLOAT, Z_UTC, Z_TZ };
/* an entry's handwriting fields: its title or text, and an event's page's */
enum { EF_TITLE, EF_WHERE, EF_NOTES, EF_WITH, EF_N };
_Static_assert(EF_N == 4, "entry.pval");
enum { REP_NEVER, REP_DAILY, REP_WEEKLY, REP_MONTHLY, REP_YEARLY, REP_N };
/* field sub of e (EF_*): NULL when e has no such field (only an event has more than its title) */
struct field *entry_sub(struct entry *e, int sub);
void entry_fields_free(struct entry *e);

struct choice {
	struct period from; /* a single period: from == to */
	int to;             /* the last day it covers, or -1: onwards */
	char tmpl[40];
};

/* an entry by its uid and, for an exception, its RECURRENCE-ID */
struct pl_del {
	char uid[PL_UID];
	bool has_rid;
	long long rid;
};

/* a calendar object as the store has it (its own text), and the planner's rendering of what
 * it read from it: a change is put into the text (ics.h), never written from the model */
struct pl_orig {
	char item[PL_HREF]; /* "": not in the store now (moved, deleted elsewhere): by its uid */
	char uid[PL_UID];
	char *text, *base;
	char *next; /* the rendering being sent */
	bool kept;  /* in pim.orig.<jid>, beside the journal */
};

struct occ_memo;
struct uidx; /* the entries by uid and by the object they are in (store.c) */
struct store {
	struct entry **e;
	int n, cap;
	uint32_t next_id;
	struct choice *c;
	int nc;
	char def[3][40];   /* each kind's default template ("" = the built-in default) */
	char *dir;         /* NULL: in memory only (tests, renders) */
	/* the settings (FR-053): the display opt-ins for every field (FR-011) */
	bool neaten, autograph;
	float strength;    /* neatening, 0..1 */
	int min_lane;      /* the day agenda's smallest lane, logical px (BK_MIN_LANE) */
	/* spec 002 FR-016: how outside entries' words are shown, the person's choice (OUT_*: typed,
	 * the default; another hand; a shipped handwriting font); hand_ready: the system announces
	 * another hand available (handwriting 007 FR-004). Another hand is used only with both */
	int outside_hand;
	bool hand_ready;
	/* the file's time zones (VTIMEZONE), as they came: outside entries' times name them */
	char *zones;
	/* the device's zone (tz.h tz_local), and the zones entries named, read once */
	const struct tz *devz;
	struct tzc *tzc;
	int ntzc;
	/* the entries' file as this store last read or wrote it: a save finds another writer's
	 * entries (another instance) by a change of it, and keeps them */
	bool seen;
	long long seen_ino, seen_size, seen_mtime;
	struct pl_del *deleted; /* entries deleted here: another writer's copy of them stays deleted */
	int ndel;
	/* the journal (store_note): this instance's is planner.journal.<jid> (jid: the process
	 * id unless set); the journals of instances that ended without saving, replayed at load */
	int jid;
	char (*replayed)[64];
	int nrep;
	/* the occurrences of series the views were given (store_events): entries of their own,
	 * found by store_get, never written; one the views changed becomes an exception */
	struct entry **ph;
	int nph, cph;
	/* a hash of the phantoms by (series id, key), so an occurrence is found without a walk of them all
	 * (phx_ok: it has every one of ph) */
	struct entry **phx;
	int cphx;
	bool phx_ok;
	/* the occurrence keys store_occurrences made, by the series and the range asked (a direct-mapped memo,
	 * each valid for the series as its sig says): a views' layout asks for the same ones again and again */
	struct occ_memo *occ;
	struct uidx *ux;
	/* the store's calendars (none without it), the default for events, to-dos and journal
	 * entries (pim 001 FR-011), and the calendars the person hid here (settings.conf) */
	struct pl_cal *cals;
	int ncal;
	/* the entries are the person's store's (pim; the pim client sets it before store_load):
	 * planner.ics is neither read nor written; the journal is pim.journal.<jid>; a save hands
	 * the entries to push (false: kept in the journal for the next save) */
	bool pim;
	bool (*push)(struct store *s, void *ud);
	void *push_ud;
	char cdef[3][PL_HREF];
	/* pim: the object deleted elsewhere while its page is open (FR-015): its entries are kept
	 * in the journal until the person answers */
	char hold[PL_HREF];
	struct pl_orig *orig;
	int norig;
	/* what of the journals was replayed over the cached entries, before the store was read
	 * (store_pim_replay_early) */
	struct pl_del *early;
	int nearly;
	char (*earlyj)[64];
	int nearlyj;
	bool origkept; /* some of its pim.orig files may be there */
	char (*hide)[PL_HREF];
	int nhide;
	/* the journal calendar (spec 003 FR-024): the href the person chose ("": on this device, the
	 * store's local calendar that takes journal entries, else the planner's own file) */
	bool jr_blank;      /* the journal's paper: blank, else lined (spec 003 FR-004) */
	int jr_sync;        /* how often the journal syncs: 0 daily (default), 1 hourly, 2 on request (FR-027) */
	int jr_index;       /* how often the index is brought up to date: 0 daily (default), 1 on idle or charging, 2 hourly, 3 on request (FR-047); kept for the search part */
	int jr_reply;       /* the reply note's timeout: 0 10 minutes (default), then 2, 5, 20 and 30 minutes (FR-043e); kept for the search part */
	char jtry[PL_HREF]; /* the account calendar being tried once with a journal object (FR-024), "": none */
	char jprev[PL_HREF]; /* the place before it, where the journal goes back if it refuses */
	char jcal[PL_HREF];
};

void store_init(struct store *s, const char *dir);

/* tests: the layout's caches off (the occurrence memo, the exception and phantom hashes, the outside words
 * kept), so every answer is computed from the entries as it was before them; a test compares both */
extern bool pl_caches_off;

/* ---- the person's store (pim client) ---- */
/* calendar object item ("": one not made yet) of uid: its entries (a series with its
 * exceptions; a mark naming its habit) and the time zones they name, as one VCALENDAR; NULL:
 * no entry is in it */
char *store_item_ics(struct store *s, const char *uid, const char *item);
/* x is now in the object item (set from outside the store: its lookups by object are kept right) */
void store_item_set(struct store *s, struct entry *x, const char *item);
/* calendar object href of calendar coll as the store has it now: its entries replace what the
 * planner had of it (by UID and RECURRENCE-ID, so open pages and regions keep them); its uid
 * into uid. false: nothing in it */
bool store_take_item(struct store *s, const char *coll, const char *href, const char *text, char *uid, size_t n);
/* the object to send for item: its own text with what changed here put into it, or a new one.
 * sending: this rendering is what store_item_sent is told of. NULL: no entry is in it, or the
 * change doesn't fit the text (never rewritten for that) */
char *store_item_body(struct store *s, const char *uid, const char *item, bool sending);
/* the store has text for item now, as store_item_body rendered it last (sending) */
void store_item_sent(struct store *s, const char *item, const char *text);
/* item's text as the store has it; NULL none */
const char *store_orig(const struct store *s, const char *item);
/* item is deleted: its text is nothing to write into any more */
void store_orig_drop(struct store *s, const char *item);
/* another app changed item meanwhile: what is changed here goes into text now */
void store_orig_text(struct store *s, const char *item, const char *text);
/* entries' object item ("": uid's) is another one now */
void store_orig_move(struct store *s, const char *uid, const char *from, const char *to);
/* a change made in an earlier run over base (the text it was made to; NULL unknown), as body:
 * item's entries with it, to be sent into the text the store has now */
void store_take_change(struct store *s, const char *coll, const char *href, const char *base, const char *body);
/* calendar object href gone from the store: its entries go */
void store_drop_item(struct store *s, const char *href);
/* the journals of instances that ended before saving, over what the store holds now (after
 * the first reading of the person's store); true: there were some, a save is due */
bool store_pim_replay(struct store *s);
/* the same for what the store held when it was last read (its entries cached), before the first
 * reading: the changes to those; the rest waits for store_pim_replay */
void store_pim_replay_early(struct store *s);
void store_free(struct store *s);
struct entry *store_add(struct store *s, enum ekind k, struct period per);
struct entry *store_get(struct store *s, uint32_t id);
void store_delete(struct store *s, uint32_t id);
/* entries of kind k whose period is exactly p (slot for notes, NULL any), in order */
int store_list(struct store *s, enum ekind k, struct period p, const char *slot, struct entry **out, int max);
/* timed and all-day events touching day */
int store_events(struct store *s, int day, struct entry **out, int max);

/* ---- a field's writing region applied to the store (wl.c; tests drive it without Wayland) ---- */

/* what a field makes when a stroke comes and it has no entry: an empty row's entry, or the
 * same again when its entry was emptied (struck out) and deleted. kind E_NKINDS: nothing */
struct fmake {
	enum ekind kind;
	struct period per;
	char slot[32];
	int rank;
};
/* a stroke for the field whose entry is *entry (0: none yet): made when there is none, the
 * stroke kept with it; *entry set. NULL when nothing is to be made */
struct entry *field_stroke(struct store *s, uint32_t *entry, int sub, const struct fmake *mk, uint32_t k,
			   const struct pl_point *p, int n);
/* the region's value: strokes that left (gone), the text and the saved state. An entry other
 * than an event whose ink and text are all gone is deleted, *entry = 0 (true). sub: which of
 * the entry's fields (EF_*; only an event's title makes or deletes anything) */
/* the value the region sends is what the field has already (a restored region tells it again) */
bool field_value_same(struct store *s, uint32_t entry, int sub, const char *text, const struct pl_word *w, int nw, size_t ngone,
		      const void *state, size_t len);
bool field_value(struct store *s, uint32_t *entry, int sub, const char *text, const struct pl_word *w, int nw,
		 const uint32_t *gone, size_t ngone, const void *state, size_t len);
/* text typed in text mode into a field with no entry yet (an empty row): its entry, made
 * with the text as its value until the region's value comes. NULL when nothing is made */
struct entry *field_typed(struct store *s, uint32_t *entry, int sub, const struct fmake *mk, const char *text);
/* a field's opt-in, its own choice or else the settings' */
bool field_neaten(const struct store *s, const struct field *f);
bool field_autograph(const struct store *s, const struct field *f);

/* the template a period uses, and how it got it: 0 its own, 1 a range, 2 onwards, 3 default */
const char *store_template(const struct store *s, struct period p, int *how);
void store_choose(struct store *s, struct period from, int to, const char *tmpl);
/* the choice i gone (its periods use the next choice that covers them, else the default) */
void store_unchoose(struct store *s, int i);
/* entry id moved to the period of its kind that holds day (an event keeps its times) */
bool store_move(struct store *s, uint32_t id, int day);

/* the files (FR-024: written at once, atomically) */
bool store_load(struct store *s);
/* entries; when the file changed since this store read or wrote it, the entries only the
 * file has (written by another instance) are taken in first, except those deleted here */
bool store_save(struct store *s);
/* entry id as it is now, kept at once (FR-024) without writing the whole file: appended to
 * this instance's journal and synced. Marks and deletes are not journalled (save them).
 * store_load replays every journal after planner.ics, the latest of each entry winning.
 * store_save writes planner.ics with what a running instance only journalled (entries it
 * doesn't know) and what an ended one left, then removes its own journal and the ended
 * ones'; a running instance's journal stays until that instance saves */
bool store_note(struct store *s, uint32_t id);
bool store_save_choices(struct store *s);
bool store_save_settings(struct store *s);
/* spec 002 FR-016: the choices for outside words */
enum { OUT_TYPED, OUT_HAND, OUT_PATRICK, OUT_ITIM, OUT_N };
/* outside words are shown in another hand: chosen, and available (spec 002 FR-016) */
bool store_outside_hand(const struct store *s);
/* the shipped handwriting font outside words are set in (its family and its size against the
 * typed face, *k), NULL: typed or another hand */
const char *store_outside_font(const struct store *s, double *k);
/* choice c's font (NULL: none), its name in the settings and its size against the typed face */
const char *store_face_font(int c, const char **name, double *k);
/* the entries' file as text (tests: a template switch must leave it byte for byte) */
char *store_ics(const struct store *s);
bool store_parse_ics(struct store *s, const char *text);

/* time zones (spec 002 FR-040 to FR-044) */
struct tz;
/* the zone a TZID names: the file's VTIMEZONE of it, the device's zone, else the system's
 * zone of that name. NULL: none (its times are read as floating) */
const struct tz *store_zone(struct store *s, const char *tzid);
/* the device's zone changed (tz_local): every zoned event's local times derived again from
 * its moment, floating ones keep their clock time. true: they were */
bool store_tz_check(struct store *s);
/* an event whose zone isn't the device's (FR-042): its zone's name for people ("New York")
 * and its start and end there, minutes from the start day's midnight there. false: none */
bool store_event_zone(struct store *s, struct entry *x, char *name, size_t n, int *start, int *end);

/* repeating events (spec 002 FR-030 to FR-037) */
enum { SCOPE_THIS, SCOPE_FOLLOWING, SCOPE_ALL };
/* x's series when x is an occurrence of one (shown, or an exception); else NULL. *first: x is
 * its first occurrence (This and following is then All, spec 002 edge cases) */
struct entry *store_series_of(struct store *s, const struct entry *x, bool *first);
/* exception id, its time put back and nothing else of its own: it goes, the occurrence is the
 * series' again (a scope card answered by a tap outside); false: it stays */
bool store_scope_revert(struct store *s, uint32_t id);

/* store_scope_change and store_scope_delete change more than one entry (the series, its
 * exceptions, a new series): the caller saves (store_save), a note isn't enough.
 * The changes the views made to occurrence id (its times, day, fields) applied to scope
 * (FR-033): This makes or changes its exception; This and following ends the series before it
 * and starts a new one from it; All changes the series, its exceptions keeping their own
 * changes. Without a call, a changed occurrence is kept as This (store_note, store_save).
 * Returns the id that now holds the change (an exception, or a series) */
uint32_t store_scope_change(struct store *s, uint32_t id, int scope);
/* occurrence id deleted for scope; store_delete of an occurrence is This */
bool store_scope_delete(struct store *s, uint32_t id, int scope);
/* each occurrence start (key) of series m in [from, to], in order, without the removed ones */
int store_occurrences(struct store *s, const struct entry *m, long long from, long long to, long long *out, int max);

/* calendars (spec 002 FR-001 to FR-004, FR-020) */
/* calendar c added or changed (by its href); its hidden flag is the person's choice here */
void store_cal_set(struct store *s, const struct pl_cal *c);
void store_cal_clear(struct store *s);
/* the default calendar of each kind: event, todo, journal hrefs (NULL: unchanged) */
void store_cal_defaults(struct store *s, const char *event, const char *todo, const char *journal);
const struct pl_cal *store_cal(const struct store *s, const char *href);
/* an entry's calendar (NULL: the planner's own file, or one the store no longer lists) */
const struct pl_cal *store_cal_of(const struct store *s, const struct entry *x);
/* the kind of calendar an entry of kind k goes in (CK_*), and the default one's href */
int store_cal_kind(enum ekind k);
const char *store_cal_default(const struct store *s, enum ekind k);
/* where a new entry of kind k goes: its default, unless that is hidden here or read-only (then
 * the first shown, writable calendar that takes it) */
const char *store_cal_new(const struct store *s, enum ekind k);
/* an entry of a read-only calendar (FR-020): nothing in it can change */
bool store_read_only(const struct store *s, const struct entry *x);
/* shown in the views: its calendar not hidden here (FR-004) */
bool store_shown(const struct store *s, const struct entry *x);
/* Show switch of calendar href (FR-004); saved with the settings */
void store_cal_show(struct store *s, const char *href, bool on);
/* entry id (a series with its exceptions, FR-003) moved to calendar href: false when either is
 * read-only or href doesn't take its kind */
bool store_cal_move(struct store *s, uint32_t id, const char *href);

/* what an outside event keeps that the planner doesn't show (spec 002 FR-011), as names for
 * its page's Also ("Link · Attachment · 2 more reminders · Status"); "" none */
void store_also(const struct entry *x, char *o, size_t n);

/* search (FR-050): entries whose current text (an event's: its title and its page's fields)
 * contains every word of q, newest first */
int store_search(struct store *s, const char *q, struct entry **out, int max);
/* the keyword fallback of Ask (spec 003 FR-048): entries that have ANY of the question's distinct words of
 * three letters or more that are not common ones (the, and, der, ...), the one with most of them first,
 * the newest first among equals. At most max */
int store_search_any(struct store *s, const char *q, struct entry **out, int max);

#endif
