// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – test of a supply without USB-C PD.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Zkouška zdroje v mm_miner: čte telemetrii, přepíná na Mid, zvedá napětí a ukládá výsledek
 *     (ADR-0056).
 */
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "mm_cfgstore.h"
#include "mm_power.h"
#include "mm_telem.h"
#include "mm_vf.h"
#include "osif.h"
#include "sh_src.h"
#include "sh_tune.h"
#include "sh_log.h" /* krok 231: kept in the black box too */

#define SH_SRC_SECT "solarhash"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static sh_src          g_src;
static int             g_started, g_again, g_held, g_mode = -1, g_budget;
static char            g_json[256];

/* "plain <idle mV>" of the power driver, 0 = a PD source or none */
static int plain_idle_mv(void)
{
    char  kind[8] = "";
    int   mv      = 0;
    FILE *f       = fopen(SH_SOURCE_FILE, "re");
    if (f) {
        if (fscanf(f, "%7s %d", kind, &mv) != 2)
            mv = 0;
        fclose(f);
    }
    return strcmp(kind, "plain") ? 0 : mv;
}

static void store(int what)
{
    char        v[24];
    const char *key = SH_SRC_KEY, *val = v;
    if (what == 'c')
        strcpy(v, "-");
    else if (sh_src_record(g_src.idle_mv, what, v, sizeof v) != 0)
        return;
    if (mm_cfgstore_commit(SH_SRC_SECT, &key, &val, 1) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash source: result not stored");
}

static void store_meas(void)
{
    char        v[96];
    const char *key = SH_SRC_MEAS_KEY, *val = v;
    if (sh_src_meas_record(&g_src, v, sizeof v) != 0)
        return;
    if (mm_cfgstore_commit(SH_SRC_SECT, &key, &val, 1) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash source: values not stored");
}

static void publish(uint64_t now)
{
    char line[sizeof g_json];
    if (sh_src_json(&g_src, now, line, sizeof line) != 0 || !strcmp(line, g_json))
        return;
    FILE *f  = fopen(SH_SRC_STATE_FILE ".tmp", "we");
    int   ok = f && fputs(line, f) >= 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (ok && rename(SH_SRC_STATE_FILE ".tmp", SH_SRC_STATE_FILE) == 0)
        snprintf(g_json, sizeof g_json, "%s", line);
}

static void apply(const sh_src_out *o)
{
    if (o->store_try)
        store('t'); /* on the flash before the load starts */
    if (o->store)
        store(o->store);
    if (o->store_meas)
        store_meas();
    if (o->budget != g_budget) {
        g_budget = o->budget;
        mm_power_sh_budget((uint16_t)g_budget);
    }
    if (o->mode != g_mode) {
        g_mode = o->mode;
        mm_power_sh_mode(g_mode);
    }
    /* every tick while held: another SolarHash path may have given the rail back */
    if (o->hold_rail)
        mm_vf_set_volt_tune(0);
    else if (g_held)
        mm_vf_set_volt_tune(1);
    g_held = o->hold_rail;
    if (o->set_rail && o->set_rail <= SH_TUNE_VOLT_MAX &&
            mm_vf_set_volt((uint16_t)o->set_rail) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash source: rail %d mV refused", o->set_rail);
}

static unsigned g_boot;

void sh_src_boot(unsigned reason)
{
    g_boot = reason;
}

void sh_src_tick(void)
{
    uint64_t   now  = osif_now_ms();
    int        idle = plain_idle_mv();
    sh_src_out o;

    pthread_mutex_lock(&g_lock);
    if (!idle) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (!g_started || g_again) {
        char rec[24] = "";
        if (g_again || mm_cfgstore_get(SH_SRC_SECT, SH_SRC_KEY, rec, sizeof rec) != 0)
            rec[0] = '\0';
        if (g_boot > 1) /* not MC_BOOTBY_POWRON, 0 unknown */
            sh_src_rec_soft(rec);
        sh_src_start(&g_src, idle, rec, now, &o);
        char meas[96] = "";
        if (g_src.phase != SH_SRC_WARM && g_src.phase != SH_SRC_WEAK &&
                mm_cfgstore_get(SH_SRC_SECT, SH_SRC_MEAS_KEY, meas, sizeof meas) == 0)
            sh_src_meas_load(&g_src, meas);
        g_started = 1;
        g_again   = 0;
        osif_log(OSIF_LOG_OP, "SolarHash source: supply without PD, %d mV, %s", idle,
                g_src.phase == SH_SRC_DONE_FULL          ? "runs everything (stored)"
                        : g_src.phase == SH_SRC_DONE_MID ? "holds Mid (stored)"
                        : g_src.phase == SH_SRC_DONE_LOW ? "Low only (stored)"
                        : g_src.phase == SH_SRC_WEAK     ? "Low only, too low for the test"
                                                         : "test in 3 minutes");
    } else {
        mm_telem_t t;
        mm_periph  per;
        memset(&per, 0, sizeof per);
        mm_telem_get(&t);
        mm_vf_snapshot(&per);
        sh_src_in in = {
            .idle_mv = idle,
            .vin_mv  = per.ps_vout_mv ? per.ps_vout_mv : t.ps_vout_mv,
            .pin_w   = t.pout_w,
            .mining  = t.in_work && t.ghs_spd > 0.0,
            .rail_mv = per.rail_mv,
        };
        int was = g_src.phase;
        sh_src_step(&g_src, &in, now, &o);
        if (was != g_src.phase)
            osif_log(OSIF_LOG_OP, "SolarHash source: step %d -> %d (%d W, %d mV)", was, g_src.phase,
                    t.pout_w, in.vin_mv);
    }
    apply(&o);
    publish(now);
    pthread_mutex_unlock(&g_lock);
}

void sh_src_restart(void)
{
    pthread_mutex_lock(&g_lock);
    g_started = g_again = g_held = g_budget = 0;
    g_mode                                  = -1;
    g_json[0]                               = '\0';
    memset(&g_src, 0, sizeof g_src);
    pthread_mutex_unlock(&g_lock);
}

int sh_src_full(void)
{
    pthread_mutex_lock(&g_lock);
    int full = g_started && !g_again && g_src.phase == SH_SRC_DONE_FULL;
    pthread_mutex_unlock(&g_lock);
    return full;
}

void sh_src_again(void)
{
    pthread_mutex_lock(&g_lock);
    g_again = 1;
    pthread_mutex_unlock(&g_lock);
}

void sh_src_respawn(void)
{
    sh_src_out o;
    pthread_mutex_lock(&g_lock);
    if (g_started &&
            (g_src.phase == SH_SRC_SETTLE || g_src.phase == SH_SRC_LOAD ||
                    g_src.phase == SH_SRC_HOLD)) {
        memset(&o, 0, sizeof o);
        o.mode  = -1;
        o.store = 'c';
        memset(&g_src.m[g_src.level - 1], 0, sizeof g_src.m[0]);
        g_src.phase = SH_SRC_ABORTED;
        if (g_src.level == 2) { /* Mid passed already */
            g_src.phase = SH_SRC_DONE_MID;
            o.budget    = SH_SRC_MID_BUDGET;
        }
        apply(&o);
        publish(osif_now_ms());
    }
    pthread_mutex_unlock(&g_lock);
}
