// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – health record (0.7.3, ADR-0021, rules in
 * sh_health.h). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Záznam o zdraví Nana: čtení a zápis souboru (zámek mezi mm_miner a core_miner, zápis
 *     přes dočasný soubor), počty za den, popis pro stránku.
 */
#include "sh_health.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

int sh_diary_event(const char *kind, const char *detail) __attribute__((weak)); /* sh_diary.c */

static const char *const g_names[SH_H_KINDS] = { "start", "unclean", "chip", "gave", "wifi", "boot",
    "safety" };

const char *sh_health_kind_name(int kind)
{
    return kind >= 0 && kind < SH_H_KINDS ? g_names[kind] : "?";
}

/* ---- pure --------------------------------------------------------------------------- */

long sh_health_date(time_t t)
{
    struct tm tm;
    if (!localtime_r(&t, &tm))
        return 0;
    return (long)(tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
}

/* the detail on one line, without brackets (the page parses " LAST[..]") */
static void clean(char *out, size_t cap, const char *in)
{
    size_t n = 0;
    for (; in && *in && n + 1 < cap; in++) {
        char c   = *in;
        out[n++] = c == '['                             ? '('
                : c == ']'                              ? ')'
                : (c == '\n' || c == '\r' || c == '\t') ? ' '
                                                        : c;
    }
    out[n] = '\0';
}

void sh_health_parse(const char *text, sh_health *h)
{
    memset(h, 0, sizeof *h);
    for (const char *p = text; p && *p;) {
        const char *eol = strchr(p, '\n');
        size_t      len = eol ? (size_t)(eol - p) : strlen(p);
        char        line[256], name[16];
        long        total, day, today, last;
        int         used = 0;
        if (len < sizeof line && *p != '#') {
            memcpy(line, p, len);
            line[len] = '\0';
            if (sscanf(line, "%15s %ld %ld %ld %ld %n", name, &total, &day, &today, &last, &used) ==
                    5) {
                for (int k = 0; k < SH_H_KINDS; k++) {
                    if (strcmp(name, g_names[k]) || total < 0 || today < 0)
                        continue;
                    h->e[k].total = total;
                    h->e[k].day   = day;
                    h->e[k].today = today;
                    h->e[k].last  = last;
                    clean(h->e[k].detail, sizeof h->e[k].detail, line + used);
                }
            }
        }
        p = eol ? eol + 1 : p + len;
    }
}

int sh_health_format(const sh_health *h, char *buf, size_t cap)
{
    size_t o = 0;
    int    r = snprintf(buf, cap,
               "# SolarHash – zdraví Nana (ADR-0021): druh celkem den dnes "
                  "poslední(unix) důvod\n");
    if (r < 0 || (size_t)r >= cap)
        return -1;
    o = (size_t)r;
    for (int k = 0; k < SH_H_KINDS; k++) {
        const sh_health_ent *e = &h->e[k];
        r = snprintf(buf + o, cap - o, "%s %ld %ld %ld %ld %s\n", g_names[k], e->total, e->day,
                e->today, e->last, e->detail);
        if (r < 0 || (size_t)r >= cap - o)
            return -1;
        o += (size_t)r;
    }
    return 0;
}

void sh_health_add(sh_health *h, int kind, const char *detail, time_t now)
{
    if (kind < 0 || kind >= SH_H_KINDS)
        return;
    sh_health_ent *e = &h->e[kind];
    long           d = sh_health_date(now);
    if (e->day != d) {
        e->day   = d;
        e->today = 0;
    }
    e->total++;
    e->today++;
    e->last = (long)now;
    clean(e->detail, sizeof e->detail, detail ? detail : "");
}

long sh_health_today(const sh_health *h, int kind, time_t now)
{
    if (kind < 0 || kind >= SH_H_KINDS)
        return 0;
    return h->e[kind].day == sh_health_date(now) ? h->e[kind].today : 0;
}

int sh_health_describe(const sh_health *h, time_t now, char *buf, size_t cap)
{
    size_t o = 0;
    int    r = snprintf(buf, cap, " HEALTH[");
    if (r < 0 || (size_t)r >= cap)
        return -1;
    o = (size_t)r;
    for (int k = 0; k < SH_H_KINDS; k++) {
        r = snprintf(buf + o, cap - o, "%s%s %ld/%ld", k ? " " : "", g_names[k],
                sh_health_today(h, k, now), h->e[k].total);
        if (r < 0 || (size_t)r >= cap - o)
            return -1;
        o += (size_t)r;
    }
    if (o + 1 >= cap)
        return -1;
    buf[o++] = ']';
    buf[o]   = '\0';
    /* the three most recent events, newest first, the detail at most 60 bytes. 0.7.5: what does
     * not fit is cut – the detail first, then the older events (the setter answer has 127 bytes:
     * MC_API_SET_REASON_CAP in mc_api_setter.c; 0.7.3/0.7.4 gave nothing at all once a long
     * "unclean" detail was in the record) */
    int shown[SH_H_KINDS] = { 0 };
    for (int n = 0; n < 3; n++) {
        int b = -1;
        for (int k = 0; k < SH_H_KINDS; k++)
            if (!shown[k] && h->e[k].last > 0 && (b < 0 || h->e[k].last >= h->e[b].last))
                b = k; /* same second: the later kind ("gave" after "chip") */
        if (b < 0)
            break;
        shown[b] = 1;
        char head[48];
        int  hn = snprintf(head, sizeof head, " LAST[%s %ld", g_names[b], h->e[b].last);
        if (hn < 0 || (size_t)hn + 2 > cap - o) /* head, "]" and the end */
            break;
        size_t room = cap - o - (size_t)hn - 2; /* bytes for " " + detail */
        int    dn   = (int)strlen(h->e[b].detail);
        if (dn > 60)
            dn = 60;
        if ((size_t)dn + 1 > room)
            dn = room > 1 ? (int)room - 1 : 0;
        while (dn > 0 && ((unsigned char)h->e[b].detail[dn] & 0xC0) == 0x80)
            dn--; /* never half a UTF-8 character ("–") */
        if (dn > 0)
            r = snprintf(buf + o, cap - o, "%s %.*s]", head, dn, h->e[b].detail);
        else
            r = snprintf(buf + o, cap - o, "%s]", head);
        if (r < 0 || (size_t)r >= cap - o)
            break;
        o += (size_t)r;
    }
    return 0;
}

/* ---- the file ------------------------------------------------------------------------ */

static int lock_take(void)
{
    int fd = open(SH_HEALTH_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    if (flock(fd, LOCK_EX) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void lock_drop(int fd)
{
    if (fd >= 0) {
        flock(fd, LOCK_UN);
        close(fd);
    }
}

static int load_unlocked(sh_health *h)
{
    char  text[2048];
    FILE *f = fopen(SH_HEALTH_FILE, "re");
    memset(h, 0, sizeof *h);
    if (!f)
        return errno == ENOENT ? 0 : -1; /* none yet = all 0 */
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    sh_health_parse(text, h);
    return 0;
}

static int save_unlocked(const sh_health *h)
{
    char text[2048], tmp[sizeof SH_HEALTH_FILE + 8];
    if (sh_health_format(h, text, sizeof text) != 0)
        return -1;
    snprintf(tmp, sizeof tmp, "%s.tmp", SH_HEALTH_FILE);
    FILE *f  = fopen(tmp, "we");
    int   ok = f && fputs(text, f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (f)
        ok &= fclose(f) == 0;
    if (!ok || rename(tmp, SH_HEALTH_FILE) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int sh_health_load(sh_health *h)
{
    int fd = lock_take();
    int r  = load_unlocked(h);
    lock_drop(fd);
    return r;
}

int sh_health_event(int kind, const char *detail)
{
    sh_health h;
    int       fd = lock_take();
    int       r  = -1;
    if (load_unlocked(&h) == 0) {
        sh_health_add(&h, kind, detail, time(NULL));
        r = save_unlocked(&h);
    }
    lock_drop(fd);
    if (sh_diary_event) /* krok 211: every one of them with its time in the diary */
        (void)sh_diary_event(sh_health_kind_name(kind), detail);
    return r;
}

long sh_health_count_today(int kind)
{
    sh_health h;
    if (sh_health_load(&h) != 0)
        return -1;
    return sh_health_today(&h, kind, time(NULL));
}

int sh_health_clear(void)
{
    sh_health h;
    int       fd = lock_take();
    memset(&h, 0, sizeof h);
    int r = save_unlocked(&h);
    lock_drop(fd);
    return r;
}

static unsigned g_boot_reason; /* 0.8.4: MC_BOOTBY_* of this start, 0 unknown */
static int      g_pover_boot;  /* ADR-0045: this start follows the 155 W restart */

void sh_health_boot_reason(unsigned reason)
{
    g_boot_reason = reason;
}

/* the firmware's own restart: web or API reboot, firmware update, the 155 W protection */
static const char *planned_restart(unsigned reason)
{
    if (g_pover_boot)
        return "mm_miner started after the 155 W restart";
    return reason == SH_BOOTBY_UPGRADE ? "mm_miner started after a firmware update"
            : reason == SH_BOOTBY_WEB  ? "mm_miner started after a restart from the web page"
            : reason == SH_BOOTBY_API  ? "mm_miner started after a restart from the API"
                                       : NULL;
}

/* first call: the mark (the unclean end is known from it, so it is read before); every call
 * until done: the two lines, once the clock is right or after SH_HEALTH_CLOCK_WAIT_S */
int sh_health_boot_at(time_t now, long mono_s)
{
    static int  state; /* 0 first call, 1 waiting for the clock, 2 written */
    static int  unclean;
    static long first_s;
    if (state == 2)
        return 1;
    if (state == 0) {
        state   = 1;
        first_s = mono_s;
        unclean = access(SH_HEALTH_RUNNING, F_OK) == 0;
        if (access(SH_HEALTH_POVER_MARK, F_OK) == 0) { /* ADR-0045 */
            g_pover_boot = 1;
            unlink(SH_HEALTH_POVER_MARK);
        }
        if (!unclean) { /* the mark, on the flash before anything else can cut the power */
            int fd = open(SH_HEALTH_RUNNING, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
            if (fd >= 0) {
                (void)fsync(fd);
                close(fd);
            }
        }
    }
    if (now < SH_HEALTH_CLOCK_OK && mono_s - first_s < SH_HEALTH_CLOCK_WAIT_S)
        return 0;
    state = 2;
    sh_health h;
    int       fd = lock_take();
    if (load_unlocked(&h) == 0) {
        const char *planned = planned_restart(g_boot_reason);
        if (unclean && !planned)
            sh_health_add(&h, SH_H_UNCLEAN,
                    "the run before ended without a stop (power cut, "
                    "crash or hard reset)",
                    now);
        sh_health_add(&h, SH_H_START, planned ? planned : "mm_miner started", now);
        save_unlocked(&h);
    }
    lock_drop(fd);
    return 1;
}

void sh_health_boot(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    (void)sh_health_boot_at(time(NULL), (long)ts.tv_sec);
}
