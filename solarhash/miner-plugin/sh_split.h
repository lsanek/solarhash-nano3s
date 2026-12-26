/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the work split among pools (ADR-0068).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Rozdělení těžby do více poolů podle procent: uložené nastavení a kdo je zrovna na řadě.
 *
 * Libor 24. 12. 2026: "že bude těžit celou dobu na jednom 70% a na druhem 30%". The Nano is
 * connected to all of them; the chips work for one at a time and change every few seconds, so that
 * over a minute each pool gets its percent (sessions and jobs: Canaan's core_stratum.c).
 * A pool is named by a hash of its address and worker, so the percents belong to the pool, not to
 * its place, and do nothing until the pools saved with them run (after the restart).
 *   ascset 0,sh-split                        SPLIT[off|wait|on] P[<pct> <really, 0.1 %> <state> <ms>;..]
 *   ascset 0,sh-split,<pct>-<hash>-<pct>-<hash>[-<pct>-<hash>]    the sum is 100
 *   ascset 0,sh-split,off
 */
#ifndef SH_SPLIT_H
#define SH_SPLIT_H

#include <stddef.h>
#include <stdint.h>

#define SH_SPLIT_POOLS     3    /* = POOL_VALID_NUM of the SDK */
#define SH_SPLIT_DWELL_MS  5000 /* a pool keeps the chips at least this long */
#define SH_SPLIT_BUCKETS   60   /* what they really got: the last 10 minutes */
#define SH_SPLIT_BUCKET_MS 10000
#define SH_SPLIT_TEXT_CAP  48

#ifndef SH_SPLIT_FILE
#define SH_SPLIT_FILE "/data/userconfig/sh_split"
#endif

typedef struct sh_split_cfg {
    int      n; /* 0 = off */
    int      pct[SH_SPLIT_POOLS];
    uint32_t id[SH_SPLIT_POOLS];
} sh_split_cfg;

typedef struct sh_split_sched {
    double   credit[SH_SPLIT_POOLS]; /* ms each pool is owed */
    uint64_t at, since;              /* the last step; the current pool since */
    int      cur;
    uint32_t run[SH_SPLIT_BUCKETS][SH_SPLIT_POOLS]; /* ms */
    uint64_t bucket;                                /* number of the newest bucket + 1, 0 none */
} sh_split_sched;

uint32_t sh_split_id(const char *url, const char *user);    /* FNV-1a of "<url>\n<user>" */
int      sh_split_parse(const char *text, sh_split_cfg *c); /* 0 ok ("off" too), -1 refused */
int      sh_split_format(const sh_split_cfg *c, char *buf, size_t cap);
int      sh_split_of(const sh_split_cfg *c, uint32_t id); /* its percent, 0 none */
/* w: the weights now (0 = no jobs from it); cur: whose job the chips have; -> whose next, -1 none */
int sh_split_next(sh_split_sched *s, const int *w, int n, int cur, uint64_t now_ms);
int sh_split_real(const sh_split_sched *s, int pool, uint64_t now_ms); /* 0.1 %, -1 nothing yet */

#endif /* SH_SPLIT_H */
