// SPDX-License-Identifier: GPL-2.0-or-later
/* What a tap repaints (view_damage): a popover or card opened or closed, a to-do ticked. For each cause, the
 * page painted whole from the state before, then only the part view_damage names painted from the state after
 * (as wl.c does), must equal the whole page painted from the state after, pixel by pixel: inside the part and
 * outside it. A cause the damage does not cover would leave old pixels on the e-ink panel. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/frame.h"
#include "../src/view.h"
#include "sample.h"
#include "synth.h"
#include "t.h"

#define SC 2

static struct view V;
static struct store S;
static struct look L;
static bool synth;

static void paint(void *ud, cairo_t *cr)
{
	cairo_scale(cr, SC, SC);
	view_paint(&V, &S, &L, cr);
}

static void lay(void)
{
	view_layout_at(&V, &S, &L, SC);
}

/* wl.c's repaint() and draw(): each rectangle widened by 4 px, the union, in device pixels */
static struct frect device_clip(const struct vrect *r, int n)
{
	struct frect u = { 0 };
	for (int i = 0; i < n; i++)
		u = frect_union(u, (struct frect){ (int)floor(r[i].x) - 4, (int)floor(r[i].y) - 4, (int)ceil(r[i].w) + 8, (int)ceil(r[i].h) + 8 });
	struct frect c = { (int)floor(u.x * SC), (int)floor(u.y * SC), 0, 0 };
	c.w = (int)ceil((u.x + u.w) * SC) - c.x, c.h = (int)ceil((u.y + u.h) * SC) - c.y;
	return c;
}

struct res {
	int n;       /* the rectangles (0: the whole page) */
	long inside; /* pixels differing from a whole paint, inside the clip */
	long outside;
	double part; /* the clip's share of the page */
};

/* mutate the state from what is painted now to the cause's; tick: the entry ticked.
 * outside: pixels outside the damage where the page before and after differ (the damage missed a change);
 * inside: pixels where the frame after the clipped repaint differs from the same clipped repaint over the
 * page after (a clipped repaint is not byte-identical to a whole paint at glyph edges, in main too: that
 * noise is the same in both and cancels; what is left is what the repaint did not reach). */
static struct res cause(void (*mutate)(void), uint32_t tick)
{
	struct res res = { 0 };
	int bw = (int)V.W * SC, bh = (int)V.H * SC;
	struct frame fr = { 0 }, ref = { 0 }, base = { 0 };
	struct frect runs[128], box;
	lay();
	frame_update(&fr, bw, bh, NULL, paint, NULL, runs, 128, &box);
	frame_update(&fr, bw, bh, NULL, paint, NULL, runs, 128, &box);
	struct vshot sh;
	view_snap(&V, &sh);
	mutate();
	lay();
	struct vrect r[3];
	res.n = view_damage(&sh, &V, tick, r, 3);
	frame_update(&ref, bw, bh, NULL, paint, NULL, runs, 128, &box);
	frame_update(&ref, bw, bh, NULL, paint, NULL, runs, 128, &box);
	if (res.n > 0) {
		struct frect c = device_clip(r, res.n);
		res.part = (double)c.w * c.h / ((double)bw * bh);
		/* outside the damage: before == after, whole paints */
		for (int y = 0; y < bh; y++)
			for (int x = 0; x < bw; x++)
				if ((x < c.x || x >= c.x + c.w || y < c.y || y >= c.y + c.h) && fr.cur[(size_t)y * bw + x] != ref.cur[(size_t)y * bw + x]) {
					if (getenv("DAMAGE_VERBOSE") && !res.outside)
						fprintf(stderr, "    first missed pixel %d,%d (logical %.1f,%.1f); clip %d,%d %dx%d\n", x, y, x / (double)SC, y / (double)SC, c.x, c.y, c.w, c.h);
					res.outside++;
				}
		/* inside: the clipped repaint over the old page == over the new page */
		frame_update(&fr, bw, bh, &c, paint, NULL, runs, 128, &box);
		frame_update(&base, bw, bh, NULL, paint, NULL, runs, 128, &box);
		frame_update(&base, bw, bh, &c, paint, NULL, runs, 128, &box);
		for (long i = 0; i < (long)bw * bh; i++)
			res.inside += fr.cur[i] != base.cur[i];
	}
	frame_free(&fr);
	frame_free(&ref);
	frame_free(&base);
	return res;
}

static void to_info(void) { V.ov = OV_INFO; }
static void to_none(void) { V.ov = OV_NONE; }
static void to_menu(void) { V.ov = OV_MENU; }
/* the field card (spec 001 FR-012): a finger tap on the first field the page has under it */
static bool fc_opened;
static void to_fcard(void)
{
	fc_opened = false;
	for (int i = 0; i < V.nf; i++) {
		const struct vfield *f = &V.f[i];
		double x = f->x + fmin(f->w / 2, 40), y = f->y + fmin(f->h / 2, 14);
		if (f->k != F_FREE && y > view_bar_h() + 8 && y < V.H - 140 && view_field_at(&V, x, y) == f && view_field_tap(&V, x, y)) {
			fc_opened = true;
			return;
		}
	}
}
static void from_fcard(void) { V.fc_on = false; }
static uint32_t card_id;
static void to_card(void) { V.ov = OV_CARD, V.title = card_id; }
static uint32_t tick_id;
static void tick(void)
{
	struct entry *e = store_get(&S, tick_id);
	if (e)
		e->done = !e->done;
}

static void expect(const char *what, struct res r, bool handled)
{
	if (getenv("DAMAGE_VERBOSE"))
		fprintf(stderr, "  %-38s rects %d, part %3.0f%% of the page, differing %ld in, %ld out\n", what, r.n, 100 * r.part, r.inside, r.outside);
	if (handled && r.n == 0)
		fprintf(stderr, "damage: %s: not handled (the whole page)\n", what);
	if (r.outside || r.inside)
		fprintf(stderr, "damage: %s: %ld pixels differ inside the clip, %ld outside it\n", what, r.inside, r.outside);
	CHECK(!handled || r.n > 0);
	CHECK_INT(r.inside, 0);
	CHECK_INT(r.outside, 0);
}

static void run_view(const char *voice, enum pkind kind)
{
	char w[96];
	const char *kn = kind == P_DAY ? "day" : kind == P_WEEK ? "week" : "month";
	look_init(&L, voice);
	V = (struct view){ .per = period_of(kind, day_today()), .today = day_today(), .W = 702, .H = 884, .hidden_kind = -1 };
	lay();
	snprintf(w, sizeof w, "%s %s: info opens", voice, kn);
	expect(w, cause(to_info, 0), true);
	V.ov = OV_INFO;
	snprintf(w, sizeof w, "%s %s: info closes", voice, kn);
	expect(w, cause(to_none, 0), true);
	V.ov = OV_NONE;
	snprintf(w, sizeof w, "%s %s: menu opens", voice, kn);
	expect(w, cause(to_menu, 0), true);
	V.ov = OV_MENU;
	snprintf(w, sizeof w, "%s %s: menu to info", voice, kn);
	expect(w, cause(to_info, 0), true);
	V.ov = OV_NONE;
	lay();
	snprintf(w, sizeof w, "%s %s: field card opens", voice, kn);
	struct res fr = cause(to_fcard, 0);
	CHECK(fc_opened || kind != P_DAY); /* the day's fields always lie where a tap reaches */
	expect(w, fr, fc_opened);
	to_fcard();
	snprintf(w, sizeof w, "%s %s: field card closes", voice, kn);
	expect(w, cause(from_fcard, 0), fc_opened);
	V.fc_on = false;
	lay();
	/* a card under an event's title (a day's agenda has them) */
	card_id = V.nev ? V.ev[0].id : 0;
	if (card_id) {
		snprintf(w, sizeof w, "%s %s: card opens", voice, kn);
		expect(w, cause(to_card, 0), false);
		V.ov = OV_CARD, V.title = card_id;
		snprintf(w, sizeof w, "%s %s: card closes", voice, kn);
		expect(w, cause(to_none, 0), false);
		V.ov = OV_NONE;
	}
	lay();
	/* each to-do ticked, and ticked back */
	int nt = 0;
	for (int i = 0; i < V.nh && nt < 6; i++)
		if (V.hit[i].a == A_TICK && !V.hit[i].fixed) {
			tick_id = V.hit[i].id;
			snprintf(w, sizeof w, "%s %s: tick %d", voice, kn, nt);
			struct res r = cause(tick, tick_id);
			expect(w, r, false);
			if (r.n)
				CHECK(r.part < 0.5);
			nt++;
			snprintf(w, sizeof w, "%s %s: tick %d back", voice, kn, nt - 1);
			expect(w, cause(tick, tick_id), false);
			lay();
		}
	if (kind == P_DAY && !synth)
		CHECK(nt > 0);
}

static double ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* the cost of a tap that opens a popover: the page painted whole, against the part view_damage names */
static void bench(void)
{
	look_init(&L, "editorial");
	V = (struct view){ .per = period_of(P_DAY, day_today()), .today = day_today(), .W = 702, .H = 884, .hidden_kind = -1 };
	lay();
	int bw = (int)V.W * SC, bh = (int)V.H * SC;
	struct frame fr = { 0 };
	struct frect runs[128], box;
	frame_update(&fr, bw, bh, NULL, paint, NULL, runs, 128, &box);
	struct vshot sh;
	view_snap(&V, &sh);
	V.ov = OV_INFO;
	lay();
	struct vrect r[3];
	int n = view_damage(&sh, &V, 0, r, 3);
	struct frect c = device_clip(r, n);
	double whole = 0, part = 0;
	for (int i = 0; i < 20; i++) {
		double t = ms();
		frame_update(&fr, bw, bh, NULL, paint, NULL, runs, 128, &box);
		whole += ms() - t;
		t = ms();
		frame_update(&fr, bw, bh, &c, paint, NULL, runs, 128, &box);
		part += ms() - t;
	}
	printf("damage bench: popover tap, paint+diff whole page %.1f ms, damaged part (%.0f%% of the page) %.1f ms\n", whole / 20, 100.0 * c.w * c.h / ((double)bw * bh), part / 20);
	frame_free(&fr);
}

int main(void)
{
	setenv("GLASSINE_PLANNER_TODAY", SAMPLE_TODAY, 1);
	setenv("GLASSINE_PLANNER_TZ", "UTC0", 1);
	setenv("GLASSINE_PLANNER_NOW", "860", 1);
	pl_caches_off = getenv("DAMAGE_NOCACHE") != NULL;
	view_ink_cache(getenv("DAMAGE_INKCACHE") != NULL); /* (a cached ink mask and a fresh one differ by a sub-pixel) */
	static const char *VOICES[] = { "white", "editorial", "stationery", "scrapbook" };
	for (int s = 0; s < 2; s++) {
		store_init(&S, NULL);
		synth = s;
		if (s)
			synth_fill(&S, 600, 7);
		else
			sample_fill(&S);
		for (int v = 0; v < 4; v++)
			for (enum pkind k = P_DAY; k <= P_MONTH; k++)
				run_view(VOICES[v], k);
		store_free(&S);
	}
	bench();
	return t_done("damage");
}
