/* SPDX-License-Identifier: GPL-2.0-or-later
 * The template editor (spec 001 FR-044, FR-045, FR-049; boards templates.editor, templates.new,
 * templates.used in GlassineOS/ui designs/planner). It works on a copy of the template and
 * only arranges: nothing here takes a store to write, so no editor action can create, change
 * or delete an entry (FR-026). Save hands the copy to the person's templates (tfile.h); Cancel
 * drops it. Every action is a plain function of the editor's state, so the tests drive it
 * without a screen. Nothing here draws or talks to Wayland.
 *
 * The arranging itself (selection, moving, weights, drops, the drag by hand, the fit check, the
 * transaction) is GlassineOS/ui's (glassine-ui-flex.h, spec 004), the same code Home uses: the
 * editor's `a` is its state. What is the planner's: the widgets' settings (hours, period,
 * slots), the name, the notice after a removal, the dialogs and sheets, the saving. */
#ifndef PL_EDITOR_H
#define PL_EDITOR_H
#include <glassine-ui-flex.h>

#include "store.h"
#include "tfile.h"

/* the operations the library does itself or draws a control for have its numbers; the
 * planner's own follow */
enum ed_op {
	ED_SELECT = UI_FLEX_SELECT, /* arg: the widget's index in the laid-out grid (the view passes the node) */
	ED_BEFORE = UI_FLEX_BEFORE, /* the selected widget before the one ahead of it */
	ED_AFTER = UI_FLEX_AFTER,
	ED_LESS = UI_FLEX_LESS,     /* weight */
	ED_MORE = UI_FLEX_MORE,
	ED_SETTINGS = UI_FLEX_SETTINGS, /* the selected widget's settings sheet */
	ED_REMOVE = UI_FLEX_REMOVE,
	ED_ADD = UI_FLEX_ADD,       /* the list of widgets */
	ED_TURN = UI_FLEX_TURN,     /* preview the other orientation */
	ED_GROW = UI_FLEX_GROW,     /* takes leftover space, on or off */
	ED_LAND = UI_FLEX_LAND,     /* its row or column, when turned: the other kind */
	ED_DROP = UI_FLEX_DROP,     /* arg: side (0 left, 1 right, 2 above, 3 below); the target set by a.target */
	ED_KEEP = UI_FLEX_CLOSE,    /* the dialog's "Keep editing", a sheet's Close */
	ED_ADD_W = UI_FLEX_APP,     /* arg: enum wkind */
	ED_NAME,     /* the name becomes a field written with the pen */
	ED_SAVE,
	ED_CANCEL,
	ED_DISCARD,  /* the dialog's "Discard changes" */
	ED_COPY_FIRST, /* the in-use dialog: edit a copy instead */
	ED_EDIT_ALL, /* the in-use dialog: edit it for every period */
	ED_FROM,     /* arg ±1: an agenda's first hour */
	ED_TO,       /* arg ±1: its last hour */
	ED_PERIOD,   /* the next period: day, week, month */
	ED_SLOTS,    /* a notes widget's slots: those in use, and a new one written with the pen */
	ED_SLOT_PICK, /* arg: the index in editor_slots */
	ED_RESTORE,  /* an edited shipped template: ask to go back to the shipped one */
	ED_RESTORE_YES,
};

enum ed_overlay { EO_NONE, EO_ADD, EO_WSET, EO_DISCARD, EO_USED, EO_SLOT, EO_RESTORE };

struct editor {
	struct tmpl *t;      /* the working copy */
	UiFlexArrange a;     /* the arranging: selection (a.sel, a.target), a.dirty, a.turned, the drop marker, the fit */
	bool fresh;          /* a new template or a copy: no period uses it yet */
	bool from_picker;    /* Save and Cancel go back to the picker, else to the view */
	bool naming;
	enum ed_overlay ov;
	struct field name;   /* the name as written (its reading names the template) */
	struct field slot;   /* a new slot's name as written (EO_SLOT) */
	char notice[200];    /* after Remove: what stays stored (the last action's only) */
	int uses;            /* periods holding entries that use the template (-1: not counted yet) */
	bool is_default;
	const struct store *data; /* read only: the slot names entries use (ED_SLOT) */
};

/* the selected widget and the target of a select or a drop, as the planner's nodes */
#define ED_SEL(e) ((struct tnode *)(e)->a.sel)
#define ED_TARGET(e) ((struct tnode *)(e)->a.target)

enum ed_result { ER_NONE, ER_CHANGED, ER_CLOSED, ER_SAVED };

/* open: on a template (its edit), a new empty one of kind k, or a copy of one */
void editor_open_edit(struct editor *e, const struct tmpl *t);
void editor_open_new(struct editor *e, enum pkind k);
void editor_open_copy(struct editor *e, const struct tmpl *t);
void editor_close(struct editor *e);

/* one action; dir is where Save writes (NULL: in memory) */
enum ed_result editor_act(struct editor *e, enum ed_op op, int arg, const char *dir);
/* a reading of the written name; empty keeps the name it has */
void editor_name_value(struct editor *e, const char *text);

/* ink written into the name (which 0) or a new slot's name (1), and its reading */
void editor_ink(struct editor *e, int which, uint32_t k, const struct pl_point *p, int n);
void editor_ink_value(struct editor *e, int which, const char *text, const uint32_t *gone, int ngone, const void *state,
		      size_t len);
/* a finger dragging the selected widget, at x, y (grid coordinates): the widget it would land
 * beside and the side (0 left, 1 right, 2 above, 3 below), or -1 */
int editor_drop_at(const struct grid *g, const struct tnode *sel, double x, double y, const struct tnode **target);
/* the library's grid of the planner's (the same placements) */
void editor_flex_grid(const struct grid *g, UiFlexGrid *out);
/* a widget's edge dragged by dx, dy: weight steps (60 px each) */
#define editor_edge_steps ui_flex_edge_steps
/* the drag by hand on the laid-out grid (ui_flex_press, _motion, _release); the grid is at
 * ox, oy on the screen. A release that applies a drag has done an action: the notice goes. */
int editor_press(struct editor *e, const struct grid *g, double x, double y, double ox, double oy);
int editor_motion(struct editor *e, const struct grid *g, double x, double y, double ox, double oy);
int editor_release(struct editor *e, const struct grid *g, double x, double y, double ox, double oy);
/* the fit check (FR-044) in both orientations of a page w x h as it is shown */
void editor_fit(struct editor *e, need_fn need, void *ud, double w, double h, double tw, double th, int land);
/* periods holding entries that use template id; *def: it is its kind's default */
int editor_uses(const struct store *s, const struct tmpl *t, bool *def);
/* periods of kind k holding notes in slot */
int editor_slot_days(const struct store *s, const char *slot, int k);
/* the window when the screen is turned: the system's status bar stays on top, so the window
 * gains its height across and loses it down (702 x 896 upright is 936 x 662 turned) */
#define SYS_BAR 40
void editor_turned_size(double W, double H, double *tw, double *th);
/* an edited shipped template (its person's version is what is shown) */
bool editor_edited_shipped(const struct editor *e);

/* the tree: the parent of n and n's index in it */
struct tnode *editor_parent(struct tnode *root, const struct tnode *n, int *idx);
int editor_widgets(const struct tnode *n);
/* the slot names to choose from: the shipped templates', the person's, and those of entries */
int editor_slots(const struct store *s, const char **out, int max);

#endif
