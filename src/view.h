/* SPDX-License-Identifier: GPL-2.0-or-later
 * One screen of the planner (the design's boards, GlassineOS/ui designs/planner): the header
 * bar (navigation and the (i)), the period's widgets on the fluid grid, and the overlays (the
 * (i) popover, the cog's menu inside it, a hidden-entries list, the template picker). The view
 * is laid out into fields (each one writing region) and tap targets, then painted with cairo.
 * No Wayland: wl.c turns the fields into regions and the taps into actions. */
#ifndef PL_VIEW_H
#define PL_VIEW_H
#include <cairo.h>
#include <stdbool.h>
#include "ask.h"
#include "editor.h"
#include "grid.h"
#include "lanes.h"
#include "look.h"
#include "store.h"

/* the pen as the planner draws it and as the panel previews it while the frame is on its
 * way (glassine_ink_v1 set_brush, the same numbers): diameters in surface px at no and at
 * full pressure, pressure^PL_INK_EXP between */
#define PL_INK_WMIN 1.3
#define PL_INK_WMAX 2.5
#define PL_INK_EXP 1.0
double pl_ink_width(double pressure);

/* OV_CARD: an event's card (a tap on its title); OV_DELETE: the card that asks before an event
 * is deleted; OV_PAGE: the event's own page, the whole screen (board event.open); OV_SCOPE: the
 * card that asks which occurrences of a repeating event a change applies to (spec 002 FR-032;
 * boards sync.scope.drag, sync.scope.write, sync.scope.delete) */
enum overlay { OV_NONE, OV_INFO, OV_MENU, OV_HIDDEN, OV_PICKER, OV_SETTINGS, OV_TITLE, OV_MOVE, OV_CARD, OV_DELETE, OV_PAGE, OV_SCOPE,
	       OV_ENTRY, /* a journal entry's card (spec 003 FR-039; boards journal.write) */
	       OV_ASK    /* the paper's reply note under the entry asked (FR-041; boards journal.ask): waiting for the answer
			  * (nothing is shown) or laid on the page. The pen and the page's targets are not blocked by it */ };
/* what the scope card asks about */
enum { SC_TIME, SC_TEXT, SC_DELETE };

/* a handwriting field: one writing region */
enum fkind {
	F_ENTRY,  /* an entry's field (its title, its text) */
	F_NEW,    /* an empty row: the first stroke makes the entry */
	F_FREE,   /* an agenda's free time: reading off, a drawn block makes an event */
	F_NAME,   /* the template editor's name, written with the pen (no entry) */
	F_SLOT,   /* a new slot's name in the template editor (no entry) */
};
struct vfield {
	enum fkind k;
	char name[PL_UID + 40]; /* the region's name, unique on the surface (an entry's uid, for a page's field with its sub) */
	uint32_t entry;     /* F_ENTRY */
	int sub;            /* F_ENTRY: which of the entry's fields (EF_*: an event's page has more) */
	enum ekind ekind;   /* F_NEW: what to make */
	struct period per;  /* F_NEW: its period; F_FREE: the day */
	char slot[32];
	int rank;
	double x, y, w, h;  /* surface coordinates */
	double guide, first; /* ruled lines in region coordinates (0: none) */
	int layer;
	/* F_FREE: minutes of the day at y and per px (its first hour's), and its scale: minutes to y
	 * (from the field's top) and back, taller where a group is drawn in rows */
	double min0, mpp;
	struct tmap tm;
};

enum act {
	A_NONE, A_VIEW, A_PREV, A_NEXT, A_TODAY, A_INFO, A_COG, A_BACK, A_CLOSE, A_TICK, A_DAY, A_HIDDEN, A_TEXTMODE,
	A_PICKER, A_PICK, A_SCOPE, A_HABIT, A_EVENT, A_MORE,
	A_SETTINGS, A_SET_NEATEN, A_SET_STRENGTH, A_SET_AUTOGRAPH, /* the settings sheet */
	A_SET_CAL, A_SET_ACCOUNTS, /* its calendars (spec 002 FR-004): a Show switch (arg the calendar), Settings' accounts page */
	A_SET_PAGE,    /* the settings' pager: arg -1 or +1 (FR-004) */
	A_SET_SHEET,   /* a sheet of the settings: arg 1 Outside entries, 2 New entries go to, 3 where the journal is kept, 4 how often it syncs, 5 the search index */
	A_SET_FACE,    /* how outside words are shown: arg OUT_* (spec 002 FR-016) */
	A_SET_DEFAULT, /* where new entries go: arg the calendar, id the kind (0 events, 1 to-dos, 2 notes; FR-002) */
	A_TM_NEATEN, A_TM_AUTOGRAPH, A_TM_DONE,                   /* the bar above the keyboard */
	A_SEARCH, A_RESULT,                                         /* search in the (i) popover */
	A_OPEN, A_MOVE, A_MOVE_NAV, A_MOVE_TO,  /* the hidden list's Open and Move; Move's calendar: arg -1/+1, a day */
	A_YEAR, A_CELL, A_RANGE_CHANGE, A_RANGE_REMOVE, /* the year planned ahead: Plan ahead, a period (arg its day), a choice (arg its index) */
	A_YEAR_NAV, /* the year's arrows: arg -1/+1 */
	A_EDIT, /* open the template editor: arg 0 edit, 1 new, 2 copy */
	A_ED,   /* an editor action: arg enum ed_op, id its argument + 100 (a widget's index for select) */
	/* an agenda's event (FR-018), id the event: its start's and its end's handle (a finger's
	 * drag moves that end, held still the card that deletes it) */
	A_EV_TOP, A_EV_BOT,
	A_EV_ASK,                /* its card's Delete event: the card that asks */
	A_EV_OPEN,               /* its card's Open: its page */
	A_DEL_KEEP, A_DEL_YES,   /* the asking card: Keep (also a tap outside), Delete event */
	/* the event's page (board event.open): Back, the day (the month to pick from), a time's
	 * − or + (arg 0 start −, 1 start +, 2 end −, 3 end +), Repeat's and Remind's choices (arg
	 * the choice), Delete event (it asks first: arg 1 the dialog's Delete event, 2 its Keep) */
	A_PG_BACK, A_PG_DAY, A_PG_TIME, A_PG_REPEAT, A_PG_REMIND, A_PG_DELETE,
	A_PG_GONE, /* deleted elsewhere (board sync.deleted): arg 0 Close, 1 Keep it */
	A_PG_CAL, /* the page's Calendar row: arg the choice (view.pg_cal) */
	A_FOLD, /* a small agenda's fold bar, arg its day: the whole day, every event in it (board event.more) */
	A_WHOLE_BACK, /* Back in the bar of the whole day opened from a fold bar: the page it was opened from */
	A_SC, /* the scope card: arg SCOPE_THIS, SCOPE_FOLLOWING, SCOPE_ALL, or -1 (Keep, a tap outside) */
	/* the journal view (spec 003; boards journal.*): a finger tap on the top edge shows the controls,
	 * a tap outside hides them; Paper (arg 0 lined, 1 blank), New entry, the day's events in the margin,
	 * the day's entries and a tap on one (id), the date's picker; a tap on an entry (id) opens its card
	 * with Delete entry (it asks: arg 1 Delete entry, 0 Keep), Edit and Ask; a note's heading and a
	 * margin event (id) open the event's card */
	A_JR_CTL, A_JR_HIDE, A_JR_PAPER, A_JR_NEW, A_JR_EVENTS, A_JR_LIST, A_JR_GO, A_JR_DATE, A_JR_ENTRY, A_JR_DEL, A_JR_TYPE,
	A_JR_ASK, A_JR_HEAD, A_JR_EV,
	/* a page mark of the header bar (FR-009a): arg -1 the page before, 1 the next */
	A_JR_PAGE,
	/* event notes (spec 003 FR-013 to FR-019): a date's mark (arg: the day), the event card's Add note
	 * (id: the event) and a note listed on it (id: the note), the delete card's two choices about
	 * the notes (arg 1: Delete event and its notes, 2: Delete event, keep notes) */
	A_JR_MARK, A_EV_NOTE, A_JR_NOTE, A_DEL_NOTES,
	/* the settings' Journal section (FR-050): a setting that goes round its choices (arg 0 the sync interval, 1 the
	 * index interval, 2 the reply note's timeout), the place chosen (arg the calendar, -1 On this device) and the
	 * card that confirms moving the entries (arg 1 Move, 0 Keep them where they are) */
	A_JR_SET, A_JR_PLACE, A_JR_PLACE_GO,
	/* a choice of the journal's interval sheets (arg 0 the sync interval, 1 the index interval; id: the value) */
	A_JR_PICK,
	/* an entry's time and date (FR-039a), on its card: A_JR_WHEN arg 1 opens the time picker, 2 the date's month, 0 closes
	 * the card (Cancel, a tap outside); A_JR_STEP the picker's hour − (0) and + (1), minute − (2) and + (3); A_JR_SETTIME
	 * its Set; A_JR_DAY a day of the month (arg: the day number), moving the entry there. The month's arrows are A_MOVE_NAV */
	A_JR_WHEN, A_JR_STEP, A_JR_SETTIME, A_JR_DAY,
	/* the reply note (FR-041 to FR-046): Ask on the card (id: the entry); a result (id: the entry it opens); More; "Search the
	 * words" (the planner's own search, FR-048); a tap anywhere else (it goes, and does nothing else) */
	A_ASK_RES, A_ASK_MORE, A_ASK_WORDS, A_ASK_OUT,
	/* the field card (spec 001 FR-012): A_FIELD_EDIT its Edit (text mode for the field it names), A_FIELD_OUT a tap anywhere
	 * else (it closes, and does nothing else) */
	A_FIELD_EDIT, A_FIELD_OUT,
};
struct vhit {
	double x, y, w, h;
	enum act a;
	int arg;        /* A_EVENT: 1 when its title is cut */
	uint32_t id;
	bool fixed;     /* on the bar above the keyboard: screen coordinates, never scrolled */
};

/* A timed event of a day agenda as its pair of brackets (FR-018; boards event.stack,
 * event.drag, event.title): page coordinates, as laid out */
struct vev {
	uint32_t id;
	int s0, e0;            /* its minutes on the agenda's day */
	struct lane ln;        /* its lane in its cluster */
	double y, h;           /* the brackets' rows: the top serif at y, the lower at y + h */
	double spine, w;       /* its "[" (2 px from spine - 1) and its lane's width: "]" at spine + w */
	double tx, tw, th;     /* its title's field: from tx, tw wide, th tall from y */
	double ink[4];         /* its title's ink on the page, x, y, w, h (w 0: none) */
	bool cut;              /* its title cut at the closing bracket */
};
#define V_EVS 64
#define V_FOLDS 8
#define V_RULES 160
struct vbox {
	double x, y, w, h;
};
/* a journal entry as the journal page laid it out (page coordinates): the rows it takes (y0 to y1),
 * its ink's box (x, y, w, h; w 0: none) and the field for the pen */
struct jrow {
	uint32_t id;
	double y0, y1, ink[4];
};
#define V_JROWS 96
#define V_JPAGES 64

/* Another hand for outside words (spec 002 FR-016 to FR-018): word() gives the strokes of one
 * word from elsewhere (text, len bytes) written in the device's other hand at px (field units,
 * from the word's left edge and the top of its line), made once and kept by whoever writes them
 * (handwriting 007 FR-030); NULL while they aren't ready, and the word is shown typed. Used only
 * while store_outside_hand(); nothing sets it until the pen interface hands text from elsewhere to
 * a region and announces another hand (handwriting 007 FR-004, FR-026), so outside words are typed */
struct pl_hand {
	const struct pl_stroke *(*word)(void *ud, const char *text, size_t len, double px, int *n);
	void *ud;
};

#define V_FIELDS 160
/* the header bar's height (logical px): 60, and taller by as much as its title and its
 * subtitle grow with the text size (GlassineOS/shell spec 012), as the last layout found */
double view_bar_h(void);
/* where a popup of height h lies vertically in [top, bot] (below the header bar, above the screen's foot): clamped; or
 * beside an item spanning [a0, a1] (gap away, below it, above it when above_first): the side where it fits, else clamped */
double view_pop_clamp(double top, double bot, double y, double h);
double view_pop_y(double top, double bot, double a0, double a1, double h, double gap, bool above_first);
#define V_BAR view_bar_h()
#define V_PAD 12 /* the page's inset */
#define V_HITS 600 /* the days of a year: a target per day */
struct view {
	/* what is shown */
	struct period per;
	int today;
	const struct tmpl *t;
	int how;          /* how the period got its template (store_template) */
	enum overlay ov;
	int hidden_kind;  /* OV_HIDDEN: which row of the popover */
	int scope;        /* OV_PICKER: 0 only this period, 3 the default */
	bool text_view;   /* the cog's text mode for the whole view (shown as on) */
	double W, H;      /* the surface, logical px */
	bool land;
	/* laid out */
	struct grid g;
	double page_y;    /* the page's top (below the bar) */
	struct vfield f[V_FIELDS];
	int nf;
	struct vhit hit[V_HITS];
	int nh;
	int hidden_count;
	double pop_x, pop_y, pop_w, pop_h; /* the open popover's rectangle */
	uint32_t drag; int drag_s0, drag_e0; /* an event being dragged (its brackets dashed), and where it was */
	int drag_end;       /* 0 it is moved by its title, 1 its start is held, 2 its end (that serif thickens) */
	/* the day agendas' events as laid out */
	struct vev ev[V_EVS];
	int nev;
	/* the now line as the last layout drew it (FR-018, board event.more): its y (0: none), its
	 * dot's middle, and the pieces of it left between the events and fold bars it breaks
	 * around (x, width); the events folded into a small agenda's bars */
	double now_y, now_dot;
	double now_seg[16][2];
	int nnow;
	int folded;
	struct vbox fold[V_FOLDS]; /* the fold bars */
	struct vbox rule[V_RULES]; /* the day agendas' hour, half-hour and row rules as drawn (h: their width) */
	int nrule;
	int nfold;
	/* the whole day opened from a fold bar: day whole_day shows the day agenda's template
	 * (every event of the day) until another period is chosen; Back in its bar returns to
	 * whole_from, the period the fold bar was on, at its scroll (whole_scroll, kept while
	 * the keyboard that moved the page, whole_vis, is still the same) */
	bool whole;
	int whole_day;
	struct period whole_from;
	double whole_scroll, whole_vis;
	/* the event the pen writes in, or hovers over: the other brackets of its cluster grey */
	uint32_t focus;
	/* the title being written (FR-018): the event whose title took the pen's last strokes,
	 * until the pen pauses (view_pen_pause), and the box those strokes cover on the page (x0,
	 * y0, x1, y1). The writing near them goes into it, wherever its pen-down lies */
	uint32_t wr;
	double wr_box[4];
	/* a bracket being drawn with the pen down the hour margin (board event.draw): its day, its
	 * minutes so far (draw_on false: none) */
	bool draw_on;
	int draw_day, draw_s, draw_e;
	/* OV_DELETE: a stroke that struck the title through, page coordinates (owned by the
	 * caller), shown while the card asks; OV_PAGE: its dialog asking before Delete */
	const struct pl_point *xout;
	int nxout;
	bool page_ask;
	/* OV_SCOPE, for event title: a time change (its old start, minutes), a text change, or a
	 * delete (with xout) */
	int sc_kind, sc_was;
	/* OV_PAGE: the calendars its Calendar row offers (indexes into the store's), A_PG_CAL's arg
	 * one of them (spec 002 FR-003) */
	int pg_cal[8], npg_cal;
	/* text mode (FR-012 to FR-017): the layout stays; the keyboard covers the screen below
	 * vis_h and the page moves up by scroll (whole rows) to reach a field under it */
	int tm;             /* 0 ink mode, 1 one field, 2 the whole view */
	char tm_name[PL_UID + 40]; /* the field being edited (its name), "" none */
	const char *tm_text; /* its text, the caret at tm_cur (bytes); owned by the caller */
	int tm_cur;
	bool tm_neaten, tm_autograph; /* its two switches as shown */
	/* the whole view: a field's current text (its reading with the edits); NULL: its value */
	const char *(*text_of)(void *ud, const struct vfield *f);
	void *text_ud;
	double vis_h;       /* 0: all of H */
	double scroll;
	/* search, at the top of the (i) popover (FR-050) */
	bool search;
	const char *q;      /* the words searched for; owned by the caller */
	int q_cur;
	bool q_any;         /* the words came from Ask's fallback (spec 003 FR-048): entries with any of them, the best first; typing makes it a plain search again */
	uint32_t title;     /* OV_TITLE: the event whose cut title shows whole, or an entry opened */
	bool pg_gone;       /* OV_PAGE: its event was deleted elsewhere (spec 002 FR-015) */
	/* OV_SETTINGS: its sheet (0 the settings, 1 Outside entries, 2 New entries go to), its page
	 * and how many the layout made (FR-004), and the sample's title (FR-016: one per showing) */
	int set_sheet, set_page, set_pages, sample;
	int idx_foot;       /* the date of the newest entry the search service has been handed (0: none), for the index sheet */
	enum overlay back;  /* OV_TITLE, OV_MOVE: where Close goes back to */
	uint32_t move;      /* OV_MOVE: the entry being moved */
	int move_at;        /* OV_MOVE: a day of the month (the year, for a month's entry) shown */
	/* OV_PICKER's year planned ahead (board templates.year) and a range being chosen: rg_n
	 * periods tapped (rg0 first, rg1 last), for the template rg_tmpl ("" none yet) */
	bool year;
	int year_off;       /* the year shown: the view's year plus this (the arrows) */
	int rg_n, rg0, rg1;
	char rg_tmpl[40];
	bool from_set;      /* "From … on" of another date than the view's (a choice changed) */
	int from_day;
	struct editor *ed;  /* the template editor, when open: it takes the whole screen */
	struct pl_hand hand; /* another hand for outside words (spec 002 FR-016) */
	char ring[40];      /* the picker rings this template (a new one just saved), else the one in use */
	/* the journal view (spec 003): the page of the date v->per.start. jr_ctl: the controls are
	 * shown (FR-003); jr_events: the day's events in the margin (FR-012, not kept); jr_list: the
	 * day's entries (FR-009); the paper (FR-004) is the store's setting; OV_ENTRY: the entry jr_entry's
	 * card, jr_ask its question before Delete entry. Laid out: the entries' rows, the empty paper's
	 * top (jr_new_y), the page's height (the scroll's end) */
	bool journal, jr_ctl, jr_events, jr_list, jr_ask;
	uint32_t jr_entry;
	int jr_pick;                  /* OV_ENTRY: 0 the card, 1 its time picker beside it, 2 its date's month in its place (FR-039a) */
	int jr_min;                   /* the time picker: the minute of the day it would set (move_at: the month shown) */
	double pk_x, pk_y, pk_w, pk_h; /* the picker's rectangle, page coordinates (0 width: none): what a step repaints */
	uint32_t jr_for;              /* "Add note": the next entry written is a note of this event */
	int jr_for_n;                 /* the event's notes when Add note was pressed: once there are more, the note is made
	                               * (it has its own heading) and the open row below it is a plain entry again */
	uint32_t jr_to;               /* the entry the page scrolls to when next laid out */
	bool jr_to_new;               /* the page scrolls to its open row when next laid out */
	double jr_top, jr_bot;        /* while the controls are shown: the page's free part lies between these screen
	                               * heights (below the bar, above the tools or the day's list); jr_bot 0: none */
	int jr_move;                  /* the settings' place card: 0 none, 1 the journal would move to this device, 2 + i to calendar i */
	int del_notes, del_sc;        /* the delete card asks about this many notes (FR-019); del_sc: the scope it waits for, -1 none */
	struct jrow jr[V_JROWS];
	int njr;
	double jr_new_y;
	/* the pages (FR-009a): where each begins (page coordinates; the first is the header bar's height), laid out; the one
	 * shown; the page the open row was on at the last layout (-1: none yet); jr_row_y: the row a tap on empty paper
	 * opened the row card at (OV_ENTRY with jr_entry 0) */
	double jr_pg[V_JPAGES];
	int jr_npg, jr_page, jr_open_pg;
	double jr_row_y;
	/* the field card (spec 001 FR-012): a finger tap on a handwriting field of the day, week, month or an event's page
	 * opens it, never text mode; fc_name: the field (view_field_tap), fc_x, fc_y: the spot tapped, page coordinates;
	 * it lies over the page, whatever the overlay (the page's own, or none) */
	bool fc_on;
	char fc_name[PL_UID + 40];
	double fc_x, fc_y;
	/* OV_ASK: the note (FR-041). Not the person's ink, not in the store, in no entry: the page under it is the page
	 * without it, byte for byte, when it is gone */
	struct ask_note note;
	int note_vis;            /* the results laid out now (the rest wait behind More or the note's scroll) */
	double note_max;         /* how far its contents scroll */
};

struct hidden_group {
	enum ekind kind;
	char slot[32];
	int n;
	char label[64];
};
int view_hidden(struct store *s, const struct tmpl *t, struct period per, struct hidden_group *out, int max);

void view_layout(struct view *v, struct store *s, const struct look *L, cairo_t *measure);
/* view_layout measured as view_paint will draw at scale (device px per logical px): text is
 * measured at the size it is painted, so what is laid out (targets, fields, a dialog's
 * buttons) lies where it is painted. A measure at another scale wraps and fits text
 * differently, and a target can land off its painted control */
void view_layout_at(struct view *v, struct store *s, const struct look *L, double scale);
void view_paint(struct view *v, struct store *s, const struct look *L, cairo_t *cr);
/* keep painted ink per field (on by default); off drops what is kept */
void view_ink_cache(bool on);
/* the refused screen (FR-001): no writing regions on this system */
void view_paint_refused(const struct look *L, cairo_t *cr, double W, double H, struct vhit *close);
/* the target at x, y on the screen (the page's targets moved up by scroll) */
const struct vhit *view_hit(const struct view *v, double x, double y);

/* ---- what a tap changed on the screen ----
 * A tap whose cause is known repaints only the part of the page it changed: a popover or card opened or closed
 * over the same page (the bar and the popover's rectangle, before and after), a to-do ticked (its row's strip).
 * view_snap before the tap, view_damage after the layout; 0: the whole page (the fallback, and what anything
 * that moved something else gets: the layouts' geometry is compared). A rectangle is in logical px on the
 * screen; tick: the entry ticked (0 none). tests compare each against a whole paint, pixel by pixel */
struct vshot {
	bool plain; /* nothing but the page: no text mode, search, editor */
	bool fc;    /* the field card is up */
	enum overlay ov;
	struct period per;
	const struct tmpl *t;
	double scroll, pop[4];
	unsigned long long geom;
};
struct vrect {
	double x, y, w, h;
};
void view_snap(const struct view *v, struct vshot *s);
int view_damage(const struct vshot *before, const struct view *v, uint32_t tick, struct vrect *r, int max);
/* the handwriting field at x, y on the screen, not under an overlay (NULL: none) */
const struct vfield *view_field_at(const struct view *v, double x, double y);
/* A finger tap at x, y on the screen (spec 001 FR-012): on a handwriting field it opens the field card at that spot, with
 * Edit, and nothing else changes: no text mode, no keyboard. Returns the field (NULL: no field there, nothing opened).
 * Edit is A_FIELD_EDIT (text mode is the planner's: the field is view_field_named(v, v->fc_name)); a tap anywhere
 * else is A_FIELD_OUT. view_field_close: the card goes (a tap outside, the pen put down, a page turn); true if it was up */
const struct vfield *view_field_tap(struct view *v, double x, double y);
bool view_field_close(struct view *v);
const struct vfield *view_field_named(const struct view *v, const char *name);
/* the page's scroll that brings field f above the bar over the keyboard (whole rows) */
double view_scroll_to(const struct view *v, const struct vfield *f);
const struct vfield *view_field_of(const struct view *v, uint32_t entry);
/* A stroke drawn into an agenda's free time f (FR-018), its points in f's coordinates. A
 * tall narrow stroke over an hour or more is the block drawn over the event's time (true):
 * start and end are its extent in 30-minute steps. Any other stroke is writing (false): the
 * event starts at the half hour it starts in and lasts an hour */
bool view_free_block(const struct vfield *f, const struct pl_point *p, int n, int *start, int *end);
/* The event that stroke makes, laid out at once (relayout lays out v again): a block's
 * stroke goes; writing's stroke is the title's first ink (*kept), stroke k of the event's
 * field, moved into it as the layout placed it, so it stays where it was written. NULL: none */
struct entry *view_free_stroke(struct view *v, struct store *s, const struct vfield *f, uint32_t k,
			       const struct pl_point *p, int n, void (*relayout)(void *ud), void *ud, bool *kept);
/* The whole day opened from a fold bar (A_FOLD, board event.more): day shows every event in
 * the day agenda's template, and the period shown before (with its scroll) is kept for Back.
 * view_whole_shown: that day is what is shown (its bar has Back). view_whole_back: Back,
 * the page the fold bar was on again (false: no whole day shown, nothing changed). Choosing
 * any other period clears it (whole false) */
void view_whole_open(struct view *v, int day);

/* ---- the journal view (spec 003) ---- */
/* the journal page of day (from any view: a mark, the header bar's Journal) */
void view_journal_open(struct view *v, int day);
/* the pen went down on the page (or writing began): the controls, the list and an entry's card go
 * (FR-003, FR-039); true when something was shown. The events in the margin go when writing again */
bool view_journal_pen(struct view *v);
/* the entry whose rows hold the pen-down y (page coordinates) and whose ink the stroke runs through
 * from before its first letter to past its last (the strike-through of 001 scenario 2): its id, else 0 */
uint32_t view_jr_strike(const struct view *v, const struct pl_point *p, int n);
/* the words in entry id's reading (its card says how many it holds) */
int view_jr_words(struct store *s, uint32_t id);
/* turn the journal page by delta pages (kept within 0..pages-1); true when it changed (FR-009a) */
bool view_jr_turn(struct view *v, int delta);
/* show the page that holds page y (the page coordinates a layout gave); true when it changed */
bool view_jr_show(struct view *v, double y);
/* where entry id's rows begin (page coordinates), or -1 */
double view_jr_scroll_to(const struct view *v, uint32_t id);

/* ---- the reply note (spec 003 FR-040 to FR-043, FR-046) ---- */
/* Ask on entry's card: the card goes, the note waits for question seq (nothing is shown until the answer) */
/* an entry's time and date (spec 003 FR-039a): the card's time (arg 1) and date (2) open their picker (the time's again closes it),
 * arg 0 (Cancel, a tap outside) closes the card; a step of the time picker: the hour − (0) and + (1) by 1, the minute − (2) and
 * + (3) by 5, each round the clock, the other part unchanged */
void view_jr_when(struct view *v, const struct entry *e, int arg);
void view_jr_step(struct view *v, int arg);

void view_ask_begin(struct view *v, uint32_t entry, uint32_t seq);
/* the answer: laid down as the note (false: it is not wanted any more, the person turned the page or
 * did something else, or asked again) */
bool view_ask_show(struct view *v, const struct ask_note *n);
/* the note goes: its page as it was (the scroll it moved for room is put back). true when one was there */
bool view_ask_close(struct view *v);
/* "More": the next results */
void view_ask_more(struct view *v);
/* the note's contents moved by dy (a finger's drag inside it): true when they moved */
bool view_ask_scroll(struct view *v, double dy);
/* a result opened (FR-046): a journal entry or event note on its journal page, an event on its card
 * (its day), a to-do in its period's view; the note goes. Returns the entry to be shown (a to-do or event the
 * view has no place for: the hidden list, as a search result's opening rule), else 0. false in *ok: the entry is gone */
uint32_t view_ask_open(struct view *v, struct store *s, uint32_t id, bool *ok);

bool view_whole_shown(const struct view *v);
bool view_whole_back(struct view *v);
/* the laid out event id (NULL: none) */
const struct vev *view_ev(const struct view *v, uint32_t id);
/* A pen stroke (page coordinates) that strikes an event's title through (FR-018, board
 * event.delete): it starts before the title's first letter and runs past its last, along the
 * title's ink. The event (whose lane holds the stroke's start), else 0: a stroke that starts
 * inside the title, or doesn't cross all of it, is writing */
uint32_t view_strike(const struct view *v, const struct pl_point *p, int n);
/* The day agenda's hour margin at x, y (page coordinates): its free time field there (NULL:
 * none). A pen stroke down the margin draws a bracket: an event over its rows (board
 * event.draw) */
const struct vfield *view_margin_at(const struct view *v, double x, double y);
/* the event whose lane holds x, y (page coordinates) and the field it writes into there, else 0 */
uint32_t view_lane_at(const struct view *v, double x, double y);
/* A stroke the free time took whose pen-down lies in an event's lane, outside its title's
 * field, or in the gap between two lanes (the nearest bracket's): that event's title's ink on
 * the pixels it was written on (FR-018, board event.route), its points q in page coordinates.
 * The title keeps it under a number of its own (*kept_as), never the free time's region's
 * number for it, nor one its title's region gave or may still give: the two regions count
 * apart. *gap: it came down in the gap. NULL: no event's */
struct entry *view_lane_stroke(const struct view *v, struct store *s, const struct pl_point *q, int n, uint32_t *kept_as,
			       bool *gap);
/* Where a pen stroke went (FR-018): nowhere; its field's own entry; a new event (writing: the
 * stroke its title's first ink; a block: the stroke goes); an event's title from its lane or
 * the gap beside its bracket; the title being written, from near its strokes. k: the number
 * its title keeps it under */
enum vpen { VP_NONE, VP_FIELD, VP_NEW, VP_BLOCK, VP_LANE, VP_GAP, VP_WRITING };
struct vpen_out {
	enum vpen how;
	uint32_t k;
};
/* The title being written (FR-018) takes the writing near it: a stroke whose pen-down lies
 * within about a line above or below the strokes it took since the pen last paused, or a
 * word's gap before or after them, whichever region took the stroke or none. Its event (0:
 * none at x, y, page coordinates) */
uint32_t view_writing_at(const struct view *v, double x, double y);
/* A stroke the region of field f took (not the free time), stroke k of that region, its points
 * q in f's coordinates: kept with the field's entry (*entry, made from mk when there is none).
 * In another event's title, near the title being written (view_writing_at) and not on that
 * title's own ink, it is the writing's (VP_WRITING): the field's entry doesn't keep it */
struct entry *view_field_pen(struct view *v, struct store *s, const struct vfield *f, uint32_t *entry,
			     const struct fmake *mk, uint32_t k, const struct pl_point *q, int n, struct vpen_out *o);
/* A stroke the free time f took (no strike-through), stroke k of its region, its points q in f's
 * coordinates: writing near the title being written is its (no block: a block makes its own
 * event); else an event's title when its pen-down lies in that event's lane or the gap beside
 * its bracket (view_lane_stroke); else a new event (view_free_stroke) */
struct entry *view_free_pen(struct view *v, struct store *s, const struct vfield *f, uint32_t k, const struct pl_point *q,
			    int n, void (*relayout)(void *ud), void *ud, struct vpen_out *o);
/* A stroke outside every field, its points q in page coordinates, that is no strike-through
 * and no bracket drawn down the hour margin: near the title being written, its; else begun in
 * an agenda's hour margin, writing there: a new event as in the free time (view_free_stroke);
 * else none (a tap, or outside every agenda) */
struct entry *view_out_pen(struct view *v, struct store *s, const struct pl_point *q, int n, void (*relayout)(void *ud),
			   void *ud, struct vpen_out *o);
/* the pen paused (the settle's pause), or did something else: no title is being written */
void view_pen_pause(struct view *v);
/* the event whose bracket is nearest x, y (page coordinates) when x lies in the gap between
 * one lane's "]" and the next lane's "[" of a group at that y (the "[" at the same distance),
 * else 0 (board event.route) */
uint32_t view_gap_at(const struct view *v, double x, double y);
/* the pen moved dx across and dy down from its pen-down in the hour margin: a bracket being
 * drawn (more than 12 px down and more down than twice across), unless it began near the title
 * being written (board event.draw) */
bool view_margin_line(double dx, double dy);
/* a line drawn down the hour margin of free time f from page y0 to y1 (either way): the
 * event's minutes, from the half hour it began in to the half hour it reached, at least 30
 * (board event.draw) */
void view_margin_span(const struct vfield *f, double y0, double y1, int *start, int *end);
/* under an overlay: the field takes no strokes */
bool view_covered(const struct view *v, const struct vfield *f);
/* the journal's controls lie over screen point (x, y): the page there takes no stroke and no tap of its own */
bool view_under_controls(const struct view *v, double x, double y);
/* the event's card's Add note (FR-014): the journal page of the event's date, its open row heading a note of it */
void view_journal_add_note(struct view *v, struct store *s, const struct entry *ev);
/* the journal view left for another view: the page's own scroll goes with it */
void view_journal_close(struct view *v);
/* the event page's Remind choices, in minutes before its start (-1: none) */
extern const int VIEW_REMIND_MIN[5];
/* the made-up sample title i (spec 002 FR-016; any i) */
const char *view_sample(int i);
/* a choice of template as the picker and the year list name it: from the period of kind k at
 * day from to the one at day to (to < 0: on from there, to == from: that period only), its year
 * added where it isn't shown_year: "weeks 1–13 · Jan–Mar", "from week 14 on · from Apr",
 * "week 20", "12 Apr to 23 Apr", "from April 2027 on" */
void view_choice_name(enum pkind k, int from, int to, int shown_year, char *o, size_t n);

/* the planner's drawing for Home's widgets (spec 004; no view, no window): the words from outside laid out
 * (once per read of the store), and a field drawn in a line as a row of the views draws it; its right edge */
void view_row_prepare(struct store *s, const struct look *L, UiGc *g);
double view_row_field(struct store *s, const struct look *L, UiGc *g, const struct field *f, double x, double y, double w, double h,
		      bool bottom);

#endif
