// SPDX-License-Identifier: GPL-2.0-or-later
/* The seat's input objects (src/seat.h) against a compositor that makes the objects of a capability that goes inert
 * (test/seat_stub.c, as wlroots does): the touchscreen gone and back (at sleep and wake) leaves a finger that still
 * reaches the planner, and a drag a finger was doing when it went is cancelled. The finger here follows wl.c's: a new
 * finger is taken only while none is down (t_down), and the seat's "gone" ends a drag as t_cancel does (in_cancel). */
#include "../src/seat.h"
#include "seat_stub.h"
#include "t.h"

#include <poll.h>
#include <stdbool.h>
#include <string.h>
#include <sys/socket.h>
#include <wayland-client.h>

static struct stub *S;
static struct wl_display *D;
static struct wl_compositor *comp;
static struct wl_seat *seat;
/* the finger as wl.c keeps it */
static int touch_id = -1, drag, downs, motions, ups, buttons, gone_touch, gone_pointer, gone_kbd;
static double fx, fy;

static void t_down(void *d, struct wl_touch *t, uint32_t s, uint32_t tm, struct wl_surface *sf, int32_t id, wl_fixed_t x, wl_fixed_t y)
{
	if (touch_id >= 0)
		return; /* one finger at a time: a second is ignored until the first is up */
	touch_id = id, drag = 1, downs++;
	fx = wl_fixed_to_double(x), fy = wl_fixed_to_double(y);
}
static void t_up(void *d, struct wl_touch *t, uint32_t s, uint32_t tm, int32_t id)
{
	if (id != touch_id)
		return;
	touch_id = -1, drag = 0, ups++;
}
static void t_motion(void *d, struct wl_touch *t, uint32_t tm, int32_t id, wl_fixed_t x, wl_fixed_t y)
{
	if (id != touch_id)
		return;
	fx = wl_fixed_to_double(x), fy = wl_fixed_to_double(y), motions++;
}
static void t_frame(void *d, struct wl_touch *t) {}
static void cancel(void)
{
	touch_id = -1, drag = 0;
}
static void t_cancel(void *d, struct wl_touch *t)
{
	cancel();
}
static void t_shape(void *d, struct wl_touch *t, int32_t id, wl_fixed_t a, wl_fixed_t b) {}
static void t_orient(void *d, struct wl_touch *t, int32_t id, wl_fixed_t o) {}
static const struct wl_touch_listener tl = { t_down, t_up, t_motion, t_frame, t_cancel, t_shape, t_orient };

static void p_enter(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *sf, wl_fixed_t x, wl_fixed_t y) {}
static void p_leave(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *sf) {}
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) {}
static void p_button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st)
{
	buttons++;
}
static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) {}
static const struct wl_pointer_listener pl = { p_enter, p_leave, p_motion, p_button, p_axis };

static void k_keymap(void *d, struct wl_keyboard *k, uint32_t f, int32_t fd, uint32_t n) {}
static void k_enter(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *sf, struct wl_array *a) {}
static void k_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *sf) {}
static void k_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t key, uint32_t st) {}
static void k_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t a, uint32_t b, uint32_t c, uint32_t g) {}
static void k_repeat(void *d, struct wl_keyboard *k, int32_t rate, int32_t delay) {}
static const struct wl_keyboard_listener kl = { k_keymap, k_enter, k_leave, k_key, k_mods, k_repeat };

static void gone(void *ud, uint32_t cap)
{
	if (cap == WL_SEAT_CAPABILITY_TOUCH)
		gone_touch++, cancel();
	if (cap == WL_SEAT_CAPABILITY_POINTER)
		gone_pointer++, cancel();
	if (cap == WL_SEAT_CAPABILITY_KEYBOARD)
		gone_kbd++;
}

static struct seat_in in = { .kl = &kl, .pl = &pl, .tl = &tl, .gone = gone };

static void caps(void *d, struct wl_seat *s, uint32_t c)
{
	seat_in_caps(&in, s, c);
}
static void name(void *d, struct wl_seat *s, const char *n) {}
static const struct wl_seat_listener seat_l = { caps, name };

static void global(void *d, struct wl_registry *r, uint32_t id, const char *iface, uint32_t ver)
{
	if (!strcmp(iface, wl_seat_interface.name) && !seat) {
		seat = wl_registry_bind(r, id, &wl_seat_interface, ver < 5 ? ver : 5); /* as the planner binds it */
		wl_seat_add_listener(seat, &seat_l, NULL);
	} else if (!strcmp(iface, wl_compositor_interface.name))
		comp = wl_registry_bind(r, id, &wl_compositor_interface, 1);
}
static void global_remove(void *d, struct wl_registry *r, uint32_t id) {}
static const struct wl_registry_listener reg_l = { global, global_remove };

/* both ends answer until nothing is left to say */
static void pump(void)
{
	for (int i = 0; i < 6; i++) {
		wl_display_flush(D);
		stub_pump(S);
		while (wl_display_prepare_read(D) != 0)
			wl_display_dispatch_pending(D);
		struct pollfd p = { wl_display_get_fd(D), POLLIN, 0 };
		if (poll(&p, 1, 0) > 0)
			wl_display_read_events(D);
		else
			wl_display_cancel_read(D);
		wl_display_dispatch_pending(D);
	}
}

/* a whole stroke: down, a move, up; true if all three reached the finger */
static bool stroke(int32_t id)
{
	int d0 = downs, m0 = motions, u0 = ups;
	stub_touch_down(S, id, 100, 200);
	pump();
	stub_touch_motion(S, id, 100, 260);
	pump();
	bool mid = drag && fy == 260;
	stub_touch_up(S, id);
	pump();
	return downs == d0 + 1 && motions == m0 + 1 && ups == u0 + 1 && mid && touch_id == -1 && !drag;
}

int main(void)
{
	int sv[2];
	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv))
		return 2;
	uint32_t all = WL_SEAT_CAPABILITY_TOUCH | WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD;
	uint32_t no_touch = all & ~WL_SEAT_CAPABILITY_TOUCH;
	S = stub_new(sv[0], all);
	D = wl_display_connect_to_fd(sv[1]);
	wl_registry_add_listener(wl_display_get_registry(D), &reg_l, NULL);
	pump();
	CHECK(seat && comp);
	CHECK(in.touch && in.pointer && in.kbd);
	if (comp)
		wl_compositor_create_surface(comp);
	pump();

	/* a finger reaches the planner */
	CHECK(stroke(1));

	/* the touchscreen goes (sleep) with a finger down, dragging: the object is released, the drag cancelled */
	stub_touch_down(S, 2, 50, 50);
	pump();
	CHECK(touch_id == 2 && drag);
	stub_caps(S, no_touch);
	pump();
	CHECK(in.touch == NULL);
	CHECK_INT(gone_touch, 1);
	CHECK(touch_id == -1 && !drag);
	CHECK(in.pointer && in.kbd); /* the others stay */
	CHECK_INT(stub_touch_down(S, 3, 1, 1), 0); /* no touchscreen: nothing to say */

	/* and comes back (wake): a new object, which down, motion and up reach */
	stub_caps(S, all);
	pump();
	CHECK(in.touch != NULL);
	CHECK(stroke(4));

	/* every wake brings the finger back */
	for (int i = 0; i < 3; i++) {
		stub_caps(S, no_touch);
		pump();
		stub_caps(S, all);
		pump();
	}
	CHECK(stroke(5));
	CHECK_INT(gone_touch, 4);

	/* the pointer and the keyboard the same way */
	stub_caps(S, WL_SEAT_CAPABILITY_TOUCH);
	pump();
	CHECK(in.pointer == NULL && in.kbd == NULL);
	CHECK_INT(gone_pointer, 1);
	CHECK_INT(gone_kbd, 1);
	stub_caps(S, all);
	pump();
	CHECK(in.pointer && in.kbd);
	CHECK_INT(stub_button(S), 1);
	pump();
	CHECK_INT(buttons, 1);
	CHECK(stroke(6)); /* the finger was untouched by that */

	wl_display_disconnect(D);
	stub_free(S);
	return t_done("seat");
}
