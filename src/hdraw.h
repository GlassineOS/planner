/* SPDX-License-Identifier: GPL-2.0-or-later
 * The planner's widgets on Home, drawn (spec 004; boards home2.widget.*): the four widgets into a rectangle in
 * a voice, with the planner's own drawing of an entry's title (view.h), and the areas that answer a tap.
 * No Home here: hmod.c is Home's side. */
#ifndef PL_HDRAW_H
#define PL_HDRAW_H
#include "hdata.h"
#include "look.h"
#include "place.h"

enum hw_kind { HW_TODAY, HW_WEEK, HW_TODO, HW_MONTH, HW_KINDS };

struct hw_rect {
	double x, y, w, h;
};
/* an area that answers a tap, and where it opens the planner */
struct hw_area {
	struct hw_rect r;
	double radius;
	struct place place;
};
struct hw_areas {
	struct hw_area *a;
	int n, cap;
};
void hw_areas_clear(struct hw_areas *a);
void hw_areas_free(struct hw_areas *a);
/* the place of the area that holds x, y (PLACE_NONE: none) */
struct place hw_areas_at(const struct hw_areas *a, double x, double y);

struct hw_card {
	enum hw_kind kind;
	struct hd_snap *snap;      /* read with hd_read; its words from outside laid out here */
	int today;                  /* the day it is (day_today()) */
	enum pkind period;          /* HW_TODO: the list's period (P_DAY, P_WEEK, P_MONTH) */
	const struct look *L;
	UiGc *g;
	struct hw_rect head, body;
	bool edit;                  /* Arrange: dimmed, no area */
	struct hw_areas *areas;     /* the areas of what was drawn (NULL: not wanted) */
};
void hw_draw(const struct hw_card *c);
/* the card's tag (FR-004): "Thu 11 March", "week 10", "this week", "March" */
void hw_tag(enum hw_kind k, int today, enum pkind period, char *out, size_t n);
/* the height of the body that shows everything at that width (the heights of FR-005): the preferred height */
double hw_preferred(const struct hw_card *c, double body_w);
/* the least a card of kind k needs at design size 1, header and padding of Home's card not counted */
double hw_least(enum hw_kind k);

/* the rows' heights (an event's, a to-do's: 34 and 48 as the boards, grown with the text size) */
double hw_row_h(const struct look *L, int kind);

#endif
