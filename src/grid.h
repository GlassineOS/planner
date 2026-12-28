/* SPDX-License-Identifier: GPL-2.0-or-later
 * Templates and the fluid grid (spec 001 FR-030 to FR-048). A template is a tree of rows and
 * columns whose leaves are widgets; a node may change kind with the orientation. Widgets
 * declare their width (minimum, preferred) and their height (minimum, and what their content
 * needs). The layout itself, the sharing of space along each axis in three steps, is
 * GlassineOS/ui's (glassine-ui-flex.h, the same as Home's); this file gives it the planner's
 * tree and the widgets' sizes. Nothing here draws or talks to Wayland. */
#ifndef PL_GRID_H
#define PL_GRID_H
#include <stdbool.h>
#include "store.h"

enum wkind { W_AGENDA, W_CAGENDA, W_TODO, W_NOTES, W_HABITS, W_MINIMONTH, W_WEEKOV, W_PRIO, W_NWIDGETS };
/* the values of glassine-ui-flex.h UI_FLEX_ROW, _COL, _ITEM (grid.c checks) */
enum nkind { N_ROW, N_COL, N_WIDGET };

#define TN_KIDS 8
struct tnode {
	enum nkind k;
	enum nkind land;     /* its kind when the screen is turned (N_WIDGET: the same) */
	double w;            /* weight, 1 when 0 */
	bool grow;
	enum wkind wg;
	int period;          /* -1: the view's own; else enum pkind */
	const char *slot;    /* notes */
	const char *title;
	int from, to;        /* agenda hours */
	int day;             /* compact agenda: the day of the week, 0 = the first */
	bool large;          /* mini month as the month grid */
	struct tnode *c[TN_KIDS];
	int nc;
};

struct tmpl {
	const char *id;
	enum pkind kind;
	const char *name, *note;
	struct tnode *root;
};

extern const struct tmpl *const pl_templates[];
extern const int pl_ntemplates;
const struct tmpl *tmpl_find(const char *id);
const struct tmpl *tmpl_default(enum pkind k);

/* a template's name and note, a widget's title and a slot's name as they are shown (i18n.h):
 * the planner's own words in the device's language, the person's as written */
const char *tmpl_label(const struct tmpl *t, char *o, size_t n);
const char *tmpl_note_label(const struct tmpl *t, char *o, size_t n);
const char *widget_title(const char *s);
const char *slot_word(const char *slot);

/* what a widget's content needs, given by the caller (counts of rows, an all-day line) */
struct need {
	int n;       /* rows of content */
	bool allday; /* the agenda has an all-day line */
};
typedef struct need (*need_fn)(const struct tnode *n, void *ud);

/* the sizes' context for the library's layout */
struct grid_ctx {
	need_fn fn;
	void *ud;
};

struct placed {
	const struct tnode *n;
	double x, y, w, h;
	double min_w, need_w, min_h, need_h; /* what the widget declared for this layout (the library's gap drag lays out again with them) */
};

#define GRID_MAX 32
struct grid {
	struct placed p[GRID_MAX];
	int n;
	bool short_;   /* the minimums don't fit */
	double deficit;
	double w, h;   /* the area it was laid out in, and its orientation (the library's grid carries them) */
	bool land;
};

void grid_solve(const struct tmpl *t, double w, double h, bool land, need_fn need, void *ud, struct grid *out);

/* the planner's tree for the layout and the arranging of glassine-ui-flex.h: the tree object is
 * a struct tmpl, a node a struct tnode */
struct UiFlexOps;
extern const struct UiFlexOps tmpl_flex_ops;

/* widget metrics shared with the drawing */
#define PL_ROW 34
#define PL_HEAD 34
#define PL_MORE 24
#define PL_PAD 10
#define PL_GAP 10

#endif
