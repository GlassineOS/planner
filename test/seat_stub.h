/* SPDX-License-Identifier: GPL-2.0-or-later */
/* test_seat's compositor (seat_stub.c): apart from the client, as the server's and the client's headers don't mix */
#ifndef PL_SEAT_STUB_H
#define PL_SEAT_STUB_H

#include <stdint.h>

struct stub;
/* the compositor's end of a socket pair, its seat starting with caps */
struct stub *stub_new(int fd, uint32_t caps);
/* what the client asked is answered, what was sent goes out */
void stub_pump(struct stub *s);
/* the seat's capabilities change: the objects of one that goes are inert from now on */
void stub_caps(struct stub *s, uint32_t caps);
/* a finger put down on the client's last surface, moved, lifted (touch id); a button pressed: sent to every live
 * object; each returns how many got it */
int stub_touch_down(struct stub *s, int32_t id, double x, double y);
int stub_touch_motion(struct stub *s, int32_t id, double x, double y);
int stub_touch_up(struct stub *s, int32_t id);
int stub_button(struct stub *s);
void stub_free(struct stub *s);

#endif
