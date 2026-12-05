/* SPDX-License-Identifier: GPL-2.0-or-later
 * The person's store (GlassineOS/pim, spec 002): the planner as one of its clients. The
 * account service on the session bus (org.glassine.Pim1.Store: GetAccess, ListCollections,
 * GetDefaults, the Changed, CollectionsChanged and DefaultsChanged signals; Accounts for the
 * calendars' names of where they are) and the store's local CalDAV server. The bus and the
 * HTTP requests are a thread's; the store is changed only by pim_dispatch, on the caller's
 * thread. Without the account service on the bus the planner keeps its own file. */
#ifndef PL_PIM_H
#define PL_PIM_H
#include <stdbool.h>
#include "store.h"

struct pim;

/* the person's store, when the session has its account service (activatable or running;
 * GLASSINE_PLANNER_PIM=off: never). It sets s->pim and the save that hands entries over, so
 * it comes before store_load. datadir: where its outbox is kept (beside the journals).
 * NULL: no store on this session, the planner's own file */
struct pim *pim_open(struct store *s, const char *datadir);
/* readable when something came from the store */
int pim_fd(const struct pim *p);
/* what came from the store into s (call it when the pen pauses: an entry never changes
 * while it is written); returns PIM_* of what changed */
enum { PIM_ENTRIES = 1, PIM_CALENDARS = 2, PIM_SAVE = 4, PIM_GONE = 8 };
int pim_dispatch(struct pim *p);
/* the entry whose page is open (0: none): deleted elsewhere, it stays until the person
 * answers, and pim_dispatch says PIM_GONE (spec 002 FR-015) */
void pim_watch(struct pim *p, uint32_t id);
/* the answer: Keep it (written again as it is on the page, with the next save) or Close (it
 * goes) */
void pim_gone_answer(struct pim *p, bool keep);
/* where new entries of a kind go (0 events, 1 to-dos and priorities, 2 notes and habit marks):
 * the store's default for every client (Store.SetDefault; spec 002 FR-002) */
void pim_set_default(struct pim *p, int kind, const char *href);
/* the store has been read once since start (before that, saves wait in the journal) */
bool pim_ready(const struct pim *p);
/* the store refused to take a new object of this UID (not offered again in this run) */
bool pim_refused_uid(const struct pim *p, const char *uid);
/* nothing waits to be sent (tests) */
bool pim_idle(const struct pim *p);
void pim_close(struct pim *p);

#endif
