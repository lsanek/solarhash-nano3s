// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – detailed trace, lines and reading (ADR-0057).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Řádky podrobného záznamu, čištění zpráv jádra a čtení uložených záznamů (bez hardwaru).
 */
#include "sh_trace.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void sh_trace_add(sh_trace_acc *a, int vin_mv, int iin_ma)
{
    int w = (int)(((long long)vin_mv * iin_ma + 500000) / 1000000);
    if (!a->n || vin_mv < a->vin_min)
        a->vin_min = vin_mv;
    if (vin_mv > a->vin_max)
        a->vin_max = vin_mv;
    if (iin_ma > a->iin_max)
        a->iin_max = iin_ma;
    if (w > a->w_max)
        a->w_max = w;
    a->n++;
}

int sh_trace_line(const sh_trace_rec *r, char *buf, size_t cap)
{
    if (!r || !buf || !cap)
        return -1;
    int n = snprintf(buf, cap, "%lld;%ld;%d;%d;%d;%d;%d;%d;%d;%d;%d;%s;%ld;%d.%02d;%ld;%d.%02d\n",
            r->t, r->up, r->a.w_max, r->a.vin_min, r->a.vin_max, r->a.iin_max, r->a.n,
            r->tick.rail_mv, r->tick.pll, r->tick.tmax, r->tick.fan,
            r->age < 0 ? "-" : sh_bbox_state_name(r->tick.state), r->age, r->ghs / 1000,
            r->ghs % 1000 / 10, r->mem_kb, r->load_x100 / 100, r->load_x100 % 100);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

static int has_ssid(const char *s)
{
    for (; *s; s++)
        if (tolower((unsigned char)s[0]) == 's' && tolower((unsigned char)s[1]) == 's' &&
                tolower((unsigned char)s[2]) == 'i' && tolower((unsigned char)s[3]) == 'd')
            return 1;
    return 0;
}

static int is_mac(const char *s)
{
    for (int i = 0; i < 17; i++) {
        if (i % 3 == 2) {
            if (s[i] != ':')
                return 0;
        } else if (!isxdigit((unsigned char)s[i])) {
            return 0;
        }
    }
    return 1;
}

int sh_trace_kmsg(const char *raw, long long t, char *buf, size_t cap)
{
    if (!raw || !buf || cap < 32)
        return 0;
    const char *m = strchr(raw, ';');
    if (!m || !isdigit((unsigned char)raw[0]))
        return 0;
    int level = (int)(strtoul(raw, NULL, 10) & 7u);
    if (level > 4 || has_ssid(++m))
        return 0;
    int len = snprintf(buf, cap, "K;%lld;%d;", t, level);
    if (len < 0 || (size_t)len >= cap)
        return 0;
    size_t n = (size_t)len;
    while (*m && *m != '\n' && n + 2 < cap) {
        if (is_mac(m) && n + 5 < cap) {
            memcpy(buf + n, "MAC", 3);
            n += 3;
            m += 17;
            continue;
        }
        char c = *m++;
        /* what the API reply would not carry, and the newline stand-in of the read */
        if (c == '"' || c == '\\' || c == '|' || c == ',' || c == '~' || c == ';' ||
                (unsigned char)c < 0x20 || (unsigned char)c >= 0x7f)
            c = ' ';
        buf[n++] = c;
    }
    buf[n++] = '\n';
    buf[n]   = '\0';
    return 1;
}

static int data_line(const char *p)
{
    return isdigit((unsigned char)p[0]) || (p[0] == 'K' && p[1] == ';');
}

const char *sh_trace_tail(const char *text, int n)
{
    const char *p = text + strlen(text);
    int         k = 0;
    while (p > text && k < n) {
        const char *q = p - 1;
        while (q > text && q[-1] != '\n')
            q--;
        k += data_line(q);
        p = q;
    }
    return p;
}

int sh_trace_list(const char *dir, long long *ids, int max)
{
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    int            n = 0;
    struct dirent *e;
    size_t         pre = strlen(SH_TRACE_CRASH);
    while ((e = readdir(d)) != NULL) {
        char     *end;
        long long id;
        if (strncmp(e->d_name, SH_TRACE_CRASH, pre) != 0)
            continue;
        id = strtoll(e->d_name + pre, &end, 10);
        if (id <= 0 || strcmp(end, ".csv") != 0)
            continue;
        int i = n < max ? n : max;
        while (i > 0 && ids[i - 1] < id) {
            if (i < max)
                ids[i] = ids[i - 1];
            i--;
        }
        if (i < max)
            ids[i] = id;
        if (n < max)
            n++;
    }
    closedir(d);
    return n;
}

long sh_trace_chunk(const char *dir, long long id, long off, char *buf, size_t cap, long *size)
{
    char path[160];
    if (!buf || cap < 2 || off < 0 || id < 0)
        return -1;
    if (id == 0) /* the journal of the chip tuning (0.8.41) */
        snprintf(path, sizeof path, "%s/sh_chiptune.csv", dir);
    else
        snprintf(path, sizeof path, "%s/" SH_TRACE_CRASH "%lld.csv", dir, id);
    FILE *f = fopen(path, "re");
    if (!f)
        return -1;
    long len = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (size)
        *size = len;
    size_t want = cap - 1 < SH_TRACE_CHUNK ? cap - 1 : SH_TRACE_CHUNK;
    size_t got  = 0;
    if (len >= 0 && off <= len && fseek(f, off, SEEK_SET) == 0)
        got = fread(buf, 1, want, f);
    else
        len = -1;
    fclose(f);
    if (len < 0)
        return -1;
    for (size_t i = 0; i < got; i++)
        if (buf[i] == '\n')
            buf[i] = '~';
    buf[got] = '\0';
    return off + (long)got;
}
