// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the measured values of the profiles (sh_pstat*.c).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test změřených hodnot profilů: ustálení, průměr, dva profily, změna, soubor a flash.
 */
#include "api_plugin_cmds.h"
#include "sh_pstat.h"
#include "sh_tune.h"

#include "osif.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail;
#define CHECK(x, name) \
    do { \
        int ok_ = !!(x); \
        printf(ok_ ? "  ok: %s\n" : "  FAIL: %s\n", name); \
        g_fail += !ok_; \
    } while (0)

static double N_ghs = 7270, N_w = 158700;
static int    N_work = 1;

void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}

void api_snapshot(mc_api_stats *s, void *ctx)
{
    (void)ctx;
    memset(s, 0, sizeof *s);
    s->telem.in_work      = N_work;
    s->telem.pin_mw       = (int)N_w;
    s->telem.ghs_spd_chip = N_ghs;
    for (int i = 0; i < 12; i++) {
        s->telem.chip_pass[0][i]  = 991;
        s->telem.chip_fail[0][i]  = 9;
        s->telem.chip_pvt_t[0][i] = i == 4 ? 97 : 85;
    }
}

static void runs(int slot, int on, int rail, int off)
{
    sh_tune_run r;
    char        t[SH_TUNE_RUN_TEXT_CAP];
    memset(&r, 0, sizeof r);
    r.valid    = slot > 0;
    r.set      = 3;
    r.slot     = slot;
    r.on       = on;
    r.volt_mv  = 3782;
    r.rail     = (int16_t)rail;
    r.base_mhz = 455;
    for (int i = 0; i < 12; i++)
        r.parent[i] = 48, r.off[i] = (int16_t)(48 + (i == 4 ? -off : i == 5 ? off : 0));
    if (sh_tune_run_format(&r, t, sizeof t) != 0)
        exit(2);
    FILE *f = fopen(SH_TUNE_RUN_FILE, "w");
    if (!f)
        exit(2);
    fputs(t, f);
    fclose(f);
}

static void ticks(int s)
{
    for (int i = 0; i < s / SH_PSTAT_POLL_S; i++)
        sh_pstat_core_tick();
}

static const char *text(const char *path)
{
    static char b[SH_PSTAT_TEXT_CAP];
    FILE       *f = fopen(path, "r");
    size_t      n = f ? fread(b, 1, sizeof b - 1, f) : 0;
    if (f)
        fclose(f);
    b[n] = '\0';
    return b;
}

int main(void)
{
    static sh_pstat p, q;
    static char     big[SH_PSTAT_TEXT_CAP];
    printf("== ADR-0071: what each profile really does\n");
    runs(1, 1, 3834, 0);
    ticks(SH_PSTAT_SETTLE_S + SH_PSTAT_MIN_S - 20);
    CHECK(!strcmp(text(SH_PSTAT_PAGE), "{\"v\":1,\"r\":[]}\n"),
            "nothing before it settled and was measured");
    ticks(40);
    CHECK(strstr(text(SH_PSTAT_PAGE),
                  "[3,455,3834,48,48,48,48,48,48,48,48,48,48,48,48,1587,7270,900,97,5,"),
            "158.7 W, 7.27 TH/s, 0.9 % errors, 97 degC with its settings");
    CHECK(strstr(text(SH_PSTAT_FILE), "3834,48"), "the first values go to the flash");
    N_w = 153000, N_ghs = 7150;
    runs(1, 0, 3782, 0);
    ticks(700);
    CHECK(strstr(text(SH_PSTAT_PAGE), "[3,455,3834,") && strstr(text(SH_PSTAT_PAGE), ",1530,7150,"),
            "the original profile beside its tuned one");
    runs(1, 1, 3834, 6);
    N_w = 100000;
    ticks(300);
    sh_pstat_parse(&p, text(SH_PSTAT_PAGE));
    CHECK(p.n == 2, "a changed one is another one, not measured yet");
    runs(0, 0, 0, 0);
    ticks(900);
    sh_pstat_parse(&p, text(SH_PSTAT_PAGE));
    CHECK(p.n == 2, "nothing while no stored profile runs complete");
    runs(1, 1, 3834, 0);
    N_work = 0;
    ticks(900);
    N_work = 1, N_w = 160000;
    ticks(SH_PSTAT_SETTLE_S + 4 * SH_PSTAT_MEAN_S);
    sh_pstat_parse(&p, text(SH_PSTAT_PAGE));
    CHECK(p.n == 2 && p.r[0].w10 == 1600 && p.r[0].min > 240, "it runs again: the newer values");
    sh_pstat_core_reset();
    unlink(SH_PSTAT_PAGE);
    runs(0, 0, 0, 0);
    ticks(10);
    sh_pstat_parse(&q, text(SH_PSTAT_PAGE));
    CHECK(q.n == 2 && q.r[1].w10 == p.r[1].w10 && q.r[0].k.mv == 3834, "back after a restart");
    CHECK(sh_pstat_parse(&q, "{\"v\":1,\"r\":[[3,455]]}") != 0 && !q.n &&
                    sh_pstat_parse(&q, "") != 0 && sh_pstat_parse(&q, NULL) != 0,
            "garbage: nothing");
    sh_pstat_now now;
    memset(&p, 0, sizeof p);
    memset(&now, 0, sizeof now);
    now.ok = 1, now.w = 150, now.ghs = 7000, now.pass = 100, now.tmax = 100;
    for (int i = 0; i < SH_PSTAT_MAX + 5; i++) {
        now.k.mv = 3400 + i;
        for (int c = 0; c < 12; c++)
            now.k.off[c] = -100;
        for (int k = 0; k < 60; k++) {
            now.at = 1798000000 + i * 1000 + k;
            sh_pstat_feed(&p, &now);
        }
    }
    int oldest = 9999;
    for (int i = 0; i < p.n; i++)
        oldest = p.r[i].k.mv < oldest ? p.r[i].k.mv : oldest;
    CHECK(p.n == SH_PSTAT_MAX && oldest == 3405, "full: the ones that ran longest ago go");
    CHECK(sh_pstat_format(&p, big, sizeof big) == 0 && sh_pstat_parse(&q, big) == 0 &&
                    q.n == SH_PSTAT_MAX,
            "all of them fit the file");
    printf(g_fail ? "test_sh_pstat: %d FAIL\n" : "test_sh_pstat: OK\n", g_fail);
    return g_fail ? 1 : 0;
}
