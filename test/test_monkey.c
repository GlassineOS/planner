// SPDX-License-Identifier: GPL-2.0-or-later
/* A monkey over the planner's own event handlers (wl.c, without a compositor): random taps, long presses, drags, store
 * syncs (items made, changed and dropped as pim_dispatch does it), calendar changes, rotation, scale and keyboard
 * changes, and a paint after most of them, sometimes before the layout asked for ran (as the main loop's draw does).
 * Meant for a sanitizer build: it fails by crashing or by a sanitizer report.
 *   test_monkey [steps [seed]] */
/* draw() and get_buffer() run as they are, with the compositor's calls that take the buffers made no-ops (the headers
 * first, as wl.c includes them, so that these only replace the calls) */
#include <wayland-client.h>
#include "glassine-ink-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-shell-client-protocol.h"
#define wl_shm_create_pool(a, b, c) ((struct wl_shm_pool *)1)
#define wl_shm_pool_create_buffer(a, b, c, d, e, f) ((struct wl_buffer *)1)
#define wl_shm_pool_destroy(a) ((void)(a))
#define wl_buffer_add_listener(a, b, c) ((void)0)
#define wl_buffer_destroy(a) ((void)0)
#define wl_surface_set_buffer_scale(a, b) ((void)0)
#define wl_surface_attach(a, b, c, d) ((void)0)
#define wl_surface_damage_buffer(a, b, c, d, e) ((void)0)
#define wl_surface_commit(a) ((void)0)
#define wp_viewport_set_destination(a, b, c) ((void)0)
#define main planner_main
#include "../src/wl.c"
#undef main
#include "sample.h"
#include "synth.h"
#include "t.h"

static unsigned rs;
static unsigned rnd(void)
{
	rs = rs * 1103515245u + 12345u;
	return rs >> 8 & 0xffffff;
}
static unsigned pick(unsigned n)
{
	return rnd() % n;
}

#define NCAL 3
static const char *CAL[NCAL] = { "/cal/main/", "/cal/work/", "/cal/ro/" };
static int item_n, crowd_day;
static char hrefs[400][80];
static int nh;

static void make_item(bool replace)
{
	char href[80], text[2048], uid[PL_UID];
	int day = crowd_day ? crowd_day : day_today() + (int)pick(9) - 3, y, m, d;
	day_to_ymd(day, &y, &m, &d);
	int id = replace && nh ? (int)pick(nh) : item_n++;
	const char *c = CAL[pick(NCAL)];
	if (replace && nh)
		snprintf(href, sizeof href, "%s", hrefs[id]);
	else {
		snprintf(href, sizeof href, "%sev-%d.ics", c, id);
		if (nh < 400)
			snprintf(hrefs[nh++], 80, "%s", href);
	}
	int h = (int)pick(23), len = 1 + (int)pick(4);
	int rep = (int)pick(6);
	char title[300];
	int tl = pick(5) == 0 ? 200 : 8 + (int)pick(20);
	for (int i = 0; i < tl; i++)
		title[i] = i % 7 == 6 ? ' ' : 'a' + (char)((i * 7 + id) % 26);
	title[tl] = 0;
	int n = snprintf(text, sizeof text, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//x//y//EN\r\nBEGIN:VEVENT\r\nUID:mk-%d@x\r\nDTSTAMP:20260101T000000Z\r\nSUMMARY:%s\r\n", id, title);
	if (pick(7) == 0)
		n += snprintf(text + n, sizeof text - n, "DTSTART;VALUE=DATE:%04d%02d%02d\r\n", y, m, d);
	else if (pick(3) == 0)
		n += snprintf(text + n, sizeof text - n, "DTSTART;TZID=Europe/Berlin:%04d%02d%02dT%02d%02d00\r\nDTEND;TZID=Europe/Berlin:%04d%02d%02dT%02d%02d00\r\n", y, m, d, h,
			      (int)pick(2) * 30, y, m, d, h + len > 23 ? 23 : h + len, (int)pick(2) * 30);
	else
		n += snprintf(text + n, sizeof text - n, "DTSTART:%04d%02d%02dT%02d%02d00Z\r\nDTEND:%04d%02d%02dT%02d%02d00Z\r\n", y, m, d, h, (int)pick(2) * 30, y, m, d,
			      h + len > 23 ? 23 : h + len, (int)pick(2) * 30);
	if (rep == 0)
		n += snprintf(text + n, sizeof text - n, "RRULE:FREQ=DAILY;COUNT=%d\r\n", 2 + (int)pick(20));
	else if (rep == 1)
		n += snprintf(text + n, sizeof text - n, "RRULE:FREQ=WEEKLY\r\nEXDATE:%04d%02d%02dT%02d0000Z\r\n", y, m, d, h);
	if (pick(3) == 0)
		n += snprintf(text + n, sizeof text - n, "DESCRIPTION:notes about it\r\n");
	snprintf(text + n, sizeof text - n, "END:VEVENT\r\nEND:VCALENDAR\r\n");
	char coll[80];
	snprintf(coll, sizeof coll, "%s", href);
	*(strrchr(coll, '/') + 1) = 0;
	store_take_item(&P.s, coll, href, text, uid, sizeof uid);
}

/* what pim_take does with what pim_dispatch applied */
static void after_sync(void)
{
	if ((P.v.ov == OV_CARD || P.v.ov == OV_PAGE || P.v.ov == OV_TITLE) && !store_get(&P.s, P.v.title))
		P.v.ov = OV_NONE;
	layout();
	P.dirty = true;
}

static void set_cals(void)
{
	store_cal_clear(&P.s);
	for (int i = 0; i < NCAL; i++) {
		struct pl_cal c = { 0 };
		snprintf(c.href, sizeof c.href, "%s", CAL[i]);
		snprintf(c.name, sizeof c.name, "Calendar %d", i);
		c.kinds = 0xff;
		c.ro = i == 2;
		if (pick(5) || i == 0)
			store_cal_set(&P.s, &c);
	}
}

/* draw() of wl.c; the compositor gives a buffer back some time after a commit (any time: it is busy till then) */
static void paint_now(void)
{
	for (int i = 0; i < 2; i++)
		if (P.buf[i].busy && pick(3))
			P.buf[i].busy = false;
	draw();
}

static int hit_event(double *x, double *y)
{
	for (int t = 0; t < 40; t++) {
		double px = 20 + pick(P.W > 40 ? P.W - 40 : 1), py = V_BAR + pick(P.H > 120 ? P.H - 120 : 1);
		const struct vhit *h = view_hit(&P.v, px, py);
		if (h && (h->a == A_EVENT || h->a == A_EV_TOP || h->a == A_EV_BOT)) {
			*x = px, *y = py;
			return 1;
		}
	}
	return 0;
}

static void op_tap(void)
{
	double x = pick(P.W), y = pick(P.H);
	if (pick(3) == 0) {
		double ex, ey;
		if (hit_event(&ex, &ey))
			x = ex, y = ey;
	}
	P.touch_id = -1;
	t_down(NULL, NULL, 0, 0, NULL, 0, wl_fixed_from_double(x), wl_fixed_from_double(y));
	t_up(NULL, NULL, 0, 0, 0);
}

/* a tap on the middle of one of the page's own targets (buttons, cards, rows), as a person aims */
static void op_aim(void)
{
	if (P.v.nh <= 0)
		return;
	const struct vhit *h = &P.v.hit[pick(P.v.nh)];
	if (P.v.ov == OV_CARD && pick(2))
		for (int i = 0; i < P.v.nh; i++)
			if (P.v.hit[i].a == A_EV_OPEN)
				h = &P.v.hit[i];
	double x = h->x + h->w / 2, y = h->y + h->h / 2 - (h->fixed ? 0 : P.v.scroll);
	if (x < 0 || y < 0 || x >= P.W || y >= P.H)
		return;
	P.touch_id = -1;
	t_down(NULL, NULL, 0, 0, NULL, 0, wl_fixed_from_double(x), wl_fixed_from_double(y));
	t_up(NULL, NULL, 0, 0, 0);
}

static void op_type(void)
{
	static const char *W[] = { "a", "hello ", "é", "☃", "x", "ü", "", "word and another word " };
	if (!P.v.tm && !P.v.search)
		return;
	if (pick(5) == 0)
		caret_move((int)pick(5) - 2);
	else
		type_text_(W[pick(8)], (int)pick(4), (int)pick(4), pick(2));
	if (pick(2))
		paint_now();
}

static void op_hold(void)
{
	double x, y;
	if (!hit_event(&x, &y))
		return;
	P.touch_id = -1;
	t_down(NULL, NULL, 0, 0, NULL, 0, wl_fixed_from_double(x), wl_fixed_from_double(y));
	if (pick(4) == 0)
		return; /* the finger stays down while other things happen */
	P.hold.t -= 700;
	hold_due();
	if (pick(2))
		layout();
	if (pick(5) == 0)
		paint_now();
	t_up(NULL, NULL, 0, 0, 0);
}

static void op_drag(void)
{
	double x, y;
	if (!hit_event(&x, &y))
		x = pick(P.W), y = pick(P.H);
	P.touch_id = -1;
	t_down(NULL, NULL, 0, 0, NULL, 0, wl_fixed_from_double(x), wl_fixed_from_double(y));
	int n = 1 + (int)pick(6);
	for (int i = 0; i < n; i++) {
		y += (int)pick(160) - 80, x += (int)pick(40) - 20;
		t_motion(NULL, NULL, 0, 0, wl_fixed_from_double(x), wl_fixed_from_double(y));
		if (pick(3) == 0)
			P.hold.t -= 700, hold_due();
		if (pick(4) == 0)
			layout();
		if (pick(4) == 0)
			paint_now();
	}
	if (pick(8) == 0)
		in_cancel();
	else
		t_up(NULL, NULL, 0, 0, 0);
}

static void op_rotate(void)
{
	int w = P.H, h = P.W;
	/* the xdg_toplevel configure, as the compositor sends it */
	top_configure(NULL, NULL, w, h, NULL);
	relayout_later();
	P.configured = true;
}

static void op_scale(void)
{
	static const int fr[] = { 120, 144, 180, 240, 300 };
	P.vp = (struct wp_viewport *)1;
	P.frac = fr[pick(5)];
	relayout_later();
}

static void op_keyboard(void)
{
	if (P.lay_h) {
		top_configure(NULL, NULL, P.W, P.lay_h, NULL);
	} else if (P.v.tm || P.v.search) {
		top_configure(NULL, NULL, P.W, P.H * 6 / 10, NULL);
	}
}

static void op_sync(void)
{
	switch (pick(6)) {
	case 0:
		if (pick(4) == 0) { /* a crowded day: far more events than the page has room for */
			crowd_day = P.v.per.start;
			for (int i = 0, n = 70 + (int)pick(80); i < n; i++)
				make_item(false);
			crowd_day = 0;
			break;
		}
		for (int i = 0, n = 1 + (int)pick(40); i < n; i++)
			make_item(false);
		break;
	case 1:
	case 2:
		for (int i = 0, n = 1 + (int)pick(5); i < n; i++)
			make_item(true);
		break;
	case 3:
		for (int i = 0, n = nh ? 1 + (int)pick(5) : 0; i < n; i++) {
			int k = (int)pick(nh);
			store_drop_item(&P.s, hrefs[k]);
		}
		break;
	case 4:
		set_cals();
		break;
	case 5:
		for (int i = 0; i < nh; i++)
			if (pick(3) == 0)
				store_drop_item(&P.s, hrefs[i]);
		break;
	}
	after_sync();
}

static void op_nav(void)
{
	/* header: a tap row at the bar */
	double x = pick(P.W);
	P.touch_id = -1;
	t_down(NULL, NULL, 0, 0, NULL, 0, wl_fixed_from_double(x), wl_fixed_from_double(10 + pick(40)));
	t_up(NULL, NULL, 0, 0, 0);
}

/* The page changes size (the keyboard comes, the output turns) while one of the two shm buffers is still on screen, then
 * goes back: the buffer that was not drawn into at the other size must not be given a rect of that frame to copy (it was:
 * rows past both the frame and the buffer, wl.c draw()) */
static void test_size_change_with_a_buffer_on_screen(void)
{
	P.out_scale = 1, P.frac = 0;
	P.W = 702, P.H = 561;
	P.dirty = true;
	layout();
	draw(); /* the first buffer, at the small size */
	P.dirty = true;
	draw(); /* it is on screen: the second, at the small size too */
	CHECK(P.buf[0].b && P.buf[1].b && P.buf[0].h == 561 && P.buf[1].h == 561);
	P.buf[0].busy = P.buf[1].busy = false; /* the compositor gave both back */
	P.H = 936;
	P.dirty = true;
	layout();
	draw(); /* the first one is made again, at the large size, and is on screen */
	CHECK(P.buf[0].h == 936 && P.buf[0].busy && P.buf[1].h == 561);
	CHECK(P.buf[1].fresh); /* the second is at the small size: all of it, when it is used */
	P.H = 561;
	P.dirty = true;
	layout();
	draw(); /* the first is still on screen: the second, at its own size, from the whole of this frame */
	CHECK(P.buf[1].busy && !P.buf[1].fresh && P.buf[1].need.w == 0);
	P.buf[0].busy = P.buf[1].busy = false;
	P.W = 702, P.H = 936, P.out_scale = 2;
	P.dirty = true;
	layout();
}

int main(int argc, char **argv)
{
	int steps = argc > 1 ? atoi(argv[1]) : 3000;
	rs = argc > 2 ? (unsigned)atoi(argv[2]) : 1;
	char dir[] = "out/monkey-XXXXXX"; /* (left behind: a run's store is kept for a look) */
	mkdir("out", 0777);
	if (!mkdtemp(dir))
		return 2;
	setenv("GLASSINE_PLANNER_DATA", dir, 1);
	setenv("GLASSINE_PLANNER_PIM", "off", 1);
	store_init(&P.s, dir);
	store_load(&P.s);
	set_cals();
	for (int i = 0; i < 60; i++)
		make_item(false);
	synth_fill(&P.s, 300, rs);
	look_voice_name(P.voice, sizeof P.voice);
	look_init(&P.L, P.voice);
	P.out_scale = 2;
	P.v.today = day_today();
	P.v.per = period_of(P_DAY, P.v.today);
	P.v.hidden_kind = -1;
	P.W = 702, P.H = 936;
	P.configured = true, P.sized = true;
	P.pen_up_ms = pick(2) ? 0 : now_ms();
	layout();
	test_size_change_with_a_buffer_on_screen();
	paint_now();
	for (int step = 0; step < steps; step++) {
		if (getenv("MONKEY_V"))
			fprintf(stderr, "step %d ov %d tm %d\n", step, P.v.ov, P.v.tm);
		switch (pick(22)) {
		case 16: case 17: case 18: case 19: case 20: case 21: op_aim(); break;
		case 0: case 1: case 2: case 3: op_tap(); break;
		case 4: op_tap(); op_type(); break;
		case 15: op_type(); P.pen_up_ms = pick(2) ? 0 : now_ms(); break;
		case 5: case 6: op_hold(); break;
		case 7: case 8: op_drag(); break;
		case 9: case 10: op_sync(); break;
		case 11: op_rotate(); break;
		case 12: op_scale(); break;
		case 13: op_keyboard(); break;
		case 14: op_nav(); break;
		}
		if (P.st.asked && pick(2))
			P.st.asked = false, layout();
		if (pick(3))
			paint_now(); /* sometimes before the layout asked for ran */
		if (P.save_due && pick(4) == 0)
			save();
		if (P.pen_up_ms == 0 && pick(2) == 0)
			P.st.asked = false;
	}
	fprintf(stderr, "monkey: %d steps, seed %u: ok (%d events in the store)\n", steps, argc > 2 ? (unsigned)atoi(argv[2]) : 1u, P.s.n);
	store_free(&P.s);
	return t_done("monkey");
}
