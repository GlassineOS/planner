// SPDX-License-Identifier: GPL-2.0-or-later
// The interface's words in the device's language (i18n.h); the reader is GlassineOS/home's.
#include "i18n.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct { char *b; uint32_t len, n, from, to; } i18n;

static uint32_t i18n_u32(uint32_t o)
{
    const unsigned char *p = (const unsigned char *)i18n.b + o;
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}
/* text i of a table; NULL: the file is damaged there */
static const char *i18n_at(uint32_t table, uint32_t i)
{
    uint32_t l = i18n_u32(table + i * 8), o = i18n_u32(table + i * 8 + 4);
    return o < i18n.len && l < i18n.len - o && !i18n.b[o + l] ? i18n.b + o : NULL;
}
static const char *i18n_find(const char *key)
{
    for (uint32_t lo = 0, hi = i18n.n; lo < hi; ) {     /* (the tables are sorted) */
        uint32_t m = lo + (hi - lo) / 2;
        const char *k = i18n_at(i18n.from, m);
        int c = k ? strcmp(key, k) : -1;
        if (!c) { const char *t = i18n_at(i18n.to, m); return t && *t ? t : NULL; }
        if (c < 0) hi = m; else lo = m + 1;
    }
    return NULL;
}
static void i18n_load(void);
static bool loaded;

const char *tr(const char *s) { if (!loaded) i18n_load(); const char *t = *s ? i18n_find(s) : NULL; return t ? t : s; }
const char *i18n_ctx(const char *key, const char *s) { if (!loaded) i18n_load(); const char *t = i18n_find(key); return t ? t : s; }

/* the language of the session's file, else of the environment ("de_DE.UTF-8"), and its
 * catalogue; read once, a change shows when the planner (or Home,
 * for its widgets) starts again */
static void i18n_load(void)
{
    loaded = true;
    const char *file = getenv("GLASSINE_LOCALE_FILE"), *dir = getenv("GLASSINE_LOCALEDIR");
    char l[256], p[512], full[24] = "", lang[8];
    free(i18n.b);
    memset(&i18n, 0, sizeof i18n);
    FILE *f = fopen(file ? file : "/etc/profile.d/glassine-locale.sh", "re");
    while (f && fgets(l, sizeof l, f)) sscanf(l, "export LANG=%23[A-Za-z0-9_.@-]", full);
    if (f) fclose(f);
    if (!full[0]) {
        const char *v = getenv("LC_ALL");
        if (!v || !*v) v = getenv("LC_MESSAGES");
        if (!v || !*v) v = getenv("LANG");
        snprintf(full, sizeof full, "%s", v ? v : "");
    }
    snprintf(lang, sizeof lang, "%.*s", (int)strspn(full, "abcdefghijklmnopqrstuvwxyz"), full);
    if (!lang[0] || !strcmp(lang, "en")) return;
    snprintf(p, sizeof p, "%s/%s/LC_MESSAGES/glassine-planner.mo", dir ? dir : "/usr/share/locale", lang);
    if (!(f = fopen(p, "rbe"))) return;
    long n = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
    if (n >= 28 && n < 1 << 24 && (i18n.b = malloc(n)) && !fseek(f, 0, SEEK_SET) && fread(i18n.b, 1, n, f) == (size_t)n) {
        i18n.len = n;
        i18n.n = i18n_u32(8); i18n.from = i18n_u32(12); i18n.to = i18n_u32(16);
        const uint32_t room = i18n.len - 8;
        if (i18n_u32(0) != 0x950412de || i18n.from > room || i18n.to > room || i18n.n > (i18n.len - i18n.from) / 8 || i18n.n > (i18n.len - i18n.to) / 8) i18n.n = 0;
    }
    fclose(f);
}

/* strftime, with the days' and months' names in the interface's language; the format is a text
 * of the interface too when a date is in it: _("%-d %b") */
void i18n_date(char *out, size_t n, const char *fmt, const struct tm *tm)
{
    static const char *const D[7][2] = { { N_("Sun"), N_("Sunday") }, { N_("Mon"), N_("Monday") }, { N_("Tue"), N_("Tuesday") }, { N_("Wed"), N_("Wednesday") },
        { N_("Thu"), N_("Thursday") }, { N_("Fri"), N_("Friday") }, { N_("Sat"), N_("Saturday") } };
    static const char *const M[12][2] = { { N_("Jan"), N_("January") }, { N_("Feb"), N_("February") }, { N_("Mar"), N_("March") }, { N_("Apr"), N_("April") },
        { N_("May"), N_("May") }, { N_("Jun"), N_("June") }, { N_("Jul"), N_("July") }, { N_("Aug"), N_("August") }, { N_("Sep"), N_("September") },
        { N_("Oct"), N_("October") }, { N_("Nov"), N_("November") }, { N_("Dec"), N_("December") } };
    char f[256];
    size_t o = 0;
    for (const char *p = fmt; *p && o < sizeof f - 1; p++) {
        const char *w = NULL;
        if (*p == '%' && p[1] && strchr("aAbB", p[1])) w = p[1] < 'a' ? (p[1] == 'A' ? D[tm->tm_wday][1] : M[tm->tm_mon][1]) : p[1] == 'a' ? D[tm->tm_wday][0] : M[tm->tm_mon][0];
        if (w) { o += snprintf(f + o, sizeof f - o, "%s", tr(w)); p++; if (o > sizeof f - 1) o = sizeof f - 1; }
        else { f[o++] = *p; if (*p == '%' && p[1] && o < sizeof f - 1) f[o++] = *++p; }
    }
    f[o] = 0;
    if (!strftime(out, n, f, tm)) out[0] = 0;
}
