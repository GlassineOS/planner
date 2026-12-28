// SPDX-License-Identifier: GPL-2.0-or-later
/* glassine-planner on plain Wayland: xdg-shell, shm buffers drawn with cairo, and the pen
 * interface's writing regions (libglassine-handwriting, GlassineOS/handwriting spec 005): every
 * handwriting field is one region, an agenda's free time one region with reading off. The pen
 * writes through the regions; a finger (wl_touch) or a pen tap outside the fields (tablet-v2)
 * works the controls. Only what changed is damaged, tile by tile, so the panel refreshes only
 * there (FR-061). */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <spawn.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include <glassine-handwriting.h>
#include "frame.h"
#include "hold.h"
#include "content.h"
#include "place.h"
#include "settle.h"
#include "winsize.h"
#include "trace.h"
#include "regions.h"
#include "seat.h"
#include "glassine-ink-v1-client-protocol.h"
#include "tablet-v2-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "text-input-unstable-v3-client-protocol.h"
#include "i18n.h"
#include "view.h"
#include "journal.h"
#include "pim.h"
#include "ask.h"
#include "xdg-shell-client-protocol.h"

#define PAUSE_MS 1200 /* the pause after the pen lifts before the page settles (FR-046) */
#define KBD_GONE_MS 1500 /* text mode left with the keyboard still up: then the page fits what is left */
#define TEXT_MAX 2048
#define SAVE_IDLE_MS 4000 /* strokes are journalled at once; planner.ics written after this idle time */

struct buffer {
	struct wl_buffer *b;
	void *px;
	size_t size;
	int w, h;
	bool busy, fresh;
	struct frect need; /* where it differs from the frame (changed since it was last on screen) */
};

/* an output: its mode and turn, and the logical size xdg-output gives it (0: not said) */
struct outp {
	struct wl_output *o;
	struct zxdg_output_v1 *xo;
	struct outp *next;
	int mode_w, mode_h, transform, lw, lh;
};

static struct {
	struct pim *pim; /* the person's store (pim.h); NULL: the planner's own file */
	struct wl_display *dpy;
	struct wl_compositor *comp;
	struct wl_shm *shm;
	struct xdg_wm_base *wm;
	struct wl_seat *seat;
	struct seat_in in; /* its keyboard, pointer and touch, as its capabilities come and go (seat.h) */
	struct zwp_tablet_manager_v2 *tabman;
	struct wl_surface *surf;
	struct xdg_surface *xs;
	struct xdg_toplevel *top;
	struct ghw_pen *pen;
	int out_scale;
	/* the outputs, for the size of a first frame the configure leaves open */
	struct zxdg_output_manager_v1 *xom;
	struct outp *outs;
	bool sized; /* a configure said the size */
	/* the surface's preferred scale in 120ths (0: none said): device pixels per design pixel
	 * (shell spec 012), a buffer of that many pixels shown at the logical size */
	struct wp_fractional_scale_manager_v1 *fsman;
	struct wp_viewporter *vpr;
	struct wp_viewport *vp;
	uint32_t frac;
	int W, H;          /* logical: design pixels */
	bool configured, running, dirty;
	struct settle st; /* the relayout asked for, and when it runs (FR-046) */
	bool in_tap; /* a tap is being handled: its end decides about the relayout asked */
	uint32_t tick; /* the to-do a tap ticked (view_damage) */
	struct content said; /* what the next commit is said to be (FR-062) */
	uint32_t ink_ver; /* the ink protocol's version bound */
	bool unsaid; /* GLASSINE_PLANNER_CONTENT=off: nothing is said (to compare on a device) */
	struct buffer buf[2];
	struct frame fr;   /* the page as last drawn (the damage is what changed in it) */
	struct frect part; /* a part to repaint (surface coordinates), when not all of it (dirty) */
	long long save_due; /* the journal is ahead of planner.ics: write it after the idle time */
	struct glassine_ink_manager_v1 *inkman;
	struct glassine_ink_surface_v1 *inks;
	struct store s;
	struct look L;
	char voice[32];
	struct view v;
	bool refused;
	struct vhit refused_close;
	struct region *regions;
	struct handback hb; /* restores still on their way to the service (regions.h) */
	long long pen_up_ms; /* last pen-up (strokes), for the hold */
	bool pen_down;
	/* a tap: finger or pen */
	int touch_id;
	double tx, ty, px, py;
	bool tool_down;
	double tool_x, tool_y;
	/* dragging an event (finger) */
	uint32_t drag;
	int drag_s0, drag_e0, drag_mode; /* 1 move (its title), 2 its end, 3 its start (the handles) */
	double drag_y0, drag_mpp;
	struct hold hold; /* a finger held still on an event: its card (FR-018) */
	/* the scope card (spec 002 FR-032): the occurrence's times and day before the change (a
	 * tap outside puts them back); an occurrence whose text the pen changes (asked at the
	 * pause), and the one whose field was answered for (not asked again while it is written) */
	int sc_s0, sc_e0, sc_day0;
	uint32_t sc_text, sc_answered;
	char sc_all[PL_UID + 40]; /* the occurrence (uid@rid) whose writing was answered All events */
	bool sc_back; /* the scope card came from the event's page: Keep goes back to it */
	/* the event whose page is open: its times and day when it opened */
	int pg_s0, pg_e0, pg_day0;
	/* the pen outside every field: its points (page coordinates), for a strike-through or
	 * a bracket drawn down the hour margin */
	struct pl_point *xpt;
	int nxs, xs_cap;
	bool xs_on;
	struct vfield draw_f; /* the free time whose margin the pen draws down */
	bool xs_join;         /* its pen-down near the title being written: writing, no bracket, no tap */
	double tool_p;        /* the pen's pressure (0..1), for the points kept outside the fields */
	int xs_timed;         /* those points up to here have their time (the tool's frames) */
	/* the title being written (view.h wr): the pen's time and the planner's when it last took
	 * a stroke, to see the pause (PAUSE_MS) between it and the next */
	uint32_t wr_t;
	long long wr_ms;
	bool wr_tool;         /* that stroke came by the tablet (outside the fields), not a region */
	struct region *strike_rg; /* the title's region whose stroke struck it through: its reading waits */
	/* the event the pen is in: its cluster's other brackets grey until BK_QUIET_MS after the
	 * pen lifts or leaves; hover: the pen reports where it is before it touches */
	long long quiet_ms;
	long long jr_hide_ms; /* the journal's controls go at this time (spec 003 FR-003) */
	/* what a tap on an entry's time or date repaints (FR-039a): 1 only the picker (a step, a month's arrow; old: where it
	 * was), 2 the entries between a moved entry's old and new place (top, bot: page y; same: it stayed on the day) */
	struct { int kind; double ox, oy, ow, oh, top, bot; bool same; uint32_t id; } jd;
	/* the reply note (spec 003 FR-041 to FR-043): the search service's client, the time the note goes at (its
	 * setting), the clocks that show the system slept, the last touch (the index is brought up to date idle) */
	struct ask *ask;
	long long ask_end_ms, last_in_ms, mono0, boot0;
	bool hover;
	/* the template editor (its drag by hand, a widget or its edge, is in ed.a) */
	struct editor ed;
	int ino, inowd;
	int lay_h;         /* the height the page is laid out for; the keyboard covers, never relays */
	/* text mode (FR-012, FR-013): the text being edited, its caret; edits of the whole view's
	 * other fields, sent to their regions when the view goes back to ink */
	char tm_buf[TEXT_MAX];
	int tm_cur;
	struct tedit {
		char name[PL_UID + 40];
		uint32_t entry;
		int sub;           /* which of its fields (EF_*) */
		char *text;
		uint8_t neaten, autograph; /* the field's own choice made in text mode, SHOW_* */
	} *tedits;
	int nted;
	long long tm_left_ms;
	char q[256];       /* search */
	uint32_t find;     /* a search result opened: shown in the hidden list when its view has no place for it */
	/* the keyboard: the system's on-screen keyboard types through wl_keyboard; text-input-v3
	 * says a text field has the focus, which brings it up */
	struct zwp_text_input_manager_v3 *tim;
	struct zwp_text_input_v3 *ti;
	bool ti_in, ti_on;
	struct xkb_context *xkb;
	struct xkb_keymap *km;
	struct xkb_state *ks;
	char *ti_commit;
	uint32_t ti_before, ti_after;
} P = { .out_scale = 1, .touch_id = -1, .running = true };

/* SIGTERM and the like: out of the loop, what is only journalled saved */
static volatile sig_atomic_t stop, stop_sig;
static void on_signal(int sig)
{
	stop = 1;
	stop_sig = sig;
}

/* why the main loop ended, on stderr: a window that just goes (a signal from the session, the compositor
 * closing the window or gone, a protocol error) left nothing in the log, and nothing else says which it was */
static void say_why(void)
{
	if (stop) {
		fprintf(stderr, "glassine-planner: ended by signal %d (%s)\n", (int)stop_sig, strsignal((int)stop_sig));
		return;
	}
	if (!P.running) {
		fprintf(stderr, "glassine-planner: the window was closed (by the compositor, or the Close of the refused screen)\n");
		return;
	}
	int e = P.dpy ? wl_display_get_error(P.dpy) : 0;
	if (e == EPROTO) {
		const struct wl_interface *i = NULL;
		uint32_t id = 0, code = wl_display_get_protocol_error(P.dpy, &i, &id);
		fprintf(stderr, "glassine-planner: protocol error %u on %s@%u: the compositor ended the connection\n", code, i ? i->name : "?", id);
	} else
		fprintf(stderr, "glassine-planner: lost the connection to the compositor: %s\n", e ? strerror(e) : "no reason given");
}

static long long now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

/* ---- buffers ---- */

static void buf_release(void *d, struct wl_buffer *b)
{
	((struct buffer *)d)->busy = false;
}
static const struct wl_buffer_listener buf_listener = { buf_release };

static struct buffer *get_buffer(int w, int h)
{
	for (int i = 0; i < 2; i++) {
		struct buffer *b = &P.buf[i];
		if (b->busy)
			continue;
		if (b->b && (b->w != w || b->h != h)) {
			wl_buffer_destroy(b->b);
			munmap(b->px, b->size);
			b->b = NULL;
		}
		if (!b->b) {
			int stride = w * 4;
			b->size = (size_t)stride * h;
			int fd = memfd_create("glassine-planner", MFD_CLOEXEC);
			if (fd < 0 || ftruncate(fd, b->size) < 0) {
				if (fd >= 0)
					close(fd);
				return NULL;
			}
			b->px = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
			struct wl_shm_pool *pool = wl_shm_create_pool(P.shm, fd, b->size);
			b->b = wl_shm_pool_create_buffer(pool, 0, w, h, stride, WL_SHM_FORMAT_XRGB8888);
			wl_shm_pool_destroy(pool);
			close(fd);
			wl_buffer_add_listener(b->b, &buf_listener, b);
			b->w = w, b->h = h;
			b->fresh = true;
		}
		return b;
	}
	return NULL;
}

/* ---- regions ---- */

static void scope_text_ask(void);
static void scope_done(int sc);
static void scope_open(uint32_t id, int kind, int s0, int e0, int day0);

/* Settings on its accounts page (shell spec 014 FR-001: its page argument), by the shell, else
 * Settings itself */
static void open_accounts(void)
{
	char *a1[] = { "glassine-shell", "launch", "glassine-settings", "new", "accounts", NULL };
	char *a2[] = { "glassine-settings", "accounts", NULL };
	pid_t pid;
	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init(&fa);
	signal(SIGCHLD, SIG_IGN); /* nothing waits for it */
	/* its own children are waited for as usual: SIGCHLD back to the default in it */
	posix_spawnattr_t at;
	posix_spawnattr_init(&at);
	sigset_t def;
	sigemptyset(&def);
	sigaddset(&def, SIGCHLD);
	posix_spawnattr_setsigdefault(&at, &def);
	posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGDEF);
	if (posix_spawnp(&pid, a1[0], &fa, &at, a1, environ) != 0 && posix_spawnp(&pid, a2[0], &fa, &at, a2, environ) != 0)
		fprintf(stderr, "glassine-planner: could not open Settings\n");
	posix_spawnattr_destroy(&at);
	posix_spawn_file_actions_destroy(&fa);
}

static void save(void)
{
	if (store_save(&P.s))
		P.save_due = 0;
	else if (P.pim) /* the person's store not read yet: kept in the journal, sent later */
		P.save_due = now_ms() + SAVE_IDLE_MS;
	else
		fprintf(stderr, "glassine-planner: could not save the entries\n");
}

static void layout_(const char *why, int line);
/* every layout names its caller in the trace: a layout twice in a row shows who asked for each */
#define layout() layout_(__func__, __LINE__)
static void relayout_later(void);

/* the sample title of the outside-words choice (spec 002 FR-016): another one, at random
 * (never the same of view_sample's eight twice in a row) */
static int new_sample(int old)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	int n = (int)(((ts.tv_nsec / 1000) ^ ts.tv_sec) & 0x7fff);
	return n % 8 == old % 8 ? n + 1 : n;
}

/* what came from the person's store, at the pen's pause (spec 002 FR-014): the views show
 * it at once, an open card or page its new version (FR-015) */
static void pim_take(void)
{
	pim_watch(P.pim, P.v.ov == OV_PAGE ? P.v.title : 0);
	int r = pim_dispatch(P.pim);
	if (P.s.jtry[0]) { /* a server being tried once with a journal object (FR-024): what the store said */
		const struct entry *o = jr_try_object(&P.s);
		if (o && pim_refused_uid(P.pim, o->uid)) {
			jr_try_result(&P.s, false, NULL);
			store_save_settings(&P.s);
			P.dirty = true;
		} else if (o && o->item[0]) {
			jr_try_result(&P.s, true, NULL);
			store_save_settings(&P.s);
		}
	}
	if (r & PIM_GONE)
		P.v.pg_gone = true;
	if ((P.v.ov == OV_CARD || P.v.ov == OV_PAGE || P.v.ov == OV_TITLE) && !store_get(&P.s, P.v.title)) {
		P.v.ov = OV_NONE; /* deleted elsewhere: a card closes */
		P.v.pg_gone = false;
		r |= PIM_ENTRIES;
	}
	if (r & PIM_SAVE && !P.save_due)
		P.save_due = now_ms() + 1;
	if (r & (PIM_ENTRIES | PIM_CALENDARS | PIM_GONE)) {
		if (P.W > 0)
			layout(); /* now: the calendars' rows and the entries' targets are the store's */
		else
			relayout_later();
		P.dirty = true;
	}
}

/* an entry changed by the pen: journalled at once (FR-024), planner.ics written after the
 * idle time, on the way out, or with the next whole save */
static void occ_key(const struct entry *e, char *o, size_t n)
{
	snprintf(o, n, "%s@%lld", e->uid, e->rid);
}

static void note(uint32_t id)
{
	struct entry *e = store_get(&P.s, id);
	char k[PL_UID + 40] = "";
	if (e)
		occ_key(e, k, sizeof k);
	if (e && e->kind == E_EVENT && store_series_of(&P.s, e, NULL) && (P.v.ov == OV_NONE || P.v.ov == OV_PAGE) &&
	    id != P.sc_answered)
		P.sc_text = id; /* asked at the pause which occurrences it changes (All: changed again) */
	else if (id != P.sc_answered)
		P.sc_answered = 0; /* another field: the answer was for the one before */
	if (P.sc_all[0] && strcmp(k, P.sc_all))
		P.sc_all[0] = 0;
	if (!store_note(&P.s, id)) {
		save();
		return;
	}
	P.save_due = now_ms() + SAVE_IDLE_MS;
}

/* a part of the page to repaint, surface coordinates */
static void repaint(double x, double y, double w, double h)
{
	struct frect r = { (int)floor(x) - 4, (int)floor(y) - 4, (int)ceil(w) + 8, (int)ceil(h) + 8 };
	P.part = frect_union(P.part, r);
}

/* what a change of a region's ink repaints: its field, unless the change moves more (an
 * event's title grows or shrinks its block) */
static void repaint_region(const struct region *rg, const struct ghw_point *p, size_t n)
{
	struct entry *e = rg->entry ? store_get(&P.s, rg->entry) : NULL;
	if (rg->f.layer || (e && e->kind == E_EVENT) || rg->w <= 0) {
		P.dirty = true;
		return;
	}
	repaint(rg->x, rg->y, rg->w, rg->h);
	for (size_t i = 0; i < n; i++) /* ink written past the field's edge */
		repaint(rg->x + p[i].x - 4, rg->y + p[i].y - 4, 8, 8);
}

/* the entry's field a region writes into (NULL: none yet) */
static struct field *rfield(const struct region *rg)
{
	return rg->entry ? entry_sub(store_get(&P.s, rg->entry), rg->f.sub) : NULL;
}

static struct region *region_of(struct ghw_region *r)
{
	for (struct region *x = P.regions; x; x = x->next)
		if (x->r == r)
			return x;
	return NULL;
}

static void relayout_later(void)
{
	P.st.asked = true;
	P.dirty = true;
}

static void restore(struct region *rg, struct entry *e);
static void restore_(struct region *rg, struct entry *e, bool live, bool empty);
static void delete_ask(uint32_t id, bool struck);
static void delete_done(bool del);
static void delete_notes_done(int choice);
static int notes_of(uint32_t id, int sc);

/* a stroke's points in page coordinates, kept in P.xpt (false: no memory) */
static bool xs_page(const struct ghw_point *p, size_t n, double dx, double dy)
{
	if (P.xs_cap < (int)n) {
		struct pl_point *nx = realloc(P.xpt, n * sizeof *nx);
		if (!nx)
			return false;
		P.xpt = nx, P.xs_cap = (int)n;
	}
	for (size_t i = 0; i < n; i++)
		P.xpt[i] = (struct pl_point){ (float)(p[i].x + dx), (float)(p[i].y + dy), (float)p[i].pressure, p[i].time };
	P.nxs = (int)n;
	return true;
}

/* a stroke kept in event e's title that its title's region didn't take (FR-018): handed back
 * to that region, so its reading has it */
static void to_title(struct entry *e)
{
	for (struct region *r2 = P.regions; r2; r2 = r2->next)
		if (r2->entry == e->id && r2->f.sub == 0)
			restore(r2, e);
	note(e->id);
}
static void free_relayout(void *ud)
{
	layout();
}

/* the title being written (FR-018): its writing ends at the pen's pause, from the last stroke
 * it took to this one's pen-down (t0, 0: none; tool: it comes by the tablet), and when the page
 * settles (the main loop) */
static void writing_end(const char *why)
{
	if (!P.v.wr)
		return;
	PL_TR("%s: event %u's title is written", why, P.v.wr);
	view_pen_pause(&P.v);
	if (P.sc_text == P.v.wr) /* only the title written now: an older change is asked where it was made */
		scope_text_ask();
}
static void writing_pause(uint32_t t0, bool tool)
{
	if (P.v.wr && settle_paused(tool == P.wr_tool, t0, P.wr_t, now_ms(), P.wr_ms, PAUSE_MS))
		writing_end("the pen paused");
}
/* a stroke was kept (its last point at pen time t): the writing, if any, goes on from it */
static void writing_on(uint32_t t, bool tool)
{
	P.wr_t = t, P.wr_ms = now_ms(), P.wr_tool = tool;
}

static void on_stroke(void *d, struct ghw_region *r, uint32_t k, const struct ghw_point *p, size_t n)
{
	struct region *rg = region_of(r);
	if (!rg || !n)
		return;
	P.pen_up_ms = now_ms();
	P.last_in_ms = P.pen_up_ms;
	if (P.v.journal && view_journal_pen(&P.v)) { /* writing: the controls, the card and the reply note go (FR-003, FR-039, FR-043a) */
		P.ask_end_ms = 0;
		relayout_later();
	}
	if (rg->f.k == F_NAME || rg->f.k == F_SLOT) { /* the editor's names: kept with the editor, never an entry */
		struct pl_point *q = malloc(n * sizeof *q);
		if (q) {
			for (size_t i = 0; i < n; i++)
				q[i] = (struct pl_point){ (float)p[i].x, (float)p[i].y, (float)p[i].pressure, p[i].time };
			editor_ink(&P.ed, rg->f.k == F_SLOT, k, q, (int)n);
			free(q);
		}
		P.dirty = true;
		return;
	}
	writing_pause(p[0].time, false);
	if (rg->f.k == F_FREE) {
		/* a block drawn in the free time: an event over that time, in 30-minute steps; a
		 * stroke written there: an event at that time, the stroke its title's first ink, its
		 * region there at once for the next stroke (FR-018) */
		/* a stroke from before an event's title to past its end strikes it through: the card
		 * asks, no event is made; one that comes down in an event's lane is that event's
		 * (FR-018) */
		if (P.v.ov == OV_NONE && xs_page(p, n, rg->f.x, rg->f.y)) {
			uint32_t id = view_strike(&P.v, P.xpt, P.nxs);
			if (id) {
				delete_ask(id, true);
				return;
			}
			P.nxs = 0;
		}
		struct pl_point *q = malloc(n * sizeof *q);
		if (!q)
			return;
		for (size_t i = 0; i < n; i++)
			q[i] = (struct pl_point){ (float)p[i].x, (float)p[i].y, (float)p[i].pressure, p[i].time };
		/* also one in the gap between one lane's "]" and the next one's "[": the nearest
		 * bracket's event's, its ink where it was written (board event.route); one in a
		 * lane's empty space is free time below: it makes an event, which joins the group */
		struct vpen_out o;
		struct vfield f = rg->f;
		struct entry *x = view_free_pen(&P.v, &P.s, &f, k, q, (int)n, free_relayout, NULL, &o);
		free(q);
		if (x)
			writing_on(p[n - 1].time, false);
		if (x && (o.how == VP_LANE || o.how == VP_GAP || o.how == VP_WRITING)) {
			PL_TR("stroke %u of the free time in %s of event %u: its title's stroke %u", k,
			      o.how == VP_GAP ? "the gap" : o.how == VP_LANE ? "the lane" : "the writing", x->id, o.k);
			to_title(x);
			P.dirty = true;
			relayout_later();
			wl_display_flush(P.dpy); /* the ink back to the service before the page is painted */
			return;
		}
		if (x && o.how == VP_NEW) {
			for (struct region *r2 = P.regions; r2; r2 = r2->next)
				if (r2->entry == x->id)
					restore(r2, x); /* read anew: the stroke is its first writing */
		}
		/* the title's region to the compositor now, not after the page is painted: the next
		 * letters come down in it, not in the free time */
		wl_display_flush(P.dpy);
		if (x)
			save();
		P.dirty = true;
		relayout_later();
		return;
	}
	struct entry *roe = rg->entry ? store_get(&P.s, rg->entry) : NULL;
	if (roe && store_read_only(&P.s, roe)) { /* a read-only calendar's: the stroke is not kept (spec 002 FR-020) */
		restore(rg, roe);
		P.nxs = 0;
		P.dirty = true;
		return;
	}
	struct entry *ev = rg->entry && rg->f.sub == 0 ? store_get(&P.s, rg->entry) : NULL;
	if (ev && ev->kind == E_EVENT && P.v.ov == OV_NONE && xs_page(p, n, rg->f.x, rg->f.y)) {
		/* the title struck through from before its first letter: the stroke is not kept, the
		 * card asks; the region's reading of it waits for the card (FR-018) */
		uint32_t id = view_strike(&P.v, P.xpt, P.nxs);
		if (id) {
			P.strike_rg = rg;
			delete_ask(id, true);
			return;
		}
		P.nxs = 0;
	}
	if (P.v.journal && rg->entry && P.v.ov == OV_NONE && xs_page(p, n, rg->f.x, rg->f.y)) {
		/* an entry struck through from before its first word to past its last: the card asks
		 * Delete this entry? (the strike of spec 001 scenario 2; FR-039) */
		uint32_t id = view_jr_strike(&P.v, P.xpt, P.nxs);
		if (id && id == rg->entry) {
			P.strike_rg = rg;
			P.v.jr_entry = id, P.v.jr_ask = true, P.v.jr_pick = 0, P.v.ov = OV_ENTRY;
			settle_done(&P.st);
			layout();
			P.dirty = true;
			content_tap(&P.said);
			return;
		}
		P.nxs = 0;
	}
	struct pl_point *q = malloc(n * sizeof *q);
	if (!q)
		return;
	for (size_t i = 0; i < n; i++)
		q[i] = (struct pl_point){ (float)p[i].x, (float)p[i].y, (float)p[i].pressure, p[i].time };
	bool made = !rg->entry || !store_get(&P.s, rg->entry);
	struct vpen_out o;
	struct entry *e = view_field_pen(&P.v, &P.s, &rg->f, &rg->entry, &rg->mk, k, q, (int)n, &o);
	free(q);
	if (!e)
		return;
	writing_on(p[n - 1].time, false);
	if (o.how == VP_WRITING) {
		/* the title being written's, come down in this event's title: that region is given its
		 * own ink back without it, the title being written its ink with it */
		PL_TR("stroke %u of %s near the writing of event %u: its title's stroke %u", k, rg->name, e->id, o.k);
		struct entry *own = rg->entry ? store_get(&P.s, rg->entry) : NULL;
		if (own)
			restore_(rg, own, true, true);
		to_title(e);
		P.dirty = true;
		relayout_later();
		wl_display_flush(P.dpy);
		return;
	}
	note(e->id); /* FR-024: kept at once */
	if (handback_again(&P.hb, rg)) {
		/* given to the service before a restore of its region reached it: gone there */
		PL_TR("stroke %u of %s came before its restore went through: handed back again", k, rg->name);
		restore(rg, e);
	}
	repaint_region(rg, p, n);
	if (made)
		relayout_later(); /* a new row to write in, after the pause */
}

static void on_value(void *d, struct ghw_region *r, uint32_t serial, const char *text, const struct ghw_word *w, size_t nw,
		     const uint32_t *gone, size_t ngone, const void *state, size_t len)
{
	struct region *rg = region_of(r);
	if (rg && (rg->f.k == F_NAME || rg->f.k == F_SLOT)) {
		char was[32];
		snprintf(was, sizeof was, "%s", ED_SEL(&P.ed) && ED_SEL(&P.ed)->slot ? ED_SEL(&P.ed)->slot : "");
		editor_ink_value(&P.ed, rg->f.k == F_SLOT, text, gone, (int)ngone, state, len);
		/* a new slot's name read: the page behind shows it (the field keeps its place) */
		if (rg->f.k == F_SLOT && ED_SEL(&P.ed) && strcmp(ED_SEL(&P.ed)->slot ? ED_SEL(&P.ed)->slot : "", was))
			relayout_later();
		P.dirty = true;
		return;
	}
	if (!rg || !rg->entry || !store_get(&P.s, rg->entry) || rg == P.strike_rg || store_read_only(&P.s, store_get(&P.s, rg->entry)))
		return;
	/* the word layout: unchanged words' ink moved along the line, edited words set in
	 * Autograph (FR-014) */
	struct pl_word *pw = nw ? calloc(nw, sizeof *pw) : NULL;
	float *buf = NULL;
	size_t nf = 0;
	for (size_t i = 0; pw && i < nw; i++)
		nf += w[i].npath;
	buf = nf ? malloc(nf * sizeof *buf) : NULL;
	size_t o = 0;
	for (size_t i = 0; pw && i < nw; i++) {
		pw[i] = (struct pl_word){ w[i].start, w[i].length, w[i].set != 0, (uint32_t *)w[i].strokes, (int)w[i].nstrokes,
			(float)w[i].dx, (float)w[i].dy, { (float)w[i].x, (float)w[i].y, (float)w[i].width, (float)w[i].height }, NULL, 0 };
		if (buf && w[i].npath) {
			pw[i].path = buf + o;
			pw[i].npath = (int)w[i].npath;
			for (size_t j = 0; j < w[i].npath; j++)
				buf[o++] = (float)w[i].path[j];
		}
	}
	PL_TR("value of %s: %zu words, %zu gone", rg->name, nw, ngone);
	if (field_value_same(&P.s, rg->entry, rg->f.sub, text, pw, pw ? (int)nw : 0, ngone, state, len)) {
		/* nothing new (a restored region tells its value again): nothing to repaint */
		PL_TR("value of %s unchanged", rg->name);
		free(pw);
		free(buf);
		return;
	}
	bool emptied = field_value(&P.s, &rg->entry, rg->f.sub, text, pw, pw ? (int)nw : 0, gone, ngone, state, len);
	free(pw);
	free(buf);
	if (emptied) {
		relayout_later(); /* all its ink went (struck out): the row is empty again */
		save(); /* a delete is never journalled */
	} else {
		note(rg->entry);
		repaint_region(rg, NULL, 0);
	}
}

/* a neatened stroke: shown while the field's Neaten is on (FR-011), the raw one kept */
static void on_neat(void *d, struct ghw_region *r, uint32_t k, int how, const struct ghw_point *p, size_t n)
{
	struct region *rg = region_of(r);
	struct entry *e = rg && rg->entry ? store_get(&P.s, rg->entry) : NULL;
	struct field *ef = rg ? entry_sub(e, rg->f.sub) : NULL;
	if (!ef || !n)
		return;
	struct pl_point *q = malloc(n * sizeof *q);
	if (!q)
		return;
	for (size_t i = 0; i < n; i++)
		q[i] = (struct pl_point){ (float)p[i].x, (float)p[i].y, (float)p[i].pressure, p[i].time };
	bool changed = field_set_neat(ef, k, q, (int)n);
	free(q);
	if (!changed) {
		PL_TR("neat stroke %u of %s unchanged", k, rg->name);
		return;
	}
	note(e->id);
	repaint_region(rg, p, n);
}

static const struct ghw_region_listener region_listener = { .stroke = on_stroke, .neat = on_neat, .value = on_value };

static bool covered(const struct vfield *f)
{
	return view_covered(&P.v, f);
}

static void hb_done(void *d, struct wl_callback *cb, uint32_t t)
{
	handback_back(&P.hb, (uint32_t)(uintptr_t)d);
	wl_callback_destroy(cb);
}
static const struct wl_callback_listener hb_listener = { hb_done };

/* the entry's ink back to its region; replaces what the region holds in the service, so a
 * stroke already given to it there but not yet here is handed back again when it comes
 * (handback, regions.h). A new region's first restore needs none: its rectangle follows */
static void restore_(struct region *rg, struct entry *e, bool live, bool empty)
{
	const struct field *f = entry_sub(e, rg->f.sub);
	if (!f || (!f->ns && !f->value && !empty))
		return;
	PL_TR("restore %s: %d strokes", rg->name, f->ns);
	struct ghw_stored_stroke *st = calloc(f->ns ? f->ns : 1, sizeof *st);
	struct ghw_point **pts = calloc(f->ns ? f->ns : 1, sizeof *pts);
	if (!st || !pts) {
		free(st);
		free(pts);
		return;
	}
	for (int i = 0; i < f->ns; i++) {
		pts[i] = calloc(f->s[i].n ? f->s[i].n : 1, sizeof **pts);
		for (int j = 0; pts[i] && j < f->s[i].n; j++) {
			const struct pl_point *q = &f->s[i].pt[j];
			pts[i][j] = (struct ghw_point){ q->x, q->y, q->t, q->p, 0, 0 };
		}
		st[i] = (struct ghw_stored_stroke){ f->s[i].k, pts[i], pts[i] ? (size_t)f->s[i].n : 0 };
	}
	ghw_region_restore(rg->r, st, f->ns, f->value, f->state, f->state_len);
	/* text from elsewhere that no region has held (an outside entry as it arrived): the
	 * pen interface reads only ink and a saved state back, so the region is given the text as
	 * an edit; it holds it as words without ink, the person's writing goes after them
	 * (spec 002 FR-010), and the words stay marked from elsewhere (store.c outside_follow) */
	if (f->nout && !f->ns && !f->state_len && f->value)
		ghw_region_edit(rg->r, f->value);
	for (int i = 0; i < f->ns; i++)
		free(pts[i]);
	free(pts);
	free(st);
	if (live) {
		struct wl_callback *cb = wl_display_sync(P.dpy);
		if (cb)
			wl_callback_add_listener(cb, &hb_listener, (void *)(uintptr_t)handback_sent(&P.hb, rg));
		wl_display_flush(P.dpy);
	}
}
static void restore(struct region *rg, struct entry *e)
{
	restore_(rg, e, true, false);
}

/* a new region for a field: what only a new one needs (the rest regions_sync sets) */
static struct ghw_region *region_make(void *ud, struct region *rg)
{
	rg->r = ghw_region_new(P.pen, rg->name, &region_listener, rg);
	if (!rg->r)
		return NULL;
	ghw_region_set_context(rg->r, GHW_NORMAL, 0, "");
	if (rg->f.k != F_FREE) {
		struct field *nf = rfield(rg);
		bool on = nf ? field_neaten(&P.s, nf) : P.s.neaten;
		ghw_region_set_neaten(rg->r, on, P.s.strength);
	}
	/* Set in Autograph before its ink comes back: one value, in the display asked for */
	ghw_region_set_display(rg->r, (rg->display = regions_display(&P.s, rg)) ? GHW_DISPLAY_SET : GHW_DISPLAY_INK);
	struct entry *e = rg->entry ? store_get(&P.s, rg->entry) : NULL;
	if (e)
		restore_(rg, e, false, false);
	return rg->r;
}

static void sync_regions(void)
{
	if (!P.pen)
		return;
	static const struct region_ops ops = {
		.make = region_make,
		.destroy = ghw_region_destroy,
		.rect = ghw_region_set_rect,
		.clip = ghw_region_set_clip,
		.layer = ghw_region_set_layer,
		.guides = ghw_region_set_guides,
		.reading = ghw_region_set_reading,
		.display = ghw_region_set_display,
	};
	struct region_env env = { &P.v, &P.s, P.H, P.pen_down, covered };
	regions_sync(&P.regions, &env, &ops);
}

/* ---- drawing ---- */

static double scale_now(void);
static void layout_(const char *why, int line)
{
	static double last_ms;
	double t0 = pl_trace ? pl_tr_now() : 0;
	/* this layout shows what was asked before it: the relayout waiting for the pause is answered (not in a tap: its
	 * end decides, and not while writing) */
	if (!P.in_tap)
		settle_laid(&P.st, P.pen_down || P.v.wr);
	pl_tr_text_ms = 0, pl_tr_text_n = 0;
	pl_tr_out_ms = pl_tr_ev_ms = pl_tr_list_ms = pl_tr_hid_ms = 0;
	pl_tr_out_n = pl_tr_out_kept = pl_tr_ev_n = pl_tr_list_n = 0;
	P.v.today = day_today();
	P.v.idx_foot = P.ask ? ask_foot(P.ask) : 0;
	P.v.W = P.W, P.v.H = P.lay_h ? P.lay_h : P.H;
	/* measured at the output's scale, as paint_page draws: else a wrapped text is taller
	 * or shorter when painted, and a dialog's buttons are painted off their targets */
	view_layout_at(&P.v, &P.s, &P.L, scale_now());
	double t1 = pl_trace ? pl_tr_now() : 0;
	sync_regions();
	PL_TR("layout %.1f ms (text %.1f ms, %d; outside words %.1f ms, %d measured, %d kept; events %.1f ms, %d; lists %.1f ms, %d; hidden %.1f ms), regions %.1f ms, %d fields, from %s:%d, %.0f ms after the last",
	      t1 - t0, pl_tr_text_ms, pl_tr_text_n, pl_tr_out_ms, pl_tr_out_n, pl_tr_out_kept, pl_tr_ev_ms, pl_tr_ev_n, pl_tr_list_ms,
	      pl_tr_list_n, pl_tr_hid_ms, pl_tr_now() - t1, P.v.nf, why, line, last_ms ? t0 - last_ms : 0.0);
	last_ms = t0;
}

/* device pixels per design pixel: the surface's preferred fractional scale, else the
 * outputs' whole one */
static double scale_now(void)
{
	return P.frac && P.vp ? P.frac / 120.0 : P.out_scale < 1 ? 1 : P.out_scale;
}

static void paint_page(void *ud, cairo_t *cr)
{
	double S = scale_now();
	cairo_scale(cr, S, S);
	if (P.refused)
		view_paint_refused(&P.L, cr, P.W, P.H, &P.refused_close);
	else
		view_paint(&P.v, &P.s, &P.L, cr);
}

/* the page into the frame, whole (dirty) or the part that changed; the buffer gets what
 * changed since it was last on screen, the surface the changed tiles (FR-061) */
static void draw(void)
{
	if (!P.configured)
		return;
	double S = scale_now();
	int bw = ui_device_px(P.W, S), bh = ui_device_px(P.H, S);
	struct buffer *b = get_buffer(bw, bh);
	if (!b)
		return; /* both are on screen: the next release draws */
	/* the part in device pixels: every pixel it touches */
	struct frect clip = { (int)floor(P.part.x * S), (int)floor(P.part.y * S), 0, 0 };
	clip.w = (int)ceil((P.part.x + P.part.w) * S) - clip.x, clip.h = (int)ceil((P.part.y + P.part.h) * S) - clip.y;
	const struct frect *cp = P.dirty || P.part.w <= 0 ? NULL : &clip;
	struct frect runs[128], box;
	double t0 = pl_trace ? pl_tr_now() : 0;
	pl_tr_text_ms = 0, pl_tr_text_n = 0, pl_tr_ink_ms = 0, pl_tr_ink_n = 0;
	int n = frame_update(&P.fr, bw, bh, cp, paint_page, NULL, runs, 128, &box);
	double t1 = pl_trace ? pl_tr_now() : 0;
	if (n < 0)
		return;
	for (int i = 0; i < 2; i++) {
		struct buffer *o = &P.buf[i];
		if (o->b && (o->w != bw || o->h != bh))
			o->fresh = true; /* another size (the output turned, the keyboard came or went): a box of this frame is no rect of it,
					  * and when it is used at its own size again (the other one was still on screen) it is all to copy */
		else
			o->need = frect_union(o->need, box);
	}
	if (b->fresh)
		b->need = (struct frect){ 0, 0, bw, bh };
	uint32_t *px = b->px;
	for (int y = b->need.y; y < b->need.y + b->need.h; y++)
		memcpy(px + (size_t)y * bw + b->need.x, P.fr.cur + (size_t)y * bw + b->need.x, (size_t)b->need.w * 4);
	b->need = (struct frect){ 0 };
	/* what this commit is, for the panel (FR-062); a frame that changed nothing is not sent */
	enum content_kind said = content_commit(&P.said, n > 0 || b->fresh);
	if (!P.inks || P.ink_ver < GLASSINE_INK_SURFACE_V1_SET_CONTENT_SINCE_VERSION || P.unsaid)
		said = CONTENT_NONE;
	PL_TR("frame %s%s: paint %.1f ms (text %.1f ms, %d; ink %.1f ms, %d), diff %.1f ms, copy %.1f ms; %d runs, box %dx%d+%d+%d%s",
	      cp ? "part" : "whole", P.st.asked ? " (relayout pending)" : "", pl_tr_paint_ms, pl_tr_text_ms, pl_tr_text_n,
	      pl_tr_ink_ms, pl_tr_ink_n, pl_tr_diff_ms, pl_trace ? pl_tr_now() - t1 : 0, n, box.w, box.h, box.x, box.y,
	      said == CONTENT_PAGE ? ", said page" : said == CONTENT_MOTION ? ", said motion" : "");
	(void)t0;
	if (P.frac && P.vp) {
		wl_surface_set_buffer_scale(P.surf, 1);
		wp_viewport_set_destination(P.vp, P.W, P.H);
	} else
		wl_surface_set_buffer_scale(P.surf, (int)S);
	wl_surface_attach(P.surf, b->b, 0, 0);
	if (b->fresh) {
		wl_surface_damage_buffer(P.surf, 0, 0, bw, bh);
		n = 1;
		b->fresh = false;
	} else
		for (int i = 0; i < n; i++)
			wl_surface_damage_buffer(P.surf, runs[i].x, runs[i].y, runs[i].w, runs[i].h);
	if (n) {
		b->busy = true;
		if (said != CONTENT_NONE)
			glassine_ink_surface_v1_set_content(P.inks, (uint32_t)said);
		wl_surface_commit(P.surf);
	}
	P.dirty = false;
	P.part = (struct frect){ 0 };
}

/* ---- text mode (FR-012 to FR-017) ---- */

static struct region *region_for(const struct vfield *f)
{
	for (struct region *x = P.regions; x; x = x->next)
		if (x->live && ((f->k == F_ENTRY && x->entry == f->entry && x->f.sub == f->sub) || !strcmp(x->name, f->name)))
			return x;
	return NULL;
}

static struct tedit *edit_of(const char *name)
{
	for (int i = 0; i < P.nted; i++)
		if (!strcmp(P.tedits[i].name, name))
			return &P.tedits[i];
	return NULL;
}

/* a field's current text in the whole view: its edit, else its value */
static const char *text_of(void *ud, const struct vfield *f)
{
	struct tedit *t = edit_of(f->name);
	if (t)
		return t->text;
	const struct field *ff = f->k == F_ENTRY ? entry_sub(store_get(&P.s, f->entry), f->sub) : NULL;
	return ff && ff->value ? ff->value : "";
}

static const struct vfield *focused(void)
{
	for (int i = 0; P.v.tm_name[0] && i < P.v.nf; i++)
		if (!strcmp(P.v.f[i].name, P.v.tm_name))
			return &P.v.f[i];
	return NULL;
}

/* the text field with the focus, told to the system's text input (the keyboard comes up) */
static void ti_state(void)
{
	if (!P.ti || !P.ti_in)
		return;
	bool want = (P.v.tm && P.v.tm_name[0]) || P.v.search || P.v.tm == 2;
	if (!want) {
		if (P.ti_on) {
			zwp_text_input_v3_disable(P.ti);
			zwp_text_input_v3_commit(P.ti);
			P.ti_on = false;
		}
		return;
	}
	if (!P.ti_on)
		zwp_text_input_v3_enable(P.ti);
	P.ti_on = true;
	const char *t = P.v.search ? P.q : P.tm_buf;
	int cur = P.v.search ? (int)strlen(P.q) : P.tm_cur;
	zwp_text_input_v3_set_surrounding_text(P.ti, t, cur, cur);
	zwp_text_input_v3_set_text_change_cause(P.ti, ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_OTHER);
	zwp_text_input_v3_set_content_type(P.ti, ZWP_TEXT_INPUT_V3_CONTENT_HINT_NONE, ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL);
	const struct vfield *f = focused();
	if (f)
		zwp_text_input_v3_set_cursor_rectangle(P.ti, (int)f->x, (int)(f->y - P.v.scroll), (int)f->w, (int)fmin(f->h, 40));
	zwp_text_input_v3_commit(P.ti);
}

/* the focused field's text into the edits */
static void keep_edit(void)
{
	const struct vfield *f = focused();
	if (!f)
		return;
	struct tedit *t = edit_of(f->name);
	if (!t) {
		struct tedit *n = realloc(P.tedits, (P.nted + 1) * sizeof *n);
		if (!n)
			return;
		P.tedits = n;
		t = &P.tedits[P.nted++];
		memset(t, 0, sizeof *t);
		snprintf(t->name, sizeof t->name, "%s", f->name);
		t->entry = f->k == F_ENTRY ? f->entry : 0;
		t->sub = f->k == F_ENTRY ? f->sub : 0;
	}
	free(t->text);
	t->text = strdup(P.tm_buf);
	struct field *tf = t->entry ? entry_sub(store_get(&P.s, t->entry), t->sub) : NULL;
	bool n = tf ? field_neaten(&P.s, tf) : P.s.neaten, a = tf ? field_autograph(&P.s, tf) : P.s.autograph;
	if (P.v.tm_neaten != n || t->neaten)
		t->neaten = P.v.tm_neaten ? SHOW_ON : SHOW_OFF;
	if (P.v.tm_autograph != a || t->autograph)
		t->autograph = P.v.tm_autograph ? SHOW_ON : SHOW_OFF;
}

/* a read-only calendar's entry: nothing is typed into it */
static bool field_ro(const struct vfield *f)
{
	return f && f->k == F_ENTRY && f->entry && store_read_only(&P.s, store_get(&P.s, f->entry));
}

static void tm_focus(const struct vfield *f, bool lay)
{
	if (field_ro(f))
		f = NULL;
	keep_edit();
	P.v.tm_name[0] = 0;
	if (f) {
		snprintf(P.v.tm_name, sizeof P.v.tm_name, "%s", f->name);
		struct tedit *t = edit_of(f->name);
		snprintf(P.tm_buf, sizeof P.tm_buf, "%s", t ? t->text : text_of(NULL, f));
		P.tm_cur = (int)strlen(P.tm_buf);
		struct field *ff = f->k == F_ENTRY ? entry_sub(store_get(&P.s, f->entry), f->sub) : NULL;
		P.v.tm_neaten = t && t->neaten ? t->neaten == SHOW_ON : ff ? field_neaten(&P.s, ff) : P.s.neaten;
		P.v.tm_autograph = t && t->autograph ? t->autograph == SHOW_ON : ff ? field_autograph(&P.s, ff) : P.s.autograph;
		double sc = view_scroll_to(&P.v, f);
		if (sc != P.v.scroll) {
			P.v.scroll = sc;
			if (lay)
				layout(); /* the regions follow the page's move; nothing is laid out again */
		}
	}
	P.v.tm_text = P.tm_buf;
	P.v.tm_cur = P.tm_cur;
	P.dirty = true;
	ti_state();
}

/* a finger tap on a field (f), or the cog's text mode for the whole view (f NULL) */
static void tm_open(const struct vfield *f)
{
	if (field_ro(f))
		return;
	P.tm_left_ms = 0;
	P.v.tm = f ? 1 : 2;
	P.v.text_of = text_of;
	if (f) {
		struct region *rg = region_for(f);
		if (rg)
			ghw_region_set_mode(rg->r, GHW_MODE_TEXT);
	} else if (P.pen)
		ghw_pen_set_mode(P.pen, GHW_MODE_TEXT);
	tm_focus(f, false); /* (the layout below shows the page's move too) */
	layout(); /* the bar's targets; every field stays where it is */
}

/* back to ink: each changed text goes to its region before the region goes back to ink mode
 * (its value comes back with the changed words set in Autograph); unchanged words keep their
 * ink. An empty row with text typed into it becomes its entry */
static void tm_close(void)
{
	if (!P.v.tm)
		return;
	keep_edit();
	bool made = false;
	for (int i = 0; i < P.nted; i++) {
		struct tedit *t = &P.tedits[i];
		struct region *rg = NULL;
		for (struct region *x = P.regions; x && !rg; x = x->next)
			if ((t->entry && x->entry == t->entry && x->f.sub == t->sub) || !strcmp(x->name, t->name))
				rg = x;
		struct entry *e = t->entry ? store_get(&P.s, t->entry) : NULL;
		struct field *tf = entry_sub(e, t->sub);
		const char *was = tf && tf->value ? tf->value : "";
		bool changed = strcmp(was, t->text) != 0;
		if (!e && rg && *t->text) {
			e = field_typed(&P.s, &rg->entry, rg->f.sub, &rg->mk, t->text);
			made = e != NULL;
		} else if (e && changed)
			field_typed(&P.s, &t->entry, t->sub, NULL, t->text); /* search finds it at once */
		if ((tf = entry_sub(e, t->sub))) {
			if (t->neaten)
				tf->neaten = t->neaten;
			if (t->autograph)
				tf->autograph = t->autograph;
		}
		if (rg && changed)
			ghw_region_edit(rg->r, t->text);
		if (rg && tf)
			ghw_region_set_neaten(rg->r, field_neaten(&P.s, tf), P.s.strength);
		free(t->text);
	}
	free(P.tedits);
	P.tedits = NULL;
	P.nted = 0;
	uint32_t asked = P.sc_text; /* an occurrence's text changed in text mode: asked as it closes */
	if (P.v.tm == 2 && P.pen)
		ghw_pen_set_mode(P.pen, GHW_MODE_INK);
	else
		for (struct region *x = P.regions; x; x = x->next)
			ghw_region_set_mode(x->r, GHW_MODE_INK);
	save();
	P.v.tm = 0;
	P.v.tm_name[0] = 0;
	P.v.text_of = NULL;
	P.tm_left_ms = P.v.vis_h > 0 ? now_ms() : 0;
	ti_state();
	layout(); /* the bar's targets go; every field stays where it is */
	P.dirty = true;
	if (made)
		relayout_later(); /* a new row to write in */
	if (asked && P.v.ov == OV_NONE)
		scope_text_ask();
}

/* the keyboard's text into the field (or the search) with the focus; before and after are
 * characters to delete around the caret, or bytes (an input method's) */
static void type_text_(const char *in, int before, int after, bool bytes)
{
	char *b = P.v.search ? P.q : P.tm_buf;
	size_t cap = P.v.search ? sizeof P.q : sizeof P.tm_buf;
	int cur = P.v.search ? (int)strlen(P.q) : P.tm_cur, len = (int)strlen(b);
	if (!P.v.search && !focused())
		return;
	if (bytes) { /* bytes to whole characters */
		int nb = 0, k = cur;
		while (k > 0 && cur - k < before) {
			k--;
			if (((unsigned char)b[k] & 0xc0) != 0x80)
				nb++;
		}
		int na = 0;
		k = cur;
		while (k < len && k - cur < after) {
			k++;
			if (k == len || ((unsigned char)b[k] & 0xc0) != 0x80)
				na++;
		}
		before = nb, after = na;
	}
	/* delete before and after the caret, whole UTF-8 characters */
	while (before-- > 0 && cur > 0) {
		int k = cur - 1;
		while (k > 0 && ((unsigned char)b[k] & 0xc0) == 0x80)
			k--;
		memmove(b + k, b + cur, len - cur + 1);
		len -= cur - k;
		cur = k;
	}
	while (after-- > 0 && cur < len) {
		int k = cur + 1;
		while (k < len && ((unsigned char)b[k] & 0xc0) == 0x80)
			k++;
		memmove(b + cur, b + k, len - k + 1);
		len -= k - cur;
	}
	size_t n = in ? strlen(in) : 0;
	if (n && len + n < cap) {
		memmove(b + cur + n, b + cur, len - cur + 1);
		memcpy(b + cur, in, n);
		cur += (int)n;
	}
	if (P.v.search) {
		P.v.q = P.q;
		P.v.q_cur = cur;
		P.v.q_any = false; /* what the person types is a plain search (001 FR-050) */
		layout(); /* the results' targets */
	} else {
		P.tm_cur = cur;
		P.v.tm_text = P.tm_buf;
		P.v.tm_cur = cur;
	}
	P.dirty = true;
	ti_state();
}

static void type_text(const char *in, int before, int after)
{
	type_text_(in, before, after, false);
}

static void caret_move(int d)
{
	if (P.v.search || !focused())
		return;
	int len = (int)strlen(P.tm_buf), c = P.tm_cur;
	if (d == -2)
		c = 0;
	else if (d == 2)
		c = len;
	else if (d < 0 && c > 0)
		for (c--; c > 0 && ((unsigned char)P.tm_buf[c] & 0xc0) == 0x80; c--)
			;
	else if (d > 0 && c < len)
		for (c++; c < len && ((unsigned char)P.tm_buf[c] & 0xc0) == 0x80; c++)
			;
	P.tm_cur = P.v.tm_cur = c;
	P.dirty = true;
	ti_state();
}

/* ---- actions ---- */

static void choose_period(struct period p)
{
	if (view_ask_close(&P.v)) /* turning the page: the note goes (FR-043b) */
		P.ask_end_ms = 0;
	P.v.whole = false; /* a period chosen: its own template again */
	view_field_close(&P.v); /* a page turn closes the field card (FR-012) */
	if (P.v.journal)
		P.v.scroll = 0, P.v.jr_page = 0, P.v.jr_open_pg = -1; /* another date opens on its first page (FR-009a) */
	P.v.per = p;
	P.v.ov = OV_NONE;
	relayout_later();
}

/* the place a widget of Home asked for (spec 004 FR-030): a day or a period, or an entry by the opening rule
 * of a search result (an entry that is gone, or an occurrence of a series: its day) */
static void place_apply(const struct place *pl)
{
	struct view *v = &P.v;
	if (pl->kind == PLACE_NONE)
		return;
	v->search = false;
	struct entry *e = pl->kind == PLACE_ENTRY ? place_entry(&P.s, pl) : NULL;
	bool ok = false;
	uint32_t f = e ? view_ask_open(v, &P.s, e->id, &ok) : 0;
	if (e && ok) {
		if (f)
			P.find = f;
		P.ask_end_ms = 0;
		relayout_later();
		return;
	}
	view_journal_close(v);
	choose_period(pl->per);
}

/* a place was written for the running planner (inotify on its folder): taken once */
static void place_take(void)
{
	char p[1100];
	if (!place_path(p, sizeof p))
		return;
	struct place pl = place_read(p);
	if (pl.kind == PLACE_NONE)
		return;
	unlink(p);
	place_apply(&pl);
}

/* ---- the template editor (FR-045, FR-049): it only arranges, it is given no store to write ---- */

/* laid out at once, even in the pause after the pen: the editor's tree (or the editor itself)
 * may just have been freed, and the next frame must not paint the old layout */
static void editor_relayout(void)
{
	if (P.configured)
		layout();
	else
		P.st.asked = true;
	P.dirty = true;
}

static void editor_enter(int how)
{
	struct view *v = &P.v;
	if (v->tm)
		tm_close(); /* the editor's page has no entry to type into, and doesn't scroll */
	v->scroll = 0;
	bool picker = v->ov == OV_PICKER;
	const struct tmpl *t = v->t;
	if (picker && v->ring[0] && tmpl_find(v->ring))
		t = tmpl_find(v->ring);
	if (how == 1)
		editor_open_new(&P.ed, v->per.kind);
	else if (how == 2 && t)
		editor_open_copy(&P.ed, t);
	else if (t)
		editor_open_edit(&P.ed, t);
	if (!P.ed.t)
		return;
	P.ed.from_picker = picker;
	P.ed.data = &P.s;
	v->ed = &P.ed;
	v->ov = OV_NONE;
	editor_relayout();
}

static void editor_leave(const char *ring)
{
	struct view *v = &P.v;
	v->ov = P.ed.from_picker ? OV_PICKER : OV_NONE;
	snprintf(v->ring, sizeof v->ring, "%s", ring && P.ed.from_picker ? ring : "");
	v->ed = NULL;
	editor_close(&P.ed);
	editor_relayout();
}

static void editor_tap(int op, int arg)
{
	struct view *v = &P.v;
	if (op == ED_SELECT)
		P.ed.a.target = arg >= 0 && arg < v->g.n ? (struct tnode *)v->g.p[arg].n : NULL;
	char id[TMPL_ID];
	snprintf(id, sizeof id, "%s", P.ed.t && P.ed.t->id ? P.ed.t->id : "");
	switch (editor_act(&P.ed, op, arg, P.s.dir)) {
	case ER_SAVED: editor_leave(id); break;
	case ER_CLOSED: editor_leave(NULL); break;
	case ER_CHANGED: editor_relayout(); break;
	default: break;
	}
}

/* ---- Ask and the index (spec 003 FR-040 to FR-048) ---- */

/* the planner's state as ask.c's rules want it: writing (the pen down or its pause not over, a title being
 * written, text being typed), how long since the last touch, and whether a battery charges */
static void ask_env_now(struct ask_env *e)
{
	static long long chg_ms;
	static bool chg;
	long long now = now_ms();
	if (!chg_ms || now - chg_ms > 30000) {
		chg = ask_charging();
		chg_ms = now;
	}
	e->now_ms = now, e->now_s = (long long)time(NULL);
	e->writing = ask_writing(P.pen_down || P.touch_id >= 0, P.v.wr || P.v.tm, now, P.pen_up_ms, PAUSE_MS);
	e->idle_ms = now - P.last_in_ms;
	e->charging = chg;
	e->mode = P.s.jr_index;
}

/* the note goes at this time (FR-043e: no touch for the set time), pushed back by a touch of the note */
static void ask_arm(void)
{
	P.ask_end_ms = now_ms() + ask_timeout_ms(P.s.jr_reply);
}

static void ask_gone(void)
{
	if (view_ask_close(&P.v))
		relayout_later();
	P.ask_end_ms = 0;
	if (P.ask)
		ask_set_writing(P.ask, false);
}

/* what the service answered (FR-041): the note is laid down, if it is still wanted */
static void ask_take(void)
{
	static struct ask_note n;
	int ev = ask_dispatch(P.ask, &P.s, &n);
	if (ev & AE_NOTE) {
		n.index_mode = P.s.jr_index;
		if (view_ask_show(&P.v, &n)) {
			ask_arm();
			relayout_later();
		}
	}
}


static void tap_(double x, double y, bool finger)
{
	struct view *v = &P.v;
	if (pl_trace) {
		const struct vhit *th = view_hit(v, x, y);
		PL_TR("tap %s %.0f,%.0f action %d", finger ? "finger" : "pen", x, y, th ? (int)th->a : -1);
	}
	if (P.refused) {
		struct vhit *h = &P.refused_close;
		if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h)
			P.running = false;
		return;
	}
	const struct vhit *h = view_hit(v, x, y);
	if (v->tm) {
		/* text mode: the bar's switches and its way out; in the whole view a finger moves
		 * the focus from field to field; a tap anywhere else goes back to ink (one field) */
		const struct vfield *f = finger ? view_field_at(v, x, y) : NULL;
		if (h && h->fixed) {
			if (h->a == A_TM_NEATEN)
				v->tm_neaten = !v->tm_neaten, P.dirty = true;
			else if (h->a == A_TM_AUTOGRAPH)
				v->tm_autograph = !v->tm_autograph, P.dirty = true;
			else if (h->a == A_TM_DONE)
				tm_close();
			return;
		}
		if (v->tm == 2 && f)
			tm_focus(f, true);
		else if (!(v->tm == 1 && f && !strcmp(f->name, v->tm_name)))
			tm_close();
		return;
	}
	if (v->search && !(h && (h->a == A_SEARCH || h->a == A_RESULT))) {
		v->search = false; /* the search ends: its words stay for the next */
		ti_state();
		P.dirty = true;
	}
	bool in_pop = (v->ov == OV_INFO || v->ov == OV_MENU) && x >= v->pop_x && x < v->pop_x + v->pop_w && y >= v->pop_y &&
		      y < v->pop_y + v->pop_h;
	if ((v->ov == OV_INFO || v->ov == OV_MENU) && !in_pop && !(h && h->a == A_INFO)) {
		/* a tap anywhere else closes the popover, and does nothing else */
		v->ov = OV_NONE;
		relayout_later();
		return;
	}
	if (v->ov == OV_SCOPE) { /* the scope card: a choice, else (Keep, a tap outside) its default */
		if (h && h->a == A_SC)
			scope_done(h->arg);
		return;
	}
	if (v->ov == OV_DELETE) { /* the asking card: Delete event, else (Keep, a tap outside) as it was */
		if (h && h->a == A_DEL_NOTES)
			delete_notes_done(h->arg);
		else if (h && (h->a == A_DEL_YES || h->a == A_DEL_KEEP))
			delete_done(h->a == A_DEL_YES);
		return;
	}
	if (v->ov == OV_PAGE && v->page_ask) { /* the page's dialog: Delete event, else Keep */
		if (h && h->a == A_PG_DELETE && h->arg == 1) {
			v->page_ask = false;
			delete_done(true);
		} else if (h && h->a == A_PG_DELETE) {
			v->page_ask = false;
			relayout_later();
		}
		return;
	}
	if (v->ov == OV_NONE && !v->ed && h && (h->a == A_EVENT || h->a == A_EV_TOP || h->a == A_EV_BOT)) {
		/* a tap on an event's title (or an end) opens its card, the whole title in it
		 * (FR-018; boards event.open, event.title) */
		v->title = h->id;
		v->ov = OV_CARD;
		relayout_later();
		return;
	}
	if (finger && !v->ed && !v->fc_on && (v->ov == OV_NONE || v->ov == OV_PAGE) && (!h || h->a == A_NONE)) {
		/* a finger tap on a field opens its card (FR-012), never text mode; the pen opens neither */
		const struct vfield *f = view_field_at(v, x, y);
		if (f && v->journal) {
			/* the journal never types from a tap (spec 003 FR-006, FR-039b): empty paper opens its row card, whose
			 * Edit opens text mode; under the header bar nothing answers */
			if (y >= V_BAR && f->k == F_NEW) {
				double top = f->y + floor((y + v->scroll - f->y) / 40.0) * 40.0;
				v->jr_entry = 0, v->jr_ask = false, v->jr_pick = 0, v->jr_row_y = top, v->ov = OV_ENTRY;
				relayout_later();
			}
			return;
		}
		if (f) {
			/* never text mode from a tap (spec 001 FR-012): the field card, at the spot, whose Edit opens it */
			if (!field_ro(f) && view_field_tap(v, x, y))
				relayout_later();
			return;
		}
	}
	if (!h)
		return;
	struct entry *e;
	switch (h->a) {
	case A_SETTINGS:
		v->ov = OV_SETTINGS, v->set_sheet = 0, v->set_page = 0;
		v->sample = new_sample(v->sample);
		relayout_later();
		break;
	case A_SET_PAGE:
		v->set_page += h->arg;
		relayout_later();
		break;
	case A_SET_SHEET:
		v->set_sheet = h->arg, v->set_page = 0;
		if (h->arg == 1) /* the sheet's sample: picked again each time it opens */
			v->sample = new_sample(v->sample);
		relayout_later();
		break;
	case A_SET_FACE: /* spec 002 FR-016: how outside words are shown */
		if (h->arg >= 0 && h->arg < OUT_N && (h->arg != OUT_HAND || P.s.hand_ready)) {
			P.s.outside_hand = h->arg;
			store_save_settings(&P.s);
			P.dirty = true;
		}
		relayout_later();
		break;
	case A_SET_DEFAULT: /* spec 002 FR-002: the store's default for the kind */
		if (h->arg >= 0 && h->arg < P.s.ncal && h->id < 3) {
			if (P.pim)
				pim_set_default(P.pim, (int)h->id, P.s.cals[h->arg].href);
			else {
				const char *d[3] = { NULL, NULL, NULL };
				d[h->id] = P.s.cals[h->arg].href;
				store_cal_defaults(&P.s, d[0], d[1], d[2]);
			}
			P.dirty = true;
		}
		relayout_later();
		break;
	case A_TEXTMODE: /* the cog's text mode for the whole view (FR-013) */
		v->ov = OV_NONE;
		tm_open(NULL);
		relayout_later();
		break;
	case A_SET_NEATEN:
	case A_SET_AUTOGRAPH:
	case A_SET_STRENGTH:
		if (h->a == A_SET_NEATEN)
			P.s.neaten = !P.s.neaten;
		else if (h->a == A_SET_AUTOGRAPH)
			P.s.autograph = !P.s.autograph;
		else /* Light, Medium, Strong */
			P.s.strength = P.s.strength < 0.5f ? 0.65f : P.s.strength < 0.85f ? 1.0f : 0.35f;
		store_save_settings(&P.s);
		for (struct region *x = P.regions; x; x = x->next) {
			struct field *rf = rfield(x);
			if (x->f.k != F_FREE)
				ghw_region_set_neaten(x->r, rf ? field_neaten(&P.s, rf) : P.s.neaten, P.s.strength);
		}
		P.dirty = true;
		relayout_later();
		break;
	case A_SEARCH:
		v->search = true;
		v->q = P.q;
		v->q_cur = (int)strlen(P.q);
		ti_state();
		relayout_later();
		break;
	case A_RESULT:
		if ((e = store_get(&P.s, h->id))) {
			v->search = false;
			ti_state();
			P.find = e->id;
			choose_period(e->per);
		}
		break;
	case A_VIEW:
		if (h->arg == 3) { /* the journal of the day in view (spec 003 FR-001) */
			int day = v->per.kind == P_DAY ? v->per.start : v->today >= v->per.start && v->today <= period_end(v->per) ? v->today : v->per.start;
			view_journal_open(v, day);
			relayout_later();
			break;
		}
		view_journal_close(v);
		choose_period(period_of(h->arg, v->per.kind == (enum pkind)h->arg ? v->per.start : (v->today >= v->per.start && v->today <= period_end(v->per) ? v->today : v->per.start))); break;
	case A_JR_CTL: v->jr_ctl = true; relayout_later(); break;
	case A_JR_PAGE: /* a page mark of the header bar (FR-009a): the card, the tools and the reply note go with the page */
		view_journal_pen(v);
		view_jr_turn(v, h->arg);
		relayout_later();
		break;
	case A_JR_HIDE: v->jr_ctl = v->jr_list = false; relayout_later(); break;
	case A_JR_PAPER:
		P.s.jr_blank = h->arg == 1;
		store_save_settings(&P.s);
		relayout_later();
		break;
	case A_JR_SET: /* a journal setting goes round its choices (FR-050) */
		if (h->arg == 0)
			P.s.jr_sync = (P.s.jr_sync + 1) % 3;
		else if (h->arg == 1)
			P.s.jr_index = (P.s.jr_index + 1) % 4;
		else
			P.s.jr_reply = (P.s.jr_reply + 1) % 5;
		store_save_settings(&P.s);
		relayout_later();
		break;
	case A_JR_PICK: /* a choice on an interval sheet */
		if (h->arg == 0 && h->id < 3)
			P.s.jr_sync = (int)h->id;
		else if (h->arg == 1 && h->id < 4)
			P.s.jr_index = (int)h->id;
		store_save_settings(&P.s);
		relayout_later();
		break;
	case A_JR_PLACE: /* the place chosen: moving what is there waits for the card (FR-024) */
		if (h->arg >= 0 && h->arg < P.s.ncal && (P.s.cals[h->arg].local ? jr_cal_takes(&P.s.cals[h->arg]) : jr_offer(&P.s.cals[h->arg])) &&
		    strcmp(jr_cal(&P.s), P.s.cals[h->arg].href)) {
			if (jr_cal_pending(&P.s, P.s.cals[h->arg].href) > 0)
				v->jr_move = 2 + h->arg;
			else { /* nothing there to move */
				jr_place_pick(&P.s, P.s.cals[h->arg].href);
				store_save_settings(&P.s);
			}
		}
		relayout_later();
		break;
	case A_JR_PLACE_GO:
		if (h->arg == 1 && v->jr_move >= 2 && v->jr_move - 2 < P.s.ncal) {
			jr_place_pick(&P.s, P.s.cals[v->jr_move - 2].href);
			store_save_settings(&P.s);
			save();
		}
		v->jr_move = 0;
		relayout_later();
		break;
	case A_JR_NEW: { /* the empty paper after the last entry: the pen goes on from there (FR-005) */
		v->jr_ctl = v->jr_list = false;
		view_jr_show(v, v->jr_new_y);
		relayout_later();
		break;
	}
	case A_JR_EVENTS: v->jr_events = !v->jr_events; relayout_later(); break;
	case A_JR_LIST: v->jr_list = !v->jr_list; relayout_later(); break;
	case A_JR_GO: /* a line of the day's entries: that entry, the controls away */
		v->jr_list = v->jr_ctl = false;
		{
			double ry = view_jr_scroll_to(v, h->id);
			if (ry >= 0)
				view_jr_show(v, ry);
		}
		relayout_later();
		break;
	case A_JR_DATE: v->ov = OV_MOVE, v->move = 0, v->back = OV_NONE, v->move_at = v->per.start; relayout_later(); break;
	case A_JR_MARK: /* a date's mark: its journal page (FR-013) */
		view_journal_open(v, h->arg);
		relayout_later();
		break;
	case A_JR_HEAD:
	case A_JR_EV: /* a note's heading, a margin event: the event's card (FR-018) */
		v->title = h->id, v->ov = OV_CARD, v->del_notes = 0, v->del_sc = -1;
		relayout_later();
		break;
	case A_EV_NOTE: /* the card's Add note: the event's date, the open row heading a note of it (FR-014) */
		if ((e = store_get(&P.s, h->id))) {
			view_journal_add_note(v, &P.s, e);
		}
		relayout_later();
		break;
	case A_JR_NOTE: /* a note listed on the card: its page, the note in view */
		if ((e = store_get(&P.s, h->id))) {
			view_journal_open(v, e->per.start);
			v->jr_to = e->id;
		}
		relayout_later();
		break;
	case A_JR_ENTRY: v->jr_entry = h->id, v->jr_ask = false, v->jr_pick = 0, v->ov = OV_ENTRY; relayout_later(); break;
	case A_JR_WHEN: /* the card's time (arg 1) or date (2): its picker; 0 (Cancel, a tap outside): the entry as it was, the card closed */
		e = store_get(&P.s, h->id);
		if (e && v->ov == OV_ENTRY && h->arg == 1) /* the picker appears (or goes) in one refresh of its area */
			P.jd.kind = 1, P.jd.ox = v->pk_x, P.jd.oy = v->pk_y, P.jd.ow = v->jr_pick == 1 ? v->pk_w : 0, P.jd.oh = v->pk_h;
		else if (e && v->ov == OV_ENTRY && h->arg == 2) /* the month takes the card's place */
			P.jd.kind = 1, P.jd.ox = v->pop_x, P.jd.oy = v->pop_y, P.jd.ow = v->pop_w, P.jd.oh = v->pop_h;
		view_jr_when(v, e, h->arg);
		relayout_later();
		break;
	case A_JR_STEP: /* the picker's − and +: the hour by 1, the minute by 5, round the clock; only the time in it changes */
		if (v->jr_pick == 1) {
			view_jr_step(v, h->arg);
			P.jd.kind = 1, P.jd.ox = v->pk_x, P.jd.oy = v->pk_y, P.jd.ow = v->pk_w, P.jd.oh = v->pk_h;
			relayout_later();
		}
		break;
	case A_JR_SETTIME:
	case A_JR_DAY:
		if ((e = store_get(&P.s, h->id)) && v->jr_pick) {
			int day = h->a == A_JR_DAY ? h->arg : e->per.start, min = h->a == A_JR_DAY ? jr_minute(e) : v->jr_min;
			double y0 = v->pop_y, bot = v->pop_y + v->pop_h; /* the card (or the month) that closes */
			for (int i = 0; i < v->njr; i++)
				if (v->jr[i].id == e->id)
					y0 = fmin(y0, v->jr[i].y0), bot = fmax(bot, v->jr[i].y1);
			int day0 = e->per.start;
			if (jr_move(&P.s, e, day, min)) {
				note(e->id);
				P.jd.kind = 2, P.jd.top = y0, P.jd.bot = bot, P.jd.same = e->per.start == day0, P.jd.id = e->id;
			}
		}
		v->ov = OV_NONE, v->jr_pick = 0;
		relayout_later();
		break;
	case A_JR_ASK: { /* Ask (FR-040): the entry is the question. The card goes; the note comes with the answer */
		struct ask_env env;
		ask_env_now(&env);
		uint32_t seq = P.ask ? ask_begin(P.ask, &P.s, h->id, &env) : 0;
		if (seq)
			view_ask_begin(v, h->id, seq), P.ask_end_ms = 0;
		else
			v->ov = OV_NONE;
		relayout_later();
		break;
	}
	case A_ASK_RES: { /* a result opens the thing, the note goes (FR-046) */
		bool ok = false;
		uint32_t f = view_ask_open(v, &P.s, h->id, &ok);
		if (!ok)
			view_ask_close(v);
		if (f)
			P.find = f;
		P.ask_end_ms = 0;
		relayout_later();
		break;
	}
	case A_ASK_MORE:
		view_ask_more(v);
		ask_arm();
		relayout_later();
		break;
	case A_ASK_WORDS: { /* the planner's own search over the same words (FR-048): the (i) popover of the day */
		const char *q = P.ask ? ask_last_question(P.ask) : "";
		size_t len = strlen(q), from = len > sizeof P.q - 1 ? len - (sizeof P.q - 1) : 0;
		while (from < len && ((unsigned char)q[from] & 0xC0) == 0x80)
			from++;
		snprintf(P.q, sizeof P.q, "%s", q + from);
		view_ask_close(v);
		P.ask_end_ms = 0;
		view_journal_close(v);
		v->ov = OV_INFO;
		v->search = true;
		v->q = P.q;
		v->q_cur = (int)strlen(P.q);
		v->q_any = true; /* a long question rarely has every word in one entry: any word, the best first */
		ti_state();
		relayout_later();
		break;
	}
	case A_ASK_OUT: /* a tap anywhere else takes it away and does nothing else (FR-043c) */
		ask_gone();
		break;
	case A_JR_TYPE: /* an entry's card (id), or the row card (id 0): text mode for the entry, or for the open row */
		for (int i = 0; i < v->nf; i++)
			if (h->id ? v->f[i].k == F_ENTRY && v->f[i].entry == h->id : v->f[i].k == F_NEW) {
				v->ov = OV_NONE;
				tm_open(&v->f[i]);
				break;
			}
		break;
	case A_FIELD_EDIT: { /* the field card's Edit: text mode for the field it was opened at (FR-012) */
		const struct vfield *ff = view_field_named(v, v->fc_name);
		view_field_close(v);
		if (ff)
			tm_open(ff);
		else
			relayout_later();
		break;
	}
	case A_FIELD_OUT: /* a tap anywhere else closes the card, and does nothing else */
		view_field_close(v);
		relayout_later();
		break;
	case A_JR_DEL:
		if (h->arg == 2) { /* the card's Delete entry: asks */
			v->jr_ask = true;
			relayout_later();
			break;
		}
		if (h->arg == 1 && store_get(&P.s, h->id)) {
			store_delete(&P.s, h->id);
			save();
		} else if (P.strike_rg) {
			struct entry *k = store_get(&P.s, h->id);
			for (struct region *r = P.regions; r; r = r->next)
				if (r == P.strike_rg && k)
					restore(r, k);
		}
		P.strike_rg = NULL;
		v->ov = OV_NONE, v->jr_ask = false, v->jr_pick = 0;
		relayout_later();
		break;
	case A_PREV: choose_period(period_step(v->per, -1)); break;
	case A_NEXT: choose_period(period_step(v->per, 1)); break;
	case A_TODAY: choose_period(period_of(v->per.kind, v->today)); break;
	case A_INFO: v->ov = v->ov == OV_NONE || v->ov == OV_HIDDEN ? OV_INFO : OV_NONE; relayout_later(); break;
	case A_COG: v->ov = OV_MENU; relayout_later(); break;
	case A_BACK: v->ov = OV_INFO; relayout_later(); break;
	case A_HIDDEN: v->ov = OV_HIDDEN; v->hidden_kind = h->arg; relayout_later(); break;
	case A_PICKER:
		v->ov = OV_PICKER, v->scope = 0, v->ring[0] = 0;
		v->year = false, v->year_off = 0, v->rg_n = 0, v->rg_tmpl[0] = 0, v->from_set = false;
		relayout_later();
		break;
	case A_YEAR: v->year = true, v->year_off = 0, v->scope = 1, v->rg_n = 0, v->rg_tmpl[0] = 0; relayout_later(); break;
	case A_YEAR_NAV: v->year_off += h->arg; relayout_later(); break; /* the year's arrows: the cells picked stay */
	case A_CELL: { /* a period of the year: the first, then the last of a range */
		enum pkind k = v->per.kind;
		if (v->rg_n != 1) {
			v->rg0 = h->arg, v->rg_n = 1;
			relayout_later();
			break;
		}
		v->rg1 = h->arg, v->rg_n = 2;
		if (v->rg1 < v->rg0) {
			int t = v->rg0;
			v->rg0 = v->rg1, v->rg1 = t;
		}
		if (v->rg_tmpl[0]) { /* the template was picked first: chosen for the range */
			store_choose(&P.s, period_of(k, v->rg0), period_end(period_of(k, v->rg1)), v->rg_tmpl);
			store_save_choices(&P.s);
			v->rg_n = 0, v->rg_tmpl[0] = 0;
		} else /* then the template for it */
			v->year = false, v->scope = 1;
		relayout_later();
		break;
	}
	case A_RANGE_CHANGE: /* a range's or a "from on"'s template, in the list */
		if (h->arg < P.s.nc) {
			const struct choice *ch = &P.s.c[h->arg];
			v->year = false;
			if (ch->to < 0)
				v->scope = 2, v->from_set = true, v->from_day = ch->from.start;
			else
				v->scope = 1, v->rg0 = ch->from.start, v->rg1 = ch->to, v->rg_n = 2;
			relayout_later();
		}
		break;
	case A_RANGE_REMOVE:
		store_unchoose(&P.s, h->arg);
		store_save_choices(&P.s);
		relayout_later();
		break;
	case A_OPEN: v->title = h->id, v->back = OV_HIDDEN, v->ov = OV_TITLE; relayout_later(); break;
	case A_MOVE:
		if ((e = store_get(&P.s, h->id))) {
			v->move = e->id, v->move_at = e->per.start, v->back = OV_HIDDEN, v->ov = OV_MOVE;
			relayout_later();
		}
		break;
	case A_MOVE_NAV:
		if (v->journal && !v->move) { /* the journal's date: any month */
			int y, m, d;
			day_to_ymd(v->move_at, &y, &m, &d);
			if ((m += h->arg) < 1)
				m = 12, y--;
			else if (m > 12)
				m = 1, y++;
			v->move_at = day_from_ymd(y, m, 1);
			if (v->ov == OV_ENTRY && v->jr_pick == 2) /* an entry's date picker: only its month repaints */
				P.jd.kind = 1, P.jd.ox = v->pk_x, P.jd.oy = v->pk_y, P.jd.ow = v->pk_w, P.jd.oh = v->pk_h;
			relayout_later();
		} else if ((e = store_get(&P.s, v->move))) {
			int y, m, d;
			day_to_ymd(v->move_at, &y, &m, &d);
			if (e->per.kind == P_MONTH)
				y += h->arg;
			else if ((m += h->arg) < 1)
				m = 12, y--;
			else if (m > 12)
				m = 1, y++;
			v->move_at = day_from_ymd(y, m, 1);
			relayout_later();
		}
		break;
	case A_EV_OPEN: /* the card's Open: the event's own page */
		v->ov = OV_PAGE, v->page_ask = false, v->pg_gone = false;
		if ((e = store_get(&P.s, h->id)))
			P.pg_s0 = e->start, P.pg_e0 = e->end, P.pg_day0 = e->per.start;
		relayout_later();
		break;
	case A_EV_ASK: /* the card's Delete event: it asks */
		delete_ask(h->id, false);
		break;
	case A_PG_GONE: /* deleted elsewhere: Keep it writes it again, Close lets it go */
		pim_gone_answer(P.pim, h->arg == 1);
		v->pg_gone = false;
		if (h->arg != 1)
			v->ov = OV_NONE;
		save();
		relayout_later();
		break;
	case A_PG_BACK: /* to the day the event is on */
		if (v->pg_gone) { /* deleted elsewhere and left unanswered: it stays deleted */
			pim_gone_answer(P.pim, false);
			v->pg_gone = false;
			v->ov = OV_NONE;
			save();
			relayout_later();
			break;
		}
		v->ov = OV_NONE;
		if ((e = store_get(&P.s, h->id)) && !(v->per.kind == P_DAY && v->per.start == e->per.start) &&
		    !(e->per.start >= v->per.start && e->per.start <= period_end(v->per)))
			choose_period((struct period){ P_DAY, e->per.start });
		if (e && store_series_of(&P.s, e, NULL) &&
		    (e->start != P.pg_s0 || e->end != P.pg_e0 || e->per.start != P.pg_day0)) {
			/* an occurrence's day or times changed on its page: asked when it is left */
			P.sc_text = 0; /* its text goes with the same answer */
			layout();
			scope_open(e->id, SC_TIME, P.pg_s0, P.pg_e0, P.pg_day0);
			break;
		}
		if (e && P.sc_text == e->id) { /* its text changed on the page */
			layout();
			scope_text_ask();
			break;
		}
		relayout_later();
		break;
	case A_PG_DAY: /* the day: picked in the month */
		if ((e = store_get(&P.s, h->id))) {
			v->move = e->id, v->move_at = e->per.start, v->back = OV_PAGE, v->ov = OV_MOVE;
			relayout_later();
		}
		break;
	case A_PG_TIME: /* − and + move the start or the end by 30 minutes, at least 30 apart */
		if ((e = store_get(&P.s, h->id))) {
			int d = h->arg & 1 ? 30 : -30;
			if (h->arg < 2 && e->start + d >= 0 && e->start + d <= e->end - 30)
				e->start += d;
			else if (h->arg >= 2 && e->end + d <= 24 * 60 && e->end + d >= e->start + 30)
				e->end += d;
			else
				break;
			save();
			relayout_later();
		}
		break;
	case A_PG_CAL: /* the page's Calendar: the event (its whole series) moves there (spec 002 FR-003) */
		if ((e = store_get(&P.s, h->id)) && h->arg >= 0 && h->arg < v->npg_cal && v->pg_cal[h->arg] < P.s.ncal &&
		    store_cal_move(&P.s, e->id, P.s.cals[v->pg_cal[h->arg]].href)) {
			save();
			relayout_later();
		}
		break;
	case A_SET_CAL: /* a calendar's Show switch (FR-004): only the planner's views change */
		if (h->arg >= 0 && h->arg < P.s.ncal) {
			store_cal_show(&P.s, P.s.cals[h->arg].href, P.s.cals[h->arg].hidden);
			store_save_settings(&P.s);
			relayout_later();
		}
		break;
	case A_SET_ACCOUNTS: /* calendars are added in Settings: its accounts page */
		open_accounts();
		break;
	case A_PG_REPEAT:
	case A_PG_REMIND:
		if ((e = store_get(&P.s, h->id)) && h->arg >= 0 && h->arg < 5) {
			if (h->a == A_PG_REPEAT)
				e->repeat = h->arg;
			else
				e->remind = VIEW_REMIND_MIN[h->arg];
			save();
			relayout_later();
		}
		break;
	case A_PG_DELETE: /* the page's Delete event: it asks first; an occurrence, which ones */
		if ((e = store_get(&P.s, h->id)) && store_series_of(&P.s, e, NULL)) {
			P.sc_back = true;
			delete_ask(e->id, false);
			break;
		}
		v->page_ask = true;
		relayout_later();
		break;
	case A_MOVE_TO:
		if (v->journal && !v->move) {
			view_journal_open(v, h->arg);
			relayout_later();
			break;
		}
		if (store_move(&P.s, v->move, h->arg))
			save();
		if (v->back == OV_PAGE) { /* the event page's day */
			v->ov = OV_PAGE, v->back = OV_NONE;
			relayout_later();
			break;
		}
		v->ov = OV_HIDDEN, v->back = OV_NONE;
		{
			struct hidden_group g[16];
			if (view_hidden(&P.s, v->t, v->per, g, 16) <= v->hidden_kind)
				v->ov = OV_NONE;
		}
		relayout_later();
		break;
	case A_EDIT: editor_enter(h->arg); break;
	case A_ED: editor_tap(h->arg, (int)h->id - 100); break;
	case A_SCOPE:
		v->scope = h->arg;
		if (h->arg == 1 && v->rg_n != 2) /* a range: its periods first, in the year */
			v->year = true, v->rg_n = 0, v->rg_tmpl[0] = 0;
		else if (h->arg != 1)
			v->year = false;
		relayout_later();
		break;
	case A_PICK: {
		const struct tmpl *ts[64];
		if (h->arg >= tmpl_list(v->per.kind, ts, 64))
			break;
		const struct tmpl *t = ts[h->arg];
		v->ring[0] = 0;
		if (v->scope == 1 && v->rg_n != 2) { /* a range: the template first, then its periods */
			snprintf(v->rg_tmpl, sizeof v->rg_tmpl, "%s", t->id);
			v->year = true, v->rg_n = 0;
			relayout_later();
			break;
		}
		if (v->scope == 3)
			snprintf(P.s.def[v->per.kind], sizeof P.s.def[0], "%s", t->id);
		else if (v->scope == 1)
			store_choose(&P.s, period_of(v->per.kind, v->rg0), period_end(period_of(v->per.kind, v->rg1)), t->id);
		else if (v->scope == 2 && v->from_set)
			store_choose(&P.s, period_of(v->per.kind, v->from_day), -1, t->id);
		else
			store_choose(&P.s, v->per, v->scope == 2 ? -1 : v->per.start, t->id);
		v->rg_n = 0, v->from_set = false;
		store_save_choices(&P.s);
		v->ov = OV_NONE;
		relayout_later();
		break;
	}
	case A_CLOSE:
		if (h->arg == 1 && h->id) { /* delete, from the hidden list */
			store_delete(&P.s, h->id);
			save();
			struct hidden_group g[16];
			if (view_hidden(&P.s, v->t, v->per, g, 16) <= v->hidden_kind)
				v->ov = OV_NONE;
		} else if (v->ov == OV_PICKER && v->year) /* the year: back to the list */
			v->year = false, v->rg_n = 0, v->rg_tmpl[0] = 0;
		else if ((v->ov == OV_TITLE || v->ov == OV_MOVE) && v->back != OV_NONE)
			v->ov = v->back, v->back = OV_NONE;
		else if (v->ov == OV_SETTINGS && v->set_sheet) /* a sheet of the settings: back to them */
			v->set_sheet = 0, v->set_page = 0;
		else
			v->ov = OV_NONE;
		relayout_later();
		break;
	case A_TICK:
		if ((e = store_get(&P.s, h->id)) && !store_read_only(&P.s, e)) {
			e->done = !e->done;
			P.tick = h->id;
			save();
			relayout_later();
		}
		break;
	case A_HABIT: {
		struct entry *m[64];
		struct period d = { P_DAY, h->arg };
		int n = store_list(&P.s, E_MARK, d, NULL, m, 64);
		bool had = false;
		for (int i = 0; i < n; i++)
			if (m[i]->habit == h->id) {
				store_delete(&P.s, m[i]->id);
				had = true;
				break;
			}
		if (!had && (e = store_add(&P.s, E_MARK, d)))
			e->habit = h->id;
		save();
		relayout_later();
		break;
	}
	case A_DAY: choose_period((struct period){ P_DAY, h->arg }); break;
	case A_FOLD: /* the whole day: every event, none folded, with Back (board event.more) */
		view_whole_open(v, h->arg);
		relayout_later();
		break;
	case A_WHOLE_BACK: /* the page the fold bar was on, as it was left */
		if (view_whole_back(v))
			relayout_later();
		break;
	default: break;
	}
	(void)finger;
}

/* what a tap changed is laid out at once, not after the pen's pause (FR-046 holds the
 * layout while the person writes; a tap on a control is no writing). Without this a pen tap
 * on the bar waited PAUSE_MS, and the page was painted once in the old layout before. A
 * relayout the writing asked for before the tap still waits for the pause, unless the tap
 * asks for one too (it then lays out everything) */
#define JR_CTL_MS 20000 /* the journal's controls hide themselves after this idle time */

/* an entry's time or date changed (P.jd): the picker's rectangle (old and new), or the entries a moved one passes and the card
 * that closes (FR-039a), repainted alone. The caller has laid out */
static void jd_repaint(const struct view *v)
{
	if (P.jd.kind == 1) {
		if (P.jd.ow > 0)
			repaint(P.jd.ox, P.jd.oy - v->scroll, P.jd.ow, P.jd.oh);
		if (v->pk_w > 0)
			repaint(v->pk_x, v->pk_y - v->scroll, v->pk_w, v->pk_h);
	} else if (P.jd.kind == 2) {
		double top = P.jd.top, bot = P.jd.same ? P.jd.bot : v->H + v->scroll;
		for (int i = 0; i < v->njr; i++)
			if (P.jd.same && v->jr[i].id == P.jd.id) {
				top = fmin(top, v->jr[i].y0);
				bot = fmax(bot, v->jr[i].y1);
			}
		repaint(0, top - v->scroll - 6, v->W, bot - top + 12);
	} else
		return;
	P.dirty = false;
}

static void tap(double x, double y, bool finger)
{
	struct view *v = &P.v;
	settle_tap_begin(&P.st); /* a relayout the writing asked for keeps its pause */
	view_pen_pause(&P.v);     /* a tap: no title is being written on (FR-018) */
	/* what is shown before: a popover opened or closed over the same page repaints only
	 * its rectangle and the bar (FR-061), not the whole page */
	struct period per0 = v->per;
	bool plain0 = !v->tm && !v->search && !v->ed && !P.dirty;
	struct vshot sh0;
	view_snap(v, &sh0);
	P.tick = 0;
	bool held = P.st.held;
	bool drawn0 = P.dirty || P.part.w > 0;
	double scroll0 = v->scroll;
	P.jr_hide_ms = 0; /* a tap: the controls' timeout starts again */
	P.jd.kind = 0;
	P.in_tap = true;
	tap_(x, y, finger);
	P.in_tap = false;
	if (settle_tap_end(&P.st) && P.configured && !P.refused) {
		settle_done(&P.st);
		layout();
		P.dirty = true;
		if (P.jd.kind && plain0 && !held && v->journal && v->scroll == scroll0 && v->per.kind == per0.kind && v->per.start == per0.start &&
		    !v->tm && !v->search && !v->ed)
			jd_repaint(v); /* an entry's time or date: one refresh of what it changed, not the page */
		struct vrect dm[3];
		int nd;
		/* a popover or a to-do's tick changes a known part of the page: only that is repainted (view_damage),
		 * the whole page when the cause is not one it knows */
		if (!P.jd.kind && plain0 && !held && (nd = view_damage(&sh0, v, P.tick, dm, 3)) > 0) {
			P.dirty = false;
			for (int i = 0; i < nd; i++)
				repaint(dm[i].x, dm[i].y, dm[i].w, dm[i].h);
		}
	}
	/* the tap's answer is a new picture, complete: a page for the panel (FR-062) */
	if (!drawn0 && (P.dirty || P.part.w > 0))
		content_tap(&P.said);
}

/* the card that deletes event id (FR-018; board event.delete), after a strike-through (its
 * stroke: P.xpt), a finger held still, or the card's Delete event; laid out at once, not
 * after the pen's pause */
static void delete_ask(uint32_t id, bool struck)
{
	struct view *v = &P.v;
	struct entry *e = store_get(&P.s, id);
	if (e && store_read_only(&P.s, e))
		return;
	v->ov = e && store_series_of(&P.s, e, NULL) ? OV_SCOPE : OV_DELETE; /* an occurrence: which ones go */
	v->del_notes = v->ov == OV_DELETE ? notes_of(id, -1) : 0, v->del_sc = -1;
	v->sc_kind = SC_DELETE;
	v->title = id;
	v->xout = struck ? P.xpt : NULL;
	v->nxout = struck ? P.nxs : 0;
	settle_done(&P.st);
	layout();
	P.dirty = true;
	content_tap(&P.said);
}

/* how many notes deleting event id takes into question (spec 003 FR-019): its own (an
 * occurrence's), every one of the series' for All events */
static int notes_of(uint32_t id, int sc)
{
	struct entry *e = store_get(&P.s, id);
	if (!e)
		return 0;
	if (sc == SCOPE_FOLLOWING)
		return jr_following(&P.s, e);
	if (sc != SCOPE_ALL) {
		struct entry *l[64];
		return jr_notes(&P.s, e, l, 64);
	}
	int n = 0;
	for (int i = 0; i < P.s.n; i++)
		n += P.s.e[i]->kind == E_JOURNAL && P.s.e[i]->ev[0] && !strcmp(P.s.e[i]->ev, e->uid);
	return n;
}

/* the delete card asks what becomes of the notes (FR-019): "This event has n notes", Delete event
 * and its notes, Delete event, keep notes; sc: the scope it waits for (-1: none) */
static void notes_ask(uint32_t id, int sc, int n)
{
	struct view *v = &P.v;
	v->title = id;
	v->ov = OV_DELETE;
	v->del_notes = n, v->del_sc = sc;
	settle_done(&P.st);
	layout();
	P.dirty = true;
	content_tap(&P.said);
}

/* the choice made: the notes go or stay as entries of their date, then the event goes */
static void delete_notes_done(int choice)
{
	struct view *v = &P.v;
	struct entry *e = store_get(&P.s, v->title);
	int sc = v->del_sc;
	v->del_notes = 0, v->del_sc = -1;
	if (e) {
		if (sc == SCOPE_FOLLOWING)
			jr_release_following(&P.s, e, choice == 2);
		else
			jr_release(&P.s, e, choice == 2, sc == SCOPE_ALL);
		if (sc >= 0)
			store_scope_delete(&P.s, v->title, sc);
		else
			store_delete(&P.s, v->title);
		save();
	}
	P.strike_rg = NULL;
	v->ov = OV_NONE;
	v->xout = NULL, v->nxout = 0;
	P.nxs = 0;
	relayout_later();
}

/* the card closed: kept (the stroke goes, the title as it was), or the event deleted */
static void delete_done(bool del)
{
	struct view *v = &P.v;
	struct region *rg = P.strike_rg;
	if (del && !v->del_notes && store_get(&P.s, v->title)) {
		int n = notes_of(v->title, -1);
		if (n) { /* the page's dialog or a strike: notes to ask about first */
			notes_ask(v->title, -1, n);
			return;
		}
	}
	v->del_notes = 0, v->del_sc = -1;
	P.strike_rg = NULL;
	struct entry *e = store_get(&P.s, v->title);
	if (del && e) {
		store_delete(&P.s, v->title);
		save(); /* a delete is never journalled */
	} else if (rg && e) {
		for (struct region *r = P.regions; r; r = r->next)
			if (r == rg)
				restore(rg, e); /* the region's ink again without the stroke */
	}
	v->ov = OV_NONE;
	v->xout = NULL, v->nxout = 0;
	P.nxs = 0;
	relayout_later();
}

/* the scope card for occurrence id (spec 002 FR-032): after a time change (s0, e0, day0 its
 * times and day before: shown dashed where it is now), a text change or on the delete card */
static void scope_open(uint32_t id, int kind, int s0, int e0, int day0)
{
	struct view *v = &P.v;
	v->ov = OV_SCOPE;
	v->title = id;
	v->sc_kind = kind;
	v->sc_was = s0;
	P.sc_s0 = s0, P.sc_e0 = e0, P.sc_day0 = day0;
	if (kind == SC_TIME)
		v->drag = id, v->drag_s0 = s0, v->drag_e0 = e0; /* dashed until the answer */
	settle_done(&P.st);
	layout();
	P.dirty = true;
	content_tap(&P.said);
}

/* the pen paused after writing into an occurrence: the card asks (This event, All events) */
static void scope_text_ask(void)
{
	uint32_t id = P.sc_text;
	if (P.v.ov != OV_NONE || P.v.tm)
		return; /* asked when its page or text mode is left */
	P.sc_text = 0;
	struct entry *e = id ? store_get(&P.s, id) : NULL;
	if (!e)
		return;
	char k[PL_UID + 40];
	occ_key(e, k, sizeof k);
	if (P.sc_all[0] && !strcmp(k, P.sc_all)) { /* answered All for this writing: All again */
		store_scope_change(&P.s, id, SCOPE_ALL);
		save();
		relayout_later();
		return;
	}
	scope_open(id, SC_TEXT, e->start, e->end, e->per.start);
}

/* the scope card answered (sc: SCOPE_*, -1 Keep or a tap outside) */
static void scope_done(int sc)
{
	struct view *v = &P.v;
	struct region *rg = P.strike_rg;
	struct entry *e = store_get(&P.s, v->title);
	int kind = v->sc_kind;
	bool back = P.sc_back;
	P.sc_back = false;
	v->ov = back && !(kind == SC_DELETE && sc >= 0) ? OV_PAGE : OV_NONE; /* Keep: back to the page */
	v->drag = 0, v->drag_end = 0;
	v->xout = NULL, v->nxout = 0;
	if (kind == SC_DELETE) {
		P.strike_rg = NULL;
		P.nxs = 0;
		if (sc >= 0 && e) {
			int nn = notes_of(v->title, sc);
			if (nn) { /* the notes are asked about before anything goes */
				notes_ask(v->title, sc, nn);
				return;
			}
			store_scope_delete(&P.s, v->title, sc);
			save();
		} else if (rg && e) {
			for (struct region *r = P.regions; r; r = r->next)
				if (r == rg)
					restore(rg, e);
		}
	} else if (e) {
		if (sc < 0 && kind == SC_TIME) { /* a time change doesn't happen */
			e->start = P.sc_s0, e->end = P.sc_e0, e->per.start = P.sc_day0;
			store_scope_revert(&P.s, e->id); /* kept while the card was open: nothing of its own now */
		} else {
			/* a text change answered (or tapped outside: This event) is kept for the field
			 * until another is written */
			if (kind == SC_TEXT) {
				P.sc_answered = sc == SCOPE_ALL ? 0 : v->title;
				P.sc_all[0] = 0;
				if (sc == SCOPE_ALL)
					occ_key(e, P.sc_all, sizeof P.sc_all);
			}
			store_scope_change(&P.s, v->title, sc < 0 ? SCOPE_THIS : sc);
		}
		save();
	}
	relayout_later();
}

/* the free time field of the agenda an event is in: its minutes per px where the event
 * starts (the scale is kept while it is dragged, where hours in rows are drawn taller); 0: none,
 * or the event is a row (a row isn't moved by its line: its card moves it) */
static double mpp_of(uint32_t id)
{
	struct entry *e = store_get(&P.s, id);
	const struct vev *ve = view_ev(&P.v, id);
	if (ve && ve->ln.rows)
		return 0;
	for (int i = 0; e && i < P.v.nf; i++)
		if (P.v.f[i].k == F_FREE && P.v.f[i].per.start == e->per.start) {
			const struct vfield *f = &P.v.f[i];
			double ppm = f->tm.n >= 2 ? tmap_ppm(&f->tm, e->start) : 0;
			return ppm > 0 ? 1 / ppm : f->mpp;
		}
	return 0;
}

/* a finger on the reply note, once More has made it longer than the room: dragging it scrolls its results */
static double ask_drag_y;
static bool ask_drag;

static void finger_down(double x, double y)
{
	P.tx = x, P.ty = y;
	P.last_in_ms = now_ms();
	ask_drag = P.v.ov == OV_ASK && P.v.note_max > 0 && x >= P.v.note.x && x < P.v.note.x + P.v.note.w &&
		   y + P.v.scroll >= P.v.note.y && y + P.v.scroll < P.v.note.y + P.v.note.h;
	ask_drag_y = y;
	P.drag = 0;
	P.ed.a.drag = 0;
	if (P.v.ed && P.ed.ov == EO_NONE) {
		/* the gap between two widgets resizes them (selected or not), the selected widget moves */
		int d = editor_press(&P.ed, &P.v.g, x, y, V_PAD, V_BAR + V_PAD);
		if (d || P.ed.a.sel)
			return;
	}
	hold_end(&P.hold);
	const struct vhit *h = P.refused || P.v.tm ? NULL : view_hit(&P.v, x, y);
	if (h && (h->a == A_EVENT || h->a == A_EV_TOP || h->a == A_EV_BOT) && P.v.ov == OV_NONE) {
		/* an event: by its title it moves, by a handle at its "[" that end; held still it
		 * opens its card (FR-018; boards event.drag, event.open) */
		struct entry *e = store_get(&P.s, h->id);
		if (e)
			hold_begin(&P.hold, e->id, x, y, now_ms());
		if (e && store_read_only(&P.s, e))
			e = NULL; /* a read-only calendar's: a drag doesn't move it (FR-020) */
		double mpp = mpp_of(h->id);
		if (e && mpp > 0) {
			P.drag = e->id;
			P.drag_s0 = e->start, P.drag_e0 = e->end;
			P.drag_y0 = y;
			P.drag_mpp = mpp;
			P.drag_mode = h->a == A_EV_BOT ? 2 : h->a == A_EV_TOP ? 3 : 1;
		}
	}
}

/* the finger held still on an event: its card, as a tap opens it (FR-018; board event.open) */
static void hold_due(void)
{
	if (!hold_fire(&P.hold, now_ms()))
		return;
	struct entry *e = store_get(&P.s, P.hold.id);
	if (!e || P.v.drag || (P.drag && (e->start != P.drag_s0 || e->end != P.drag_e0))) {
		hold_end(&P.hold); /* it was moved: a drag */
		return;
	}
	P.drag = 0;
	P.v.drag = 0;
	P.v.title = e->id;
	P.v.ov = OV_CARD;
	settle_done(&P.st);
	layout();
	P.dirty = true;
	content_tap(&P.said);
}

static void finger_motion(double x, double y)
{
	if (ask_drag) {
		if (view_ask_scroll(&P.v, ask_drag_y - y)) {
			ask_drag_y = y;
			ask_arm();
			relayout_later();
		}
		return;
	}
	if (editor_motion(&P.ed, &P.v.g, x, y, V_PAD, V_BAR + V_PAD)) {
		/* the widget dragged: a marker where it would land (board event.drag move) */
		editor_relayout();
		content_step(&P.said);
		return;
	}
	if (P.hold.fired || !P.drag)
		return;
	struct entry *e = store_get(&P.s, P.drag);
	if (!e)
		return;
	hold_move(&P.hold, x, y);
	int mode = P.drag_mode == 1 ? 0 : P.drag_mode == 3 ? 1 : 2;
	if (P.v.drag != P.drag && (fabs(x - P.tx) > HOLD_SLOP || fabs(y - P.ty) > HOLD_SLOP)) {
		writing_end("an event dragged"); /* the event moves: no title is written on */
		/* past the slop: a drag; moved, its brackets turn dashed, an end held, its serifs
		 * thicken */
		P.v.drag = P.drag, P.v.drag_end = mode;
		P.v.drag_s0 = P.drag_s0, P.v.drag_e0 = P.drag_e0;
		relayout_later();
		content_step(&P.said);
	}
	if (P.v.drag != P.drag)
		return;
	int steps = (int)lround((y - P.drag_y0) * P.drag_mpp / 30);
	int s = P.drag_s0, en = P.drag_e0;
	if (P.drag_mode == 1)
		s += steps * 30, en += steps * 30;
	else if (P.drag_mode == 2)
		en = en + steps * 30 > s + 30 ? en + steps * 30 : s + 30;
	else
		s = s + steps * 30 < en - 30 ? s + steps * 30 : en - 30;
	if (s < 0)
		en -= P.drag_mode == 1 ? s : 0, s = 0;
	if (en > 24 * 60)
		s -= P.drag_mode == 1 ? en - 24 * 60 : 0, en = 24 * 60;
	if (s != e->start || en != e->end) {
		e->start = s, e->end = en;
		relayout_later(); /* once per step, only where the brackets leave and enter */
		content_step(&P.said);
	}
}

static void finger_up(double x, double y)
{
	ask_drag = false;
	content_end(&P.said); /* what is drawn now is a drag's result, no step */
	int dragged = editor_release(&P.ed, &P.v.g, x, y, V_PAD, V_BAR + V_PAD);
	if (dragged) /* a drag applied, or a short one whose marker went: laid out again */
		editor_relayout();
	if (dragged & UI_FLEX_R_APPLIED)
		return;
	bool fired = P.hold.fired;
	hold_end(&P.hold);
	if (fired)
		return; /* held: the card is open */
	if (P.drag) {
		struct entry *e = store_get(&P.s, P.drag);
		bool moved = e && (e->start != P.drag_s0 || e->end != P.drag_e0), lifted = P.v.drag != 0;
		P.drag = 0;
		P.v.drag = 0, P.v.drag_end = 0;
		if (moved && store_series_of(&P.s, e, NULL)) { /* an occurrence: which ones move */
			scope_open(e->id, SC_TIME, P.drag_s0, P.drag_e0, e->per.start);
			return;
		}
		if (moved) {
			save();
			relayout_later();
			return;
		}
		if (lifted) { /* put down where it was: solid again */
			relayout_later();
			return;
		}
	}
	if (P.v.journal && P.v.ov == OV_NONE && !P.v.tm && fabs(y - P.ty) >= 60 && fabs(y - P.ty) > 2 * fabs(x - P.tx) && P.v.jr_npg > 1) {
		/* a swipe of a finger down or up turns the page; it writes nothing (FR-009a) */
		view_journal_pen(&P.v);
		if (view_jr_turn(&P.v, y < P.ty ? 1 : -1))
			relayout_later();
		return;
	}
	if (fabs(x - P.tx) < 12 && fabs(y - P.ty) < 12)
		tap(x, y, true);
}

/* ---- seat: the finger (touch), a mouse (pointer), the pen outside the fields (tablet) ---- */

static void t_down(void *d, struct wl_touch *t, uint32_t serial, uint32_t time, struct wl_surface *s, int32_t id,
		   wl_fixed_t x, wl_fixed_t y)
{
	if (P.touch_id >= 0)
		return;
	P.touch_id = id;
	finger_down(wl_fixed_to_double(x), wl_fixed_to_double(y));
	P.px = wl_fixed_to_double(x), P.py = wl_fixed_to_double(y);
}
static void t_up(void *d, struct wl_touch *t, uint32_t serial, uint32_t time, int32_t id)
{
	if (id != P.touch_id)
		return;
	P.touch_id = -1;
	finger_up(P.px, P.py);
}
static void t_motion(void *d, struct wl_touch *t, uint32_t time, int32_t id, wl_fixed_t x, wl_fixed_t y)
{
	if (id != P.touch_id)
		return;
	P.px = wl_fixed_to_double(x), P.py = wl_fixed_to_double(y);
	finger_motion(P.px, P.py);
}
static void t_frame(void *d, struct wl_touch *t) {}
/* the finger (or the button) is gone without its up: a drag is put back where it was, nothing is tapped */
static void in_cancel(void)
{
	P.touch_id = -1;
	content_end(&P.said);
	hold_end(&P.hold);
	if (P.drag) {
		struct entry *e = store_get(&P.s, P.drag);
		if (e)
			e->start = P.drag_s0, e->end = P.drag_e0;
		P.drag = 0;
		P.v.drag = 0, P.v.drag_end = 0;
		relayout_later();
	}
}
static void t_cancel(void *d, struct wl_touch *t)
{
	in_cancel();
}
static void t_shape(void *d, struct wl_touch *t, int32_t id, wl_fixed_t a, wl_fixed_t b) {}
static void t_orient(void *d, struct wl_touch *t, int32_t id, wl_fixed_t o) {}
static const struct wl_touch_listener touch_listener = { t_down, t_up, t_motion, t_frame, t_cancel, t_shape, t_orient };

static void p_enter(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *sf, wl_fixed_t x, wl_fixed_t y)
{
	P.px = wl_fixed_to_double(x), P.py = wl_fixed_to_double(y);
}
static void p_leave(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *sf) {}
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{
	P.px = wl_fixed_to_double(x), P.py = wl_fixed_to_double(y);
	if (P.drag)
		finger_motion(P.px, P.py);
}
static void p_button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st)
{
	if (st == WL_POINTER_BUTTON_STATE_PRESSED)
		finger_down(P.px, P.py);
	else
		finger_up(P.px, P.py);
}
static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) {}
static void p_frame(void *d, struct wl_pointer *p) {}
static void p_axis_source(void *d, struct wl_pointer *p, uint32_t s) {}
static void p_axis_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) {}
static void p_axis_discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t v) {}
static const struct wl_pointer_listener pointer_listener = { p_enter, p_leave, p_motion, p_button, p_axis, p_frame,
	p_axis_source, p_axis_stop, p_axis_discrete };

/* the pen: its strokes reach the fields through the regions; here only a tap outside them */
static bool in_field(double x, double y)
{
	if (view_under_controls(&P.v, x, y))
		return false; /* the journal's controls lie over the page: a pen tap there is theirs */
	y += P.v.scroll;
	for (int i = 0; i < P.v.nf; i++) {
		const struct vfield *f = &P.v.f[i];
		if (x >= f->x && x < f->x + f->w && y >= f->y && y < f->y + f->h && !covered(f))
			return true;
	}
	return false;
}
/* a point of the pen's stroke outside the fields, screen coordinates */
static void xs_add(double x, double y)
{
	if (P.nxs == P.xs_cap) {
		int cap = P.xs_cap ? 2 * P.xs_cap : 256;
		struct pl_point *n = realloc(P.xpt, cap * sizeof *n);
		if (!n)
			return;
		P.xpt = n, P.xs_cap = cap;
	}
	P.xpt[P.nxs++] = (struct pl_point){ (float)x, (float)(y + P.v.scroll), (float)P.tool_p, 0 };
}

/* the event the pen is in (down, or hovering): the other brackets of its cluster grey; none,
 * black again BK_QUIET_MS later (FR-018, board event.stack) */
static void pen_focus(double x, double y)
{
	struct view *v = &P.v;
	uint32_t id = v->ov == OV_NONE && !v->ed && !v->tm ? view_lane_at(v, x, y + v->scroll) : 0;
	if (id) {
		P.quiet_ms = 0;
		if (id != v->focus)
			v->focus = id, P.dirty = true;
	} else if (v->focus && !P.quiet_ms)
		P.quiet_ms = now_ms() + BK_QUIET_MS;
}

/* the bracket drawn down the hour margin so far: from the half hour it began in to the half
 * hour the pen is at, at least 30 minutes (board event.draw) */
static void draw_step(void)
{
	struct view *v = &P.v;
	int s, e;
	view_margin_span(&P.draw_f, P.xpt[0].y, P.tool_y + v->scroll, &s, &e);
	if (!v->draw_on || s != v->draw_s || e != v->draw_e) {
		v->draw_on = true, v->draw_day = P.draw_f.per.start, v->draw_s = s, v->draw_e = e;
		P.dirty = true;
		content_step(&P.said);
	}
}

static void tt_type(void *d, struct zwp_tablet_tool_v2 *t, uint32_t type) {}
static void tt_serial(void *d, struct zwp_tablet_tool_v2 *t, uint32_t hi, uint32_t lo) {}
static void tt_wacom(void *d, struct zwp_tablet_tool_v2 *t, uint32_t hi, uint32_t lo) {}
static void tt_cap(void *d, struct zwp_tablet_tool_v2 *t, uint32_t c)
{
	if (c == ZWP_TABLET_TOOL_V2_CAPABILITY_DISTANCE)
		P.hover = true; /* it reports where it is above the screen */
}
static void tt_done(void *d, struct zwp_tablet_tool_v2 *t) {}
static void tt_removed(void *d, struct zwp_tablet_tool_v2 *t)
{
	zwp_tablet_tool_v2_destroy(t);
}
static void tt_in(void *d, struct zwp_tablet_tool_v2 *t, uint32_t s, struct zwp_tablet_v2 *tab, struct wl_surface *sf) {}
static void tt_out(void *d, struct zwp_tablet_tool_v2 *t)
{
	if (!P.tool_down && P.v.focus && !P.quiet_ms)
		P.quiet_ms = now_ms() + BK_QUIET_MS;
}
static double down_x, down_y;
static void tt_down(void *d, struct zwp_tablet_tool_v2 *t, uint32_t s)
{
	if (P.v.tm)
		tm_close(); /* writing with the pen goes back to ink (FR-012) */
	if (view_field_close(&P.v)) /* the pen put down closes the field card; the stroke then begins as writing (FR-012) */
		relayout_later();
	P.tool_down = true;
	P.pen_down = true;
	P.last_in_ms = now_ms();
	if (P.ask)
		ask_set_writing(P.ask, true); /* no batch is sent from now on */
	if (P.v.ov == OV_ASK) /* the pen down on the page: the reply note goes, the stroke begins as writing (FR-043a) */
		ask_gone();
	down_x = P.tool_x, down_y = P.tool_y;
	pen_focus(down_x, down_y);
	if (P.v.journal && (P.v.jr_ctl || P.v.jr_list)) { /* the pen on the page: the controls go (FR-003) */
		const struct vhit *jh = view_hit(&P.v, down_x, down_y);
		if (!jh || jh->a == A_JR_HIDE) {
			view_journal_pen(&P.v);
			relayout_later();
		}
	}
	/* outside every field: no region takes the stroke, so it comes only here; kept for a
	 * strike-through, or a bracket drawn down the hour margin (FR-018) */
	P.nxs = 0;
	P.v.draw_on = false;
	P.xs_on = !P.v.tm && P.v.ov == OV_NONE && !P.v.ed && !in_field(down_x, down_y);
	P.xs_timed = 0;
	/* near the title being written: writing, never a bracket or a tap (FR-018) */
	writing_pause(0, true); /* its time comes with the frame: the planner's clock */
	P.xs_join = P.xs_on && view_writing_at(&P.v, down_x, down_y + P.v.scroll);
	const struct vfield *mf = P.xs_on && !P.xs_join ? view_margin_at(&P.v, down_x, down_y + P.v.scroll) : NULL;
	P.draw_f = mf ? *mf : (struct vfield){ 0 };
	if (P.xs_on)
		xs_add(P.tool_x, P.tool_y);
}
/* a stroke outside every field that is no strike-through, bracket or tap (FR-018): the title
 * being written's when it began near it, else writing in an agenda's hour margin makes an
 * event as in its free time; never dropped while it is writing there */
static void out_stroke(void)
{
	uint32_t last = P.xs_timed > 0 ? P.xpt[P.xs_timed - 1].t : 0;
	for (int i = P.xs_timed; i < P.nxs; i++) /* the points since the last frame: its time */
		P.xpt[i].t = last;
	struct vpen_out o;
	struct entry *x = view_out_pen(&P.v, &P.s, P.xpt, P.nxs, free_relayout, NULL, &o);
	if (!x) {
		PL_TR("stroke outside the fields, %d points: nowhere", P.nxs);
		return;
	}
	writing_on(P.xpt[P.nxs - 1].t, true);
	if (o.how == VP_WRITING) {
		PL_TR("stroke outside the fields, %d points, near the writing of event %u: its title's stroke %u", P.nxs, x->id, o.k);
		to_title(x);
		relayout_later();
	} else {
		PL_TR("stroke outside the fields, %d points, in the hour margin: event %u", P.nxs, x->id);
		if (o.how == VP_NEW)
			for (struct region *r2 = P.regions; r2; r2 = r2->next)
				if (r2->entry == x->id)
					restore(r2, x); /* read anew: the stroke is its first writing */
		save();
		relayout_later();
	}
	P.dirty = true;
	wl_display_flush(P.dpy);
}
static void tt_up(void *d, struct zwp_tablet_tool_v2 *t)
{
	P.tool_down = false;
	P.pen_down = false;
	P.pen_up_ms = now_ms();
	PL_TR("pen up %.0f,%.0f", P.tool_x, P.tool_y);
	if (P.v.focus && !P.quiet_ms)
		P.quiet_ms = now_ms() + BK_QUIET_MS;
	bool xs = P.xs_on, drawn = P.v.draw_on;
	P.xs_on = false;
	P.v.draw_on = false;
	uint32_t id = xs && P.nxs > 1 ? view_strike(&P.v, P.xpt, P.nxs) : 0;
	if (id) {
		PL_TR("stroke outside the fields, %d points: strikes %u through", P.nxs, id);
		delete_ask(id, true);
	} else if (drawn) {
		/* drawn down the margin: a new event over that time, a dotted line where its title
		 * goes (board event.draw) */
		struct entry *x = store_add(&P.s, E_EVENT, P.draw_f.per);
		PL_TR("bracket drawn %d-%d", P.v.draw_s, P.v.draw_e);
		if (x) {
			x->start = P.v.draw_s, x->end = P.v.draw_e;
			save();
		}
		/* laid out at once: its title takes the next stroke, not the free time */
		settle_done(&P.st);
		layout();
		P.dirty = true;
		content_tap(&P.said);
	} else if (xs && P.nxs > 0 && (P.xs_join || fabs(P.tool_x - down_x) >= 8 || fabs(P.tool_y - down_y) >= 8)) {
		out_stroke();
	} else if (fabs(P.tool_x - down_x) < 8 && fabs(P.tool_y - down_y) < 8 && !in_field(down_x, down_y) && !P.v.tm)
		tap(down_x, down_y, false);
	P.xs_join = false;
}
static void tt_motion(void *d, struct zwp_tablet_tool_v2 *t, wl_fixed_t x, wl_fixed_t y)
{
	P.tool_x = wl_fixed_to_double(x), P.tool_y = wl_fixed_to_double(y);
	if (!P.tool_down) {
		if (P.hover)
			pen_focus(P.tool_x, P.tool_y); /* hover: the same before it touches */
		return;
	}
	if (P.xs_on) {
		xs_add(P.tool_x, P.tool_y);
		/* down the margin, more down than across: a bracket being drawn */
		double dy = fabs(P.tool_y - down_y), dx = fabs(P.tool_x - down_x);
		if (P.draw_f.k == F_FREE && P.draw_f.mpp > 0 && (P.v.draw_on || view_margin_line(dx, dy)))
			draw_step();
	}
}
static void tt_pressure(void *d, struct zwp_tablet_tool_v2 *t, uint32_t p)
{
	P.tool_p = p / 65535.0;
}
static void tt_distance(void *d, struct zwp_tablet_tool_v2 *t, uint32_t p) {}
static void tt_tilt(void *d, struct zwp_tablet_tool_v2 *t, wl_fixed_t a, wl_fixed_t b) {}
static void tt_rot(void *d, struct zwp_tablet_tool_v2 *t, wl_fixed_t a) {}
static void tt_slider(void *d, struct zwp_tablet_tool_v2 *t, int32_t a) {}
static void tt_wheel(void *d, struct zwp_tablet_tool_v2 *t, wl_fixed_t a, int32_t b) {}
static void tt_button(void *d, struct zwp_tablet_tool_v2 *t, uint32_t s, uint32_t b, uint32_t st) {}
static void tt_frame(void *d, struct zwp_tablet_tool_v2 *t, uint32_t time)
{
	for (; P.xs_on && P.xs_timed < P.nxs; P.xs_timed++)
		P.xpt[P.xs_timed].t = time; /* the points outside the fields: the pen's time, as a region's have */
}
static const struct zwp_tablet_tool_v2_listener tool_listener = { tt_type, tt_serial, tt_wacom, tt_cap, tt_done,
	tt_removed, tt_in, tt_out, tt_down, tt_up, tt_motion, tt_pressure, tt_distance, tt_tilt, tt_rot, tt_slider,
	tt_wheel, tt_button, tt_frame };

static void ts_tablet(void *d, struct zwp_tablet_seat_v2 *s, struct zwp_tablet_v2 *t) {}
static void ts_tool(void *d, struct zwp_tablet_seat_v2 *s, struct zwp_tablet_tool_v2 *t)
{
	zwp_tablet_tool_v2_add_listener(t, &tool_listener, NULL);
}
static void ts_pad(void *d, struct zwp_tablet_seat_v2 *s, struct zwp_tablet_pad_v2 *p) {}
static const struct zwp_tablet_seat_v2_listener tseat_listener = { ts_tablet, ts_tool, ts_pad };


/* ---- the keyboard: the system's on-screen keyboard (wl_keyboard), an input method
 * (text-input-v3) ---- */

static void k_keymap(void *d, struct wl_keyboard *k, uint32_t fmt, int32_t fd, uint32_t size)
{
	if (fmt != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
		close(fd);
		return;
	}
	char *m = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (m == MAP_FAILED)
		return;
	if (!P.xkb)
		P.xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	struct xkb_keymap *km = P.xkb ? xkb_keymap_new_from_string(P.xkb, m, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
	munmap(m, size);
	if (!km)
		return;
	if (P.ks)
		xkb_state_unref(P.ks);
	if (P.km)
		xkb_keymap_unref(P.km);
	P.km = km;
	P.ks = xkb_state_new(km);
}
static void k_enter(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *sf, struct wl_array *keys) {}
static void k_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *sf) {}
static void k_key(void *d, struct wl_keyboard *k, uint32_t serial, uint32_t time, uint32_t key, uint32_t st)
{
	if (st != WL_KEYBOARD_KEY_STATE_PRESSED || !P.ks || !(P.v.tm || P.v.search))
		return;
	xkb_keysym_t sym = xkb_state_key_get_one_sym(P.ks, key + 8);
	const struct vfield *f = focused();
	switch (sym) {
	case XKB_KEY_BackSpace: type_text(NULL, 1, 0); return;
	case XKB_KEY_Delete: type_text(NULL, 0, 1); return;
	case XKB_KEY_Left: caret_move(-1); return;
	case XKB_KEY_Right: caret_move(1); return;
	case XKB_KEY_Home: caret_move(-2); return;
	case XKB_KEY_End: caret_move(2); return;
	case XKB_KEY_Escape:
		if (P.v.search)
			P.v.search = false, ti_state(), P.dirty = true;
		else
			tm_close();
		return;
	case XKB_KEY_Return:
	case XKB_KEY_KP_Enter:
		if (!P.v.search && f && f->h > 48)
			type_text("\n", 0, 0); /* a note's next line */
		else if (!P.v.search)
			tm_close();
		return;
	default: break;
	}
	char u[16];
	if (xkb_state_key_get_utf8(P.ks, key + 8, u, sizeof u) > 0 && (unsigned char)u[0] >= 0x20 && u[0] != 0x7f)
		type_text(u, 0, 0);
}
static void k_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t dep, uint32_t lat, uint32_t lock, uint32_t grp)
{
	if (P.ks)
		xkb_state_update_mask(P.ks, dep, lat, lock, 0, 0, grp);
}
static void k_repeat(void *d, struct wl_keyboard *k, int32_t rate, int32_t delay) {}
static const struct wl_keyboard_listener kbd_listener = { k_keymap, k_enter, k_leave, k_key, k_mods, k_repeat };

static void ti_enter(void *d, struct zwp_text_input_v3 *t, struct wl_surface *s)
{
	P.ti_in = true;
	P.ti_on = false;
	ti_state();
}
static void ti_leave(void *d, struct zwp_text_input_v3 *t, struct wl_surface *s)
{
	P.ti_in = false;
	P.ti_on = false;
}
static void ti_preedit(void *d, struct zwp_text_input_v3 *t, const char *text, int32_t b, int32_t e) {}
static void ti_commit(void *d, struct zwp_text_input_v3 *t, const char *text)
{
	free(P.ti_commit);
	P.ti_commit = text ? strdup(text) : NULL;
}
static void ti_delete(void *d, struct zwp_text_input_v3 *t, uint32_t before, uint32_t after)
{
	P.ti_before = before, P.ti_after = after;
}
static void ti_done(void *d, struct zwp_text_input_v3 *t, uint32_t serial)
{
	if (P.ti_commit || P.ti_before || P.ti_after)
		type_text_(P.ti_commit, (int)P.ti_before, (int)P.ti_after, true);
	free(P.ti_commit);
	P.ti_commit = NULL;
	P.ti_before = P.ti_after = 0;
}
static const struct zwp_text_input_v3_listener ti_listener = { ti_enter, ti_leave, ti_preedit, ti_commit, ti_delete, ti_done };

/* a capability gone (seat.h): what the finger, the button or a held modifier was doing ends with it */
static void in_gone(void *d, uint32_t cap)
{
	if (cap == WL_SEAT_CAPABILITY_TOUCH || cap == WL_SEAT_CAPABILITY_POINTER)
		in_cancel();
	else if (cap == WL_SEAT_CAPABILITY_KEYBOARD && P.ks)
		xkb_state_update_mask(P.ks, 0, 0, 0, 0, 0, 0); /* no key release comes: no modifier stays held */
}

static void seat_caps(void *d, struct wl_seat *s, uint32_t caps)
{
	P.in.kl = &kbd_listener, P.in.pl = &pointer_listener, P.in.tl = &touch_listener, P.in.gone = in_gone;
	seat_in_caps(&P.in, s, caps);
}
static void seat_name(void *d, struct wl_seat *s, const char *n) {}
static const struct wl_seat_listener seat_listener = { seat_caps, seat_name };

/* ---- output, shell ---- */

static void o_geometry(void *d, struct wl_output *o, int32_t x, int32_t y, int32_t pw, int32_t ph, int32_t sp,
		       const char *mk, const char *md, int32_t t)
{
	((struct outp *)d)->transform = t;
}
static void o_mode(void *d, struct wl_output *o, uint32_t f, int32_t w, int32_t h, int32_t r)
{
	struct outp *u = d;
	if (f & WL_OUTPUT_MODE_CURRENT)
		u->mode_w = w, u->mode_h = h;
}
static void o_done(void *d, struct wl_output *o) {}
static void load_metrics(void);
static void o_scale(void *d, struct wl_output *o, int32_t f)
{
	if (f > P.out_scale) {
		P.out_scale = f;
		load_metrics();
		relayout_later(); /* the page is measured at the scale it is painted at */
	}
	P.dirty = true;
}
static const struct wl_output_listener output_listener = { o_geometry, o_mode, o_done, o_scale };

static void xo_pos(void *d, struct zxdg_output_v1 *x, int32_t px, int32_t py) {}
static void xo_size(void *d, struct zxdg_output_v1 *x, int32_t w, int32_t h)
{
	struct outp *u = d;
	u->lw = w, u->lh = h;
}
static void xo_done(void *d, struct zxdg_output_v1 *x) {}
static void xo_name(void *d, struct zxdg_output_v1 *x, const char *n) {}
static void xo_desc(void *d, struct zxdg_output_v1 *x, const char *n) {}
static const struct zxdg_output_v1_listener xo_listener = { xo_pos, xo_size, xo_done, xo_name, xo_desc };

/* the logical size of every output that has none yet (the manager may come after the outputs) */
static void xdg_outputs(void)
{
	for (struct outp *u = P.outs; P.xom && u; u = u->next)
		if (!u->xo) {
			u->xo = zxdg_output_manager_v1_get_xdg_output(P.xom, u->o);
			zxdg_output_v1_add_listener(u->xo, &xo_listener, u);
		}
}

/* the size the window has when no configure has said: the first output's logical size */
static void first_size(void)
{
	int ow = 0, oh = 0;
	for (struct outp *u = P.outs; u && !ow; u = u->next)
		win_output_logical(u->lw, u->lh, u->mode_w, u->mode_h, u->transform, scale_now(), &ow, &oh);
	win_size(0, 0, ow, oh, &P.W, &P.H);
}

static void fs_scale(void *d, struct wp_fractional_scale_v1 *f, uint32_t scale)
{
	if (scale == P.frac)
		return;
	P.frac = scale;
	load_metrics(); /* the minimums are millimetres at this scale */
	relayout_later();
}
static const struct wp_fractional_scale_v1_listener fs_listener = { fs_scale };

static void wm_ping(void *d, struct xdg_wm_base *wm, uint32_t serial)
{
	xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = { wm_ping };

static void xs_configure(void *d, struct xdg_surface *xs, uint32_t serial)
{
	xdg_surface_ack_configure(xs, serial);
	P.configured = true;
	if (!P.sized) /* the compositor left the size to the window: the output's */
		first_size();
	relayout_later();
}
static const struct xdg_surface_listener xs_listener = { xs_configure };

static void top_configure(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *st)
{
	/* the keyboard came up over a text field: the window is shorter, the page is not laid
	 * out again; it moves up by whole rows to keep the field above the keyboard (FR-013) */
	int lh = P.lay_h ? P.lay_h : P.H;
	if (w > 0 && h > 0 && w == P.W && h < lh && (P.v.tm || P.v.search || P.lay_h)) {
		P.lay_h = lh;
		P.v.vis_h = h;
		P.H = h;
		P.dirty = true;
		const struct vfield *f = focused();
		P.v.scroll = f ? view_scroll_to(&P.v, f) : P.v.scroll;
		if (P.configured)
			layout();
		P.dirty = true;
		return;
	}
	if (w > 0 && h > 0 && P.lay_h && w == P.W && h >= P.lay_h) {
		/* the keyboard went: all of the page again */
		P.lay_h = 0;
		P.v.vis_h = 0;
		P.v.scroll = 0;
		P.tm_left_ms = 0;
	}
	if (w > 0 && h > 0)
		P.sized = true;
	if (w > 0 && h > 0 && (w != P.W || h != P.H)) {
		P.W = w, P.H = h;
		P.dirty = true;
	}
}
static void top_close(void *d, struct xdg_toplevel *t)
{
	P.running = false;
}
static void top_bounds(void *d, struct xdg_toplevel *t, int32_t w, int32_t h) {}
static void top_caps(void *d, struct xdg_toplevel *t, struct wl_array *c) {}
static const struct xdg_toplevel_listener top_listener = { top_configure, top_close, top_bounds, top_caps };

static void global(void *d, struct wl_registry *r, uint32_t name, const char *iface, uint32_t ver)
{
	if (!strcmp(iface, wl_compositor_interface.name))
		P.comp = wl_registry_bind(r, name, &wl_compositor_interface, ver < 4 ? ver : 4);
	else if (!strcmp(iface, wl_shm_interface.name))
		P.shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	else if (!strcmp(iface, xdg_wm_base_interface.name)) {
		P.wm = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
		xdg_wm_base_add_listener(P.wm, &wm_listener, NULL);
	} else if (!strcmp(iface, wl_seat_interface.name) && !P.seat) {
		P.seat = wl_registry_bind(r, name, &wl_seat_interface, ver < 5 ? ver : 5);
		wl_seat_add_listener(P.seat, &seat_listener, NULL);
	} else if (!strcmp(iface, wl_output_interface.name)) {
		struct wl_output *o = wl_registry_bind(r, name, &wl_output_interface, ver < 2 ? ver : 2);
		struct outp *u = calloc(1, sizeof *u);
		u->o = o;
		u->next = P.outs;
		P.outs = u;
		wl_output_add_listener(o, &output_listener, u);
		xdg_outputs();
	} else if (!strcmp(iface, zxdg_output_manager_v1_interface.name)) {
		P.xom = wl_registry_bind(r, name, &zxdg_output_manager_v1_interface, ver < 3 ? ver : 3);
		xdg_outputs();
	} else if (!strcmp(iface, zwp_tablet_manager_v2_interface.name))
		P.tabman = wl_registry_bind(r, name, &zwp_tablet_manager_v2_interface, 1);
	else if (!strcmp(iface, glassine_ink_manager_v1_interface.name) && ver >= 2) {
		P.ink_ver = ver < 4 ? ver : 4; /* 2: the brush; 4: what a commit is (FR-062) */
		P.inkman = wl_registry_bind(r, name, &glassine_ink_manager_v1_interface, P.ink_ver);
	}
	else if (!strcmp(iface, zwp_text_input_manager_v3_interface.name))
		P.tim = wl_registry_bind(r, name, &zwp_text_input_manager_v3_interface, 1);
	else if (!strcmp(iface, wp_fractional_scale_manager_v1_interface.name))
		P.fsman = wl_registry_bind(r, name, &wp_fractional_scale_manager_v1_interface, 1);
	else if (!strcmp(iface, wp_viewporter_interface.name))
		P.vpr = wl_registry_bind(r, name, &wp_viewporter_interface, 1);
}
static void global_remove(void *d, struct wl_registry *r, uint32_t name) {}
static const struct wl_registry_listener reg_listener = { global, global_remove };

static void pen_caps(void *d, uint32_t caps)
{
	/* another hand for outside words (spec 002 FR-016): the pen interface doesn't announce it
	 * yet (handwriting 007 FR-004), so it is never ready and outside words are typed */
	P.s.hand_ready = false;
	bool ok = caps & GHW_CAP_REGIONS;
	if (ok == !P.refused)
		return;
	P.refused = !ok;
	relayout_later();
}
static const struct ghw_pen_listener pen_listener = { .capabilities = pen_caps };

/* ---- the data directory, the voice ---- */

static void data_dir(char *out, size_t n)
{
	const char *e = getenv("GLASSINE_PLANNER_DATA"), *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
	if (e && *e)
		snprintf(out, n, "%s", e);
	else if (x && *x)
		snprintf(out, n, "%s/glassine-planner", x);
	else
		snprintf(out, n, "%s/.local/share/glassine-planner", h ? h : "");
}

static void watch_voice(void)
{
	P.ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (P.ino < 0)
		return;
	char d[1100];
	const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
	if (x && *x)
		snprintf(d, sizeof d, "%s/glassine-shell", x);
	else
		snprintf(d, sizeof d, "%s/.config/glassine-shell", h ? h : "");
	P.inowd = inotify_add_watch(P.ino, d, IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);
	/* the text size and the outputs' scales (shell spec 012): their directories, as the
	 * files are replaced whole */
	char f[1100];
	for (int i = 0; i < 2; i++)
		if ((i ? ui_output_scale_file(f, sizeof f) : ui_text_size_file(f, sizeof f)) && strrchr(f, '/')) {
			*strrchr(f, '/') = 0;
			inotify_add_watch(P.ino, f, IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);
		}
	/* a place a widget of Home asks the planner to open (spec 004): its file is written whole and renamed */
	char pp[1100];
	if (place_path(pp, sizeof pp) && strrchr(pp, '/')) {
		*strrchr(pp, '/') = 0;
		mkdir(pp, 0700);
		inotify_add_watch(P.ino, pp, IN_CLOSE_WRITE | IN_MOVED_TO);
	}
	/* the device's time zone (spec 002 FR-040): /etc/localtime is replaced when it changes */
	inotify_add_watch(P.ino, "/etc", IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE);
}
/* the text size (shell spec 012 FR-024) and the length of a design pixel on the output the
 * window is on, for the minimums (FR-022): the published line of the surface's scale (0:
 * not known, no minimums) */
static void load_metrics(void)
{
	UiOutputScale os[16];
	int n = ui_output_scale_read(NULL, os, 16), best = -1;
	double S = scale_now();
	for (int i = 0; i < n && i < 16; i++)
		if (fabs(os[i].factor - S) < 0.005 && (best < 0 || fabs(os[i].factor - S) < fabs(os[best].factor - S)))
			best = i;
	ui_metrics_voice(P.L.uv, best < 0 ? 0 : ui_mm_per_px(os[best].factor, os[best].density), ui_text_size_read(NULL) / 100.0);
}
/* true: they changed */
static bool reload_metrics(void)
{
	double a[4], b[4];
	int f = ui_font_get();
	ui_metrics_get(&a[0], &a[1], &a[2], &a[3]);
	load_metrics(); /* (and the person's font, GlassineOS/ui spec 006) */
	ui_metrics_get(&b[0], &b[1], &b[2], &b[3]);
	return memcmp(a, b, sizeof a) != 0 || f != ui_font_get();
}

static void reload_voice(void)
{
	char v[32];
	look_voice_name(v, sizeof v);
	if (strcmp(v, P.voice)) {
		snprintf(P.voice, sizeof P.voice, "%s", v);
		look_init(&P.L, v);
		relayout_later(); /* FR-060: the voice changes with the system's */
	}
	if (reload_metrics())
		relayout_later();
}

/* glassine-planner --resubmit: started by the bus when the search service asks the planner, which is not
 * running, to hand its documents over again (search 001 FR-022; data/org.glassine.Planner.service). No
 * window, no Wayland: the store is read, the name is held (ask_open), the documents go when the device is
 * charging (or idle: $GLASSINE_PLANNER_IDLE_MS says how long it has been, 0 when nothing says), and
 * the process ends when the resubmission and its FinishReread are done, when no request came within a
 * minute, or after a quarter of an hour (the service asks again at its next start) */
static int resubmit_main(void)
{
	char dir[PATH_MAX];
	data_dir(dir, sizeof dir);
	store_init(&P.s, dir);
	P.pim = pim_open(&P.s, dir);
	store_load(&P.s);
	P.ask = ask_open(&P.s);
	if (!P.ask) {
		store_free(&P.s);
		return 1;
	}
	struct sigaction sa = { .sa_handler = on_signal };
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	long long t0 = now_ms();
	/* the person's store first: its entries are what is handed over */
	while (P.pim && !pim_ready(P.pim) && now_ms() - t0 < 30000 && !stop) {
		struct pollfd pf = { pim_fd(P.pim), POLLIN, 0 };
		poll(&pf, 1, 500);
		pim_dispatch(P.pim);
	}
	if (P.pim)
		pim_dispatch(P.pim);
	const char *ims = getenv("GLASSINE_PLANNER_IDLE_MS");
	const char *fs = getenv("GLASSINE_PLANNER_SERVE_FIRST_MS"), *ms = getenv("GLASSINE_PLANNER_SERVE_MAX_MS");
	struct ask_serve st = { 0 };
	int r;
	do {
		struct pollfd pf = { ask_fd(P.ask), POLLIN, 0 };
		poll(&pf, 1, 1000);
		struct ask_env env;
		long long now = now_ms();
		env = (struct ask_env){ .now_ms = now, .now_s = (long long)time(NULL), .writing = false,
				       .idle_ms = ims ? atoll(ims) : 0, .charging = ask_charging(), .mode = 3 };
		r = ask_serve(P.ask, &P.s, &env, &st, fs ? atoll(fs) : 60000, ms ? atoll(ms) : 900000);
	} while (r == ASK_SERVE_WAIT && !stop);
	if (stop)
		fprintf(stderr, "glassine-planner: ended by signal %d (%s)\n", (int)stop_sig, strsignal((int)stop_sig));
	pim_close(P.pim);
	ask_close(P.ask);
	store_free(&P.s);
	return 0;
}

int main(int argc, char **argv)
{
	pl_trace = getenv("GLASSINE_PLANNER_TRACE") && *getenv("GLASSINE_PLANNER_TRACE") == '1';
	P.unsaid = getenv("GLASSINE_PLANNER_CONTENT") && !strcmp(getenv("GLASSINE_PLANNER_CONTENT"), "off");
	for (int i = 1; i < argc; i++)
		if (!strcmp(argv[i], "--help")) {
			printf("usage: glassine-planner [--resubmit]\n  --resubmit: no window; hands the documents over to the search service when it asks (D-Bus activation)\n  the pen-first planner; its entries are kept in "
			       "$XDG_DATA_HOME/glassine-planner (GLASSINE_PLANNER_DATA overrides)\n");
			return 0;
		}
	for (int i = 1; i < argc; i++)
		if (!strcmp(argv[i], "--resubmit"))
			return resubmit_main();
	/* the planner runs once (shell 001 FR-049); a place named on the command line (spec 004 FR-031) is the one file
	 * the system hands an app: the running planner is given it, a new one starts there */
	const char *placefile = NULL;
	for (int i = 1; i < argc; i++)
		if (argv[i][0] == '/')
			placefile = argv[i];
	if (!place_single(placefile))
		return 0;
	char dir[PATH_MAX];
	data_dir(dir, sizeof dir);
	store_init(&P.s, dir);
	P.pim = pim_open(&P.s, dir); /* the person's store, when the session has it */
	store_load(&P.s);
	P.ask = ask_open(&P.s); /* the system's search service, when the session has it (spec 003 FR-048: not needed) */
	P.last_in_ms = now_ms();
	if (P.s.nrep)
		P.save_due = 1; /* journals of an earlier run: into planner.ics when idle */
	struct sigaction sa = { .sa_handler = on_signal }; /* no SA_RESTART: poll returns */
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	tmpl_user_load(dir);
	look_voice_name(P.voice, sizeof P.voice);
	look_init(&P.L, P.voice);
	load_metrics();
	P.v.today = day_today();
	P.v.per = period_of(P_DAY, P.v.today);
	P.v.hidden_kind = -1;
	if (placefile) {
		struct place pl = place_read(placefile);
		char std[1100];
		if (pl.kind != PLACE_NONE && place_path(std, sizeof std) && !strcmp(placefile, std))
			unlink(std);
		place_apply(&pl);
	}

	P.dpy = wl_display_connect(NULL);
	if (!P.dpy) {
		fprintf(stderr, "glassine-planner: no Wayland display\n");
		return 1;
	}
	struct wl_registry *reg = wl_display_get_registry(P.dpy);
	wl_registry_add_listener(reg, &reg_listener, NULL);
	wl_display_roundtrip(P.dpy);
	if (!P.comp || !P.shm || !P.wm) {
		fprintf(stderr, "glassine-planner: the compositor lacks wl_compositor, wl_shm or xdg_wm_base\n");
		return 1;
	}
	if (P.tabman && P.seat) {
		struct zwp_tablet_seat_v2 *ts = zwp_tablet_manager_v2_get_tablet_seat(P.tabman, P.seat);
		zwp_tablet_seat_v2_add_listener(ts, &tseat_listener, NULL);
	}
	if (P.tim && P.seat) {
		P.ti = zwp_text_input_manager_v3_get_text_input(P.tim, P.seat);
		zwp_text_input_v3_add_listener(P.ti, &ti_listener, NULL);
	}
	wl_display_roundtrip(P.dpy);
	P.surf = wl_compositor_create_surface(P.comp);
	if (P.fsman && P.vpr) {
		P.vp = wp_viewporter_get_viewport(P.vpr, P.surf);
		wp_fractional_scale_v1_add_listener(wp_fractional_scale_manager_v1_get_fractional_scale(P.fsman, P.surf),
						    &fs_listener, NULL);
	}
	P.pen = ghw_pen_new(P.dpy, P.surf, &pen_listener, NULL);
	if (P.inkman) {
		/* the panel previews a stroke in the fields with the pen the planner draws with, so
		 * the line doesn't change when the frame replaces the preview */
		P.inks = glassine_ink_manager_v1_get_ink_surface(P.inkman, P.surf);
		glassine_ink_surface_v1_set_brush(P.inks, GLASSINE_INK_SURFACE_V1_TOOL_TIP, GLASSINE_INK_SURFACE_V1_KIND_PEN,
						  wl_fixed_from_double(PL_INK_WMIN), wl_fixed_from_double(PL_INK_WMAX),
						  wl_fixed_from_double(PL_INK_EXP));
		glassine_ink_surface_v1_set_brush(P.inks, GLASSINE_INK_SURFACE_V1_TOOL_ERASER, GLASSINE_INK_SURFACE_V1_KIND_NONE,
						  0, 0, wl_fixed_from_int(1));
	}
	/* FR-001: without writing regions read by the service, the planner doesn't start */
	P.refused = !P.pen || !(ghw_pen_capabilities(P.pen) & GHW_CAP_REGIONS);
	if (P.refused)
		fprintf(stderr, "glassine-planner: this system has no writing regions (the handwriting service): not starting\n");
	P.xs = xdg_wm_base_get_xdg_surface(P.wm, P.surf);
	xdg_surface_add_listener(P.xs, &xs_listener, NULL);
	P.top = xdg_surface_get_toplevel(P.xs);
	xdg_toplevel_add_listener(P.top, &top_listener, NULL);
	xdg_toplevel_set_app_id(P.top, "glassine-planner");
	xdg_toplevel_set_title(P.top, _("Planner"));
	P.W = WIN_FALLBACK_W, P.H = WIN_FALLBACK_H; /* until the first configure: its size, else the output's */
	P.tool_p = 0.5;
	wl_surface_commit(P.surf);
	watch_voice();

	while (P.running && !stop) {
		/* the page settles: the title being written is written (FR-018); its layout rewraps it */
		if (P.v.wr && !P.pen_down && now_ms() - P.pen_up_ms >= PAUSE_MS) {
			writing_end("the page settles");
			P.dirty = true;
		}
		if (P.configured && settle_due(&P.st, P.pen_down, now_ms(), P.pen_up_ms, PAUSE_MS)) {
			PL_TR("relayout after the pen's pause");
			if (!P.refused)
				layout();
			P.dirty = true;
		} else if (P.st.asked && P.configured && !P.refused && (P.drag || P.v.ov != OV_NONE || P.pen_up_ms == 0)) {
			P.st.asked = false;
			layout();
		}
		if (P.tm_left_ms && !P.v.tm && !P.v.search && now_ms() - P.tm_left_ms > KBD_GONE_MS) {
			/* text mode was left and the keyboard stays: the page fits what is left */
			P.tm_left_ms = 0;
			P.lay_h = 0, P.v.vis_h = 0, P.v.scroll = 0;
			relayout_later();
		}
		if (P.find && !P.st.asked) {
			/* a search result whose view has no place for it: the hidden list (FR-050) */
			uint32_t id = P.find;
			P.find = 0;
			struct entry *fe = store_get(&P.s, id);
			if (fe && !view_field_of(&P.v, id) && fe->kind != E_MARK) {
				struct hidden_group g[16];
				int ng = view_hidden(&P.s, P.v.t, P.v.per, g, 16);
				for (int i = 0; i < ng; i++)
					if (g[i].kind == fe->kind && !strcmp(g[i].slot, fe->slot)) {
						P.v.ov = OV_HIDDEN;
						P.v.hidden_kind = i;
						relayout_later();
					}
			}
		}
		hold_due();
		if (P.quiet_ms && !P.pen_down && now_ms() >= P.quiet_ms) { /* the cluster black again */
			P.quiet_ms = 0;
			P.v.focus = 0;
			P.dirty = true;
		}
		if (P.v.journal && (P.v.jr_ctl || P.v.jr_list || P.v.ov == OV_ENTRY)) {
			if (!P.jr_hide_ms)
				P.jr_hide_ms = now_ms() + JR_CTL_MS;
			else if (!P.pen_down && now_ms() >= P.jr_hide_ms) { /* idle: the controls and the card go */
				P.jr_hide_ms = 0;
				if (view_journal_pen(&P.v))
					relayout_later();
			}
		} else
			P.jr_hide_ms = 0;
		if (P.ask) {
			/* the index (FR-047): batches at the set interval, resubmissions when the service asks, only
			 * when the person isn't writing; and the reply note's end: its time, or the system's sleep (FR-043e) */
			struct ask_env env;
			ask_env_now(&env);
			ask_tick(P.ask, &P.s, &env);
			struct timespec bt, mt;
			clock_gettime(CLOCK_BOOTTIME, &bt);
			clock_gettime(CLOCK_MONOTONIC, &mt);
			long long b1 = bt.tv_sec * 1000LL + bt.tv_nsec / 1000000, m1 = mt.tv_sec * 1000LL + mt.tv_nsec / 1000000;
			bool slept = P.boot0 && ask_slept(P.mono0, P.boot0, m1, b1);
			P.boot0 = b1, P.mono0 = m1;
			if (P.v.ov == OV_ASK && (slept || (P.ask_end_ms && now_ms() >= P.ask_end_ms)))
				ask_gone();
		}
		bool pim_now = P.pim && !P.pen_down && !P.v.wr; /* never while the pen writes */
		if (pim_now)
			pim_take();
		if (P.save_due && !P.pen_down && now_ms() >= P.save_due)
			save(); /* the journal into planner.ics (or the person's store), idle */
		if (P.dirty || P.part.w > 0)
			draw();
		wl_display_flush(P.dpy);
		struct pollfd fds[4] = { { wl_display_get_fd(P.dpy), POLLIN, 0 }, { P.ino, POLLIN, 0 }, { pim_now ? pim_fd(P.pim) : -1, POLLIN, 0 },
					 { P.ask ? ask_fd(P.ask) : -1, POLLIN, 0 } };
		int timeout = -1;
		if (P.st.asked || P.v.wr) {
			long long left = PAUSE_MS - (now_ms() - P.pen_up_ms);
			timeout = left > 0 ? (int)left + 5 : 50;
		}
		if (P.save_due) {
			long long left = P.save_due - now_ms();
			int t2 = left > 0 ? (int)left + 5 : 5;
			timeout = timeout < 0 || t2 < timeout ? t2 : timeout;
		}
		if (P.tm_left_ms) {
			long long left = KBD_GONE_MS - (now_ms() - P.tm_left_ms);
			int t2 = left > 0 ? (int)left + 5 : 5;
			timeout = timeout < 0 || t2 < timeout ? t2 : timeout;
		}
		long long hl = hold_left(&P.hold, now_ms());
		if (hl >= 0)
			timeout = timeout < 0 || hl + 1 < timeout ? (int)hl + 1 : timeout;
		if (P.jr_hide_ms) {
			long long left = P.jr_hide_ms - now_ms();
			int t2 = left > 0 ? (int)left + 5 : 5;
			timeout = timeout < 0 || t2 < timeout ? t2 : timeout;
		}
		if (P.v.ov == OV_ASK && P.ask_end_ms) {
			long long left = P.ask_end_ms - now_ms();
			int t2 = left > 0 ? (int)(left < 30000 ? left + 5 : 30000) : 5; /* and a look for the system's sleep */
			timeout = timeout < 0 || t2 < timeout ? t2 : timeout;
		}
		if (P.quiet_ms) {
			long long left = P.quiet_ms - now_ms();
			int t2 = left > 0 ? (int)left + 5 : 5;
			timeout = timeout < 0 || t2 < timeout ? t2 : timeout;
		}
		if (wl_display_prepare_read(P.dpy) < 0) {
			wl_display_dispatch_pending(P.dpy);
			continue;
		}
		int r = poll(fds, 4, timeout);
		if (r > 0 && (fds[0].revents & POLLIN)) {
			if (wl_display_read_events(P.dpy) < 0)
				break;
		} else
			wl_display_cancel_read(P.dpy);
		if (wl_display_dispatch_pending(P.dpy) < 0)
			break;
		if (r > 0 && P.ask && (fds[3].revents & POLLIN))
			ask_take();
		if (r > 0 && P.ino >= 0 && (fds[1].revents & POLLIN)) {
			char buf[4096];
			while (read(P.ino, buf, sizeof buf) > 0)
				;
			reload_voice();
			place_take();
			if (store_tz_check(&P.s)) /* another zone: zoned events at their new local times */
				relayout_later();
		}
	}
	say_why();
	/* every change was kept when it was made (FR-024); what is only journalled goes into
	 * planner.ics now (a save merges another instance's entries, never writes over them) */
	if (P.save_due)
		save();
	/* what is being sent: a moment to reach the store (what doesn't is in the outbox) */
	for (int i = 0; P.pim && i < 300 && !pim_idle(P.pim); i++) {
		usleep(10000);
		pim_dispatch(P.pim);
	}
	pim_close(P.pim);
	ask_close(P.ask);
	for (struct region *x = P.regions; x;) {
		struct region *n = x->next;
		ghw_region_destroy(x->r);
		free(x);
		x = n;
	}
	if (P.pen)
		ghw_pen_destroy(P.pen);
	wl_display_disconnect(P.dpy);
	store_free(&P.s);
	return 0;
}
