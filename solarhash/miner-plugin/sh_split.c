// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the work split among pools, the logic
 * (ADR-0068, sh_split.h). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Čistá logika rozdělení: čtení procent a výběr poolu, který má čipy teď dostat.
 */
#include "sh_split.h"

#include <stdio.h>
#include <string.h>

uint32_t sh_split_id(const char *url, const char *user)
{
    uint32_t    h       = 2166136261u;
    const char *part[3] = { url ? url : "", "\n", user ? user : "" };
    for (int i = 0; i < 3; i++)
        for (const char *p = part[i]; *p; p++)
            h = (h ^ (unsigned char)*p) * 16777619u;
    return h;
}

int sh_split_parse(const char *text, sh_split_cfg *c)
{
    memset(c, 0, sizeof *c);
    if (!text || !strcmp(text, "off"))
        return text ? 0 : -1;
    sh_split_cfg r;
    memset(&r, 0, sizeof r);
    int         sum = 0;
    const char *p   = text;
    for (;;) {
        int      pct = 0, d = 0;
        uint32_t id = 0;
        while (*p >= '0' && *p <= '9' && d < 2) {
            pct = pct * 10 + (*p++ - '0');
            d++;
        }
        if (!pct || *p++ != '-' || r.n >= SH_SPLIT_POOLS)
            return -1;
        for (d = 0; d < 8; d++, p++) {
            int v = *p >= '0' && *p <= '9' ? *p - '0' : *p >= 'a' && *p <= 'f' ? *p - 'a' + 10 : -1;
            if (v < 0)
                return -1;
            id = id << 4 | (uint32_t)v;
        }
        if (sh_split_of(&r, id))
            return -1;
        r.pct[r.n]  = pct;
        r.id[r.n++] = id;
        sum += pct;
        if (!*p)
            break;
        if (*p++ != '-')
            return -1;
    }
    if (r.n < 2 || sum != 100)
        return -1;
    *c = r;
    return 0;
}

int sh_split_format(const sh_split_cfg *c, char *buf, size_t cap)
{
    size_t n = 0;
    if (!c->n)
        return snprintf(buf, cap, "off") < (int)cap ? 0 : -1;
    for (int i = 0; i < c->n; i++) {
        int k = snprintf(buf + n, cap - n, "%s%d-%08x", i ? "-" : "", c->pct[i], c->id[i]);
        if (k < 0 || (size_t)k >= cap - n)
            return -1;
        n += (size_t)k;
    }
    return 0;
}

int sh_split_of(const sh_split_cfg *c, uint32_t id)
{
    for (int i = 0; i < c->n; i++)
        if (c->id[i] == id)
            return c->pct[i];
    return 0;
}

static void ran(sh_split_sched *s, int pool, uint32_t ms, uint64_t now)
{
    uint64_t b = now / SH_SPLIT_BUCKET_MS + 1;
    if (!s->bucket || b - s->bucket >= SH_SPLIT_BUCKETS)
        memset(s->run, 0, sizeof s->run);
    else
        for (uint64_t i = s->bucket + 1; i <= b; i++)
            memset(s->run[i % SH_SPLIT_BUCKETS], 0, sizeof s->run[0]);
    s->bucket = b;
    if (pool >= 0 && pool < SH_SPLIT_POOLS)
        s->run[b % SH_SPLIT_BUCKETS][pool] += ms;
}

int sh_split_next(sh_split_sched *s, const int *w, int n, int cur, uint64_t now_ms)
{
    int sum = 0, best = -1;
    if (n > SH_SPLIT_POOLS)
        n = SH_SPLIT_POOLS;
    if (cur >= n)
        cur = -1;
    if (!s->at || now_ms < s->at) {
        s->at    = now_ms;
        s->since = now_ms;
        s->cur   = cur;
    }
    if (cur != s->cur) { /* the chips were given to it elsewhere */
        s->cur   = cur;
        s->since = now_ms;
    }
    double dt = (double)(now_ms - s->at);
    if (cur >= 0)
        ran(s, cur, (uint32_t)dt, now_ms);
    s->at = now_ms;
    for (int i = 0; i < n; i++)
        sum += w[i] > 0 ? w[i] : 0;
    for (int i = 0; i < n; i++) {
        if (w[i] <= 0 || cur < 0 || w[cur] <= 0) { /* not in it now: it is owed nothing */
            s->credit[i] = 0;
            continue;
        }
        s->credit[i] += dt * w[i] / sum - (i == cur ? dt : 0);
    }
    for (int i = 0; i < n; i++)
        if (w[i] > 0 &&
                (best < 0 || s->credit[i] > s->credit[best] ||
                        (s->credit[i] == s->credit[best] && w[i] > w[best])))
            best = i;
    if (best < 0)
        return -1;
    if (cur >= 0 && w[cur] > 0 &&
            (now_ms - s->since < SH_SPLIT_DWELL_MS || s->credit[best] <= s->credit[cur]))
        return cur;
    s->cur   = best;
    s->since = now_ms;
    return best;
}

int sh_split_real(const sh_split_sched *s, int pool, uint64_t now_ms)
{
    uint64_t all = 0, one = 0, b = now_ms / SH_SPLIT_BUCKET_MS + 1;
    if (!s->bucket || pool < 0 || pool >= SH_SPLIT_POOLS || b < s->bucket)
        return -1;
    for (uint64_t k = 0; k < SH_SPLIT_BUCKETS && k < s->bucket; k++) {
        if (b - (s->bucket - k) >= SH_SPLIT_BUCKETS)
            break;
        for (int i = 0; i < SH_SPLIT_POOLS; i++)
            all += s->run[(s->bucket - k) % SH_SPLIT_BUCKETS][i];
        one += s->run[(s->bucket - k) % SH_SPLIT_BUCKETS][pool];
    }
    return all ? (int)((one * 1000 + all / 2) / all) : -1;
}
