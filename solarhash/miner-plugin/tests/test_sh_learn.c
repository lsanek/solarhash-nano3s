// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test učení čipů: body, průměr, ustálení, jiné napětí, restart, deník ladění z 0.8.43.
 */
#include "api_plugin_cmds.h"
#include "core_internal.h"
#include "sh_ct.h"
#include "sh_learn.h"
#include "sh_tune.h"

#include "osif.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        int ok_ = !!(cond); \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        if (!ok_) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

static struct {
    int work, mv, mhz[12], err[12]; /* 0.001 % */
} N;

void api_snapshot(mc_api_stats *s, void *ctx)
{
    (void)ctx;
    memset(s, 0, sizeof *s);
    s->telem.in_work   = N.work;
    s->telem.chip_n[0] = 12;
    s->telem.ps[5]     = N.mv;
    for (int i = 0; i < 12; i++) {
        s->telem.chip_cf[0][i][0] = (uint16_t)N.mhz[i];
        s->telem.chip_pvt_t[0][i] = 90;
        s->telem.chip_fail[0][i]  = (uint32_t)N.err[i] * 10;
        s->telem.chip_pass[0][i]  = 1000000u - (uint32_t)N.err[i] * 10;
    }
}
void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}
int core_ctrl_send(mc_ctrl_cmd *cmd, mc_ctrl_ack *ack)
{
    (void)cmd;
    (void)ack;
    return -1;
}

static char        g_text[SH_LEARN_TEXT_CAP];
static const char *file(const char *p)
{
    FILE  *f = fopen(p, "r");
    size_t n = f ? fread(g_text, 1, sizeof g_text - 1, f) : 0;
    if (f)
        fclose(f);
    g_text[n] = '\0';
    return g_text;
}
static const char *again(const sh_learn *l)
{
    static char  t[SH_LEARN_TEXT_CAP];
    sh_learn_now n;
    memset(&n, 0, sizeof n);
    return sh_learn_format(l, &n, t, sizeof t) == 0 ? t : "";
}
static void run_s(int s)
{
    for (int t = 0; t < s; t += SH_LEARN_POLL_S)
        sh_learn_core_tick();
}

int main(void)
{
    static sh_learn a, b;
    struct stat     st;

    printf("== points\n");
    CHECK(sh_learn_add(&a, 2, 3782, 450, 0.016, 94) == 1 && a.n == 1 &&
                    (int)(a.p[0].err + 0.5f) == 1600,
            "new");
    CHECK(sh_learn_add(&a, 2, 3780, 450, 0.014, 94) == 0 && a.n == 1 &&
                    (int)(a.p[0].err + 0.5f) == 1500 && a.p[0].n == 2,
            "the same point: the mean");
    CHECK(sh_learn_add(&a, 2, 3808, 450, 0.010, 94) == 1 && a.n == 2,
            "another rail, another point");
    for (int i = 0; i < 2000; i++)
        sh_learn_add(&a, 2, 3782, 450, 0.0100, 94);
    CHECK(a.p[0].err < 1030 && a.p[0].n == SH_LEARN_N_MAX, "it follows the chip (%d)",
            (int)a.p[0].err);
    CHECK(!sh_learn_add(&a, 12, 3782, 450, 0.01, 9) && !sh_learn_add(&a, 1, 3782, 0, 0.01, 9) &&
                    !sh_learn_add(&a, 1, 3782, 450, 0.9, 9) && a.n == 2,
            "nonsense left out");
    for (int i = 0; i < SH_LEARN_MAX + 50; i++)
        sh_learn_add(&a, i % 12, 3300 + i / 100 * 26, 300 + i % 100, 0.01, 90);
    CHECK(a.n == SH_LEARN_MAX && a.p[0].n == SH_LEARN_N_MAX, "full: the well measured point stays");
    sh_learn_now nn;
    memset(&nn, 0, sizeof nn);
    CHECK(sh_learn_format(&a, &nn, g_text, sizeof g_text) == 0 && sh_learn_parse(&b, g_text) == 0 &&
                    b.n == a.n && !strcmp(again(&b), g_text),
            "to text and back (%zu bytes)", strlen(g_text));
    CHECK(sh_learn_parse(&b, "{\"v\":2,\"pts\":[[1,1,1,1,1,1]]}") == -1 && b.n == 0 &&
                    sh_learn_parse(&b, "{\"v\":1,\"pts\":[[9999,1,1,1,1,1],[3782,3,450,16") == 0 &&
                    b.n == 0,
            "another version, nonsense and a cut file");

    printf("== the Nano mines\n");
    N.work = 1;
    N.mv   = 3782;
    for (int i = 0; i < 12; i++) {
        N.mhz[i] = 450;
        N.err[i] = 1500 + i;
    }
    run_s(230);
    CHECK(strstr(file(SH_LEARN_PAGE), "\"pts\":[]"), "nothing before it settles");
    run_s(150);
    CHECK(strstr(file(SH_LEARN_PAGE), "\"mv\":3782,\"mhz\":[450,") &&
                    strstr(g_text, "[3782,1,450,1500,1,90]") &&
                    strstr(g_text, "[3782,12,450,1511,1,90]"),
            "after 6 min a point of every chip: %.90s", g_text);
    CHECK(strstr(file(SH_LEARN_FILE), "[3782,12,450,1511,1,90]"), "also on the flash");
    int flash = 0;
    stat(SH_LEARN_FILE, &st);
    for (int i = 0; i < 360; i++) {
        ino_t was = st.st_ino;
        run_s(10);
        stat(SH_LEARN_FILE, &st);
        flash += st.st_ino != was;
    }
    CHECK(flash == 1, "nothing new for an hour: one write to the flash (%d)", flash);

    printf("== the chip tuning: a change every 6 min, seen 40 s late\n");
    for (int k = 1; k <= 3; k++) {
        run_s(40);
        N.mhz[2] = 450 - 4 * k;
        N.err[2] = 1500 - 300 * k; /* the counters of the chips are later still */
        run_s(320);
    }
    N.mhz[2] = 450;
    run_s(20);
    file(SH_LEARN_PAGE);
    CHECK(strstr(g_text, "[3782,3,446,1200,") && strstr(g_text, "[3782,3,442,900,") &&
                    strstr(g_text, "[3782,3,438,600,"),
            "every step of the chip is a point");
    N.work = 0;
    run_s(600);
    N.work = 1;
    N.mv   = 3808;
    run_s(380);
    CHECK(strstr(file(SH_LEARN_PAGE), "[3808,3,450,"), "a higher rail: a curve of its own");
    sh_learn_core_reset();
    run_s(10);
    CHECK(strstr(file(SH_LEARN_PAGE), "[3782,3,438,600,"), "a restart keeps it");

    printf("== the journal of a tuning by 0.8.43\n");
    sh_learn_core_reset();
    remove(SH_LEARN_FILE);
    N.mv    = 3782;
    FILE *f = fopen(SH_CT_LOG, "w");
    if (f) {
        fputs("1766470000,down,3,1517,0,0,-4,0,0,0,0,0,0,0,0,0,"
              "0.01500,0.01500,0.01300,0.01500,0.01500,0.01500,0.01500,0.01500,0.01500,0.01500,"
              "0.01500,0.01500,90,90,91,90,90,90,90,90,90,90,90,90,"
              "308,308,308,308,308,308,308,308,308,308,308,308,keep\n"
              "1766470360,down,4,0,0,0,-4,-4,0,0,0,0,0,0,0,0,"
              "0.00000,0.00000,0.00000,0.00000,0.00000,0.00000,0.00000,0.00000,0.00000,0.00000,"
              "0.00000,0.00000,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,dead-4\n"
              "1766470360,base,0,0,1517,1,2\n",
                f);
        fclose(f);
    }
    f = fopen(SH_TUNE_RUN_FILE, "w");
    if (f) {
        fputs("3 0 1 3782 0 0,0,0,0,0,0,0,0,0,0,0,0 0,0,-20,0,0,0,0,0,0,0,0,0\n", f);
        fclose(f);
    }
    N.mhz[2] = 430; /* the tuned chip: 450 - 20 */
    run_s(380);
    file(SH_LEARN_PAGE);
    CHECK(strstr(g_text, "[3782,3,446,1300,1,91]") && strstr(g_text, "[3782,3,430,"),
            "its measurements taken over, with the right MHz");
    CHECK(!strstr(g_text, "[3782,4,446,"), "a dropped step is no measurement");
    long long n1 = (long long)strlen(g_text);
    sh_learn_core_reset();
    run_s(380);
    CHECK((long long)strlen(file(SH_LEARN_PAGE)) - n1 < 40, "only once");

    {
        static sh_learn dmg;
        static char     line[600];
        const int       base[SH_LEARN_CHIPS] = { 0 };
        strcpy(line, "1766470000,down,3,1517,4.4e33"); /* a damaged MHz, then 48 plain columns */
        for (int i = 0; i < 47; i++)
            strcat(line, ",0");
        strcat(line, ",keep");
        CHECK(sh_learn_journal(&dmg, line, 3782, base) == 0 && dmg.n == 0,
                "a damaged line of the journal is left out");
    }
    static sh_learn known;
    double          sl[SH_LEARN_CHIPS];
    memset(&known, 0, sizeof known);
    for (int k = 0; k < 4; k++)
        sh_learn_add(&known, 2, 3782, 429 + 7 * k, 0.0044 + 0.0035 * k, 90);
    sh_learn_add(&known, 3, 3782, 441, 0.02, 90);
    sh_learn_add(&known, 3, 3782, 445, 0.022, 90);
    sh_learn_slopes(&known, 3784, sl);
    CHECK(sl[2] > 0.00049 && sl[2] < 0.00051 && sl[3] == 0 && sl[0] == 0,
            "slope from 4 points %.5f, two close points say nothing", sl[2]);
    sh_learn_slopes(&known, 3730, sl);
    CHECK(sl[2] == 0, "another rail: not known");

    printf("test_sh_learn: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
