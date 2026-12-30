// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ventilátor v mm_miner: uloží nastavení, řídí otáčky podle nejteplejšího čipu, noční výkon.
 *
 * Změna B – the mm_miner side of sh-fan (ADR-0006, controller ADR-0008).
 *
 *   sh_fan_route()   control op from core_miner: validate, store in systemcfg.ini
 *                    [solarhash] at once (flash write only on a user command), apply now.
 *   sh_fan_tick()    CTRL_PLUGIN_VF_TICK, every V/F tick while mining: loads the
 *                    stored settings once; with a user target or a fixed duty runs
 *                    the plugin controller on the HOTTEST chip and hands its duty to
 *                    the SDK as a fixed duty; otherwise leaves the SDK PID (average
 *                    chip, calibration target) exactly as from the factory.
 *                    0.4.1: inside the night window (local time) the controller also
 *                    runs on factory settings and keeps the fan at most at the night
 *                    cap, unless the hottest chip reaches SH_FAN_NIGHT_TMAX (Změna C).
 *   sh_fan_respawn() CTRL_PLUGIN_VF_RESPAWN: re-apply after an asic_miner restart.
 *
 * 0.7.1 (ADR-0016): "test-<degC>" overrides the target of work mode 2 in RAM only (Boost
 * autotest); "test-off", 15 min without a new "test-<degC>" or a restart end it.
 *
 * Only SDK entry points are used: mm_fan_target_set_manual(), mm_fan_pid_fixed(),
 * fan_dev_last_duty_x10(), cali_resolve(), mm_cfgstore_get/commit(), mm_telem_get(),
 * osif_now_ms(). The SDK fan_rule() keeps its order: fan controller check, soft-off
 * pinning, 90 s no-temperature failsafe, then the PID or the duty set here.
 */
#include "ctrl_cmds.h"
#include "sh_fan.h"

#include "board_desc.h"
#include "cali.h"
#include "fan_dev.h"
#include "mc_paths.h"
#include "mm_cfgstore.h"
#include "mm_fan.h"
#include "mm_internal.h"
#include "mm_telem.h"
#include "osif.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

static pthread_mutex_t g_sh_lock = PTHREAD_MUTEX_INITIALIZER; /* guards everything below */
static sh_fan_cfg      g_cfg;                                 /* stored settings, RAM copy */
static int             g_loaded;           /* g_cfg read from systemcfg.ini flag */
static int             g_target_set = -1;  /* SDK PID target last handed over, degC; -1 none */
static int             g_plan       = -1;  /* 0 SDK PID, 1 plugin controller; -1 not decided */
static int             g_plan_t, g_plan_f; /* controller target (degC) and floor (%) in force */
static sh_fan_ctl      g_ctl;              /* plugin controller on the hottest chip */
static int             g_restart_x10 = -1; /* a new fixed duty: restart the controller there */
static int             g_night_lift;       /* night cap lifted: hottest chip too hot */
static int             g_plan_c = -1;      /* controller ceiling (%) in force */
static int             g_nm_seen;          /* 0.6.1: this night was handled */
static int             g_nm_saved = -2;    /* 0.6.1: day mode to restore, -1 none, -2 not read */
static uint64_t        g_nm_retry_at;      /* 0.6.1: a refused switch is retried after this */
static int             g_nm_stby;          /* 0.8.11: soft-off by the night power (stored) */
static int             g_nm_restby;        /* 0.8.11: standby re-applied after this start */
static uint8_t         g_test_t;           /* 0.7.1: temporary target of work mode 2, 0 none */
static uint64_t        g_test_until;       /* ...ends here without a refresh */
static uint8_t         g_fix_pct;          /* 0.7.10: temporary fixed duty of work mode 2, 0 none */
/* ADR-0046: the fan of the profile that runs, for its work mode only, RAM */
static int      g_pf_on, g_pf_mode, g_pf_fixed, g_pf_target;
static uint64_t g_fix_until; /* ...ends here without a refresh */

static const char *cfgstore_text(void *ctx, const char *key, char *buf, size_t cap)
{
    (void)ctx;
    return mm_cfgstore_get(SH_FAN_SECT, key, buf, cap) == 0 ? buf : NULL;
}

static void load_locked(void)
{
    sh_fan_cfg_load(&g_cfg, cfgstore_text, NULL);
    g_loaded = 1;
    char d[160];
    sh_fan_cfg_describe(&g_cfg, d, sizeof d);
    osif_log(OSIF_LOG_INFO, "SolarHash fan settings loaded: %s", d);
}

/* local hour 0..23, or -1 while the clock is not set (no NTP yet: year < 2024).
 * The time zone is the SDK's (/etc/localtime, settz; factory Etc/UTC). Weak so the
 * host test can drive the clock. */
__attribute__((weak)) int sh_fan_local_hour(void)
{
    time_t    now = time(NULL);
    struct tm tm;
    if (now == (time_t)-1 || !localtime_r(&now, &tm) || tm.tm_year + 1900 < 2024)
        return -1;
    return tm.tm_hour;
}

/* calibration target of a work mode (what the SDK PID uses on the AVERAGE chip) */
static int cali_target(uint8_t mode)
{
    cali_param cp;
    uint8_t    aged = 0;
    cali_resolve(CALI_INI_PATH, g_board.max_asic, mode, 0, &cp, &aged);
    return cp.temp;
}

/*
 * ADR-0008: with a user target or a fixed duty the plugin drives the fan itself
 * (sh_fan_ctl_step on the hottest chip, handed to the SDK as a fixed duty on every
 * tick – the SDK soft-off code releases fixed duties on resume); otherwise the SDK
 * PID runs exactly as from the factory with the calibration target.
 */
static void apply_locked(int force)
{
    mm_telem_t t;
    uint8_t    mode = mm_workmode_running();
    int        target, floor_pct, ceil_pct;

    mm_telem_get(&t);
    if (g_test_t && osif_now_ms() >= g_test_until) {
        g_test_t = 0;
        force    = 1;
        osif_log(OSIF_LOG_OP, "SolarHash fan: temporary test target expired");
    }
    if (g_fix_pct && osif_now_ms() >= g_fix_until) {
        g_fix_pct = 0;
        force     = 1;
        osif_log(OSIF_LOG_OP, "SolarHash fan: temporary fixed duty expired");
    }
    sh_fan_cfg cfg = g_cfg;
    if (g_pf_on && g_pf_mode == mode && mode < SH_FAN_MODES) { /* ADR-0046 */
        cfg.fixed        = (uint8_t)g_pf_fixed;
        cfg.target[mode] = (uint8_t)g_pf_target;
    }
    if (g_test_t)
        cfg.target[SH_FAN_MODES - 1] = g_test_t;
    /* 0.7.10 (ADR-0027): Použít cools the chips before the point – at least this duty, the
     * controller adds more over the target (sh_fan_plan: fixed = floor) */
    if (g_fix_pct && mode == SH_FAN_MODES - 1)
        cfg.fixed = g_fix_pct;
    int plan = sh_fan_plan2(&cfg, mode, sh_fan_local_hour(), t.tmax, &g_night_lift, &target,
            &floor_pct, &ceil_pct);
    if (plan) {
        int start = g_restart_x10 >= 0 ? g_restart_x10 : fan_dev_last_duty_x10();
        int duty =
                sh_fan_ctl_step2(&g_ctl, t.tmax, target, floor_pct, ceil_pct, start, osif_now_ms());
        g_restart_x10 = -1;
        mm_fan_pid_fixed(duty);
        if (force || g_plan != 1 || target != g_plan_t || floor_pct != g_plan_f ||
                ceil_pct != g_plan_c)
            osif_log(OSIF_LOG_INFO,
                    "SolarHash fan: own control in work mode %u – hottest chip target %d degC, "
                    "fan %d..%d %% (now %d %%, hottest %d degC)%s",
                    (unsigned)mode, target, floor_pct, ceil_pct, duty, t.tmax,
                    ceil_pct < SH_FAN_DUTY_MAX ? " – night quiet"
                            : g_night_lift     ? " – night cap lifted, chips too hot"
                                               : "");
        g_plan_t = target;
        g_plan_f = floor_pct;
        g_plan_c = ceil_pct;
    } else {
        int cal = cali_target(mode);
        if (g_plan != 0 || force) {
            sh_fan_ctl_stop(&g_ctl);
            mm_fan_pid_fixed(-1);
        }
        if (force || g_plan != 0 || cal != g_target_set) {
            mm_fan_target_set_manual((uint16_t)cal);
            g_target_set = cal;
            osif_log(OSIF_LOG_INFO,
                    "SolarHash fan: factory control in work mode %u – average chip target %d degC",
                    (unsigned)mode, cal);
        }
    }
    g_plan = plan;
}

static void nm_store_locked(int saved)
{
    char        v[8];
    const char *k[1] = { SH_FAN_KEY_NSAVED }, *vv[1] = { v };
    snprintf(v, sizeof v, "%d", saved);
    if (mm_cfgstore_commit(SH_FAN_SECT, k, vv, 1) != 0)
        osif_log(OSIF_LOG_ERR, "SolarHash night: %s not saved", SH_FAN_KEY_NSAVED);
    g_nm_saved = saved;
}

static void nm_stby_store_locked(int on)
{
    const char *k[1] = { SH_FAN_KEY_NSTBY }, *vv[1] = { on ? "1" : "0" };
    if (mm_cfgstore_commit(SH_FAN_SECT, k, vv, 1) != 0)
        osif_log(OSIF_LOG_ERR, "SolarHash night: %s not saved", SH_FAN_KEY_NSTBY);
    g_nm_stby = on;
}

/* 0.8.11: soft-off / soft-on now, as the page's Pohotovost does (Canaan API path) */
static mc_set_result nm_soft(int on)
{
    mc_ctrl_cmd c;
    memset(&c, 0, sizeof c);
    c.v.soft.immediate = 1;
    return mm_apply_soft(on ? CTRL_OP_SOFTON : CTRL_OP_SOFTOFF, &c);
}

/* 0.6.1 night power: decide under the lock, switch the work mode outside it (the SDK
 * work-mode path takes its own locks), then record what to restore in the morning. */
static void nmode_tick(void)
{
    char     buf[8];
    uint64_t now = osif_now_ms();
    int      to  = -1, act, cur;

    pthread_mutex_lock(&g_sh_lock);
    if (g_nm_saved == -2) {
        int v = -1;
        if (mm_cfgstore_get(SH_FAN_SECT, SH_FAN_KEY_NSAVED, buf, sizeof buf) == 0 &&
                buf[0] >= '0' && buf[0] < '0' + SH_FAN_MODES && !buf[1])
            v = buf[0] - '0';
        g_nm_saved = v;
        g_nm_stby  = mm_cfgstore_get(SH_FAN_SECT, SH_FAN_KEY_NSTBY, buf, sizeof buf) == 0 &&
                !strcmp(buf, "1");
    }
    if (g_nm_retry_at && now < g_nm_retry_at) {
        pthread_mutex_unlock(&g_sh_lock);
        return;
    }
    cur      = mm_workmode_running();
    act      = sh_fan_nmode_step(&g_cfg, sh_fan_local_hour(), cur, g_nm_saved, &g_nm_seen, &to);
    int stby = g_nm_stby;
    if (act == SH_NMODE_RESTORE && to == cur && !stby) {
        nm_store_locked(-1); /* already in the day mode (switched by hand) */
        act = SH_NMODE_NONE;
    }
    /* 0.8.11: a restart inside a Standby night mines again – go back to standby once */
    int restby = act == SH_NMODE_NONE && stby && !g_nm_restby &&
            g_cfg.night_mode == SH_FAN_NMODE_STBY + 1 &&
            sh_fan_in_window(g_cfg.nm_from, g_cfg.nm_to, sh_fan_local_hour());
    if (restby)
        g_nm_restby = 1;
    pthread_mutex_unlock(&g_sh_lock);
    if (restby) {
        mc_set_result rr = nm_soft(0);
        osif_log(rr == MC_SET_OK ? OSIF_LOG_OP : OSIF_LOG_WARN,
                "SolarHash night: standby again after a restart (%d)", (int)rr);
    }
    if (act == SH_NMODE_NONE)
        return;

    mc_set_result r       = MC_SET_OK;
    int           on_done = 0;
    if (act == SH_NMODE_TO_STANDBY) {
        r = nm_soft(0);
    } else {
        if (act == SH_NMODE_RESTORE && stby) {
            r       = nm_soft(1); /* 0.8.11: the end of a Standby night: mining again first */
            on_done = r == MC_SET_OK;
        }
        if (r == MC_SET_OK && to != cur) {
            mc_ctrl_cmd c;
            memset(&c, 0, sizeof c);
            c.v.workmode.mode  = (uint8_t)to;
            c.v.workmode.level = 0;
            r                  = mm_apply_workmode(CTRL_OP_WORKMODE, &c);
        }
    }

    pthread_mutex_lock(&g_sh_lock);
    if (on_done)
        nm_stby_store_locked(0);
    if (r != MC_SET_OK) {
        g_nm_seen     = 0;
        g_nm_retry_at = now + SH_FAN_NMODE_RETRY_MS;
        osif_log(OSIF_LOG_WARN, "SolarHash night: %s refused (%d) – again in 5 min",
                act == SH_NMODE_TO_STANDBY ? "standby"
                        : on_done || !stby ? "work mode"
                                           : "soft-on",
                (int)r);
    } else if (act == SH_NMODE_TO_STANDBY) {
        g_nm_retry_at = 0;
        nm_store_locked(cur);
        nm_stby_store_locked(1);
        g_nm_restby = 1; /* this start is handled */
        osif_log(OSIF_LOG_OP, "SolarHash night: standby (not mining), work mode %d kept", cur);
    } else {
        g_nm_retry_at = 0;
        nm_store_locked(act == SH_NMODE_TO_NIGHT ? cur : -1);
        osif_log(OSIF_LOG_OP, "SolarHash night: work mode %d -> %d (%s)", cur, to,
                act == SH_NMODE_TO_NIGHT ? "night power"
                        : stby           ? "morning, mining again, day mode back"
                                         : "morning, day mode back");
    }
    pthread_mutex_unlock(&g_sh_lock);
}

void sh_fan_tick(void)
{
    pthread_mutex_lock(&g_sh_lock);
    if (!g_loaded)
        load_locked();
    apply_locked(0);
    pthread_mutex_unlock(&g_sh_lock);
    nmode_tick();
}

/* host tests: read systemcfg.ini again (a store written behind the plugin's back) */
void sh_fan_reload_for_test(void)
{
    pthread_mutex_lock(&g_sh_lock);
    load_locked();
    pthread_mutex_unlock(&g_sh_lock);
}

void sh_fan_respawn(void)
{
    pthread_mutex_lock(&g_sh_lock);
    g_target_set = -1;
    g_plan       = -1;
    g_night_lift = 0;
    sh_fan_ctl_stop(&g_ctl); /* restart bumpless from the duty the fan runs at */
    pthread_mutex_unlock(&g_sh_lock);
}

/*
 * Write the changed keys to systemcfg.ini now (mm_cfgstore_commit: file first,
 * then the RAM copy). mm_cfgstore_set() would only change the RAM copy, which the
 * SDK flushes every 30 s; core_miner reads the file for "sh-fan" without an
 * argument, so the page would show the old values until then.
 */
static int store_locked(const sh_fan_req *r)
{
    char        kbuf[SH_FAN_MAX_KEYS][24], vbuf[SH_FAN_MAX_KEYS][8];
    const char *keys[SH_FAN_MAX_KEYS], *vals[SH_FAN_MAX_KEYS];
    size_t      n = sh_fan_cfg_keys(&g_cfg, r, kbuf, vbuf);

    for (size_t i = 0; i < n; i++) {
        keys[i] = kbuf[i];
        vals[i] = vbuf[i];
    }
    return mm_cfgstore_commit(SH_FAN_SECT, keys, vals, n);
}

static int g_pf_user; /* krok 231: the override is the owner's APPLY, not a profile's */

static const char *duty_text(int fixed, char *buf, size_t cap)
{
    if (fixed)
        snprintf(buf, cap, "fixed %d %%", fixed);
    else
        snprintf(buf, cap, "automatic");
    return buf;
}

static const char *target_text(int target, char *buf, size_t cap)
{
    if (target)
        snprintf(buf, cap, "target %d degC", target);
    else
        snprintf(buf, cap, "default target");
    return buf;
}

/* krok 78: the fan in force for core_miner's read (" USE[..]"), RAM; g_sh_lock held */
static void use_write_locked(void)
{
    FILE *f = fopen(SH_FAN_USE_FILE ".tmp", "we");
    if (!f)
        return;
    fprintf(f, "on=%d mode=%d fixed=%d target=%d\n", g_pf_on, g_pf_mode, g_pf_fixed, g_pf_target);
    if (fclose(f) == 0)
        (void)rename(SH_FAN_USE_FILE ".tmp", SH_FAN_USE_FILE);
}

/* krok 231: the duty the fan has, for the records of mm_miner */
int sh_fan_duty_pct(void)
{
    return (fan_dev_last_duty_x10() + 5) / 10;
}

void sh_fan_profile_get(uint8_t mode, int *fixed, int *target)
{
    pthread_mutex_lock(&g_sh_lock);
    if (!g_loaded)
        load_locked();
    int pf = g_pf_on && g_pf_mode == mode;
    if (fixed)
        *fixed = pf ? g_pf_fixed : g_cfg.fixed;
    if (target)
        *target = pf ? g_pf_target : mode < SH_FAN_MODES ? g_cfg.target[mode] : SH_FAN_DEFAULT;
    pthread_mutex_unlock(&g_sh_lock);
}

void sh_fan_profile_set(int on, uint8_t mode, int fixed, int target)
{
    pthread_mutex_lock(&g_sh_lock);
    if (!g_loaded)
        load_locked();
    int changed = on != g_pf_on ||
            (on && (mode != g_pf_mode || fixed != g_pf_fixed || target != g_pf_target));
    if (changed && g_pf_user && (on ? fixed != g_pf_fixed || target != g_pf_target : 1)) {
        char was[24], is[24], wt[24], it[24];
        osif_log(OSIF_LOG_OP,
                "SolarHash fan: your APPLY setting (%s, %s) is dropped, a profile is applied "
                "again – now %s, %s",
                duty_text(g_pf_fixed, was, sizeof was), target_text(g_pf_target, wt, sizeof wt),
                duty_text(on ? fixed : g_cfg.fixed, is, sizeof is),
                target_text(on ? target
                               : g_cfg.target[mode < SH_FAN_MODES ? mode : SH_FAN_MODES - 1],
                        it, sizeof it));
    }
    if (changed)
        g_pf_user = 0;
    g_pf_on     = on;
    g_pf_mode   = mode;
    g_pf_fixed  = fixed;
    g_pf_target = target;
    if (changed) {
        if (on) {
            char d[24], t[24];
            osif_log(OSIF_LOG_OP, "SolarHash fan: profile's fan in work mode %u – %s, %s",
                    (unsigned)mode, duty_text(fixed, d, sizeof d),
                    target_text(target, t, sizeof t));
            if (fixed) { /* a fixed duty takes effect exactly, at once */
                sh_fan_ctl_stop(&g_ctl);
                g_restart_x10 = fixed * 10;
            }
        } else {
            osif_log(OSIF_LOG_OP, "SolarHash fan: profile's fan off – the stored settings again");
        }
        apply_locked(1);
        use_write_locked();
    }
    pthread_mutex_unlock(&g_sh_lock);
}

mc_set_result sh_fan_route(uint16_t op, const struct mc_ctrl_cmd *c)
{
    mc_set_result res = MC_SET_OK;

    (void)op;
    pthread_mutex_lock(&g_sh_lock);
    if (!g_loaded)
        load_locked();
    sh_fan_cfg next = g_cfg;
    if (c->v.sh_fan.kind == SH_FAN_USE) { /* krok 78: the running mode's fan now, as a profile's */
        uint8_t d = c->v.sh_fan.value, tg = c->v.sh_fan.to, m = mm_workmode_running();
        if ((d != SH_FAN_AUTO && (d < SH_FAN_DUTY_MIN || d > SH_FAN_DUTY_MAX)) ||
                (tg != SH_FAN_DEFAULT && (tg < SH_FAN_T_MIN || tg > SH_FAN_T_MAX))) {
            res = MC_SET_ERR_ARG;
        } else {
            g_pf_on     = 1;
            g_pf_user   = 1;
            g_pf_mode   = m;
            g_pf_fixed  = d;
            g_pf_target = tg;
            char dt[24], tt[24];
            osif_log(OSIF_LOG_OP,
                    "SolarHash fan: used in work mode %u – %s, %s (not stored; a profile keeps it)",
                    (unsigned)m, duty_text((int)d, dt, sizeof dt),
                    target_text((int)tg, tt, sizeof tt));
            if (d) {
                sh_fan_ctl_stop(&g_ctl);
                g_restart_x10 = d * 10;
            }
            apply_locked(1);
            use_write_locked();
        }
    } else if (c->v.sh_fan.kind == SH_FAN_TESTFIX) {
        uint8_t d = c->v.sh_fan.value;
        if (d != SH_FAN_AUTO && (d < SH_FAN_DUTY_MIN || d > SH_FAN_DUTY_MAX)) {
            res = MC_SET_ERR_ARG;
        } else {
            int changed = d != g_fix_pct;
            g_fix_pct   = d;
            g_fix_until = osif_now_ms() + SH_FAN_TEST_MS;
            if (changed) {
                if (d) {
                    osif_log(OSIF_LOG_OP, "SolarHash fan: temporary fixed duty %u %% (not stored)",
                            d);
                    sh_fan_ctl_stop(&g_ctl);
                    g_restart_x10 = d * 10;
                } else {
                    osif_log(OSIF_LOG_OP, "SolarHash fan: temporary fixed duty off");
                }
                apply_locked(1);
            }
        }
    } else if (c->v.sh_fan.kind == SH_FAN_TEST) {
        uint8_t t = c->v.sh_fan.value;
        if (t != SH_FAN_DEFAULT && (t < SH_FAN_T_MIN || t > SH_FAN_T_MAX)) {
            res = MC_SET_ERR_ARG;
        } else {
            int changed  = t != g_test_t;
            g_test_t     = t;
            g_test_until = osif_now_ms() + SH_FAN_TEST_MS;
            if (changed) {
                if (t)
                    osif_log(OSIF_LOG_OP,
                            "SolarHash fan: temporary test target %u degC (not stored)", t);
                else
                    osif_log(OSIF_LOG_OP, "SolarHash fan: temporary test target off");
                apply_locked(1);
            }
        }
    } else if (c->v.sh_fan.kind == SH_FAN_NIGHT && c->v.sh_fan.value != SH_FAN_NIGHT_OFF) {
        osif_log(OSIF_LOG_WARN,
                "SolarHash fan: quiet night removed in 0.6.4 – use the night power mode");
        res = MC_SET_ERR_ARG;
    } else if (sh_fan_cfg_apply(&next, &c->v.sh_fan) != 0) {
        res = MC_SET_ERR_ARG;
    } else {
        sh_fan_cfg prev = g_cfg;
        g_cfg           = next;
        if (store_locked(&c->v.sh_fan) != 0) {
            g_cfg = prev;
            osif_log(OSIF_LOG_ERR, "SolarHash fan setting could not be saved — nothing changed");
            res = MC_SET_ERR_HW;
        } else {
            /* ADR-0046: the user's own setting wins over a running profile's fan */
            if (g_pf_on &&
                    (c->v.sh_fan.kind == SH_FAN_FIXED || c->v.sh_fan.kind == SH_FAN_TARGET)) {
                g_pf_on   = 0;
                g_pf_user = 0;
                osif_log(OSIF_LOG_OP, "SolarHash fan: set by hand – the profile's fan ends");
                use_write_locked();
            }
            /* a new fixed duty takes effect exactly, at once (the controller only
             * raises it later if the hottest chip gets above its target) */
            if (c->v.sh_fan.kind == SH_FAN_FIXED && c->v.sh_fan.value != SH_FAN_AUTO) {
                sh_fan_ctl_stop(&g_ctl);
                g_restart_x10 = c->v.sh_fan.value * 10;
            }
            apply_locked(1);
        }
    }
    pthread_mutex_unlock(&g_sh_lock);
    return res;
}
