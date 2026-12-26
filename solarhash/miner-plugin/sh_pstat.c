// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Změřené hodnoty profilů – výpočet a soubor (sh_pstat.h). Bez hardwaru.
 */
#include "sh_pstat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int same(const sh_pstat_key *a, const sh_pstat_key *b)
{
    return a->set == b->set && a->base == b->base && a->mv == b->mv &&
            !memcmp(a->off, b->off, sizeof a->off);
}

/* its record, a new one in the place of the oldest when all are taken */
static sh_pstat_rec *place(sh_pstat *p, const sh_pstat_key *k)
{
    int old = 0;
    for (int i = 0; i < p->n; i++) {
        if (same(&p->r[i].k, k))
            return &p->r[i];
        if (p->r[i].at < p->r[old].at)
            old = i;
    }
    if (p->n < SH_PSTAT_MAX)
        old = p->n++;
    memset(&p->r[old], 0, sizeof p->r[old]);
    p->r[old].k = *k;
    return &p->r[old];
}

static void window(sh_pstat *p, const sh_pstat_key *k)
{
    p->k       = *k;
    p->still_s = p->sum_s = p->all_s = 0;
    p->w = p->ghs = p->pass = p->fail = p->tmax = 0;
}

int sh_pstat_feed(sh_pstat *p, const sh_pstat_now *now)
{
    static const sh_pstat_key none;
    if (!now->ok) {
        window(p, &none);
        return 0;
    }
    if (!same(&p->k, &now->k)) {
        window(p, &now->k);
        return 0;
    }
    p->still_s += SH_PSTAT_POLL_S;
    if (p->still_s <= SH_PSTAT_SETTLE_S)
        return 0;
    if (p->sum_s >= SH_PSTAT_MEAN_S) { /* the old half weighs half: a room gets warmer */
        p->sum_s /= 2;
        p->w /= 2, p->ghs /= 2, p->pass /= 2, p->fail /= 2, p->tmax /= 2;
    }
    p->sum_s += SH_PSTAT_POLL_S;
    p->all_s += SH_PSTAT_POLL_S;
    p->w += now->w;
    p->ghs += now->ghs;
    p->pass += now->pass;
    p->fail += now->fail;
    p->tmax += now->tmax;
    if (p->all_s < SH_PSTAT_MIN_S || p->all_s % 60)
        return 0;
    double        n = p->sum_s / (double)SH_PSTAT_POLL_S, all = p->pass + p->fail;
    sh_pstat_rec *r = place(p, &p->k);
    r->at           = now->at;
    r->min += p->all_s == SH_PSTAT_MIN_S ? SH_PSTAT_MIN_S / 60 : 1;
    r->w10  = (int)(p->w / n * 10 + 0.5);
    r->ghs  = (int)(p->ghs / n + 0.5);
    r->err  = all > 0 ? (int)(p->fail / all * 100000 + 0.5) : -1;
    r->tmax = (int)(p->tmax / n + 0.5);
    return p->all_s == SH_PSTAT_MIN_S || p->all_s % 3600 == 0 ? 2 : 1;
}

int sh_pstat_format(const sh_pstat *p, char *buf, size_t cap)
{
    int n = snprintf(buf, cap, "{\"v\":1,\"r\":[");
    for (int i = 0; i < p->n; i++) {
        const sh_pstat_rec *r = &p->r[i];
        if (n < 0 || (size_t)n + 200 > cap)
            return -1;
        n += snprintf(buf + n, cap - (size_t)n, "%s[%d,%d,%d", i ? "," : "", r->k.set, r->k.base,
                r->k.mv);
        for (int c = 0; c < SH_PSTAT_CHIPS; c++)
            n += snprintf(buf + n, cap - (size_t)n, ",%d", r->k.off[c]);
        n += snprintf(buf + n, cap - (size_t)n, ",%d,%d,%d,%d,%d,%ld]", r->w10, r->ghs, r->err,
                r->tmax, r->min, r->at);
    }
    if (n < 0 || (size_t)n + 4 > cap)
        return -1;
    snprintf(buf + n, cap - (size_t)n, "]}\n");
    return 0;
}

int sh_pstat_parse(sh_pstat *p, const char *text)
{
    memset(p, 0, sizeof *p);
    const char *s = text ? strstr(text, "\"r\":[") : NULL;
    if (!s || strncmp(text, "{\"v\":1,", 7))
        return -1;
    s += 5;
    while (*s == '[' && p->n < SH_PSTAT_MAX) {
        long v[3 + SH_PSTAT_CHIPS + 6];
        int  want = (int)(sizeof v / sizeof v[0]);
        s++;
        for (int i = 0; i < want; i++) {
            char *e;
            v[i] = strtol(s, &e, 10);
            if (e == s || *e != (i + 1 < want ? ',' : ']'))
                goto junk;
            s = e + 1;
        }
        if (v[0] < 0 || v[0] > 3)
            goto junk;
        sh_pstat_rec *r = &p->r[p->n++];
        r->k.set        = (int)v[0];
        r->k.base       = (int)v[1];
        r->k.mv         = (int)v[2];
        for (int c = 0; c < SH_PSTAT_CHIPS; c++)
            r->k.off[c] = (int16_t)v[3 + c];
        const long *q = v + 3 + SH_PSTAT_CHIPS;
        r->w10        = (int)q[0];
        r->ghs        = (int)q[1];
        r->err        = (int)q[2];
        r->tmax       = (int)q[3];
        r->min        = (int)q[4];
        r->at         = q[5];
        if (*s == ',')
            s++;
    }
    if (*s == ']')
        return 0;
junk:
    memset(p, 0, sizeof *p);
    return -1;
}
