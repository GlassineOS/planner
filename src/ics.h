/* SPDX-License-Identifier: GPL-2.0-or-later
 * A change put into an iCalendar object's own text (RFC 5545): what the change doesn't touch
 * stays byte for byte as it was. No store, no model. */
#ifndef PL_ICS_H
#define PL_ICS_H

/* a planner's own line in a rendered component, naming it across renderings (never written) */
#define ICS_TAG "X-GLASSINE-TAG"

/* target with the difference from base to cur applied: each property (and VALARM) that differs
 * between them changed in target's component of the same kind, UID and RECURRENCE-ID (base and
 * cur are matched by ICS_TAG when they have it), its other lines, parameters, components, time
 * zones and folding kept. A component cur has and base doesn't is added (with the time zones it
 * newly names), one base has and cur doesn't goes. X-GLASSINE-* properties of a component that
 * changed are cur's. stamp (UTC, "20270101T120000Z"): a changed component's DTSTAMP, and its
 * LAST-MODIFIED when it has one; its SEQUENCE, when it has one and no ORGANIZER, goes up with
 * its times. NULL: they stay. base NULL: cur is laid over the components of target it shares,
 * which keep the properties cur doesn't name.
 * Allocated; NULL when target isn't an object the change fits into */
char *ics_patch(const char *target, const char *base, const char *cur, const char *stamp);

#endif
