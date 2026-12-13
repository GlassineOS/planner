/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The seat's input objects: a wl_keyboard, wl_pointer and wl_touch follow the seat's capabilities. One is taken when its
 * capability comes and released when it goes. A compositor makes the objects of a capability that goes inert (wlroots:
 * the touchscreen's input device removed at sleep and added again at wake, or replaced by a clone): an object kept from
 * before gets no more events, so a new one is taken when the capability comes back. */
#ifndef PLANNER_SEAT_H
#define PLANNER_SEAT_H

#include <stdint.h>
#include <wayland-client.h>

struct seat_in {
	struct wl_keyboard *kbd;
	struct wl_pointer *pointer;
	struct wl_touch *touch;
	/* the listeners each new object gets, with ud */
	const struct wl_keyboard_listener *kl;
	const struct wl_pointer_listener *pl;
	const struct wl_touch_listener *tl;
	void *ud;
	/* an object released (its capability, WL_SEAT_CAPABILITY_*): no up, button release or key release comes for what
	 * it was doing, so that ends here (a finger down, a drag, a modifier held). NULL: nothing to end */
	void (*gone)(void *ud, uint32_t cap);
};

/* the seat's capabilities now (wl_seat.capabilities) */
void seat_in_caps(struct seat_in *si, struct wl_seat *seat, uint32_t caps);

#endif
