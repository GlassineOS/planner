// SPDX-License-Identifier: GPL-2.0-or-later
/* The planner's look (look.h). */
#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "look.h"

#define RGB(x) (0xff000000u | (x))

static UiFont font(const char *fam, int w, int it, float px, int sc, float ls, int tcase)
{
	return (UiFont){ fam, w, it, px, sc, ls, tcase };
}

static bool pencil; /* boxes and rules drawn by hand, GlassineOS/ui's (Scrapbook) */

static int voice_of(const char *n)
{
	return !n                        ? V_WHITE :
	       !strcmp(n, "editorial")   ? V_EDITORIAL :
	       !strcmp(n, "stationery")  ? V_STATIONERY :
	       !strcmp(n, "scrapbook")   ? V_SCRAPBOOK :
					   V_WHITE;
}

void look_init(struct look *L, const char *voice)
{
	memset(L, 0, sizeof *L);
	L->voice = voice_of(voice);
	pencil = L->voice == V_SCRAPBOOK;
	L->caps = L->voice == V_EDITORIAL || L->voice == V_STATIONERY;
	L->uv = ui_voice_find(voice);
	ui_flex_look(L->uv, &L->fx);
	/* the E-ink scheme (web/tokens.css: eink, stationery-eink) */
	L->paper = RGB(0xffffff);
	L->ink = RGB(0x111111);
	L->soft = RGB(0x444444);
	L->rule = RGB(0xbbbbbb);
	L->shade = RGB(0xbbbbbb);
	L->highlight = RGB(0xcccccc);
	L->pen = RGB(0x111111);
	L->gilt = RGB(0xbbbbbb);
	L->bar_bg = L->paper;
	L->bar_fg = L->ink;
	L->mono = "IBM Plex Mono";
	L->small = font(L->mono, 500, 0, 10.5f, 0, 0, UI_CASE_NONE);
	switch (L->voice) {
	case V_WHITE:
		L->text = L->head = "IBM Plex Sans";
		L->label = font(L->mono, 500, 0, 11.5f, 0, 0.08f, UI_CASE_UPPER);
		L->wlabel = font(L->mono, 600, 0, 11, 0, 0.08f, UI_CASE_UPPER);
		L->tag = font(L->mono, 400, 0, 11, 0, 0, UI_CASE_NONE);
		L->h1 = font(L->head, 600, 0, 22, 0, -0.02f, UI_CASE_NONE);
		L->sub = font(L->text, 400, 0, 13, 0, 0, UI_CASE_NONE);
		L->num = font(L->head, 600, 0, 14, 0, 0, UI_CASE_NONE);
		L->more = font(L->mono, 500, 0, 12, 0, 0, UI_CASE_NONE);
		L->ui_r = 12;
		L->card_r = 16;
		L->wg_r = 16;
		L->edge = 1.5;
		L->wg_edge = L->ink;
		L->row_w = 1, L->row_c = L->ink, L->row_dash = 2;
		L->bar_rule = 1.5;
		L->tick_shape = 0;
		break;
	case V_EDITORIAL:
		L->text = L->head = "Source Serif 4";
		L->label = font(L->text, 400, 0, 16, 1, 0.1f, UI_CASE_LOWER);
		L->wlabel = font(L->text, 400, 0, 15, 1, 0.1f, UI_CASE_LOWER);
		L->tag = font(L->text, 400, 1, 13, 0, 0, UI_CASE_NONE);
		L->h1 = font(L->head, 600, 0, 22, 0, -0.01f, UI_CASE_NONE);
		L->sub = font(L->text, 400, 0, 13, 0, 0, UI_CASE_NONE);
		L->num = font(L->head, 400, 1, 17, 0, 0, UI_CASE_NONE);
		L->more = font(L->text, 400, 1, 14, 0, 0, UI_CASE_NONE);
		L->edge = 1;
		L->wg_edge = L->ink;
		L->row_w = 1, L->row_c = L->rule, L->row_dash = 0;
		L->bar_rule = 3;
		L->tick_shape = 1;
		L->ev_bar = 1;
		break;
	case V_SCRAPBOOK:
		L->text = "Nunito";
		L->head = "Shantell Sans";
		L->label = font(L->head, 600, 0, 14.5f, 0, 0.01f, UI_CASE_NONE);
		L->wlabel = font(L->head, 700, 0, 14, 0, 0, UI_CASE_NONE);
		L->tag = font(L->text, 400, 0, 13, 0, 0, UI_CASE_NONE);
		L->h1 = font(L->head, 700, 0, 22, 0, 0, UI_CASE_NONE);
		L->sub = font(L->text, 400, 0, 13, 0, 0, UI_CASE_NONE);
		L->num = font(L->head, 700, 0, 16, 0, 0, UI_CASE_NONE);
		L->more = font(L->head, 500, 0, 13, 0, 0, UI_CASE_NONE);
		L->ui_r = 13;
		L->card_r = 18;
		L->wg_r = 18;
		L->edge = 2;
		L->wg_edge = L->ink;
		L->row_w = 1, L->row_c = L->rule, L->row_dash = 0;
		L->bar_rule = 1.5;
		L->tick_shape = 0;
		/* scrapbook-eink: the bar is kraft card */
		L->bar_bg = RGB(0xdddddd);
		break;
	default:
		L->text = L->head = "EB Garamond";
		L->label = font(L->text, 400, 0, 17, 1, 0.1f, UI_CASE_LOWER);
		L->wlabel = font(L->text, 400, 0, 15, 1, 0.1f, UI_CASE_LOWER);
		L->tag = font(L->text, 400, 1, 13, 0, 0, UI_CASE_NONE);
		L->h1 = font(L->head, 500, 1, 22, 0, 0, UI_CASE_NONE);
		L->sub = font(L->text, 400, 1, 14, 0, 0, UI_CASE_NONE);
		L->num = font(L->head, 400, 1, 17, 0, 0, UI_CASE_NONE);
		L->more = font(L->text, 400, 1, 14, 0, 0, UI_CASE_NONE);
		L->ui_r = 6;
		L->card_r = 3;
		L->wg_r = 3;
		L->edge = 1;
		L->wg_edge = L->soft;
		L->row_w = 1, L->row_c = L->rule, L->row_dash = 0;
		L->bar_rule = 0;
		L->tick_shape = 2;
		/* stationery-eink: the leather bar is ink, its type gilt */
		L->bar_bg = RGB(0x111111);
		L->bar_fg = L->gilt;
		break;
	}
	L->body = font(L->text, 400, 0, 15, 0, 0, UI_CASE_NONE);
}

void look_voice_name(char *out, int len)
{
	snprintf(out, len, "white");
	const char *e = getenv("GLASSINE_PLANNER_VOICE");
	if (e && *e) {
		snprintf(out, len, "%s", e);
		return;
	}
	char p[1200];
	const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
	if (x && *x)
		snprintf(p, sizeof p, "%s/glassine-shell/theme", x);
	else
		snprintf(p, sizeof p, "%s/.config/glassine-shell/theme", h ? h : "");
	FILE *f = fopen(p, "re");
	if (f) {
		char name[32];
		if (fscanf(f, "%31s", name) == 1)
			snprintf(out, len, "%s", name);
		fclose(f);
	}
}

/* ---- drawing ---- */

static void src(cairo_t *cr, ui_col c)
{
	cairo_set_source_rgba(cr, (c >> 16 & 255) / 255.0, (c >> 8 & 255) / 255.0, (c & 255) / 255.0, (c >> 24 & 255) / 255.0);
}

/* At a fractional scale (shell spec 012 FR-021) the planner's own boxes and rules have their
 * edges on whole device pixels and a whole number of them, one or more, as their line width;
 * a whole scale draws the values as given. */
static bool fractional(cairo_t *cr)
{
	double s = ui_dev_scale(cr);
	return fabs(s - round(s)) > 1e-6;
}
static void snap_box(cairo_t *cr, double *x, double *y, double *w, double *h)
{
	double x1 = ui_snap_x(cr, *x + *w), y1 = ui_snap_y(cr, *y + *h);
	*x = ui_snap_x(cr, *x), *y = ui_snap_y(cr, *y);
	*w = x1 - *x, *h = y1 - *y;
}

static void rect(cairo_t *cr, double x, double y, double w, double h, double r)
{
	if (r > w / 2)
		r = w / 2;
	if (r > h / 2)
		r = h / 2;
	cairo_new_sub_path(cr);
	if (r <= 0) {
		cairo_rectangle(cr, x, y, w, h);
		return;
	}
	cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
	cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
	cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
	cairo_close_path(cr);
}

void lk_rect(cairo_t *cr, double x, double y, double w, double h, double r)
{
	if (fractional(cr))
		snap_box(cr, &x, &y, &w, &h);
	rect(cr, x, y, w, h, r);
}

void lk_fill(cairo_t *cr, ui_col c)
{
	src(cr, c);
	cairo_fill(cr);
}

/* an inset keyline (CSS inset box-shadow): lw inside the box */
void lk_stroke_box(cairo_t *cr, double x, double y, double w, double h, double r, double lw, ui_col c)
{
	if (pencil && lw >= 1) {
		UiGc g = { cr, 1, NULL };
		ui_stroke_rrect(&g, x, y, w, h, fmin(r, fmin(w, h) / 2), lw, c, 2);
		return;
	}
	cairo_save(cr);
	if (fractional(cr)) {
		snap_box(cr, &x, &y, &w, &h);
		lw = ui_snap_len(cr, lw);
	}
	rect(cr, x + lw / 2, y + lw / 2, w - lw, h - lw, r > lw / 2 ? r - lw / 2 : 0);
	src(cr, c);
	cairo_set_line_width(cr, lw);
	cairo_stroke(cr);
	cairo_restore(cr);
}

void lk_bar(cairo_t *cr, double x, double y, double w, double h, ui_col c)
{
	if (w <= 0 || h <= 0)
		return;
	cairo_save(cr);
	src(cr, c);
	if (fractional(cr))
		snap_box(cr, &x, &y, &w, &h);
	cairo_rectangle(cr, x, y, w, h);
	cairo_fill(cr);
	cairo_restore(cr);
}

void lk_rule(cairo_t *cr, double x, double y, double w, double lw, ui_col c, int dash)
{
	if (lw <= 0 || w <= 0)
		return;
	if (pencil) {
		UiGc g = { cr, 1, NULL };
		ui_hline(&g, x, y, w, lw, c, 4);
		return;
	}
	cairo_save(cr);
	src(cr, c);
	double k = 1;
	if (fractional(cr)) { /* the dots too: whole device pixels on and off */
		double h = lw;
		snap_box(cr, &x, &y, &w, &h);
		lw = ui_snap_len(cr, lw);
		k = ui_snap_len(cr, 1.5 * lw) / (1.5 * lw);
	}
	if (dash == 0) {
		cairo_rectangle(cr, x, y, w, lw);
		cairo_fill(cr);
	} else {
		double on = dash == 2 ? lw : 3 * lw, off = dash == 2 ? lw * 1.5 * k : 2 * lw;
		/* dotted (CSS): square dots one line width wide */
		for (double p = x; p < x + w; p += on + off) {
			cairo_rectangle(cr, p, y, fmin(on, x + w - p), lw);
		}
		cairo_fill(cr);
	}
	cairo_restore(cr);
}

/* the design's line icons (24-unit SVG path data): GlassineOS/ui's ui_icon_path */
void lk_tick(cairo_t *cr, const struct look *L, double x, double y, double size, bool done, bool soft)
{
	double r = L->tick_shape == 0 ? 3 : L->tick_shape == 1 ? 0 : size / 2;
	lk_stroke_box(cr, x, y, size, size, r, 1.5, soft && !done ? L->soft : L->ink);
	if (!done)
		return;
	double k = size / 17;
	cairo_save(cr);
	cairo_set_source_rgba(cr, (L->ink >> 16 & 255) / 255.0, (L->ink >> 8 & 255) / 255.0, (L->ink & 255) / 255.0, 1);
	cairo_set_line_width(cr, 2);
	cairo_move_to(cr, x + 4 * k, y + 9 * k);
	cairo_line_to(cr, x + 7.5 * k, y + 12.5 * k);
	cairo_line_to(cr, x + 13 * k, y + 4.5 * k);
	cairo_stroke(cr);
	cairo_restore(cr);
}

void lk_icon(cairo_t *cr, const char *d, double x, double y, double px, ui_col c, double sw)
{
	ui_icon_path(cr, d, x, y, px, c, sw);
}

const char *const IC_CHEV_L = "M15 5l-7 7 7 7";
const char *const IC_CHEV_R = "M9 5l7 7-7 7";
const char *const IC_COG = "M12 9a3 3 0 1 0 0 6 3 3 0 0 0 0-6z M19.4 13.4l1.7 1.3-1.9 3.3-2-.8a7.4 7.4 0 0 1-1.8 1l-.3 2.1h-3.8l-.3-2.1a7.4 7.4 0 0 1-1.8-1l-2 .8-1.9-3.3 1.7-1.3a7.6 7.6 0 0 1 0-2.8L3.3 9.3l1.9-3.3 2 .8a7.4 7.4 0 0 1 1.8-1l.3-2.1h3.8l.3 2.1a7.4 7.4 0 0 1 1.8 1l2-.8 1.9 3.3-1.7 1.3a7.6 7.6 0 0 1 0 2.8z";
const char *const IC_INFO = "M12 3a9 9 0 1 0 0 18 9 9 0 0 0 0-18z M12 11v6 M12 7.5h.01";
const char *const IC_HIDDEN = "M3 3l18 18 M10.6 6.1A9.8 9.8 0 0 1 12 6c5 0 9 6 9 6a15.6 15.6 0 0 1-2.6 3.1 M6.6 7.6C4.3 9.2 3 12 3 12s4 6 9 6a8.7 8.7 0 0 0 4-1 M9.9 9.9a3 3 0 0 0 4.2 4.2";
const char *const IC_KEYBOARD = "M3 6h18v12H3z M7 10h.01 M11 10h.01 M15 10h.01 M7 14h10";
const char *const IC_LAYOUT = "M4 4h16v16H4z M4 10h16 M10 10v10";
const char *const IC_EDIT = "M4 20h4L19 9l-4-4L4 16z M13.5 6.5l4 4";
const char *const IC_SLIDERS = "M4 7h10 M18 7h2 M4 17h4 M12 17h8 M16 5v4 M10 15v4";
const char *const IC_SEARCH = "M10.5 4a6.5 6.5 0 1 0 0 13 6.5 6.5 0 0 0 0-13z M15.3 15.3L20 20";
const char *const IC_HAND = "M3 21h12 M4 17c2-4 3.5-4 4.5-.5s3 2.5 5-1.5 M14 13l6.5-6.5 2 2L16 15l-3 1z";
