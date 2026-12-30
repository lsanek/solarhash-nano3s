// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – watchdog of the hash chips in core_miner
 * (0.7.2, ADR-0018, rule in sh_chip.h). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Hlídač čipů v core_miner: každých 10 s čte výsledky po čipech a při potížích restartuje
 *     těžbu (softoff / softon s odpovědí mm_miner); restarty zapisuje do zdraví Nana a nejvýš
 *     12 za den, i přes restarty Nana (0.7.3, ADR-0021).
 *
 * Runs in core_miner because only core has the valid nonces per chip (estats MW). Started
 * once by core_miner's main (API_PLUGIN_CORE_START, a marked line in core_miner_main.c). The
 * restart is the user's own Standby and back: Canaan's softoff / softon "now" over the control
 * channel with mm_miner's answer (core_ctrl_send), so every refusal of mm (cool-down, fault)
 * counts.
 */
#include "api_plugin_cmds.h"
#include "core_ctrl.h"
#include "core_internal.h"
#include "ctrl_args.h"
#include "ctrl_cmds.h"
#include "sh_chip.h"
#include "sh_health.h"

#include "osif.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

static pthread_mutex_t g_cl = PTHREAD_MUTEX_INITIALIZER; /* guards g_st */
static sh_chip_st      g_st;

__attribute__((weak)) unsigned sh_chip_sleep(unsigned s)
{
    return sleep(s);
}

/* softoff / softon "now", answered by mm_miner; 0 accepted */
__attribute__((weak)) int sh_chip_soft(uint16_t op)
{
    mc_ctrl_cmd cmd;
    mc_ctrl_ack ack;
    if (ctrl_parse_cmd(op, "now", &cmd) != 0)
        return -1;
    memset(&ack, 0, sizeof ack);
    if (core_ctrl_send(&cmd, &ack) != 0)
        return -1;
    return ack.result == MC_SET_OK ? 0 : -1;
}

/* the restart: soft-off, wait, soft-on; soft-on is repeated until mm takes it (a Nano left
 * off by the watchdog would be worse than one chip missing) */
#ifndef SH_CHIP_MINER_LOG
#define SH_CHIP_MINER_LOG "/tmp/log/miner.log" /* osif_logpath.h MINER_LOG_PATH (ADR-0020) */
#endif
#define SH_CHIP_LOG_TAIL 65536

/* 0.8.19 krok 95: what asic_miner logged about the chips (the tail of miner.log) */
static void log_facts(char *out, size_t cap)
{
    static char buf[SH_CHIP_LOG_TAIL + 1]; /* one watchdog thread */
    out[0]  = '\0';
    FILE *f = fopen(SH_CHIP_MINER_LOG, "re");
    if (!f)
        return;
    if (fseek(f, 0, SEEK_END) == 0) {
        long end = ftell(f);
        fseek(f, end > SH_CHIP_LOG_TAIL ? end - SH_CHIP_LOG_TAIL : 0, SEEK_SET);
    }
    size_t n = fread(buf, 1, SH_CHIP_LOG_TAIL, f);
    fclose(f);
    buf[n] = '\0';
    sh_chip_log_facts(buf, out, cap);
}

static void restart(int attempt, int chip)
{
    char d[SH_HEALTH_DETAIL + 1], lf[64];
    log_facts(lf, sizeof lf);
    if (chip)
        snprintf(d, sizeof d, "chip %d no nonce – restart %d/%d%s", chip, attempt, SH_CHIP_TRIES,
                lf);
    else
        snprintf(d, sizeof d, "fewer than %d chips – restart %d/%d%s", SH_CHIP_MAX, attempt,
                SH_CHIP_TRIES, lf);
    sh_health_event(SH_H_CHIP, d);
    if (lf[0])
        osif_log(OSIF_LOG_OP, "SolarHash chips: asic_miner logged%s", lf);
    if (chip)
        osif_log(OSIF_LOG_OP,
                "SolarHash chips: chip %d gives no valid nonce while the others do – "
                "restarting the mining (standby %d s and back), attempt %d of %d",
                chip, SH_CHIP_OFF_MS / 1000, attempt, SH_CHIP_TRIES);
    else
        osif_log(OSIF_LOG_OP,
                "SolarHash chips: fewer than %d chips for %d s – restarting the mining "
                "(standby %d s and back), attempt %d of %d",
                SH_CHIP_MAX, SH_CHIP_SHORT_MS / 1000, SH_CHIP_OFF_MS / 1000, attempt,
                SH_CHIP_TRIES);
    if (sh_chip_soft(CTRL_OP_SOFTOFF) != 0) {
        osif_log(OSIF_LOG_WARN, "SolarHash chips: standby refused by mm_miner – no restart now");
        return;
    }
    sh_chip_sleep(SH_CHIP_OFF_MS / 1000);
    for (int i = 0; i < 30; i++) {
        if (sh_chip_soft(CTRL_OP_SOFTON) == 0) {
            osif_log(OSIF_LOG_OP, "SolarHash chips: mining on again – chips set up anew");
            return;
        }
        osif_log(OSIF_LOG_WARN, "SolarHash chips: soft-on refused (try %d), again in 10 s", i + 1);
        sh_chip_sleep(10);
    }
    osif_log(OSIF_LOG_ERR,
            "SolarHash chips: mining could not be switched on again – switch it on on the page");
}

void sh_chip_core_tick(uint64_t now_ms)
{
    static mc_api_stats s; /* one watchdog thread */
    uint64_t            mw[SH_CHIP_MAX];

    api_snapshot(&s, NULL);
    int chips = s.telem.chip_n[0] > SH_CHIP_MAX ? SH_CHIP_MAX : s.telem.chip_n[0];
    for (int i = 0; i < chips; i++)
        mw[i] = s.telem.chip_mw[0][i];
    /* a Boost test or "Použít" switches the mining itself: nothing judged meanwhile */
    int busy = sh_auto_core_busy();
    pthread_mutex_lock(&g_cl);
    int a = sh_chip_step(&g_st, now_ms, s.telem.in_work && !s.telem.softoff_rsn && !busy, chips,
            mw);
    int attempt = g_st.restarts, chip = g_st.bad_chip;
    pthread_mutex_unlock(&g_cl);
    /* 0.7.3 (ADR-0021): at most SH_HEALTH_CHIP_DAY restarts a day, counted over restarts of the
     * Nano too – a chip that does not come back is not restarted again after every reboot */
    long today = a == SH_CHIP_RESTART ? sh_health_count_today(SH_H_CHIP) : 0;
    if (a == SH_CHIP_RESTART && today >= SH_HEALTH_CHIP_DAY) {
        pthread_mutex_lock(&g_cl);
        g_st.gave_up = 1;
        pthread_mutex_unlock(&g_cl);
        osif_log(OSIF_LOG_ERR,
                "SolarHash chips: %ld restarts today already – no more today; unplug the Nano for "
                "10 s, or clear the health record on the page",
                today);
        sh_health_event(SH_H_CHIP_GAVE, "restarts of the day used up");
    } else if (a == SH_CHIP_RESTART) {
        restart(attempt, chip);
    } else if (a == SH_CHIP_GIVE_UP) {
        osif_log(OSIF_LOG_ERR,
                "SolarHash chips: %s after %d restarts – no more restarts; unplug the Nano "
                "for 10 s",
                chip ? "a chip still gives no nonce" : "still fewer than 12 chips", SH_CHIP_TRIES);
        sh_health_event(SH_H_CHIP_GAVE,
                chip ? "a chip still gives no nonce after 3 restarts"
                     : "still fewer than 12 chips after 3 restarts");
    } else if (a == SH_CHIP_BACK)
        osif_log(OSIF_LOG_OP, "SolarHash chips: all %d chips work again", SH_CHIP_MAX);
}

static void *watch(void *arg)
{
    (void)arg;
    for (;;) {
        sh_chip_sleep(SH_CHIP_PERIOD_MS / 1000);
        sh_chip_core_tick(osif_now_ms());
    }
    return NULL;
}

void sh_chip_core_start(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, watch, NULL) != 0) {
        osif_log(OSIF_LOG_ERR, "SolarHash chips: watchdog not started");
        return;
    }
    pthread_detach(t);
    osif_log(OSIF_LOG_INFO, "SolarHash chips: watchdog started (every %d s)",
            SH_CHIP_PERIOD_MS / 1000);
}

/* back to "nothing seen" (host tests) */
void sh_chip_core_reset(void)
{
    pthread_mutex_lock(&g_cl);
    memset(&g_st, 0, sizeof g_st);
    pthread_mutex_unlock(&g_cl);
}

void sh_chip_core_state(char *buf, size_t cap)
{
    pthread_mutex_lock(&g_cl);
    sh_chip_st st = g_st;
    pthread_mutex_unlock(&g_cl);
    if (sh_chip_describe(&st, buf, cap) != 0 && cap)
        buf[0] = '\0';
}
