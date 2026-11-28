/* SPDX-License-Identifier: GPL-2.0-or-later
 * The view's fields as the handwriting service's writing regions: one region per field,
 * kept across layouts (its ink stays) and told where the field now lies. After every layout
 * each live region's rectangle, clip, layer, guides, reading and display equal the field's (a moved
 * or stretched event, a template or view switch, the keyboard, the page's move). No Wayland
 * here: wl.c passes the handwriting calls, the tests pass recorders. */
#ifndef PL_REGIONS_H
#define PL_REGIONS_H
#include <stdbool.h>
#include "view.h"

struct ghw_region;

struct region {
	struct ghw_region *r;
	char name[PL_UID + 40];
	uint32_t entry;       /* 0 until its first stroke makes one (an empty row) */
	struct vfield f;      /* the field it was made for (its kind, what to make) */
	struct fmake mk;      /* what a stroke makes when it has no entry (an empty row, or its
	                       * entry struck out and deleted before the page settles) */
	bool live;            /* still a field of the view */
	double x, y, w, h;    /* the rectangle as last set */
	int cx, cy, cw, ch;   /* the clip as last set (cw 0: none) */
	int layer, reading;   /* as last set (-1: not yet) */
	int display;          /* as last set: 1 its words shown set in Autograph (-1: not yet) */
	double guide, first;  /* as last set (guide -1: not yet) */
	uint32_t hb;          /* the marker of the last restore that may still be on its way (0: none) */
	struct region *next;
};

struct region_ops {
	/* a new region for rg (named rg->name; rg->f, rg->entry, rg->mk set): it sets what only
	 * a new region needs (context, neaten, the entry's ink back); NULL when it can't */
	struct ghw_region *(*make)(void *ud, struct region *rg);
	void (*destroy)(struct ghw_region *r);
	void (*rect)(struct ghw_region *r, double x, double y, double w, double h);
	void (*clip)(struct ghw_region *r, int x, int y, int w, int h);
	void (*layer)(struct ghw_region *r, int layer);
	void (*guides)(struct ghw_region *r, double spacing, double first);
	void (*reading)(struct ghw_region *r, int on);
	/* the words shown as ink (0) or set in Autograph (1): the field's Set in Autograph */
	void (*display)(struct ghw_region *r, int set);
	void *ud;
};

struct region_env {
	const struct view *v;
	struct store *s;
	double H;                                /* the surface's height */
	bool pen_down;                           /* a stroke is being written */
	bool (*covered)(const struct vfield *f); /* under an overlay: takes no strokes */
};

/* the display a region's field asks for: 1 when its words are shown set in Autograph (its
 * own Set in Autograph, else the settings'; FR-011), 0 for ink and fields that are no entry */
int regions_display(const struct store *s, const struct region *rg);

/* the regions after a layout of e->v (its fields): made, moved, set, or gone */
void regions_sync(struct region **list, const struct region_env *e, const struct region_ops *ops);

/* Handing a region's stored ink back (restore) replaces what the handwriting service holds
 * for it. A stroke the compositor gave the region before the restore reached it, still on its
 * way to the planner, is then gone in the service while the planner keeps it: its letter is
 * missing from the reading. So each restore is followed by a round trip, its marker; a stroke
 * that comes for the region before that marker has come back is handed back again, with the
 * rest of the region's ink. One that comes after it reached the service after the restore. */
struct handback {
	uint32_t sent; /* the last restore's marker */
	uint32_t back; /* the last marker that came back (they come back in order) */
};
/* a restore of rg was sent: its marker, to send a round trip with */
uint32_t handback_sent(struct handback *h, struct region *rg);
/* marker m came back: every restore sent before it reached the compositor */
void handback_back(struct handback *h, uint32_t m);
/* a stroke for rg came and was kept: true when a restore of rg may have reached the service
 * after the stroke did (hand the region's ink back again) */
bool handback_again(const struct handback *h, const struct region *rg);

#endif
