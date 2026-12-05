// SPDX-License-Identifier: GPL-2.0-or-later
/* Where the planner opens (place.h). */
#include "place.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static bool run_dir(char *out, size_t n)
{
	const char *r = getenv("XDG_RUNTIME_DIR");
	if (!r || r[0] != '/')
		return false;
	return snprintf(out, n, "%s/glassine-planner", r) < (int)n;
}

bool place_path(char *out, size_t n)
{
	char d[1024];
	return run_dir(d, sizeof d) && snprintf(out, n, "%s/place", d) < (int)n;
}

static const char *const KIND[] = { "day", "week", "month" };

bool place_text(const struct place *pl, char *out, size_t n)
{
	if (pl->kind == PLACE_PERIOD) {
		int y, m, d;
		day_to_ymd(pl->per.start, &y, &m, &d);
		return snprintf(out, n, "%s %04d-%02d-%02d", KIND[pl->per.kind], y, m, d) < (int)n;
	}
	if (pl->kind == PLACE_ENTRY && pl->uid[0] && !strpbrk(pl->uid, "\r\n")) {
		int y, m, d;
		day_to_ymd(pl->per.start, &y, &m, &d);
		return snprintf(out, n, "entry %04d-%02d-%02d %s", y, m, d, pl->uid) < (int)n;
	}
	return false;
}

struct place place_parse(const char *line)
{
	struct place none = { PLACE_NONE }, pl = { PLACE_NONE };
	if (!line)
		return none;
	char w[16];
	int y, m, d, end = 0;
	if (sscanf(line, "%15s %d-%d-%d%n", w, &y, &m, &d, &end) != 4 || y < 1970 || y > 9999 || m < 1 || m > 12 || d < 1 ||
	    d > days_in_month(y, m))
		return none;
	struct period day = period_of(P_DAY, day_from_ymd(y, m, d));
	if (line[end] == 0 || line[end] == '\n') {
		for (int k = 0; k < 3; k++)
			if (!strcmp(w, KIND[k])) {
				pl.kind = PLACE_PERIOD;
				pl.per = period_of(k, day.start);
				return pl;
			}
		return none;
	}
	if (!strcmp(w, "entry") && line[end] == ' ') {
		const char *u = line + end + 1;
		size_t l = strcspn(u, "\r\n");
		if (l > 0 && l < sizeof pl.uid && !u[l + strspn(u + l, "\r\n")]) {
			pl.kind = PLACE_ENTRY;
			pl.per = day;
			memcpy(pl.uid, u, l);
			return pl;
		}
	}
	return none;
}

bool place_write(const char *path, const struct place *pl)
{
	char line[PL_UID + 16], tmp[1100], dir[1100];
	if (!place_text(pl, line, sizeof line) || snprintf(tmp, sizeof tmp, "%s.%d", path, (int)getpid()) >= (int)sizeof tmp)
		return false;
	snprintf(dir, sizeof dir, "%s", path);
	char *sl = strrchr(dir, '/');
	if (sl) {
		*sl = 0;
		mkdir(dir, 0700);
	}
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
	if (fd < 0)
		return false;
	size_t l = strlen(line);
	bool ok = write(fd, line, l) == (ssize_t)l && write(fd, "\n", 1) == 1 && close(fd) == 0;
	if (!ok || rename(tmp, path) < 0) {
		unlink(tmp);
		return false;
	}
	return true;
}

struct place place_read(const char *path)
{
	struct place none = { PLACE_NONE };
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
	if (fd < 0)
		return none;
	struct stat st;
	char buf[PL_UID + 32];
	ssize_t n = -1;
	if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == getuid() && st.st_size > 0 && st.st_size < (off_t)sizeof buf)
		n = read(fd, buf, sizeof buf - 1);
	close(fd);
	if (n <= 0)
		return none;
	buf[n] = 0;
	return place_parse(buf);
}

struct entry *place_entry(struct store *s, const struct place *pl)
{
	if (pl->kind != PLACE_ENTRY)
		return NULL;
	for (int i = 0; i < s->n; i++) {
		struct entry *e = s->e[i];
		if (!strcmp(e->uid, pl->uid) && !e->has_rid && !e->series && !e->rule && !e->nrdt)
			return e;
	}
	return NULL;
}

bool place_single(const char *path)
{
	char d[1024], l[1100];
	if (!run_dir(d, sizeof d))
		return true; /* no runtime folder: no one to hand over to */
	mkdir(d, 0700);
	snprintf(l, sizeof l, "%s/lock", d);
	int fd = open(l, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
	if (fd < 0)
		return true;
	if (flock(fd, LOCK_EX | LOCK_NB) == 0)
		return true; /* kept open as long as the process lives */
	close(fd);
	/* another planner runs: it reads the place from the standard file; a place named by another path goes there */
	char std[1100];
	if (path && place_path(std, sizeof std) && strcmp(path, std)) {
		struct place pl = place_read(path);
		if (pl.kind != PLACE_NONE)
			place_write(std, &pl);
	}
	return false;
}
