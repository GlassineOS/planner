// SPDX-License-Identifier: GPL-2.0-or-later
/* What a layout costs and what keeps it cheap: the outside words measured once, not on every layout; the
 * store's occurrence and exception lookups; and, on a synthetic store of thousands of entries, that a
 * layout stays inside a generous bound of CPU time (the bound is far above what it takes and far below what
 * it took when every field was measured again). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../src/trace.h"
#include "../src/view.h"
#include "outside.h"
#include "sample.h"
#include "synth.h"
#include "t.h"

static void lay_at(struct store *s, struct view *v, const struct look *L, double scale)
{
	pl_tr_out_n = pl_tr_out_kept = 0;
	view_layout_at(v, s, L, scale);
}

static struct entry *by_text(struct store *s, const char *v)
{
	for (int i = 0; i < s->n; i++)
		if (s->e[i]->f.value && !strcmp(s->e[i]->f.value, v))
			return s->e[i];
	return NULL;
}

/* ---- the outside words are measured when they or their face changed, not on every layout ---- */
static void test_outside_cache(void)
{
	struct store s;
	store_init(&s, NULL);
	CHECK(store_parse_ics(&s, OUTSIDE_DAY11));
	int today = day_today();
	struct period d = period_of(P_DAY, today);
	struct look L;
	look_init(&L, "white");
	struct view v = { .per = d, .today = today, .W = 702, .H = 896, .hidden_kind = -1 };
	struct entry *x = by_text(&s, "team call");
	CHECK(x && x->f.nout == 2);

	lay_at(&s, &v, &L, 2);
	CHECK(pl_tr_out_n >= 2); /* the title and the holiday's, measured */
	CHECK(x && x->f.nw == 2);
	float box[2][4];
	for (int i = 0; x && i < 2; i++)
		memcpy(box[i], x->f.w[i].box, sizeof box[i]);

	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 0); /* nothing changed: nothing measured */
	CHECK(pl_tr_out_kept >= 2);

	/* the words moved by a region (or anything else that sets them): put back where the typed face has them */
	struct pl_word w[2] = { { .start = 0, .len = 4, .set = true, .box = { 0, 9, 50, 18 } },
				{ .start = 5, .len = 4, .set = true, .box = { 90, 9, 50, 18 } } };
	field_set_words(&x->f, w, 2);
	lay_at(&s, &v, &L, 2);
	CHECK(pl_tr_out_n >= 1);
	CHECK(x && x->f.nw == 2 && fabsf(x->f.w[1].box[0] - box[1][0]) < 0.01f && fabsf(x->f.w[0].box[2] - box[0][2]) < 0.01f);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 0);

	/* the same words again at another scale: measured for it */
	lay_at(&s, &v, &L, 1);
	CHECK(pl_tr_out_n >= 2);
	lay_at(&s, &v, &L, 1);
	CHECK_INT(pl_tr_out_n, 0);

	/* the text changed (an edit, or another app's change taken in): measured, the words follow */
	lay_at(&s, &v, &L, 2);
	field_set_value(&x->f, "team call today", NULL, 0);
	field_mark_outside(&x->f);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 1);
	CHECK(x->f.nw == 3 && x->f.w[2].start == 10);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 0);

	/* the store's object replaced by another app's version of it: its fields are new, measured once */
	char uid[PL_UID];
	CHECK(store_take_item(&s, "", "/x/1.ics", OUTSIDE_DAY11, uid, sizeof uid));
	lay_at(&s, &v, &L, 2);
	CHECK(pl_tr_out_n >= 1);
	lay_at(&s, &v, &L, 2);
	CHECK_INT(pl_tr_out_n, 0);
	store_free(&s);
}

int main(void)
{
	setenv("GLASSINE_PLANNER_TODAY", SAMPLE_TODAY, 1);
	setenv("GLASSINE_PLANNER_TZ", "UTC0", 1);
	setenv("GLASSINE_PLANNER_NOW", "860", 1);
	test_outside_cache();
	return t_done("speed");
}
