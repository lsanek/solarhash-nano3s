// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – "sh-pools", the list of pools kept in the
 * Nano, in core_miner (0.8.9, ADR-0036, logic in sh_pools.h).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Příkaz sh-pools v core_miner: zápis a smazání poolu v seznamu (soubor na flash), čtení.
 *
 * The list is only a list: the mining keeps the Canaan pools (pool1..3) until the page saves its
 * choice through POST /api/v1/pools. The reply never carries an address, worker or password.
 */
#include "api_plugin_cmds.h"
#include "sh_pools.h"
#include "sh_quiet.h"

#include "osif.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

static pthread_mutex_t g_pl = PTHREAD_MUTEX_INITIALIZER;

int sh_pools_reads(const char *args)
{
    return !args || !*args;
}

static void load(sh_pool_ent *list)
{
    char  buf[SH_POOLS_JSON_CAP];
    FILE *f = fopen(SH_POOLS_FILE, "re");
    memset(list, 0, sizeof *list * SH_POOLS_MAX);
    if (!f)
        return;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    if (sh_pools_parse(buf, list) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash pools: %s unreadable, the list starts empty",
                SH_POOLS_FILE);
}

static int store(const sh_pool_ent *list)
{
    char buf[SH_POOLS_JSON_CAP];
    if (sh_pools_json(list, buf, sizeof buf) != 0)
        return -1;
    FILE *f  = fopen(SH_POOLS_FILE ".tmp", "we");
    int   ok = f && fputs(buf, f) >= 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(SH_POOLS_FILE ".tmp", SH_POOLS_FILE) != 0) {
        unlink(SH_POOLS_FILE ".tmp");
        return -1;
    }
    return 0;
}

mc_set_result sh_pools_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    static sh_pool_ent list[SH_POOLS_MAX]; /* under g_pl */
    sh_pool_ent        e;
    int                what, idx;
    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    if (sh_pools_parse_args(args, &what, &idx, &e) != 0) {
        snprintf(msg, msgcap,
                "sh-pools: use set-<1..%d>-<hex url>-<hex worker>-<hex password> or del-<1..%d>",
                SH_POOLS_MAX, SH_POOLS_MAX);
        return MC_SET_ERR_ARG;
    }
    pthread_mutex_lock(&g_pl);
    load(list);
    if (what == SH_POOLS_READ) {
        snprintf(msg, msgcap, "POOLS[%d]", sh_pools_count(list));
        pthread_mutex_unlock(&g_pl);
        sh_read_quiet();
        return MC_SET_INFO;
    }
    if (what == SH_POOLS_SET)
        list[idx - 1] = e;
    else
        memset(&list[idx - 1], 0, sizeof list[idx - 1]);
    int rc = store(list), n = sh_pools_count(list);
    pthread_mutex_unlock(&g_pl);
    if (rc != 0) {
        snprintf(msg, msgcap, "sh-pools: the list cannot be written");
        return MC_SET_ERR_HW;
    }
    /* the log names the place only: no address, worker or password on the flash log */
    osif_log(OSIF_LOG_OP, "SolarHash pools: place %d %s, %d in the list", idx,
            what == SH_POOLS_SET ? "saved" : "deleted", n);
    snprintf(msg, msgcap, "sh-pools: place %d %s", idx, what == SH_POOLS_SET ? "saved" : "deleted");
    return MC_SET_OK;
}
