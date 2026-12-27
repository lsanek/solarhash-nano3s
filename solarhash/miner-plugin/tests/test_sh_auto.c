// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the Boost search logic (sh_auto.c, 0.7.3, ADR-0019).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test hledání Boostu na modelu Nana: najde nejlepší bod modelu (nejvíc TH/s do 138 W),
 *     začne od továrního napětí, finále střídavě, meze teploty a chyb, soubor v4; 0.7.8: chyby
 *     při dorovnání, průběh z 5. 12., pokračování po restartu a snížení stropu po výpadku.
 *
 * A model Nano from the measurements of 27./28. 11. and 4. 12.:
 *   - power ~ f * V^2, 0.6 % more per degC of the hottest chip, the fan itself 4.5 / 2.5 /
 *     1.5 W at a target of 85 / 90 / 95+ degC; the hottest chip settles at the fan target
 *     - 2 degC, plus 0.5 degC per W over 142 W (the fan at its limit);
 *   - hashrate 15.87 GH/s per MHz, fewer TH/s per MHz with little voltage margin over the
 *     error cliff (4. 12.: 422 MHz 3704 mV 6.31 TH/s, 3756 mV 6.83 TH/s): 7 % less at the
 *     cliff, nothing missing 80 mV above it; +-1 % noise on every sample;
 *   - errors: chip 4 2.8 % whatever the voltage (28. 11.), the others ~1 %; every chip falls
 *     off a cliff (15 %) below 3716 + 2.6 mV per MHz over 422 (chip 5: 26 mV more).
 * The best point of the model is found by brute force over the same grid and compared.
 */
#include "sh_auto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

/* ---- the model Nano ----------------------------------------------------------------- */
static double   g_pf = 1.0; /* power factor of the Nano */
static int      g_shift;    /* chips need this many mV more */
static int      g_warm;     /* a weaker fan: the hottest chip this much warmer */
static unsigned g_seed = 1;
static long     g_time_s;
static int      g_out_of_range, g_windows, g_fans_tried; /* mask 1 85, 2 90, 4 95, 8 100 */

static double fan_w(int fan)
{
    return fan <= 85 ? 4.5 : fan <= 90 ? 2.5 : 1.5;
}
static int vmin(int chip, int f)
{
    return 3716 + (f - 422) * 26 / 10 + (chip == 4 ? 26 : 0) + g_shift;
}
/* power and hottest chip once settled */
static double settle(int f, int v, int fan, double *t)
{
    double temp = fan - 2 + g_warm, p = 0;
    for (int i = 0; i < 60; i++) {
        p    = g_pf * 2.32e-8 * f * (double)v * v * (1 + 0.006 * (temp - 91)) + fan_w(fan);
        temp = fan - 2 + g_warm + (p > 142 ? (p - 142) * 0.5 : 0);
    }
    *t = temp;
    return p;
}
static double yield(int f, int v)
{
    double m = v - (3716 + (f - 422) * 2.6 + g_shift);
    if (m < 0)
        return 0.93;
    return m >= 80 ? 1.0 : 1 - 0.07 * (1 - m / 80) * (1 - m / 80);
}
static double noise(void)
{
    g_seed = g_seed * 1103515245u + 12345u;
    return ((int)((g_seed >> 16) % 2001) - 1000) / 1000.0 * 0.01;
}
static void errors(int f, int v, uint32_t *pass, uint32_t *fail)
{
    for (int i = 0; i < 12; i++) {
        int e   = v < vmin(i, f) ? 1500 : i == 3 ? 280 : 80 + i * 4; /* 0.01 % */
        pass[i] = (uint32_t)(10000 - e);
        fail[i] = (uint32_t)e;
    }
}
/* the window of the step now, sampled every 10 s */
static void window(const sh_auto *a, sh_auto_meas *m)
{
    sh_auto_win w;
    uint32_t    pass[12], fail[12];
    double      t, p = settle(a->mhz, a->mv, a->fan, &t);
    memset(&w, 0, sizeof w);
    errors(a->mhz, a->mv, pass, fail);
    for (int s = 0; s < sh_auto_meas_s(a) / SH_AUTO_SAMPLE_S; s++)
        sh_auto_win_add(&w, (int)(p * 1000), 15.87 * a->mhz * yield(a->mhz, a->mv) * (1 + noise()),
                (int)(t + 0.5), a->mv, 12, pass, fail);
    sh_auto_win_meas(&w, m);
}
/* the best point of the model (useful GH/s), its W and the point */
static int model_best(int *bf, int *bv, int *bfan, double *bw)
{
    static const int fans[] = SH_AUTO_FANS;
    double           best   = 0;
    for (int k = 0; k < SH_AUTO_FAN_N; k++)
        for (int v = SH_AUTO_VOLT_FLOOR; v <= SH_AUTO_VOLT_CEIL; v += 2)
            for (int f = SH_AUTO_FREQ_MIN; f <= SH_AUTO_FREQ_MAX; f += 2) {
                double t, p;
                if (sh_auto_grid_up(v) != v || v < vmin(4, f))
                    continue;
                p = settle(f, v, fans[k], &t);
                /* 0.7.6: the 100 degC target has its own limits */
                if (p > SH_AUTO_W_MAX_X10 / 10.0 ||
                        t > (fans[k] >= SH_AUTO_FAN_HOT ? SH_AUTO_TAVG_MAX_HOT : SH_AUTO_TAVG_MAX))
                    continue;
                /* average errors above the cliff: chip 4 2.80 %, chip i 0.80 + 0.04 * i % */
                double g = 15.87 * f * yield(f, v) * (1 - (280 + 1224 - 92) / 12.0 / 10000);
                if (g > best) {
                    best  = g;
                    *bf   = f;
                    *bv   = v;
                    *bfan = fans[k];
                    *bw   = p;
                }
            }
    return (int)best;
}

static void run(sh_auto *a, int start_mv)
{
    sh_auto_meas m;
    g_time_s = g_out_of_range = g_windows = g_fans_tried = 0;
    sh_auto_start(a, start_mv);
    while (!a->done && g_windows++ < 400) {
        if (a->mv < SH_AUTO_VOLT_FLOOR || a->mv > SH_AUTO_VOLT_CEIL || a->mhz < SH_AUTO_FREQ_MIN ||
                a->mhz > SH_AUTO_FREQ_MAX)
            g_out_of_range++;
        g_fans_tried |= a->fan == 85 ? 1 : a->fan == 90 ? 2 : a->fan == 95 ? 4 : 8;
        window(a, &m);
        /* 0.7.8: the driver ends a window with gross errors after SH_AUTO_GROSS_MIN samples */
        g_time_s += sh_auto_settle_s(a) +
                (sh_auto_gross(&m) ? SH_AUTO_GROSS_MIN * SH_AUTO_SAMPLE_S : sh_auto_meas_s(a));
        int k = a->kind, f = a->mhz, v = a->mv, fan = a->fan;
        int r = sh_auto_result(a, &m);
        if (getenv("TRACE"))
            printf("     %-7s %d/%d/%d: %.1f W %d (%d) GH/s %d/%d degC -> %s\n",
                    sh_auto_kind_text(k), f, v, fan, m.w_x10 / 10.0, m.ghs, m.eff_ghs, m.tavg,
                    m.tmax, sh_auto_verdict_text(r));
    }
}

static int all_within(const sh_auto *a)
{
    for (int i = 0; i < a->n; i++) {
        const sh_auto_meas *m   = &a->pt[i].m;
        int                 hot = a->pt[i].fan >= SH_AUTO_FAN_HOT; /* 0.7.6 */
        if (a->pt[i].ok &&
                (m->w_x10 > SH_AUTO_W_MAX_X10 ||
                        m->tavg > (hot ? SH_AUTO_TAVG_MAX_HOT : SH_AUTO_TAVG_MAX) ||
                        m->tmax > (hot ? SH_AUTO_TPEAK_MAX_HOT : SH_AUTO_TPEAK_MAX) ||
                        m->err_x100 > SH_AUTO_ERR_MAX_X100))
            return 0;
    }
    return 1;
}

int main(void)
{
    static sh_auto a;
    sh_auto_meas   m;
    static char    buf[24576];

    printf("== rail grid\n");
    CHECK(sh_auto_grid_up(3600) == 3600 && sh_auto_grid_up(3601) == 3626 &&
                    sh_auto_grid_up(3756) == 3756 && sh_auto_grid_up(3757) == 3782 &&
                    sh_auto_grid_up(3599) == 3600 && sh_auto_grid_up(3574) == 3574 &&
                    sh_auto_grid_up(3573) == 3574,
            "3600 +- k * 26 mV, rounded up");

    printf("== window: the two worst chips are not judged by 4 %%, hottest chip peak and "
           "average\n");
    {
        sh_auto_win w;
        uint32_t    pass[12], fail[12];
        memset(&w, 0, sizeof w);
        for (int i = 0; i < 12; i++) {
            int e   = i == 3 ? 280 : i == 9 ? 520 : 100;
            pass[i] = (uint32_t)(10000 - e);
            fail[i] = (uint32_t)e;
        }
        sh_auto_win_add(&w, 140000, 6700.0, 91, 3764, 12, pass, fail);
        sh_auto_win_add(&w, 142000, 6700.0, 95, 3764, 12, pass, fail);
        sh_auto_win_meas(&w, &m);
        CHECK(m.ign_chip[0] == 10 && m.ign_x100[0] == 520 && m.ign_chip[1] == 4 &&
                        m.ign_x100[1] == 280,
                "ignored: chip 10 5.20 %%, chip 4 2.80 %% (%d %d, %d %d)", m.ign_chip[0],
                m.ign_x100[0], m.ign_chip[1], m.ign_x100[1]);
        CHECK(m.err_x100 == 100 && m.err_chip == 1, "judged worst: chip 1 1.00 %%");
        CHECK(m.w_x10 == 1410 && m.tmax == 95 && m.tavg == 93 && m.ghs == 6700,
                "141.0 W, hottest 95 peak / 93 average, 6700 GH/s raw");
        CHECK(m.err_avg_x100 == (280 + 520 + 1000) / 12 &&
                        m.eff_ghs == 6700 * (10000 - 150) / 10000,
                "useful %d GH/s at %d.%02d %% average errors (as on the main page)", m.eff_ghs,
                m.err_avg_x100 / 100, m.err_avg_x100 % 100);
    }

    printf("== the results file of a full table fits the core's buffer (0.7.6: per chip)\n");
    {
        static char big[65536]; /* sh_auto_core.c */
        sh_auto_start(&a, 3626);
        a.n = SH_AUTO_MAX_POINTS;
        for (int i = 0; i < a.n; i++) {
            sh_auto_point *p = &a.pt[i];
            memset(p, 0, sizeof *p);
            p->mhz = 1000 + i, p->mv = 3990, p->fan = 100, p->kind = SH_STEP_FINAL, p->ok = 1;
            p->m.w_x10 = 1499, p->m.ghs = p->m.eff_ghs = p->m.spd_ghs = 99999, p->m.nonce = 1;
            p->m.fr_mhz = 999, p->m.tmax = p->m.tavg = 105,
            p->m.err_x100 = p->m.err_avg_x100 = 9999;
            p->m.err_chip = 12, p->m.ign_chip[0] = 11, p->m.ign_chip[1] = 12;
            p->m.ign_x100[0] = p->m.ign_x100[1] = 9999, p->m.chip_n = 12;
            for (int c = 0; c < 12; c++) {
                p->m.chip_ghs[c] = 99999, p->m.chip_e[c] = 9999, p->m.chip_t[c] = 105;
                p->m.chip_mv[c] = 4000, p->m.chip_fr[c] = 999;
            }
        }
        a.res     = a.pt[0].m;
        a.res_mhz = 1000;
        a.result  = 0;
        int r     = sh_auto_json(&a, "done", "05.12. 10:00", 0, big, sizeof big);
        CHECK(r == 0 && strlen(big) < sizeof big,
                "%d points with the longest numbers: %zu of %zu bytes", SH_AUTO_MAX_POINTS,
                strlen(big), sizeof big);
    }

    printf("== window: TH/s of the verified nonces (0.7.6, 4. 12. 20:00)\n");
    {
        /* 466 MHz base on the Nano: GHSspd 6.99 TH/s, verified nonces 5.93 TH/s */
        sh_auto_win w;
        uint32_t    pass[12], fail[12];
        memset(&w, 0, sizeof w);
        for (int i = 0; i < 12; i++) {
            pass[i] = 978;
            fail[i] = 22;
        }
        double per_s = 5930.0 * 1e9 / 4294967296.0; /* Diff1 Work per second */
        for (int t = 0; t < 30; t++) {
            sh_auto_win_add(&w, 149000, 6990.0, 90, 3782, 12, pass, fail);
            sh_auto_win_nonce(&w, 1e6 + per_s * 10 * t, 5000000u + 10000u * t, 491);
        }
        sh_auto_win_meas(&w, &m);
        CHECK(m.nonce == 1 && m.ghs >= 5928 && m.ghs <= 5932 && m.eff_ghs == 6836 &&
                        m.spd_ghs == 6990 && m.fr_mhz == 491,
                "verified %d GH/s kept, the search ranks by GHSspd minus errors (%d: precise; "
                "~25 nonces a minute are not, 0.7.7), real %d MHz",
                m.ghs, m.eff_ghs, m.fr_mhz);
        /* a measured point with verified under 75 % of it: lost (gross only, ADR-0024) */
        sh_auto_start(&a, 3782);
        for (int k = 0; k < 8 && a.kind == SH_STEP_FILL; k++) {
            sh_auto_meas f;
            memset(&f, 0, sizeof f);
            f.samples = 6, f.w_x10 = 1378, f.ghs = f.eff_ghs = f.spd_ghs = 7000, f.tmax = 90;
            f.tavg = 90, f.rail_mv = a.mv;
            sh_auto_result(&a, &f);
        }
        sh_auto_meas l = m;
        l.w_x10        = 1378;
        l.rail_mv      = a.mv;
        l.tmax = l.tavg = 90;
        l.ghs           = 5000; /* 73 % of 6836 */
        int vl          = a.kind == SH_STEP_MEASURE ? sh_auto_result(&a, &l) : -1;
        CHECK(vl == SH_AUTO_LOST && !a.pt[a.n - 1].ok &&
                        !strcmp(sh_auto_verdict_text(SH_AUTO_LOST), "lost"),
                "verified 5000 of 6836 GHSspd useful (73 %%): lost, not kept");
        sh_auto_start(&a, 3782);
        for (int k = 0; k < 8 && a.kind == SH_STEP_FILL; k++) {
            sh_auto_meas f;
            memset(&f, 0, sizeof f);
            f.samples = 6, f.w_x10 = 1378, f.ghs = f.eff_ghs = f.spd_ghs = 7000, f.tmax = 90;
            f.tavg = 90, f.rail_mv = a.mv;
            sh_auto_result(&a, &f);
        }
        l.ghs = 5930; /* 87 %: the 4. 12. point is not thrown out here, the final decides */
        vl    = a.kind == SH_STEP_MEASURE ? sh_auto_result(&a, &l) : -1;
        CHECK(vl == SH_AUTO_KEPT, "verified 87 %% of it: kept for the final to decide (%d)", vl);
        memset(&w, 0, sizeof w);
        for (int t = 0; t < 3; t++) {
            sh_auto_win_add(&w, 149000, 6990.0, 90, 3782, 12, pass, fail);
            sh_auto_win_nonce(&w, 1e6 + per_s * 10 * t, 5000000u + 10000u * t, 491);
        }
        sh_auto_win_meas(&w, &m);
        CHECK(m.nonce == 0 && m.ghs == 6990 && m.eff_ghs == 6990 * (10000 - 220) / 10000,
                "20 s of nonces (< %d s): not enough, GHSspd minus the errors, flagged (%d)",
                SH_AUTO_NONCE_MIN_S, m.eff_ghs);
        memset(&w, 0, sizeof w);
        for (int t = 0; t < 30; t++) {
            sh_auto_win_add(&w, 149000, 6990.0, 90, 3782, 12, pass, fail);
            sh_auto_win_nonce(&w, 1e6, 5000000u + 10000u * t, 491);
        }
        sh_auto_win_meas(&w, &m);
        CHECK(m.nonce == 0, "no new nonce in the window (pool away): not a verified window");
    }

    printf("== search on the model Nano (factory High rail 3704 mV)\n");
    {
        int    bf = 0, bv = 0, bfan = 0;
        double bw   = 0;
        int    best = model_best(&bf, &bv, &bfan, &bw);
        printf("     model best: %d MHz / %d mV / fan %d, %.1f W, %d GH/s useful\n", bf, bv, bfan,
                bw, best);
        run(&a, 3704);
        CHECK(a.done == 1 && a.result >= 0, "finished with a Boost point (%d windows, %d points)",
                a.tried, a.n);
        CHECK(!g_out_of_range, "never outside %d-%d mV / %d-%d MHz", SH_AUTO_VOLT_FLOOR,
                SH_AUTO_VOLT_CEIL, SH_AUTO_FREQ_MIN, SH_AUTO_FREQ_MAX);
        CHECK(a.pt[0].mv == 3704 && a.start_mv == 3704,
                "first point at the factory rail, nothing from a stored profile (%d mV)",
                a.pt[0].mv);
        const sh_auto_point *b = a.result >= 0 ? &a.pt[a.result] : NULL;
        if (b) {
            printf("     Boost: %d MHz / %d mV / fan %d: %.1f W, %d GH/s (useful %d), %d/%d degC\n",
                    a.res_mhz, b->mv, b->fan, a.res.w_x10 / 10.0, a.res.ghs, a.res.eff_ghs,
                    a.res.tavg, a.res.tmax);
            CHECK(a.res.eff_ghs * 1000L >= best * 995L,
                    "within 0.5 %% of the model's best (%d vs %d GH/s useful)", a.res.eff_ghs,
                    best);
            CHECK(a.res.w_x10 >= 1370 && a.res.w_x10 <= SH_AUTO_W_MAX_X10,
                    "%.1f W: filled up to the limit, at most 138 W (ADR-0052)", a.res.w_x10 / 10.0);
            /* ADR-0052: 138 W, the band 137.5-138.0 W */
            int lo = 9999, hi = 0, bound = 0, loose = 0;
            for (int i = 0; i < a.n; i++)
                if (a.pt[i].kind == SH_STEP_MEASURE && a.pt[i].ok) {
                    const sh_auto_point *q = &a.pt[i];
                    /* 0.7.8: under the band only where the chips carry no more frequency at this
                     * voltage (the model's error cliff within SH_AUTO_ERR_GAP + 2 MHz) */
                    if (q->m.w_x10 < 1365) {
                        if (q->mv < vmin(4, q->mhz + SH_AUTO_ERR_GAP + 2))
                            bound++;
                        else
                            loose++;
                        continue;
                    }
                    lo = q->m.w_x10 < lo ? q->m.w_x10 : lo;
                    hi = q->m.w_x10 > hi ? q->m.w_x10 : hi;
                }
            /* the model takes ~0.8 W per 2 MHz (the Nano 0.22 W, 4. 12.): a point under 137.5 W
             * is one where 2 MHz more went over 138 W */
            CHECK(lo >= 1365 && hi <= SH_AUTO_W_MAX_X10 && !loose,
                    "every measured point %.1f-%.1f W (137.5-138.0, or 2 MHz under 138 W), "
                    "%d under it bound by the errors, %d without reason",
                    lo / 10.0, hi / 10.0, bound, loose);
            /* 0.7.8: no point measured past the error cliff (5. 12.: 520 MHz, 54 %%) */
            int past = 0;
            for (int i = 0; i < a.n; i++)
                past += a.pt[i].kind == SH_STEP_MEASURE && a.pt[i].mv < vmin(4, a.pt[i].mhz);
            CHECK(!past, "no point measured past the error cliff (%d)", past);
            CHECK(b->fan == bfan && b->mv == bv, "the model's fan target and voltage (%d, %d mV)",
                    b->fan, b->mv);
            int weak4 = 0;
            for (int k = 0; k < SH_AUTO_IGNORE; k++)
                weak4 |= a.res.ign_chip[k] == 4 && a.res.ign_x100[k] == 280;
            CHECK(weak4, "chip 4 (2.8 %%) is ignored and named");
        }
        int finals = 0, alt = 1, last = -1;
        for (int i = 0; i < a.n; i++) {
            if (a.pt[i].kind == SH_STEP_FINAL) {
                int id = a.pt[i].fan * 10000 + a.pt[i].mv;
                alt &= id != last;
                last = id;
                finals++;
            }
        }
        CHECK(g_fans_tried == 15, "tried 85, 90, 95 and 100 degC (mask %d)", g_fans_tried);
        CHECK(finals == SH_AUTO_FINALISTS * SH_AUTO_FINAL_ROUNDS && alt,
                "final: %d windows, the two finalists alternately", finals);
        CHECK(all_within(&a),
                "every point within the limits is at most 148 W, 100/102 degC (fan 100: 101/104), "
                "4 %%");
        /* 0.7.6: the narrow band takes more fill windows (0.7.3: under 4 h); 0.7.8: gross errors
         * end a window after 30 s */
        CHECK(g_time_s < 330 * 60,
                "windows take %ld min (without the rail and fan pacing; 0.7.7 296, 0.7.8 more "
                "fill windows at the error limit, under the 5.5 h on the page)",
                g_time_s / 60);
        CHECK(sh_auto_json(&a, "done", "04.12. 16:00", 0, buf, sizeof buf) == 0,
                "results file fits (%zu bytes)", strlen(buf));
        CHECK(strstr(buf, "\"v\":4,\"state\":\"done\",\"why\":\"ok\"") && strstr(buf, "\"spd\":") &&
                        strstr(buf, "\"nv\":0") && strstr(buf, "\"fr\":") &&
                        strstr(buf,
                                "\"start\":3704,\"cap\":138.0,\"cut\":0.0,\"rs\":0,\"go\":0,"
                                "\"best\":{\"f\":") &&
                        strstr(buf, "\"ths\":") && strstr(buf, "\"eths\":") &&
                        strstr(buf, "\"ta\":") && strstr(buf, "\"ew\":") &&
                        strstr(buf, "\"weak\":[{\"c\":4,\"e\":2.80}]") &&
                        strstr(buf, "\"k\":\"final\"") && strstr(buf, "\"k\":\"measure\""),
                "file v4: TH/s, GHSspd, nonce flag, real MHz, errors, start rail, final");
    }

    printf("== another Nano: factory High at 3652 mV\n");
    run(&a, 3652);
    CHECK(a.pt[0].mv == 3652 && a.done == 1 && a.result >= 0,
            "starts at its own factory rail and finds a point");

    printf("== a hotter Nano (+6 %% power)\n");
    {
        g_pf      = 1.06;
        int    bf = 0, bv = 0, bfan = 0;
        double bw   = 0;
        int    best = model_best(&bf, &bv, &bfan, &bw);
        run(&a, 3704);
        CHECK(a.done == 1 && a.result >= 0 && a.res.eff_ghs * 1000L >= best * 995L &&
                        a.res.w_x10 <= SH_AUTO_W_MAX_X10 && all_within(&a),
                "%d GH/s useful at %.1f W (model %d at %d/%d/%d)", a.res.eff_ghs,
                a.res.w_x10 / 10.0, best, bf, bv, bfan);
        g_pf = 1.0;
    }

    printf("== chips that need 60 mV more\n");
    {
        g_shift   = 60;
        int    bf = 0, bv = 0, bfan = 0;
        double bw   = 0;
        int    best = model_best(&bf, &bv, &bfan, &bw);
        run(&a, 3704);
        const sh_auto_point *b = a.result >= 0 ? &a.pt[a.result] : NULL;
        CHECK(b && a.res.eff_ghs * 1000L >= best * 995L && b->mv >= vmin(4, a.res_mhz),
                "the search goes up: %d mV, %d GH/s useful (model %d)", b ? b->mv : 0,
                a.res.eff_ghs, best);
    }

    printf("== a Nano whose chips are never stable (400 mV more needed)\n");
    g_shift = 400;
    run(&a, 3704);
    CHECK(a.done == 1 && a.result < 0 && g_windows < 120, "no point (%d windows)", g_windows);
    CHECK(sh_auto_json(&a, "done", "", 0, buf, sizeof buf) == 0 && strstr(buf, "\"best\":null"),
            "file: best null");
    g_shift = 0;

    printf("== a weaker fan: chips 12 degC warmer\n");
    g_warm = 12;
    run(&a, 3704);
    {
        int hot100 = 0;
        for (int i = 0; i < a.n; i++)
            hot100 |= a.pt[i].fan == 100 && a.pt[i].kind == SH_STEP_MEASURE;
        CHECK(a.done == 1 && all_within(&a) && !hot100,
                "the fan cannot hold 90 degC and hotter: those targets given up, %s",
                a.result >= 0 ? "a point at 85 degC" : "no point");
    }
    g_warm = 0;

    printf("== ranking: no band of \"equal\" (0.7.2 took two points within 1 %% as equal)\n");
    {
        sh_auto x;
        memset(&x, 0, sizeof x);
        x.n          = 2;
        x.cap_x10    = SH_AUTO_W_MAX_X10;
        x.pt[0].kind = x.pt[1].kind = SH_STEP_MEASURE;
        x.pt[0].ok = x.pt[1].ok = 1;
        x.pt[0].m.eff_ghs       = 6800;
        x.pt[0].m.w_x10         = 1360;
        x.pt[1].m.eff_ghs       = 6834; /* 0.5 % more, 2 W more */
        x.pt[1].m.w_x10         = 1378;
        CHECK(sh_auto_best(&x) == 1, "0.5 %% more TH/s wins");
        x.pt[1].m.eff_ghs = 6800;
        CHECK(sh_auto_best(&x) == 0, "exactly equal: the one with less power");
    }

    printf("== the final: a finalist over the limit once (warmer room), then errors\n");
    {
        int k_power = 0, k_err = 0, first = -1;
        sh_auto_start(&a, 3704);
        while (!a.done) {
            window(&a, &m);
            if (a.kind == SH_STEP_FINAL) {
                int id = a.fan * 10000 + a.mv;
                if (first < 0)
                    first = id;
                if (id == first && !k_power) {
                    m.w_x10 = 1393;
                    k_power = a.mhz;
                } else if (id == first && k_power && a.mhz < k_power && a.mhz >= k_power - 8 &&
                        !k_err) {
                    k_err = 1; /* the repeat a few MHz lower is fine */
                } else if (id == first && k_err == 1) {
                    m.ign_x100[0] = 1200; /* its second round: a chip over 10 % */
                    k_err         = 2;
                }
            }
            sh_auto_result(&a, &m);
        }
        const sh_auto_point *b = a.result >= 0 ? &a.pt[a.result] : NULL;
        CHECK(k_power && k_err == 2,
                "the first finalist: 139.3 W (over 138) -> repeated lower by what it was over, "
                "then "
                "a chip over 10 %%");
        CHECK(b && b->fan * 10000 + b->mv != first, "the other finalist wins (%d / %d mV)",
                b ? b->fan : 0, b ? b->mv : 0);
    }

    printf("== krok 214: every finalist over the limit in its last measurement (25. 12., 2nd "
           "Nano)\n");
    {
        /* the room is 3 W warmer in the final than in the search: before, no Boost after 5.5 h */
        sh_auto_start(&a, 3704);
        int low = 0;
        while (!a.done) {
            window(&a, &m);
            if (a.kind == SH_STEP_FINAL)
                m.w_x10 += 30;
            sh_auto_result(&a, &m);
        }
        for (int k = 0; k < a.fin_n; k++)
            low += a.fin_retry[k] > 0;
        CHECK(a.done == 1 && a.result >= 0 && a.res.w_x10 <= SH_AUTO_W_MAX_X10 && low > 0 &&
                        a.res_n >= SH_AUTO_FINAL_ROUNDS,
                "a Boost all the same: %d MHz, %.1f W over %d windows, %d finalists went lower",
                a.res_mhz, a.res.w_x10 / 10.0, a.res_n, low);
        /* a final where the power never fits */
        sh_auto_start(&a, 3704);
        while (!a.done) {
            window(&a, &m);
            if (a.kind == SH_STEP_FINAL)
                m.w_x10 = 1450;
            sh_auto_result(&a, &m);
        }
        CHECK(a.done == 1 && a.result >= 0 && a.pt[a.result].ok &&
                        a.pt[a.result].kind == SH_STEP_MEASURE && a.res_mhz <= a.pt[a.result].mhz,
                "nothing fits: the best measured point stays for Pouzit (%d MHz)", a.res_mhz);
        /* and one where every finalist shows errors: those points are out */
        sh_auto_start(&a, 3704);
        while (!a.done) {
            window(&a, &m);
            if (a.kind == SH_STEP_FINAL)
                m.err_x100 = 900;
            sh_auto_result(&a, &m);
        }
        int out = 1;
        for (int k = 0; k < a.fin_n; k++)
            out &= a.fin_i[k] != a.result;
        CHECK(out, "errors in the final: that point is not offered (result %d)", a.result);
    }

    printf("== fill: 2 MHz steps over the band are boxed in, the band is hit when it can be\n");
    {
        /* power 0.11 W per MHz as on the Nano (432 -> 466 MHz base: 135.3 -> 139.0 W) */
        sh_auto_start(&a, 3782);
        int fills = 0, measured = 0;
        while (!a.done && fills < 12 && !measured) {
            memset(&m, 0, sizeof m);
            m.samples = 6;
            m.w_x10   = (int)((135.3 + (a.mhz - 432) * 0.109) * 10 + 0.5);
            m.ghs = m.eff_ghs = 7000;
            m.tmax = m.tavg = 90;
            m.rail_mv       = a.mv;
            m.nonce         = 1;
            if (a.kind == SH_STEP_FILL)
                fills++;
            else
                measured = m.w_x10;
            sh_auto_result(&a, &m);
        }
        CHECK(measured >= SH_AUTO_W_NEAR_X10 && measured <= SH_AUTO_W_MAX_X10,
                "Nano-like slope: measured at %.1f W after %d fills (137.5-138.0)", measured / 10.0,
                fills);
        /* a slope of 1.2 W per 2 MHz: 137.3 W, and 2 MHz more is 138.5 W (limit 138) */
        sh_auto_start(&a, 3782);
        fills = measured = 0;
        while (!a.done && fills < 12 && !measured) {
            memset(&m, 0, sizeof m);
            m.samples = 6;
            m.w_x10   = (int)((137.3 + (a.mhz - 436) * 0.6) * 10 + 0.5);
            m.ghs = m.eff_ghs = 7000;
            m.tmax = m.tavg = 90;
            m.rail_mv       = a.mv;
            if (a.kind == SH_STEP_FILL)
                fills++;
            else
                measured = m.w_x10 * 1000 + a.mhz;
            sh_auto_result(&a, &m);
        }
        CHECK(measured == 1373 * 1000 + 436,
                "steep slope: 137.3 W at 436 MHz measured (438 MHz "
                "is 138.5 W), %d fills",
                fills);
    }

    printf("== steps the driver gave up (over the limit foreseen on the way)\n");
    {
        int skips = 0;
        sh_auto_start(&a, 3704);
        while (!a.done && skips < 400) {
            if (a.kind == SH_STEP_FILL && a.mv >= 3782 && a.mhz >= 400 && skips < 20) {
                skips++;
                sh_auto_skip(&a, SH_AUTO_POWER);
                continue;
            }
            window(&a, &m);
            sh_auto_result(&a, &m);
        }
        CHECK(skips > 0 && a.done == 1 && a.result >= 0 && all_within(&a),
                "%d skips, still a point within the limits", skips);
    }

    printf("== 0.7.8: the fill of 5. 12. (3626 mV: 9.9 %% errors at 480, 54 %% at 520 MHz)\n");
    {
        /* the chips at 3626 mV: errors 1.8 % at 400, 2.4 % at 440 (chip 4 3.4 %), 9.9 % at 480,
         * 54 % at 520; power 121.9 / 125.9 / 134.4 / 145.3 W */
        static const int f_[] = { 400, 440, 480, 520 }, w_[] = { 1219, 1259, 1344, 1453 },
                         e_[] = { 180, 240, 990, 5400 };
        int measured_bad = 0, measured_f = 0, fills = 0, maxf = 0, maxw = 0;
        sh_auto_start(&a, 3626);
        while (!a.done && a.mv == 3626 && fills < 20) {
            int k = 0;
            while (k < 2 && a.mhz > f_[k + 1])
                k++;
            double      t = (double)(a.mhz - f_[k]) / (f_[k + 1] - f_[k]);
            int         e = (int)(e_[k] + t * (e_[k + 1] - e_[k]));
            int         w = (int)(w_[k] + t * (w_[k + 1] - w_[k]));
            sh_auto_win ww;
            uint32_t    pass[12], fail[12];
            memset(&ww, 0, sizeof ww);
            for (int i = 0; i < 12; i++) {
                int ei  = i == 3 ? e + 100 : e;
                pass[i] = (uint32_t)(10000 - ei);
                fail[i] = (uint32_t)ei;
            }
            for (int smp = 0; smp < 6; smp++)
                sh_auto_win_add(&ww, w * 100, 6300.0, 90, 3626, 12, pass, fail);
            sh_auto_win_meas(&ww, &m);
            maxf = a.mhz > maxf ? a.mhz : maxf;
            maxw = w > maxw ? w : maxw;
            if (a.kind == SH_STEP_FILL) {
                fills++;
            } else {
                measured_f = a.mhz;
                measured_bad |= e > SH_AUTO_ERR_MAX_X100;
            }
            if (getenv("TRACE"))
                printf("     %s %d: %d W x10, %d.%02d %%\n", sh_auto_kind_text(a.kind), a.mhz, w,
                        e / 100, e % 100);
            sh_auto_result(&a, &m);
        }
        CHECK(maxf <= 460 && measured_f && !measured_bad,
                "never above 460 MHz (5. 12.: 520), measured %d MHz within the errors, %d fills",
                measured_f, fills);
        CHECK(maxw < 1400, "the fill stayed under 140 W at 3626 mV (5. 12.: 145-147 W)");
        CHECK(a.mv == 3652 && a.mhz <= measured_f + SH_AUTO_ERR_UP_MHZ,
                "the next voltage starts at most %d MHz over it (%d MHz / %d mV; 5. 12.: 520)",
                SH_AUTO_ERR_UP_MHZ, a.mhz, a.mv);
        sh_auto_win ww;
        uint32_t    pass[12], fail[12];
        memset(&ww, 0, sizeof ww);
        for (int i = 0; i < 12; i++) {
            pass[i] = i == 4 ? 4600 : 9800;
            fail[i] = i == 4 ? 5400 : 200;
        }
        sh_auto_win_add(&ww, 145000, 3200.0, 90, 3626, 12, pass, fail);
        sh_auto_win_add(&ww, 145000, 3200.0, 90, 3626, 12, pass, fail);
        sh_auto_win_meas(&ww, &m);
        int g2 = sh_auto_gross(&m);
        sh_auto_win_add(&ww, 145000, 3200.0, 90, 3626, 12, pass, fail);
        sh_auto_win_meas(&ww, &m);
        CHECK(!g2 && sh_auto_gross(&m),
                "one chip at 54 %%: gross after %d samples (the window ends, 30 s)",
                SH_AUTO_GROSS_MIN);
        for (int i = 0; i < 12; i++) {
            pass[i] = 9700;
            fail[i] = 300;
        }
        memset(&ww, 0, sizeof ww);
        for (int smp = 0; smp < 6; smp++)
            sh_auto_win_add(&ww, 145000, 6300.0, 90, 3626, 12, pass, fail);
        sh_auto_win_meas(&ww, &m);
        CHECK(!sh_auto_gross(&m), "3 %% everywhere: not gross");
    }

    printf("== 0.7.8: a search taken up again (restart, stop, night mode)\n");
    {
        static sh_auto b, c;
        g_seed = 7;
        sh_auto_start(&a, 3704);
        while (!a.done && a.n < 6) {
            window(&a, &m);
            sh_auto_result(&a, &m);
        }
        b        = a; /* kept before the step now */
        int kind = b.kind, f = b.mhz, v = b.mv, fan = b.fan, tried = b.tried, n = b.n;
        CHECK(sh_auto_resume(&b, 0) == 0 && b.kind == kind && b.mhz == f && b.mv == v &&
                        b.fan == fan && b.tried == tried && b.n == n && b.resumed == 1 &&
                        b.cap_x10 == SH_AUTO_W_MAX_X10,
                "after a stop: the step now once more (%s %d/%d/%d), %d windows and %d points kept",
                sh_auto_kind_text(kind), f, v, fan, tried, n);
        int same = 1;
        while (!b.done) {
            window(&b, &m);
            sh_auto_result(&b, &m);
        }
        for (int i = 0; i < n; i++)
            same &= b.pt[i].mhz == a.pt[i].mhz && b.pt[i].mv == a.pt[i].mv &&
                    b.pt[i].m.w_x10 == a.pt[i].m.w_x10;
        CHECK(same && b.done == 1 && b.result >= 0,
                "goes on to a Boost point, the %d points before are not measured again", n);

        /* 5. 12. 11:27: 520 MHz / 3652 mV took 137.1 W, the step now 518 / 3678 */
        sh_auto_start(&c, 3626);
        c.phase = SH_PH_SEARCH, c.kind = SH_STEP_FILL, c.mhz = 518, c.mv = 3678, c.fan = 90;
        c.last_mhz = 520, c.last_mv = 3652, c.last_w_x10 = 1371;
        int e = sh_auto_est_x10(&c);
        CHECK(e >= 1384 && e <= 1389, "518 MHz / 3678 mV foreseen at %d.%d W", e / 10, e % 10);
        CHECK(sh_auto_resume(&c, 1) == 0 && c.cap_x10 == e - SH_AUTO_CAP_CUT_X10 &&
                        c.cap_cut_x10 == e && c.kind == SH_STEP_FILL && c.mhz < 518,
                "the power went away there: limit %d.%d W, filled again lower (%d MHz)",
                c.cap_x10 / 10, c.cap_x10 % 10, c.mhz);
        sh_auto_start(&c, 3626);
        c.mhz = 400, c.mv = 3626, c.last_mhz = 400, c.last_mv = 3626, c.last_w_x10 = 1219;
        CHECK(sh_auto_resume(&c, 1) == 0 && c.cap_x10 == SH_AUTO_W_MAX_X10,
                "cut at 121.9 W (a power cut of the house, not the adapter): limit stays 138 W");
        sh_auto_start(&c, 3626); /* the third cut: limit 134.0 W, the step foreseen at 131.2 W */
        c.cap_x10 = 1340, c.mhz = 400, c.mv = 3626, c.last_mhz = 400, c.last_mv = 3626;
        c.last_w_x10 = 1312;
        CHECK(sh_auto_resume(&c, 1) == 0 && c.cap_x10 == SH_AUTO_CAP_MIN_X10,
                "never under %d W (ADR-0052)", SH_AUTO_CAP_MIN_X10 / 10);

        /* ADR-0084: the owner's limit stays with the kept search, never over the top */
        sh_auto_start(&c, 3626);
        c.cap_x10 = 1500;
        CHECK(sh_auto_resume(&c, 0) == 0 && c.cap_x10 == 1500, "the owner's 150 W is kept");
        c.cap_x10 = 1900;
        CHECK(sh_auto_resume(&c, 0) == 0 && c.cap_x10 == SH_AUTO_W_TOP_X10, "never over 168 W");

        /* cut in the final: the final starts over (all finalists alternately again) */
        b = a;
        while (!b.done && b.phase != SH_PH_FINAL) {
            window(&b, &m);
            sh_auto_result(&b, &m);
        }
        window(&b, &m);
        sh_auto_result(&b, &m);
        window(&b, &m);
        sh_auto_result(&b, &m);
        int steps = b.fin_step;
        CHECK(b.phase == SH_PH_FINAL && steps == 2 && sh_auto_resume(&b, 1) == 0 &&
                        b.phase == SH_PH_FINAL && b.fin_step == 0 && b.fin_cnt[0] == 0 &&
                        b.fin_cnt[1] == 0 && b.kind == SH_STEP_FINAL,
                "cut after %d final windows: the final from its start", steps);
        while (!b.done) {
            window(&b, &m);
            sh_auto_result(&b, &m);
        }
        CHECK(b.done == 1 && b.result >= 0 && sh_auto_resume(&b, 0) == -1,
                "finished: nothing to take up");

        sh_auto_state_hdr h;
        sh_auto_state_hdr_fill(&h, 1);
        int ok1 = sh_auto_state_hdr_ok(&h) && h.ended == 1;
        h.ver++;
        int ok2 = sh_auto_state_hdr_ok(&h);
        sh_auto_state_hdr_fill(&h, 0);
        h.size--;
        CHECK(ok1 && !ok2 && !sh_auto_state_hdr_ok(&h) && h.ended == 0,
                "kept state: another version or size is not taken up");
        sh_auto_start(&c, 3626);
        c.resumed = 2, c.cap_x10 = 1366, c.cap_cut_x10 = 1386;
        CHECK(sh_auto_json(&c, "run", "", 0, buf, sizeof buf) == 0 &&
                        strstr(buf, "\"cap\":136.6,\"cut\":138.6,\"rs\":2,\"go\":1"),
                "file: limit, the cut step, times taken up, can go on");
    }

    printf("== verdicts\n");
    sh_auto_start(&a, 3704);
    window(&a, &m);
    m.rail_mv = a.mv - 60;
    CHECK(sh_auto_result(&a, &m) == SH_AUTO_REVERTED && a.done == 2,
            "rail 60 mV off: reverted, abort");
    sh_auto_start(&a, 3704);
    window(&a, &m);
    m.w_x10 = 0;
    CHECK(sh_auto_result(&a, &m) == SH_AUTO_NODATA && a.done == 2, "no power reading: abort");
    sh_auto_start(&a, 3704);
    a.kind = SH_STEP_MEASURE;
    window(&a, &m);
    m.ign_x100[0] = 1100;
    CHECK(sh_auto_result(&a, &m) == SH_AUTO_ERRORS, "an ignored chip over 10 %%: errors");
    sh_auto_start(&a, 3704);
    window(&a, &m);
    m.err_x100 = 500;
    CHECK(a.kind == SH_STEP_FILL && sh_auto_result(&a, &m) == SH_AUTO_ERRORS && a.mhz < 400 &&
                    a.kind == SH_STEP_FILL,
            "0.7.8: a fill window with a chip at 5 %%: errors, lower (%d MHz), not measured",
            a.mhz);
    sh_auto_start(&a, 3704);
    window(&a, &m);
    m.tavg = 101;
    CHECK(sh_auto_result(&a, &m) == SH_AUTO_HOT, "hottest chip 101 degC on average: hot");
    sh_auto_start(&a, 3704);
    window(&a, &m);
    m.tavg = 98;
    m.tmax = 103;
    CHECK(sh_auto_result(&a, &m) == SH_AUTO_HOT, "a peak of 103 degC: hot");
    sh_auto_start(&a, 3704);
    window(&a, &m);
    m.tavg = 100;
    m.tmax = 102;
    CHECK(sh_auto_result(&a, &m) != SH_AUTO_HOT, "100 degC average, 102 peak: still fine");
    CHECK(!strcmp(sh_auto_why_code(SH_WHY_NONE), "none") &&
                    !strcmp(sh_auto_kind_text(SH_STEP_FILL), "fill") &&
                    !strcmp(sh_auto_kind_text(SH_STEP_FINAL), "final"),
            "texts");
    sh_auto_start(&a, 3704);
    CHECK(sh_auto_left_s(&a) > 2 * 3600 && sh_auto_left_s(&a) < 4 * 3600,
            "ETA at the start: %d min", sh_auto_left_s(&a) / 60);

    printf("== 0.8.11: delete a setting from the results (pt-drop)\n");
    {
        static char j[16384];
        /* clang-format off */
        static const char real[] = /* the 4. 12. results, shortened */
            "{\"v\":4,\"state\":\"done\",\"why\":\"ok\",\"when\":\"4.12. 14:05\",\"now\":{\"f\":438,\"v\":3808,\"f"
            "an\":85},\"best\":{\"f\":438,\"v\":3808,\"fan\":85,\"w\":148.8,\"weak\":[{\"c\":4,\"e\":2.8}],\"ch"
            "ips\":[[640,1.1],[631,1.38]]},\"points\":[{\"f\":456,\"v\":3704,\"fan\":90,\"k\":\"measure\","
            "\"ok\":0,\"why\":\"errors\",\"weak\":[]},{\"f\":438,\"v\":3808,\"fan\":85,\"k\":\"measure\",\"ok\":1"
            ",\"weak\":[{\"c\":4,\"e\":2.8}],\"chips\":[[640,1.1]]},{\"f\":434,\"v\":3808,\"fan\":90,\"k\":\"m"
            "easure\",\"ok\":1,\"weak\":[{\"c\":4,\"e\":2.8}]},{\"f\":438,\"v\":3808,\"fan\":85,\"k\":\"final\","
            "\"ok\":1,\"chips\":[[640,1.1]]},{\"f\":422,\"v\":3808,\"fan\":85,\"k\":\"down\",\"ok\":0,\"why\":\""
            "lost\"}]}";
        /* clang-format on */
        snprintf(j, sizeof j, "%s", real);
        int n = sh_auto_json_drop(j, 438, 3808, 85);
        CHECK(n == 3 && strstr(j, "\"best\":null,\"points\":[") &&
                        !strstr(j, "\"f\":438,\"v\":3808,\"fan\":85,") &&
                        strstr(j, "{\"f\":434,\"v\":3808,\"fan\":90,"),
                "4. 12. results: 438/3808/85 gone from the best and every point (%d), 434/3808/90 "
                "kept",
                n);
        int depth = 0, ok = 1;
        for (const char *q = j; *q; q++) {
            depth += (*q == '{' || *q == '[') - (*q == '}' || *q == ']');
            ok &= depth >= 0;
        }
        CHECK(ok && depth == 0 && !strstr(j, ",,") && !strstr(j, "[,") && !strstr(j, ",]"),
                "still well formed: brackets balanced, no stray comma");
        CHECK(sh_auto_json_drop(j, 438, 3808, 85) == 0, "the same again: nothing left (0)");

        char one[] = "{\"v\":4,\"best\":null,\"points\":[{\"f\":1,\"v\":2,\"fan\":3,\"k\":\"x\"}]}";
        CHECK(sh_auto_json_drop(one, 1, 2, 3) == 1 &&
                        !strcmp(one, "{\"v\":4,\"best\":null,\"points\":[]}"),
                "the only point: an empty list (%s)", one);
        char last[] = "{\"v\":4,\"best\":null,\"points\":[{\"f\":1,\"v\":2,\"fan\":3,\"w\":[1,2]},"
                      "{\"f\":5,\"v\":6,\"fan\":7,\"why\":\"a}\\\"]\"}]}";
        CHECK(sh_auto_json_drop(last, 5, 6, 7) == 1 &&
                        !strcmp(last,
                                "{\"v\":4,\"best\":null,\"points\":[{\"f\":1,\"v\":2,\"fan\":3,"
                                "\"w\":[1,2]}]}"),
                "the last point (a } and an escaped quote inside a string): its comma goes (%s)",
                last);
        char pref[] = "{\"v\":4,\"best\":null,\"points\":[{\"f\":43,\"v\":2,\"fan\":3}]}";
        CHECK(sh_auto_json_drop(pref, 4, 2, 3) == 0 && sh_auto_json_drop(pref, 43, 2, 30) == 0,
                "only the exact setting: 4 is not 43, 30 is not 3");
        char bad[]  = "{\"v\":4,\"points\":[{\"f\":1,\"v\":2,\"fan\":3}";
        char bad2[] = "garbage";
        CHECK(sh_auto_json_drop(bad, 1, 2, 3) == -1 &&
                        !strcmp(bad, "{\"v\":4,\"points\":[{\"f\":1,\"v\":2,\"fan\":3}") &&
                        sh_auto_json_drop(bad2, 1, 2, 3) == -1 &&
                        sh_auto_json_drop(NULL, 1, 2, 3) == -1,
                "cut or no results text: refused, left as it was");
    }
    printf("test_sh_auto: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
