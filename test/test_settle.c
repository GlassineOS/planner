// SPDX-License-Identifier: GPL-2.0-or-later
/* When the page is laid out again (FR-046): a pen tap on a control (the bar, a date, a
 * popover) at once, also right after writing; the writing's own relayout only after the
 * pen's pause, and a tap that asks for nothing doesn't bring it forward. */
#include "../src/settle.h"
#include "t.h"

#define PAUSE 1200

int main(void)
{
	struct settle s = { 0 };
	/* nothing asked: nothing due */
	CHECK(!settle_due(&s, false, 5000, 0, PAUSE));

	/* writing asks (a new row): not while the pen is down, nor within the pause */
	s.asked = true;
	CHECK(!settle_due(&s, true, 1000, 0, PAUSE));
	CHECK(!settle_due(&s, false, 1100, 1000, PAUSE));
	CHECK(s.asked);
	/* after the pause: due once */
	CHECK(settle_due(&s, false, 2200, 1000, PAUSE));
	CHECK(!s.asked);
	CHECK(!settle_due(&s, false, 2300, 1000, PAUSE));

	/* a pen tap on the bar (next day) 100 ms after the pen lifted from a word: at once */
	settle_tap_begin(&s);
	s.asked = true; /* the tap's action: relayout_later() */
	CHECK(settle_tap_end(&s));
	settle_done(&s);
	CHECK(!s.asked);
	CHECK(!settle_due(&s, false, 5000, 1000, PAUSE)); /* and no second relayout later */

	/* writing asked, then a tap on a control: the tap lays out everything, at once */
	s.asked = true;
	settle_tap_begin(&s);
	CHECK(!s.asked);
	s.asked = true;
	CHECK(settle_tap_end(&s));
	settle_done(&s);
	CHECK(!s.asked);

	/* writing asked, then a tap that asks for nothing (a dot beside a field): the writing's
	 * relayout keeps its pause */
	s.asked = true;
	settle_tap_begin(&s);
	CHECK(!settle_tap_end(&s));
	CHECK(s.asked);
	CHECK(!settle_due(&s, false, 1500, 1000, PAUSE));
	CHECK(settle_due(&s, false, 2300, 1000, PAUSE));

	/* a layout for another reason (a sync took entries in) answers a relayout asked before it: no second one at the
	 * pause. While writing, the relayout keeps waiting for the pause */
	s.asked = true;
	settle_laid(&s, false);
	CHECK(!s.asked);
	CHECK(!settle_due(&s, false, 9000, 1000, PAUSE));
	s.asked = true;
	settle_laid(&s, true); /* the pen is down, or a title is being written */
	CHECK(s.asked);
	CHECK(settle_due(&s, false, 2300, 1000, PAUSE));
	s.asked = false, s.held = true; /* kept from before a tap; the layout shows it all */
	settle_laid(&s, false);
	CHECK(!s.held && !s.asked);
	/* a change asked after that layout is a new one */
	s.asked = true;
	CHECK(settle_due(&s, false, 9500, 1000, PAUSE));

	/* the layouts a run of events costs: a relayout asked while the page is not being written, then a sync's own
	 * layout before the pause. Before: both ran (the second at the pause, nothing changed); now one */
	{
		int old_n = 0, new_n = 0;
		for (int mode = 0; mode < 2; mode++) {
			struct settle t = { 0 };
			t.asked = true; /* a card opened by the pen: relayout_later() */
			int lay = 1;    /* the sync's layout, before the pause */
			if (mode)
				settle_laid(&t, false);
			if (settle_due(&t, false, 3000, 1000, PAUSE))
				lay++;
			if (mode)
				new_n = lay;
			else
				old_n = lay;
		}
		CHECK_INT(old_n, 2);
		CHECK_INT(new_n, 1);
	}

	/* the pause between two strokes (FR-018): by the pen's times when both came the same way */
	CHECK(!settle_paused(true, 2100, 1000, 9000, 1000, PAUSE));
	CHECK(settle_paused(true, 2300, 1000, 1100, 1000, PAUSE)); /* a busy planner: the pen's time */
	CHECK(!settle_paused(true, 5, 0xfffffc00u, 1, 0, PAUSE));   /* across the wrap: 1029 ms */
	CHECK(settle_paused(true, 300, 0xfffffc00u, 1, 0, PAUSE));  /* 1324 ms */
	CHECK(!settle_paused(true, 1000, 2000, 1, 0, PAUSE));       /* out of order: not a pause */
	CHECK(settle_paused(true, 0, 1000, 2300, 1000, PAUSE));     /* no time: the planner's clock */
	CHECK(!settle_paused(true, 2300, 0, 1500, 1000, PAUSE));
	CHECK(settle_paused(false, 1100, 1000, 2300, 1000, PAUSE)); /* another way: the planner's clock */
	CHECK(!settle_paused(false, 9000, 1000, 1500, 1000, PAUSE));

	/* a tap that asks for nothing, nothing asked before: nothing asked after */
	settle_tap_begin(&s);
	CHECK(!settle_tap_end(&s));
	CHECK(!s.asked);
	return t_done("settle");
}
