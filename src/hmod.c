// SPDX-License-Identifier: GPL-2.0-or-later
/* The planner's widgets as Home modules (spec 004), through the public interface only (glassine-home/module.h).
 * One source, built once per widget (HW_KIND: HW_TODAY, HW_WEEK, HW_TODO or HW_MONTH), each with its manifest.
 *
 * It reads the planner's data itself (hdata.h: a snapshot, read again when the files changed), draws it with
 * the planner's own drawing (hdraw.h) and answers a tap with an action that opens the planner at a place
 * (place.h): the place is written to a small file and the file is what the system hands the planner. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glassine-home/module.h>

#include "hdraw.h"
#include "i18n.h"

#ifndef HW_KIND
#error "build with -DHW_KIND=HW_TODAY, HW_WEEK, HW_TODO or HW_MONTH"
#endif

#define PLANNER_APP "org.glassine.Planner"

struct inst {
	const struct ghm_host *host;
	struct hd_snap snap;
	struct look L;
	char voice[32];
	struct hw_areas areas;
	char place[1100];        /* the file a tap writes: what its answer names */
	char (*files)[PATH_MAX]; /* what files() answers */
	const char **fp;
	size_t cap;
};

static enum pkind period_of_setting(const struct inst *in)
{
	const char *p = HW_KIND == HW_TODO ? in->host->setting_str(in->host->ctx, "period") : NULL;
	return p && !strcmp(p, "day") ? P_DAY : p && !strcmp(p, "month") ? P_MONTH : P_WEEK;
}

static void use_voice(struct inst *in, const char *name)
{
	if (strcmp(in->voice, name)) {
		snprintf(in->voice, sizeof in->voice, "%s", name);
		look_init(&in->L, name);
	}
}

static void *m_init(const struct ghm_host *host, char *err, size_t errlen)
{
	struct inst *in = calloc(1, sizeof *in);
	if (!in) {
		snprintf(err, errlen, "out of memory");
		return NULL;
	}
	in->host = host;
	char dir[PATH_MAX];
	hd_data_dir(dir, sizeof dir);
	hd_open(&in->snap, dir);
	hd_read(&in->snap);
	char v[32];
	look_voice_name(v, sizeof v);
	use_voice(in, v);
	if (!place_path(in->place, sizeof in->place))
		in->place[0] = 0;
	return in;
}

static void m_destroy(void *p)
{
	struct inst *in = p;
	hd_close(&in->snap);
	hw_areas_free(&in->areas);
	free(in->files);
	free(in->fp);
	free(in);
}

static struct hw_card card_of(struct inst *in, UiGc *g)
{
	return (struct hw_card){ .kind = HW_KIND, .snap = &in->snap, .today = day_today(), .period = period_of_setting(in),
				 .L = &in->L, .g = g, .areas = &in->areas };
}

static void m_draw(void *p, const struct ghm_draw *d)
{
	struct inst *in = p;
	use_voice(in, d->voice->name);
	hw_areas_clear(&in->areas);
	struct hw_card c = card_of(in, d->gc);
	c.head = (struct hw_rect){ d->head.x, d->head.y, d->head.w, d->head.h };
	c.body = (struct hw_rect){ d->body.x, d->body.y, d->body.w, d->body.h };
	c.edit = d->edit;
	hw_draw(&c);
	for (int i = 0; i < in->areas.n; i++) {
		const struct hw_area *a = &in->areas.a[i];
		d->hit(d->hit_ctx, (struct ghm_rect){ a->r.x, a->r.y, a->r.w, a->r.h }, a->radius, 0);
	}
}

static bool m_preferred(void *p, double body_w, double *body_h)
{
	struct inst *in = p;
	UiGc g = { NULL, 0, in->L.uv };
	struct hw_card c = card_of(in, &g);
	*body_h = hw_preferred(&c, body_w);
	return true;
}

/* The card's title in the device's language (the manifest's name is English); false: the name. */
static bool m_title(void *p, char *buf, size_t len)
{
	const char *en = HW_KIND == HW_TODAY ? N_("Today") : HW_KIND == HW_WEEK ? N_("This week") : HW_KIND == HW_TODO ? N_("To-dos") : N_("Month");
	const char *t = tr(en);
	if (!strcmp(t, en))
		return false;
	snprintf(buf, len, "%s", t);
	return true;
}

static struct ghm_action m_tap(void *p, double x, double y)
{
	struct inst *in = p;
	struct ghm_action none = { GHM_NONE, NULL, NULL, NULL };
	struct place pl = hw_areas_at(&in->areas, x, y);
	if (pl.kind == PLACE_NONE || !in->place[0] || !place_write(in->place, &pl))
		return none;
	return (struct ghm_action){ GHM_OPEN_APP, PLANNER_APP, in->place, NULL };
}

static void m_wake(void *p, unsigned trigger)
{
	struct inst *in = p;
	hd_read(&in->snap); /* only when the files changed; the day is read at every draw */
}

static size_t m_files(void *p, const char **paths, size_t max)
{
	struct inst *in = p;
	if (in->cap < max) {
		char (*f)[PATH_MAX] = realloc(in->files, max * sizeof *f);
		if (f)
			in->files = f;
		const char **q = realloc(in->fp, max * sizeof *q);
		if (q)
			in->fp = q;
		if (!f || !q)
			return 0;
		in->cap = max;
	}
	size_t n = hd_files(in->snap.dir, in->files, max);
	for (size_t i = 0; i < n; i++)
		paths[i] = in->files[i];
	return n;
}

static const struct ghm_module mod = {
	.abi_major = GHM_ABI_MAJOR,
	.abi_minor = GHM_ABI_MINOR,
	.size = sizeof(struct ghm_module),
	.init = m_init,
	.destroy = m_destroy,
	.draw = m_draw,
	.tap = m_tap,
	.wake = m_wake,
	.files = m_files,
	.preferred = m_preferred,
	.title = m_title,
};

__attribute__((visibility("default"))) const struct ghm_module *ghm_module_entry(void)
{
	return &mod;
}
