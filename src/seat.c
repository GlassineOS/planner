/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "seat.h"

#include <stdbool.h>

void seat_in_caps(struct seat_in *si, struct wl_seat *seat, uint32_t caps)
{
	/* release (version 3) tells the compositor the object is gone; before it, the proxy is only destroyed */
	bool rel = wl_seat_get_version(seat) >= 3;
	if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !si->kbd) {
		si->kbd = wl_seat_get_keyboard(seat);
		wl_keyboard_add_listener(si->kbd, si->kl, si->ud);
	} else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && si->kbd) {
		if (rel)
			wl_keyboard_release(si->kbd);
		else
			wl_keyboard_destroy(si->kbd);
		si->kbd = NULL;
		if (si->gone)
			si->gone(si->ud, WL_SEAT_CAPABILITY_KEYBOARD);
	}
	if ((caps & WL_SEAT_CAPABILITY_POINTER) && !si->pointer) {
		si->pointer = wl_seat_get_pointer(seat);
		wl_pointer_add_listener(si->pointer, si->pl, si->ud);
	} else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && si->pointer) {
		if (rel)
			wl_pointer_release(si->pointer);
		else
			wl_pointer_destroy(si->pointer);
		si->pointer = NULL;
		if (si->gone)
			si->gone(si->ud, WL_SEAT_CAPABILITY_POINTER);
	}
	if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !si->touch) {
		si->touch = wl_seat_get_touch(seat);
		wl_touch_add_listener(si->touch, si->tl, si->ud);
	} else if (!(caps & WL_SEAT_CAPABILITY_TOUCH) && si->touch) {
		if (rel)
			wl_touch_release(si->touch);
		else
			wl_touch_destroy(si->touch);
		si->touch = NULL;
		if (si->gone)
			si->gone(si->ud, WL_SEAT_CAPABILITY_TOUCH);
	}
}
