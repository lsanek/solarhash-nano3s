// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the black box (sh_bbox.c, sh_bbox_mm.c, sh_bbox_core.c,
 * 0.8.16, krok 84). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test černé skříňky: kruh vzorků, CSV, souhrn, čtení, záznam předchozího běhu, zápisy na flash.
 */
#include "api_plugin_cmds.h"
#include "sh_bbox.h"
#include "sh_health.h"

#include "osif.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        if (cond) { \
            printf("  ok: "); \
        } else { \
            printf("  FAIL: "); \
            g_fail++; \
        } \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}

static sh_bbox_rec rec(long long t, int w, int vin, int rail, int pll, int tmax, int st)
{
    sh_bbox_rec r = { t, w, vin, 5200, rail, pll, tmax, 48, st };
    return r;
}

static long fsize(const char *p)
{
    struct stat s;
    return stat(p, &s) == 0 ? (long)s.st_size : -1;
}

static int lines(const char *p)
{
    FILE *f = fopen(p, "r");
    int   n = 0, c;
    if (!f)
        return -1;
    while ((c = fgetc(f)) != EOF)
        n += c == '\n';
    fclose(f);
    return n;
}

int main(void)
{
    static sh_bbox b;
    static char    csv[SH_BBOX_CSV_CAP];
    char           line[96], msg[256];
    sh_bbox_rec    r;
    sh_bbox_sum    sum;

    setenv("TZ", "CET-1", 1);
    tzset();
    printf("== black box: ring, CSV, summary\n");
    for (int i = 0; i < SH_BBOX_N + 30; i++) {
        sh_bbox_rec x = rec(1766141000 + i, 140 + i % 13, 27400 - i, 3808, 418, 99, SH_BBOX_PROF);
        sh_bbox_push(&b, &x);
    }
    CHECK(b.n == SH_BBOX_N, "the ring keeps %d samples (%d)", SH_BBOX_N, b.n);
    CHECK(sh_bbox_csv(&b, csv, sizeof csv) == 0 && !strncmp(csv, SH_BBOX_HEAD "\n", 47) &&
                    strstr(csv, "\n1766141030;") && !strstr(csv, "\n1766141029;"),
            "CSV oldest first, the 30 oldest gone");
    CHECK(strlen(csv) < SH_BBOX_CSV_CAP - 200, "fits the buffer (%zu B)", strlen(csv));
    CHECK(sh_bbox_summary(csv, &sum) == 0 && sum.n == SH_BBOX_N && sum.maxw == 152 &&
                    sum.minv == 27400 - (SH_BBOX_N + 29) && sum.last.t == 1766141149 &&
                    sum.last.pll == 418,
            "summary: %d samples, max %d W, min %d mV, last %lld", sum.n, sum.maxw, sum.minv,
            sum.last.t);
    r = rec(1766141149, 151, 27330, 3808, 418, 100, SH_BBOX_FRAMP);
    CHECK(sh_bbox_line(&r, line, sizeof line) == 0 &&
                    !strcmp(line, "1766141149;151;27330;5200;3808;418;100;48;framp"),
            "one line: %s", line);
    sh_bbox_rec q;
    CHECK(sh_bbox_parse_line(line, &q) == 0 && !memcmp(&q, &r, sizeof q), "line read back");
    CHECK(sh_bbox_parse_line("x;1;2", &q) < 0 && sh_bbox_parse_line("1;2;3;4;5;6;7;8;nope", &q) < 0,
            "nonsense refused");
    CHECK(sh_bbox_summary("t;W\nbad\n", &sum) < 0, "no usable sample: no summary");
    CHECK(sh_bbox_hot(&r) && !sh_bbox_hot(&(sh_bbox_rec){ 1, 120, 27400, 0, 3600, 0, 80, 30, 0 }) &&
                    sh_bbox_hot(&(sh_bbox_rec){ 1, 120, 26900, 0, 3600, 0, 80, 30, 0 }) &&
                    sh_bbox_hot(&(sh_bbox_rec){ 1, 120, 27400, 0, 3600, 0, 101, 30, 0 }),
            "hot: >= 140 W, < 27.0 V or >= 100 degC");

    printf("== the read\n");
    sh_bbox_summary(csv, &sum);
    CHECK(sh_bbox_describe(&r, &sum, msg, SH_HEALTH_REPLY_CAP) == 0 &&
                    !strcmp(msg,
                            "NOW[418 3808 framp] PREV[11:45:49 120s max 152W min 27.25V end 146W "
                            "3808mV 418MHz 99C prof]"),
            "%s (%zu of %d)", msg, strlen(msg), SH_HEALTH_REPLY_CAP);
    r     = rec(1766141149, 9999, 99999, 3999, 600, 105, SH_BBOX_MANUAL);
    sum.n = 120, sum.maxw = 9999, sum.minv = 99999;
    sum.last = r;
    CHECK(sh_bbox_describe(&r, &sum, msg, SH_HEALTH_REPLY_CAP) == 0,
            "the longest fits the 111 (%zu)", strlen(msg));
    CHECK(sh_bbox_describe(NULL, NULL, msg, sizeof msg) == 0 && !strcmp(msg, "NOW[-] PREV[-]"),
            "nothing yet: %s", msg);

    printf("== mm_miner: the run before, flash writes\n");
    unlink(SH_BBOX_FILE);
    unlink(SH_BBOX_PREV);
    FILE *f = fopen(SH_BBOX_FILE, "w");
    fputs(SH_BBOX_HEAD "\n1766140000;150;27300;5100;3808;418;100;47;prof\n", f);
    fclose(f);
    uint64_t now = 5000000;
    r            = rec(1766141000, 120, 27400, 3626, 0, 90, SH_BBOX_FACTORY);
    sh_bbox_sample(&r, now);
    CHECK(fsize(SH_BBOX_FILE) < 0 && lines(SH_BBOX_PREV) == 2,
            "at the start the trace of the run before moves to the previous file");
    CHECK(lines(SH_BBOX_NOW) == 1, "the newest sample in RAM every second");
    for (int i = 1; i < 60; i++) {
        r.t++;
        sh_bbox_sample(&r, now + (uint64_t)i * 1000);
    }
    CHECK(fsize(SH_BBOX_FILE) < 0, "cool (120 W): nothing on the flash before a minute");
    r.t++;
    sh_bbox_sample(&r, now + 60000);
    CHECK(lines(SH_BBOX_FILE) == 62, "after a minute: header + 61 samples (%d lines)",
            lines(SH_BBOX_FILE));
    r.w = 151;
    for (int i = 61; i <= 70; i++) {
        r.t++;
        sh_bbox_sample(&r, now + (uint64_t)i * 1000);
    }
    CHECK(lines(SH_BBOX_FILE) == 72, "hot (151 W): written again after 10 s (%d lines)",
            lines(SH_BBOX_FILE));
    r.state = SH_BBOX_FRAMP; /* krok 114: a profile going up / gliding: every second */
    r.t++;
    sh_bbox_sample(&r, now + 71000);
    int l1 = lines(SH_BBOX_FILE);
    r.t++;
    sh_bbox_sample(&r, now + 72000);
    CHECK(l1 == 73 && lines(SH_BBOX_FILE) == 74, "framp: on the flash every second (%d, %d lines)",
            l1, lines(SH_BBOX_FILE));
    r.state = SH_BBOX_RAMP;
    r.t++;
    sh_bbox_sample(&r, now + 73000);
    CHECK(lines(SH_BBOX_FILE) == 75, "ramp too (%d lines)", lines(SH_BBOX_FILE));
    r.state = SH_BBOX_FACTORY;
    r.t++;
    sh_bbox_sample(&r, now + 74000); /* the newest sample in RAM is the factory one again */

    printf("== sh-bbox in core_miner\n");
    CHECK(sh_bbox_reads(NULL) && sh_bbox_reads("") && !sh_bbox_reads("x"), "only reads");
    CHECK(sh_bbox_setter(0, NULL, NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    strstr(msg, "NOW[0 3626 fac]") && strstr(msg, "PREV[") &&
                    strstr(msg, "max 150W min 27.30V end 150W 3808mV 418MHz 100C prof]"),
            "%s", msg);
    CHECK(sh_bbox_setter(0, "clear", NULL, msg, sizeof msg, NULL) == MC_SET_ERR_ARG,
            "an argument: refused (%s)", msg);
    unlink(SH_BBOX_PREV);
    unlink(SH_BBOX_NOW);
    CHECK(sh_bbox_setter(0, NULL, NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    !strcmp(msg, "NOW[-] PREV[-]"),
            "no files: %s", msg);
    unlink(SH_BBOX_FILE);
    printf("test_sh_bbox: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
