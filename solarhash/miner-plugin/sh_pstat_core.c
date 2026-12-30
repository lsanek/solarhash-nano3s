// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Změřené hodnoty profilů v core_miner: čte měření, píše soubor pro stránku a do flash.
 */
#include "api_plugin_cmds.h"
#include "core_internal.h"
#include "sh_pstat.h"
#include "sh_tune.h"

#include "osif.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

#ifndef SH_PSTAT_FILE
#define SH_PSTAT_FILE "/data/userconfig/sh_pstat.json"
#endif
#ifndef SH_PSTAT_PAGE
#define SH_PSTAT_PAGE "/tmp/sh_pstat.json" /* the page reads this one, RAM */
#endif

static sh_pstat g_p; /* one thread, the one of sh_learn */
static int      g_loaded;

static int put(const char *path, const char *text, int sync)
{
    char tmp[96];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f  = fopen(tmp, "we");
    int   ok = f && fputs(text, f) >= 0;
    if (f && fflush(f) == 0 && sync)
        (void)fsync(fileno(f));
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        osif_log(OSIF_LOG_WARN, "SolarHash profile values: %s not written", path);
        return -1;
    }
    return 0;
}

static void save(int flash)
{
    static char t[SH_PSTAT_TEXT_CAP];
    if (sh_pstat_format(&g_p, t, sizeof t) != 0)
        return;
    put(SH_PSTAT_PAGE, t, 0);
    if (flash)
        put(SH_PSTAT_FILE, t, 1);
}

static void load(void)
{
    static char t[SH_PSTAT_TEXT_CAP];
    FILE       *f = fopen(SH_PSTAT_FILE, "re");
    if (!f)
        return;
    size_t n = fread(t, 1, sizeof t - 1, f);
    fclose(f);
    t[n] = '\0';
    if (sh_pstat_parse(&g_p, t) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash profile values: %s unreadable, from nothing",
                SH_PSTAT_FILE);
}

void sh_pstat_core_tick(void)
{
    static mc_api_stats s;
    sh_pstat_now        now;
    sh_tune_run         r;
    char                line[SH_TUNE_RUN_TEXT_CAP];

    if (!g_loaded) {
        g_loaded = 1;
        load();
        save(0);
    }
    memset(&now, 0, sizeof now);
    FILE *f  = fopen(SH_TUNE_RUN_FILE, "re");
    int   ok = f && fgets(line, sizeof line, f) && sh_tune_run_parse(line, &r) == 0 && r.valid;
    if (f)
        fclose(f);
    if (ok) {
        api_snapshot(&s, NULL);
        now.ok     = s.telem.in_work && s.telem.pin_mw > 0 && s.telem.ghs_spd_chip > 0;
        now.at     = (long)time(NULL);
        now.w      = s.telem.pin_mw / 1000.0;
        now.ghs    = s.telem.ghs_spd_chip;
        now.k.set  = r.set;
        now.k.base = r.base_mhz;
        now.k.mv   = r.rail ? r.rail : r.volt_mv;
        for (int i = 0; i < SH_PSTAT_CHIPS; i++) {
            now.k.off[i] = r.off[i];
            now.pass += s.telem.chip_pass[0][i];
            now.fail += s.telem.chip_fail[0][i];
            if (s.telem.chip_pvt_t[0][i] > now.tmax)
                now.tmax = (int)s.telem.chip_pvt_t[0][i];
        }
    }
    int rc = sh_pstat_feed(&g_p, &now);
    if (rc)
        save(rc == 2);
}

void sh_pstat_core_reset(void)
{
    memset(&g_p, 0, sizeof g_p);
    g_loaded = 0;
}
