// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Učení čipů v core_miner: každých 10 s přečte čipy, po 2 minutách měření doplní body a uloží.
 *
 * ADR-0059. Only reads; it changes nothing on the chips. The page gets the copy in the RAM; the
 * flash is written when a point is new, else once an hour.
 */
#include "api_plugin_cmds.h"
#include "core_internal.h"
#include "sh_ct.h"
#include "sh_learn.h"
#include "sh_tune.h"

#include "osif.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

#ifndef SH_LEARN_FILE
#define SH_LEARN_FILE "/data/userconfig/sh_learn.json"
#endif
#ifndef SH_LEARN_PAGE
#define SH_LEARN_PAGE "/tmp/sh_learn.json"
#endif
#define SH_LEARN_SAVE_S 3600

static sh_learn     g_l;
static sh_learn_win g_w;
static int          g_loaded, g_import, g_since_s;

static void put_file(const char *path, const char *text, int sync)
{
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f  = fopen(tmp, "we");
    int   ok = f && fputs(text, f) >= 0 && fflush(f) == 0 && (!sync || fsync(fileno(f)) == 0);
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(tmp, path) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash learning: %s not written", path);
}

static void save(const sh_learn_now *now, int flash)
{
    char *t = malloc(SH_LEARN_TEXT_CAP);
    if (t && sh_learn_format(&g_l, now, t, SH_LEARN_TEXT_CAP) == 0) {
        put_file(SH_LEARN_PAGE, t, 0);
        if (flash) {
            put_file(SH_LEARN_FILE, t, 1);
            g_since_s = 0;
        }
    }
    free(t);
}

static void load(void)
{
    char *t = malloc(SH_LEARN_TEXT_CAP);
    FILE *f = t ? fopen(SH_LEARN_FILE, "re") : NULL;
    if (f) {
        size_t n = fread(t, 1, SH_LEARN_TEXT_CAP - 1, f);
        fclose(f);
        t[n] = '\0';
        if (sh_learn_parse(&g_l, t) != 0)
            osif_log(OSIF_LOG_WARN, "SolarHash learning: %s unreadable, from nothing",
                    SH_LEARN_FILE);
    } else
        g_import = 1; /* the first start: the tuning before had only its journal */
    free(t);
}

/* the journal of a tuning by 0.8.43: usable while the profile it tuned runs (its rail and the
 * MHz of a chip without an offset are known only then) */
static void import(const sh_learn_now *now)
{
    static const char *const from[] = { SH_CT_LOG ".1", SH_CT_LOG };
    char                     line[640];
    sh_tune_run              r;
    int                      base[SH_LEARN_CHIPS], used = 0;
    FILE                    *f = fopen(SH_TUNE_RUN_FILE, "re");
    if (!f)
        return;
    int ok = fgets(line, sizeof line, f) && sh_tune_run_parse(line, &r) == 0 && r.valid;
    fclose(f);
    if (!ok || abs(r.rail - now->mv) > SH_LEARN_MV_NEAR)
        return;
    for (int i = 0; i < SH_LEARN_CHIPS; i++)
        base[i] = now->mhz[i] - r.off[i];
    g_import = 0;
    for (int k = 0; k < 2; k++) {
        f = fopen(from[k], "re");
        while (f && fgets(line, sizeof line, f))
            used += sh_learn_journal(&g_l, line, now->mv, base);
        if (f)
            fclose(f);
    }
    osif_log(OSIF_LOG_OP, "SolarHash learning: %d measurements of the last chip tuning taken over",
            used);
}

void sh_learn_core_tick(void)
{
    static mc_api_stats s; /* one thread */
    sh_learn_now        now;

    if (!g_loaded) {
        g_loaded = 1;
        load();
        memset(&now, 0, sizeof now);
        save(&now, 0);
    }
    api_snapshot(&s, NULL);
    memset(&now, 0, sizeof now);
    now.ok = s.telem.in_work && s.telem.chip_n[0] >= SH_LEARN_CHIPS && s.telem.ps[5] > 0;
    now.mv = s.telem.ps[5];
    for (int i = 0; i < SH_LEARN_CHIPS; i++) {
        now.mhz[i]  = s.telem.chip_cf[0][i][0];
        now.temp[i] = s.telem.chip_pvt_t[0][i] > 0 ? s.telem.chip_pvt_t[0][i] : 0;
        now.pass[i] = s.telem.chip_pass[0][i];
        now.fail[i] = s.telem.chip_fail[0][i];
        now.ok      = now.ok && now.mhz[i] > 0;
    }
    g_since_s += SH_LEARN_POLL_S;
    int r = sh_learn_feed(&g_l, &g_w, &now);
    if (r < 0)
        return;
    if (g_import)
        import(&now);
    save(&now, r > 0 || g_since_s >= SH_LEARN_SAVE_S);
}

static void *learn(void *arg)
{
    (void)arg;
    for (;;) {
        sleep(SH_LEARN_POLL_S);
        sh_learn_core_tick();
        sh_pstat_core_tick(); /* ADR-0071, the same period */
    }
    return NULL;
}

void sh_learn_core_start(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, learn, NULL) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash learning: not started");
    else
        pthread_detach(t);
}

/* back to "nothing loaded", as after a restart (host tests) */
void sh_learn_core_reset(void)
{
    memset(&g_l, 0, sizeof g_l);
    memset(&g_w, 0, sizeof g_w);
    g_loaded = g_import = g_since_s = 0;
}
