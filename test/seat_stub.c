/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A compositor's seat for test_seat, in the test's own process: a wl_compositor (surfaces to touch) and one wl_seat whose
 * capabilities the test sets. As wlroots does (wlr_seat_set_capabilities), the objects of a capability that goes are
 * made inert: they stay, but no event reaches them again; only an object taken after the capability came back gets its
 * events. */
#include "seat_stub.h"

#include <stdlib.h>
#include <wayland-server.h>

struct stub {
	struct wl_display *dpy;
	struct wl_client *client;
	struct wl_resource *seat, *surf;
	uint32_t caps, serial;
	struct wl_list touches, pointers; /* the live ones (resource links); an inert one is in neither */
};

static void res_release(struct wl_client *c, struct wl_resource *r)
{
	wl_resource_destroy(r);
}
static void res_gone(struct wl_resource *r)
{
	wl_list_remove(wl_resource_get_link(r));
}
static const struct wl_touch_interface touch_impl = { .release = res_release };
static void p_set_cursor(struct wl_client *c, struct wl_resource *r, uint32_t serial, struct wl_resource *s, int32_t x, int32_t y)
{
}
static const struct wl_pointer_interface pointer_impl = { .set_cursor = p_set_cursor, .release = res_release };
static const struct wl_keyboard_interface keyboard_impl = { .release = res_release };

/* an object of a capability the seat has is live; one asked for without it is inert from the start */
static void live(struct stub *s, struct wl_list *l, uint32_t cap, struct wl_resource *r)
{
	if (s->caps & cap)
		wl_list_insert(l, wl_resource_get_link(r));
	else
		wl_list_init(wl_resource_get_link(r));
}
static void get_touch(struct wl_client *c, struct wl_resource *seat, uint32_t id)
{
	struct stub *s = wl_resource_get_user_data(seat);
	struct wl_resource *r = wl_resource_create(c, &wl_touch_interface, wl_resource_get_version(seat), id);
	wl_resource_set_implementation(r, &touch_impl, s, res_gone);
	live(s, &s->touches, WL_SEAT_CAPABILITY_TOUCH, r);
}
static void get_pointer(struct wl_client *c, struct wl_resource *seat, uint32_t id)
{
	struct stub *s = wl_resource_get_user_data(seat);
	struct wl_resource *r = wl_resource_create(c, &wl_pointer_interface, wl_resource_get_version(seat), id);
	wl_resource_set_implementation(r, &pointer_impl, s, res_gone);
	live(s, &s->pointers, WL_SEAT_CAPABILITY_POINTER, r);
}
static void get_keyboard(struct wl_client *c, struct wl_resource *seat, uint32_t id)
{
	struct wl_resource *r = wl_resource_create(c, &wl_keyboard_interface, wl_resource_get_version(seat), id);
	wl_resource_set_implementation(r, &keyboard_impl, NULL, NULL);
}
static const struct wl_seat_interface seat_impl = { get_pointer, get_keyboard, get_touch, res_release };

static void seat_bind(struct wl_client *c, void *data, uint32_t ver, uint32_t id)
{
	struct stub *s = data;
	s->seat = wl_resource_create(c, &wl_seat_interface, ver, id);
	wl_resource_set_implementation(s->seat, &seat_impl, s, NULL);
	wl_seat_send_capabilities(s->seat, s->caps);
}

/* a surface: only something a finger can be put down on */
static const struct wl_surface_interface surface_impl = { .destroy = res_release };
static void create_surface(struct wl_client *c, struct wl_resource *comp, uint32_t id)
{
	struct stub *s = wl_resource_get_user_data(comp);
	s->surf = wl_resource_create(c, &wl_surface_interface, wl_resource_get_version(comp), id);
	wl_resource_set_implementation(s->surf, &surface_impl, s, NULL);
}
static void create_region(struct wl_client *c, struct wl_resource *comp, uint32_t id)
{
	wl_resource_post_error(comp, 0, "no regions here");
}
static const struct wl_compositor_interface comp_impl = { create_surface, create_region };
static void comp_bind(struct wl_client *c, void *data, uint32_t ver, uint32_t id)
{
	struct wl_resource *r = wl_resource_create(c, &wl_compositor_interface, ver, id);
	wl_resource_set_implementation(r, &comp_impl, data, NULL);
}

struct stub *stub_new(int fd, uint32_t caps)
{
	struct stub *s = calloc(1, sizeof *s);
	s->caps = caps;
	wl_list_init(&s->touches);
	wl_list_init(&s->pointers);
	s->dpy = wl_display_create();
	wl_global_create(s->dpy, &wl_compositor_interface, 1, s, comp_bind);
	wl_global_create(s->dpy, &wl_seat_interface, 7, s, seat_bind);
	s->client = wl_client_create(s->dpy, fd);
	return s;
}

void stub_pump(struct stub *s)
{
	wl_event_loop_dispatch(wl_display_get_event_loop(s->dpy), 0);
	wl_display_flush_clients(s->dpy);
}

static void make_inert(struct wl_list *l)
{
	struct wl_resource *r, *t;
	wl_resource_for_each_safe(r, t, l) {
		wl_list_remove(wl_resource_get_link(r));
		wl_list_init(wl_resource_get_link(r));
	}
}

void stub_caps(struct stub *s, uint32_t caps)
{
	if (caps == s->caps)
		return;
	s->caps = caps;
	if (!(caps & WL_SEAT_CAPABILITY_TOUCH))
		make_inert(&s->touches);
	if (!(caps & WL_SEAT_CAPABILITY_POINTER))
		make_inert(&s->pointers);
	if (s->seat)
		wl_seat_send_capabilities(s->seat, caps);
}

int stub_touch_down(struct stub *s, int32_t id, double x, double y)
{
	int n = 0;
	struct wl_resource *r;
	if (!s->surf)
		return 0;
	wl_resource_for_each(r, &s->touches) {
		wl_touch_send_down(r, ++s->serial, 0, s->surf, id, wl_fixed_from_double(x), wl_fixed_from_double(y));
		wl_touch_send_frame(r);
		n++;
	}
	return n;
}

int stub_touch_motion(struct stub *s, int32_t id, double x, double y)
{
	int n = 0;
	struct wl_resource *r;
	wl_resource_for_each(r, &s->touches) {
		wl_touch_send_motion(r, 0, id, wl_fixed_from_double(x), wl_fixed_from_double(y));
		wl_touch_send_frame(r);
		n++;
	}
	return n;
}

int stub_touch_up(struct stub *s, int32_t id)
{
	int n = 0;
	struct wl_resource *r;
	wl_resource_for_each(r, &s->touches) {
		wl_touch_send_up(r, ++s->serial, 0, id);
		wl_touch_send_frame(r);
		n++;
	}
	return n;
}

int stub_button(struct stub *s)
{
	int n = 0;
	struct wl_resource *r;
	wl_resource_for_each(r, &s->pointers) {
		wl_pointer_send_button(r, ++s->serial, 0, 0x110, WL_POINTER_BUTTON_STATE_PRESSED);
		n++;
	}
	return n;
}

void stub_free(struct stub *s)
{
	wl_display_destroy_clients(s->dpy);
	wl_display_destroy(s->dpy);
	free(s);
}
