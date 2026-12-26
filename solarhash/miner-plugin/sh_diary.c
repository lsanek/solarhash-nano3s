// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the diary of the Nano: sums, alerts that last
 * and the files (1.0.2, krok 211, ADR-0079). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Deník Nana: součty za minutu, výstrahy, které trvají, a soubory na flash.
 */
#include "sh_diary.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#define CLOCK_SET 1767225600L /* 1. 1. 2026, as SH_HEALTH_CLOCK_OK */

void sh_diary_add(sh_diary_acc *a, const sh_diary_now *n)
{
    if (!a->n++) {
        a->vin_min  = 0;
        a->wifi_min = -1;
    }
    a->ths += n->ths_x100;
    if (n->tmax > a->tmax)
        a->tmax = n->tmax;
    if (n->wifi_q >= 0 && (a->wifi_min < 0 || n->wifi_q < a->wifi_min))
        a->wifi_min = n->wifi_q;
    if (n->w < 0)
        return;
    a->pn++;
    a->w += n->w;
    if (n->w > a->w_max)
        a->w_max = n->w;
    if (n->vin_mv > 0 && (!a->vin_min || n->vin_mv < a->vin_min))
        a->vin_min = n->vin_mv;
    a->rail  = n->rail;
    a->pll   = n->pll;
    a->fan   = n->fan;
    a->state = n->state;
}

int sh_diary_err(const sh_light_in *in)
{
    uint64_t p = 0, f = 0;
    for (int i = 0; i < in->chips && i < SH_LIGHT_CHIPS; i++) {
        p += in->pass[i];
        f += in->fail[i];
    }
    return p + f ? (int)(f * 10000u / (p + f)) : -1;
}

static int has(const sh_light_keys *k, const char *key)
{
    for (int i = 0; k && i < k->n; i++)
        if (!strcmp(k->k[i], key))
            return 1;
    return 0;
}

static void alert_seen(sh_diary_alerts *d, const char *key, uint64_t now_ms)
{
    int n = (int)(sizeof d->a / sizeof d->a[0]), slot = -1;
    for (int i = 0; i < n; i++) {
        if (!strcmp(d->a[i].k, key))
            return;
        if (slot < 0 && !d->a[i].k[0])
            slot = i;
    }
    if (slot < 0)
        return;
    snprintf(d->a[slot].k, sizeof d->a[slot].k, "%s", key);
    d->a[slot].since = now_ms;
    d->a[slot].lit   = 1;
    d->a[slot].told  = 0;
}

int sh_diary_alert(sh_diary_alerts *d, const sh_light_keys *warn, const sh_light_keys *caut,
        uint64_t now_ms, const char **kind, char *key, size_t cap)
{
    for (int i = 0; i < warn->n; i++)
        alert_seen(d, warn->k[i], now_ms);
    for (int i = 0; i < caut->n; i++)
        alert_seen(d, caut->k[i], now_ms);
    for (size_t i = 0; i < sizeof d->a / sizeof d->a[0]; i++) {
        if (!d->a[i].k[0])
            continue;
        int w = has(warn, d->a[i].k), lit = w || has(caut, d->a[i].k);
        if (lit != d->a[i].lit) {
            d->a[i].lit   = lit;
            d->a[i].since = now_ms;
        }
        int held = now_ms - d->a[i].since >= SH_DIARY_HOLD_MS;
        if (lit && !d->a[i].told && (w || held)) { /* a red one at once */
            d->a[i].told = 1;
            *kind        = w ? "warn" : "caut";
            snprintf(key, cap, "%s", d->a[i].k);
            return 1;
        }
        if (!lit && (held || !d->a[i].told)) {
            int told = d->a[i].told;
            snprintf(key, cap, "%s", d->a[i].k);
            d->a[i].k[0] = '\0';
            *kind        = "ok";
            if (told)
                return 1;
        }
    }
    return 0;
}

void sh_diary_clean(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    for (; in && *in && n + 1 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        out[n++]        = c < 0x20 || c >= 0x7f || strchr(";,\"\\|", c) ? ' ' : (char)c;
    }
    if (cap)
        out[n] = '\0';
}

static long number(const char *name)
{
    size_t pre = strlen(SH_DIARY_NAME);
    char  *end;
    if (strncmp(name, SH_DIARY_NAME, pre) != 0)
        return -1;
    long n = strtol(name + pre, &end, 10);
    return n > 0 && end != name + pre && !strcmp(end, ".csv") ? n : -1;
}

int sh_diary_range(long *first, long *last)
{
    int  n = 0;
    DIR *d = opendir(SH_DIARY_DIR);
    *first = *last = 0;
    if (!d)
        return 0;
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        long k = number(e->d_name);
        if (k < 0)
            continue;
        if (!n || k < *first)
            *first = k;
        if (!n || k > *last)
            *last = k;
        n++;
    }
    closedir(d);
    return n;
}

static void name_of(char *p, size_t cap, long n)
{
    snprintf(p, cap, "%s/" SH_DIARY_NAME "%ld.csv", SH_DIARY_DIR, n);
}

/* the oldest files away, less of them when the flash is getting full */
static void trim(void)
{
    struct statvfs v;
    long           first, last;
    int            keep = SH_DIARY_KEEP, n = sh_diary_range(&first, &last);
    if (statvfs(SH_DIARY_DIR, &v) == 0 &&
            (long long)v.f_bavail * (long long)v.f_frsize < SH_DIARY_FREE)
        keep = SH_DIARY_LOW;
    while (n > keep) {
        char p[160];
        name_of(p, sizeof p, first);
        if (unlink(p) != 0)
            return;
        n = sh_diary_range(&first, &last);
    }
}

static const char *boot_id(void)
{
    static char id[9];
    if (!id[0]) {
        FILE *f = fopen("/proc/sys/kernel/random/boot_id", "re");
        if (!f || fread(id, 1, 8, f) != 8)
            snprintf(id, sizeof id, "0");
        id[8] = '\0';
        if (f)
            fclose(f);
    }
    return id;
}

int sh_diary_put(char kind, const char *rest)
{
    char            line[SH_DIARY_LINE], p[160];
    struct timespec up = { 0, 0 };
    struct stat     st;
    long            first, last;
    long long       t = (long long)time(NULL);
    clock_gettime(CLOCK_BOOTTIME, &up);
    int len = snprintf(line, sizeof line, "%c;%s;%lld;%ld;%s\n", kind, boot_id(),
            t >= CLOCK_SET ? t : 0, (long)up.tv_sec, rest);
    if (len < 0 || (size_t)len >= sizeof line)
        return -1;
    if (!sh_diary_range(&first, &last))
        last = 1;
    name_of(p, sizeof p, last);
    int fresh = 0;
    if (stat(p, &st) == 0 && st.st_size + len > SH_DIARY_SEG) {
        name_of(p, sizeof p, last + 1);
        fresh = 1;
    }
    int fd = open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    int ok = write(fd, line, (size_t)len) == len; /* one write: two processes do not mix lines */
    ok     = fdatasync(fd) == 0 && ok;
    ok     = close(fd) == 0 && ok;
    if (fresh)
        trim();
    return ok ? 0 : -1;
}

int sh_diary_event(const char *kind, const char *detail)
{
    static time_t   hour;
    static int      count;
    struct timespec up;
    char            d[128], rest[170];
    clock_gettime(CLOCK_BOOTTIME, &up);
    if (up.tv_sec / 3600 != hour) {
        hour  = up.tv_sec / 3600;
        count = 0;
    }
    if (count >= SH_DIARY_HOUR_MAX)
        return -1;
    count++;
    sh_diary_clean(detail ? detail : "", d, sizeof d);
    snprintf(rest, sizeof rest, "%s;%s", kind, d);
    return sh_diary_put('E', rest);
}
