// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – the 0.4.0 fan controller against a thermal model of
 * the Nano 3S hottest chip (ADR-0008). Model from the measurements of 26. 11. 2026:
 * fan 30 % -> hottest chip ~100-106 degC at 133 W; time constant ~60 s; the chip
 * sensor reads whole degC. Checks: reaches the target, no oscillation, holds a fixed
 * duty when cool, only ever raises a fixed duty, bumpless start.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test regulátoru ventilátoru na tepelném modelu Nana.
 */
#include "sh_fan.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        int ok_ = (cond); \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        if (!ok_) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

/* steady hottest-chip temperature for a fan duty (percent), degC */
static double t_eq(double duty, double load)
{
    return 72.0 + load * 1600.0 / (duty + 23.0); /* 30 % -> ~102, 60 % -> ~91, 100 % -> ~85 */
}

typedef struct {
    double t;     /* hottest chip, degC */
    double duty;  /* fan, percent (actual, slews 10 %/s) */
    double tau_s; /* thermal time constant, s */
    double load;  /* 1.0 = 133 W */
} model;

static void model_step(model *m, double cmd, double dt)
{
    double d   = cmd - m->duty;
    double lim = 10.0 * dt;
    m->duty += d > lim ? lim : d < -lim ? -lim : d;
    m->t += dt / m->tau_s * (t_eq(m->duty, m->load) - m->t);
}

/* run sim_s seconds; returns final temp; reports max overshoot after first crossing
 * and the number of duty direction reversals in the last half */
static int g_delay_steps; /* sensor dead time, 100 ms steps */

static double run(model *m, sh_fan_ctl *c, int target, int floor_pct, int sim_s, double *t_min,
        double *t_max_late, int *flips_late, int *duty_out)
{
    uint64_t now      = 1000000;
    int      last_cmd = -1, dir = 0;
    *t_min      = 1e9;
    *t_max_late = -1e9;
    *flips_late = 0;
    static double hist[4096];
    for (int i = 0; i < 4096; i++)
        hist[i] = m->t;
    for (int s = 0; s < sim_s * 10; s++) { /* 100 ms steps */
        now += 100;
        hist[s % 4096] = m->t;
        double seen    = hist[(s - g_delay_steps + 4096 * 4) % 4096];
        int    tmax    = (int)floor(seen + 0.5);
        int    cmd     = sh_fan_ctl_step(c, tmax, target, floor_pct, (int)(m->duty * 10), now);
        model_step(m, cmd, 0.1);
        if (s > sim_s * 5) {
            if (m->t < *t_min)
                *t_min = m->t;
            if (m->t > *t_max_late)
                *t_max_late = m->t;
            if (last_cmd >= 0 && cmd != last_cmd) {
                int nd = cmd > last_cmd ? 1 : -1;
                if (dir && nd != dir)
                    (*flips_late)++;
                dir = nd;
            }
        }
        last_cmd = cmd;
    }
    *duty_out = last_cmd;
    return m->t;
}

/* Změna C: night with the plan2 + ceiling path, as sh_fan_mm.c runs it every 2 s */
static void night_run(model *m, const sh_fan_cfg *cfg, int hour, int sim_s, double *t_max,
        int *duty_max, int *lifted)
{
    sh_fan_ctl c    = { 0 };
    uint64_t   now  = 5000000;
    int        lift = 0;
    *t_max          = -1e9;
    *duty_max       = 0;
    *lifted         = 0;
    for (int s = 0; s < sim_s * 10; s++) {
        now += 100;
        int tmax = (int)floor(m->t + 0.5), tg, fl, ce;
        if (!sh_fan_plan2(cfg, 2, hour, tmax, &lift, &tg, &fl, &ce))
            break;
        int cmd = sh_fan_ctl_step2(&c, tmax, tg, fl, ce, (int)(m->duty * 10), now);
        model_step(m, cmd, 0.1);
        if (s > 100 && m->t > *t_max)
            *t_max = m->t;
        if (cmd > *duty_max)
            *duty_max = cmd;
        if (lift)
            *lifted = 1;
    }
}

int main(void)
{
    double lo, hi;
    int    flips, duty;

    printf("== controller on the hottest chip, thermal model of the Nano 3S\n");
    for (int tau = 30; tau <= 120; tau += 45) {
        int targets[] = { 85, 90, 95, 100 };
        for (size_t i = 0; i < sizeof targets / sizeof targets[0]; i++) {
            model      m   = { 103.0, 30.0, tau, 1.0 };
            sh_fan_ctl c   = { 0 };
            double     end = run(&m, &c, targets[i], SH_FAN_DUTY_MIN, 900, &lo, &hi, &flips, &duty);
            CHECK(fabs(end - targets[i]) <= 1.5 && hi - lo <= 3.0 && flips <= 8,
                    "tau %3d s, target %3d: end %.1f degC, last 7.5 min %.1f-%.1f, %d reversals, "
                    "fan %d %%",
                    tau, targets[i], end, lo, hi, flips, duty);
        }
    }

    printf("== robustness: 15 s sensor dead time (telemetry age), tau 60 s\n");
    g_delay_steps = 150;
    for (int target = 85; target <= 100; target += 5) {
        model      m   = { 103.0, 30.0, 60, 1.0 };
        sh_fan_ctl c   = { 0 };
        double     end = run(&m, &c, target, SH_FAN_DUTY_MIN, 900, &lo, &hi, &flips, &duty);
        CHECK(fabs(end - target) <= 1.5 && hi - lo <= 3.0 && flips <= 8,
                "dead time 15 s, target %3d: end %.1f, late %.1f-%.1f, %d reversals", target, end,
                lo, hi, flips);
    }
    g_delay_steps = 0;

    printf("== reaction time: 100 -> 85 degC (tau 60 s)\n");
    {
        model      m       = { 100.0, 30.0, 60, 1.0 };
        sh_fan_ctl c       = { 0 };
        uint64_t   now     = 1000000;
        int        reached = -1;
        for (int s = 0; s < 6000 && reached < 0; s++) {
            now += 100;
            int cmd = sh_fan_ctl_step(&c, (int)floor(m.t + 0.5), 85, 25, (int)(m.duty * 10), now);
            model_step(&m, cmd, 0.1);
            if (m.t <= 86.0)
                reached = s / 10;
        }
        CHECK(reached > 0 && reached <= 300,
                "hottest chip within 1 degC of 85 after %d s (<= 5 min)", reached);
    }

    printf("== fixed duty is a floor: held while cool, raised only when hot\n");
    {
        model      m = { 85.0, 60.0, 60, 0.6 }; /* low load: chips cool */
        sh_fan_ctl c = { 0 };
        run(&m, &c, SH_FAN_FIXED_TMAX, 60, 600, &lo, &hi, &flips, &duty);
        CHECK(duty == 60, "cool chips: fixed 60 %% held exactly (%d %%)", duty);
        m.load = 1.15; /* hotter */
        run(&m, &c, SH_FAN_FIXED_TMAX, 30, 900, &lo, &hi, &flips, &duty);
        CHECK(duty > 30 && m.t <= SH_FAN_FIXED_TMAX + 1.5,
                "hot chips with fixed 30 %%: fan raised to %d %%, hottest %.1f degC (limit %d)",
                duty, m.t, SH_FAN_FIXED_TMAX);
    }

    printf("== bumpless start and limits\n");
    {
        sh_fan_ctl c = { 0 };
        CHECK(sh_fan_ctl_step(&c, 95, 95, 25, 393, 1000) == 39,
                "first step = duty the fan runs at (39 %%)");
        CHECK(sh_fan_ctl_step(&c, 95, 95, 25, 0, 1500) == 39, "no step before 2 s");
        CHECK(sh_fan_ctl_step(&c, 120, 95, 25, 0, 3000) <= 49, "max +10 %% per step");
        sh_fan_ctl d = { 0 };
        sh_fan_ctl_step(&d, 70, 95, 25, 1000, 1000);
        CHECK(sh_fan_ctl_step(&d, 70, 95, 25, 0, 3000) >= 97, "max -3 %% per step (quiet descent)");
        sh_fan_ctl e = { 0 };
        CHECK(sh_fan_ctl_step(&e, -273, 95, 50, 300, 1000) == 50, "start below floor -> floor");
        CHECK(sh_fan_ctl_step(&e, -273, 95, 50, 0, 5000) == 50, "unknown temperature holds");
    }

    printf("== which control drives the fan\n");
    {
        sh_fan_cfg cfg = { { 0, 0, 0 }, 0, 0, 22, 7, 0, 22, 7 };
        int        t, f;
        CHECK(sh_fan_plan(&cfg, 2, &t, &f) == 0, "auto + no target -> SDK PID (factory)");
        cfg.target[2] = 92;
        CHECK(sh_fan_plan(&cfg, 2, &t, &f) == 1 && t == 92 && f == 25,
                "auto + target 92 -> plugin, floor 25");
        CHECK(sh_fan_plan(&cfg, 1, &t, &f) == 0, "other mode without target -> SDK PID");
        cfg.fixed = 45;
        CHECK(sh_fan_plan(&cfg, 1, &t, &f) == 1 && t == SH_FAN_FIXED_TMAX && f == 45,
                "fixed 45 without target -> plugin, limit %d, floor 45", SH_FAN_FIXED_TMAX);
        CHECK(sh_fan_plan(&cfg, 2, &t, &f) == 1 && t == 92 && f == 45,
                "fixed 45 + target 92 -> limit 92");
    }

    printf("== night quiet mode: cap 35 %%, model\n");
    {
        sh_fan_cfg cfg = { { 0, 0, 88 }, 0, 35, 22, 7, 0, 22, 7 };
        model      m   = { t_eq(70, 1.0), 70, 60, 1.0 }; /* day: target 88 at ~70 % */
        double     tm;
        int        dm, lifted;
        night_run(&m, &cfg, 23, 1800, &tm, &dm, &lifted);
        CHECK(dm <= 35 && !lifted && m.t < 101.5,
                "133 W, 22:00 from a day of 70 %%: fan held at <= 35 %% (max %d), hottest chip "
                "settles at %.1f degC (model), cap never lifted",
                dm, m.t);
        model w = { t_eq(35, 1.15), 35, 60, 1.15 }; /* warmer room / more heat: 35 % not enough */
        night_run(&w, &cfg, 23, 1800, &tm, &dm, &lifted);
        CHECK(lifted && tm < 104.5 && dm > 35,
                "too hot at 35 %% (model ~%.0f degC): safety lifts the cap, hottest chip peaks at "
                "%.1f degC, fan up to %d %%",
                t_eq(35, 1.15), tm, dm);
        model d = { t_eq(70, 1.0), 70, 60, 1.0 };
        night_run(&d, &cfg, 12, 600, &tm, &dm, &lifted);
        CHECK(dm > 35 && !lifted, "by day the same settings are not capped (fan max %d %%)", dm);
    }

    printf("test_sh_fan_sim: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
