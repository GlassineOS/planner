/* SPDX-License-Identifier: GPL-2.0-or-later
 * The journal's data (spec 003): journal entries and event notes as calendar journal objects
 * (E_JOURNAL; the exact properties are in the README), the journal calendar and its place,
 * the entries of a date in the order begun, the marks of the week and month views, and what
 * becomes of an event's notes when it moves or is deleted. No cairo, no Wayland. */
#ifndef PL_JOURNAL_H
#define PL_JOURNAL_H
#include "store.h"

/* an entry the journal page of its date shows (FR-021, FR-025): a journal entry or event note,
 * or a journal entry made elsewhere without a slot (002 FR-013's "Notes", also shown there) */
bool jr_is(const struct entry *x);

/* ---- the journal calendar and its place (FR-024) ---- */
/* the href new entries and notes go to: the one the person chose while it is there and takes
 * journal entries and isn't read-only, else the store's local ("On this device") calendar that
 * takes them, else "" (the planner's own file, without the store) */
const char *jr_cal(const struct store *s);
/* the choice: href, or NULL/"" for "On this device" (saved with store_save_settings) */
void jr_cal_choose(struct store *s, const char *href);
/* how many of the journal's entries and notes are not in calendar href, and moving them all
 * there (with their ink) with the choice. false: href takes no journal entries or is read-only */
int jr_cal_pending(const struct store *s, const char *href);
/* whether calendar c can be the journal's place: takes journal entries and isn't read-only */
bool jr_cal_takes(const struct pl_cal *c);
/* what a calendar of an account is for the journal's place (spec 003 FR-024, Scenario 8): offered
 * (its server lists journal entries among its components), not offered (it lists only events and
 * to-dos, is read-only, or refused a journal object when tried), or tried once (it says nothing) */
enum { JR_OFFER_NO, JR_OFFER_YES, JR_OFFER_TRY };
int jr_offer(const struct pl_cal *c);
/* the person picked calendar href: offered ones take the journal at once (with their entries); one
 * to be tried takes them tentatively, and what the server says decides: jr_try_result(accepted) keeps
 * it, a refusal sends the journal back where it was and records the reason (why: the server's own words,
 * or NULL for plain ones) on the calendar. false: not offered */
bool jr_place_pick(struct store *s, const char *href);
void jr_try_result(struct store *s, bool accepted, const char *why);
/* the journal object the try is made with: the oldest journal entry in the calendar being tried (NULL: none
 * written yet, the first one written is the try) */
const struct entry *jr_try_object(const struct store *s);
bool jr_cal_move(struct store *s, const char *href);

/* ---- a date's page ---- */
/* the entries and notes of day shown there, in the order begun (hidden calendars' left out) */
int jr_day(struct store *s, int day, struct entry **out, int max);
/* marks[i] for day from + i, 0 <= i <= to - from: the day holds entries or notes (FR-013),
 * computed without reading ink. Returns how many are marked */
int jr_marks(struct store *s, int from, int to, bool *marks);
/* ---- changing when an entry was begun (FR-039a) ---- */
/* the minute of the day (0..1439, local time) x was begun */
int jr_minute(const struct entry *x);
/* x's date is its event's day and changed only by moving the event: a note still linked to its event */
bool jr_day_fixed(const struct entry *x);
/* x was begun at minute (0..1439) of day instead: its place among the day's entries follows (they are shown
 * in the order begun, a tie keeping the order it had, the moved one last), and on another day it shows there.
 * A note keeps its event's day. Only when it was begun and the day it belongs to change: its ink, reading and
 * place in its own lines are untouched (the search index follows with the day in what is handed over, FR-047).
 * false: not a journal entry, read-only, or nothing changed. The caller journals the change */
bool jr_move(struct store *s, struct entry *x, int day, int minute);

/* a new, empty entry of day, in the journal calendar; ev: the event it is a note of (an
 * occurrence of a repeating one: that occurrence). NULL: out of memory */
struct entry *jr_add(struct store *s, int day, const struct entry *ev);
/* x (made empty by field_stroke for a note's row) becomes a note of ev */
void jr_link(struct store *s, struct entry *x, const struct entry *ev);

/* ---- event notes (FR-016 to FR-020) ---- */
/* the notes of event ev (an occurrence: its own), in the order begun */
int jr_notes(struct store *s, const struct entry *ev, struct entry **out, int max);
/* the event a note belongs to, as shown on the note's date (an occurrence for a repeating
 * one); NULL: it belongs to none (kept as a plain entry, or its event isn't there) */
struct entry *jr_note_event(struct store *s, const struct entry *note);
/* the event's title as text for note's heading: its event's reading, else the last known */
void jr_heading(struct store *s, const struct entry *note, char *o, size_t n);
/* ev changed (moved to another day, its title changed): its notes follow, each noted in the
 * journal when journal is set (else the caller saves). How many changed */
int jr_follow(struct store *s, const struct entry *ev, bool journal);
/* ev is to be deleted (FR-019): what its notes become. keep: each stays as a journal entry of
 * its date headed by the event's last title, linked to no event; else they are deleted. Of a
 * repeating event's occurrence its own notes, of a series (all: every occurrence's) */
int jr_release(struct store *s, const struct entry *ev, bool keep, bool all);
/* the same for "This and following events": the notes of occurrence ev and of every later occurrence
 * of its series, each given the choice the person made (keep: plain entries headed by the event's
 * title; else deleted). Notes of earlier occurrences and notes of every occurrence are untouched.
 * jr_following counts them without changing anything */
int jr_release_following(struct store *s, const struct entry *ev, bool keep);
int jr_following(struct store *s, const struct entry *ev);

#endif
