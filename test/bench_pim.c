/* SPDX-License-Identifier: GPL-2.0-or-later
 * How long a start takes against a running glassine-pim (test/pim-bench.sh; not part of
 * check): until the first event is there, until the store has been read, and what the
 * planner's thread spent of it. */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../src/pim.h"

static double ms(clockid_t c)
{
	struct timespec t;
	clock_gettime(c, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
	struct store s;
	double t0 = ms(CLOCK_MONOTONIC), c0 = ms(CLOCK_THREAD_CPUTIME_ID), first = -1, all = -1;
	int want = argc > 2 ? atoi(argv[2]) : 0;
	store_init(&s, argv[1]);
	struct pim *p = pim_open(&s, argv[1]);
	if (!p)
		return 1;
	store_load(&s);
	double worst = 0;
	while (!pim_ready(p) && ms(CLOCK_MONOTONIC) - t0 < 300000) {
		if (s.n && first < 0)
			first = ms(CLOCK_MONOTONIC) - t0;
		if (want && s.n >= want && all < 0)
			all = ms(CLOCK_MONOTONIC) - t0;
		struct pollfd f = { pim_fd(p), POLLIN, 0 };
		poll(&f, 1, 100);
		double a = ms(CLOCK_MONOTONIC);
		pim_dispatch(p);
		a = ms(CLOCK_MONOTONIC) - a;
		worst = a > worst ? a : worst;
	}
	if (s.n && first < 0)
		first = ms(CLOCK_MONOTONIC) - t0;
	if (want && s.n >= want && all < 0)
		all = ms(CLOCK_MONOTONIC) - t0;
	printf("first event %.0f ms, all %d %.0f ms, store read %.0f ms, planner's thread %.0f ms cpu, longest dispatch %.0f ms\n", first,
	       s.n, all, ms(CLOCK_MONOTONIC) - t0, ms(CLOCK_THREAD_CPUTIME_ID) - c0, worst);
	fflush(stdout);
	pim_close(p);
	store_free(&s);
	return 0;
}
