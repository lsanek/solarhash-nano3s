// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the detailed trace (sh_trace.c, sh_trace_mm.c, ADR-0057).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test podrobného záznamu: vzorky, řádky, zprávy jádra, uchování po pádu, čtení po kouscích.
 */
#include "api_plugin_cmds.h"
#include "sh_health.h"
#include "sh_trace.h"

#include "i2c_dev.h"
#include "mm_telem.h"
#include "osif.h"

#include <fcntl.h>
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

static int g_bus = 22280, g_cur = 15150, g_i2c_fail; /* 27.85 V, 5.548 A */

void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}

uint64_t osif_now_ms(void)
{
    return 0;
}

int i2c_read(uint8_t id, uint16_t slave_addr, uint8_t reg, uint8_t *val, uint8_t len)
{
    (void)id;
    if (g_i2c_fail || slave_addr != 0x40 || len != 2)
        return -1;
    int v  = reg == 0x02 ? g_bus : g_cur;
    val[0] = (uint8_t)(v >> 8);
    val[1] = (uint8_t)v;
    return 0;
}

void mm_telem_get(mm_telem_t *t)
{
    memset(t, 0, sizeof *t);
    t->ghs_spd = 7152.0;
    for (int k = 0; k < MM_PLL_POINTS; k++) { /* 474 + 0/20/40/60 MHz, the same cores: 504 */
        t->pll_mhz[k]   = 474 + 20 * k;
        t->pll_cores[k] = 100;
    }
}

static char g_text[128 * 1024];

static const char *file(const char *name)
{
    char p[256];
    snprintf(p, sizeof p, "%s/%s", SH_TRACE_DIR, name);
    FILE  *f = fopen(p, "r");
    size_t n = 0;
    if (f) {
        n = fread(g_text, 1, sizeof g_text - 1, f);
        fclose(f);
    }
    g_text[n] = '\0';
    return g_text;
}

static int count(const char *text, const char *what)
{
    int n = 0;
    for (const char *p = text; (p = strstr(p, what)) != NULL; p++)
        n++;
    return n;
}

static void seconds(uint64_t *now, int n)
{
    for (int i = 0; i < n * 10; i++) {
        *now += 100;
        sh_trace_step(*now);
    }
}

int main(void)
{
    char      msg[576], line[SH_TRACE_LINE_CAP];
    long long ids[SH_TRACE_KEEP + 2];
    uint64_t  now = 1000;

    CHECK(system("rm -rf '" SH_TRACE_DIR "' && mkdir -p '" SH_TRACE_DIR "'") == 0, "folder");
    CHECK(mkfifo(SH_TRACE_KMSG, 0600) == 0, "kernel log stand-in");

    printf("== samples and lines\n");
    sh_trace_acc a = { 0 };
    sh_trace_add(&a, 27850, 5548);
    sh_trace_add(&a, 26100, 100);
    sh_trace_add(&a, 27900, 6000);
    CHECK(a.n == 3 && a.vin_min == 26100 && a.vin_max == 27900 && a.iin_max == 6000 &&
                    a.w_max == 167,
            "min/max of a second: %d..%d mV %d mA %d W", a.vin_min, a.vin_max, a.iin_max, a.w_max);
    sh_trace_rec r = { .t = 1766436000,
        .up               = 460,
        .a                = a,
        .age              = 1,
        .ghs              = 7152,
        .mem_kb           = 40000,
        .load_x100        = 215 };
    r.tick.rail_mv = 3782;
    r.tick.state   = SH_BBOX_PROF;
    CHECK(sh_trace_line(&r, line, sizeof line) == 0 &&
                    !strcmp(line,
                            "1766436000;460;167;26100;27900;6000;3;3782;0;0;0;prof;1;7.15;40000;2."
                            "15\n"),
            "%s", line);

    printf("== kernel messages\n");
    char k[128];
    CHECK(sh_trace_kmsg("3,12,900,-;i2c error, \"bus\" 1\n", 5, k, sizeof k) == 1 &&
                    !strcmp(k, "K;5;3;i2c error   bus  1\n"),
            "warning kept and cleaned: %s", k);
    CHECK(sh_trace_kmsg("6,13,901,-;just info\n", 5, k, sizeof k) == 0, "info dropped");
    CHECK(sh_trace_kmsg("4,14,902,-;joined SSID home\n", 5, k, sizeof k) == 0,
            "Wi-Fi name dropped");
    CHECK(sh_trace_kmsg("4,15,903,-;peer a0:b1:c2:d3:e4:f5 lost\n", 5, k, sizeof k) == 1 &&
                    strstr(k, "peer MAC lost") && !strstr(k, "e4:f5"),
            "MAC masked: %s", k);

    printf("== the writer\n");
    sh_trace_begin(0x01, 0);
    CHECK(sh_trace_list(SH_TRACE_DIR, ids, SH_TRACE_KEEP) == 0,
            "nothing to keep at the first start");
    int w = open(SH_TRACE_KMSG, O_WRONLY | O_NONBLOCK);
    CHECK(w >= 0, "kernel writer");
    seconds(&now, 3);
    CHECK(write(w, "2,1,1,-;power glitch\n", 21) == 21, "a kernel error");
    seconds(&now, 2);
    const char *cur = file(SH_TRACE_CUR);
    CHECK(strstr(cur, SH_TRACE_HEAD "\n") == cur && strstr(cur, ";155;27850;27850;5548;") &&
                    strstr(cur, ";7.15;") && count(cur, "K;") == 1 &&
                    strstr(cur, ";2;power glitch"),
            "lines with the meter and the kernel message:\n%s", cur);
    CHECK(strstr(cur, ";10;0;504;"), "no fixed base: the frequency the chips run at");
    g_i2c_fail = 1;
    seconds(&now, 2);
    CHECK(strstr(file(SH_TRACE_CUR), ";0;0;0;0;0;"), "meter not readable: n = 0, the line goes on");
    g_i2c_fail = 0;
    seconds(&now, SH_TRACE_ROTATE + 20);
    CHECK(strstr(file(SH_TRACE_OLD), "power glitch") && !strstr(file(SH_TRACE_CUR), "power glitch"),
            "rotated after %d lines", SH_TRACE_ROTATE);
    int kept = count(file(SH_TRACE_CUR), "\n") - 1;

    printf("== after a restart nobody asked for\n");
    g_bus = 21000;
    seconds(&now, 2);
    sh_trace_begin(0x01, 0);
    CHECK(sh_trace_list(SH_TRACE_DIR, ids, SH_TRACE_KEEP) == 1, "one record kept");
    char name[64];
    snprintf(name, sizeof name, SH_TRACE_CRASH "%lld.csv", ids[0]);
    const char *c = file(name);
    CHECK(strstr(c, "BOOT;0x01;0x00000000\n" SH_TRACE_HEAD "\n") == c &&
                    count(c, "\n") == SH_TRACE_TAIL + 2 && strstr(c, ";26250;26250;"),
            "%d lines, the last seconds included (%d were in the current file)", count(c, "\n") - 2,
            kept);
    CHECK(strlen(file(SH_TRACE_OLD)) == 0 && count(file(SH_TRACE_CUR), "\n") == 1, "a fresh trace");
    seconds(&now, 2);
    CHECK(count(file(name), "\nB;") == 1, "1.0.3: when it came up again, added once the clock is set");

    printf("== read in core_miner, piece by piece\n");
    CHECK(sh_bbox_reads("list") && sh_bbox_reads("get-1-0") && !sh_bbox_reads("clear"),
            "reads only");
    char want[64];
    snprintf(want, sizeof want, "CRASH[%lld]", ids[0]);
    CHECK(sh_bbox_setter(0, "list", NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    !strcmp(msg, want),
            "%s", msg);
    static char got[64 * 1024];
    long        off = 0, size = 1, longest = 0, asked = 0;
    size_t      len = 0;
    while (off < size && asked++ < 2000) {
        char arg[64];
        long next = 0;
        int  at   = 0;
        snprintf(arg, sizeof arg, "get-%lld-%ld", ids[0], off);
        if (sh_bbox_setter(0, arg, NULL, msg, sizeof msg, NULL) != MC_SET_INFO ||
                sscanf(msg, "D[%ld %ld]%n", &next, &size, &at) != 2 || !at || next <= off)
            break;
        if ((long)strlen(msg) > longest)
            longest = (long)strlen(msg);
        for (const char *p = msg + at; *p && len + 1 < sizeof got; p++)
            got[len++] = *p == '~' ? '\n' : *p;
        off = next;
    }
    got[len] = '\0';
    CHECK(!strcmp(got, file(name)), "the whole record in %ld reads (%zu bytes)", asked, len);
    CHECK(longest < 128 && !strpbrk(got, "\",|\\"), "a reply fits (%ld bytes), nothing to escape",
            longest);
    /* 0.8.41: id 0 = the journal of the chip tuning */
    FILE *jf = fopen(SH_TRACE_DIR "/sh_chiptune.csv", "w");
    if (jf) {
        fputs("1766470000,base,0\n", jf);
        fclose(jf);
    }
    CHECK(sh_bbox_setter(0, "get-0-0", NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    !strcmp(msg, "D[18 18]1766470000,base,0~"),
            "journal of the tuning: %s", msg);
    CHECK(sh_bbox_setter(0, "get-5-0", NULL, msg, sizeof msg, NULL) == MC_SET_ERR_ARG &&
                    sh_bbox_setter(0, "get-../x", NULL, msg, sizeof msg, NULL) == MC_SET_ERR_ARG,
            "no such record / nonsense: refused");

    printf("== planned restarts and the limit\n");
    seconds(&now, 2);
    sh_trace_begin(0x0D, 0);
    sh_trace_begin(0x02, 0);
    CHECK(sh_trace_list(SH_TRACE_DIR, ids, SH_TRACE_KEEP) == 1,
            "update and web restart keep nothing");
    for (int i = 0; i < SH_TRACE_KEEP + 3; i++) {
        seconds(&now, 1);
        sh_trace_begin(0x06, 0xF1);
    }
    int n = sh_trace_list(SH_TRACE_DIR, ids, SH_TRACE_KEEP + 2);
    CHECK(n == SH_TRACE_KEEP, "%d records, the newest kept", n);
    CHECK(n > 1 && ids[0] > ids[1], "newest first");
    snprintf(name, sizeof name, SH_TRACE_CRASH "%lld.csv", ids[0]);
    CHECK(strstr(file(name), "BOOT;0x06;0x000000F1\n"), "with the reason of the start");

    char path[512];
    printf("== 0.8.44: three days without a crash: once a minute\n");
    CHECK(system("rm -f '" SH_TRACE_DIR "'/sh_crash_*") == 0, "the old records gone");
    snprintf(path, sizeof path, "%s/" SH_TRACE_CRASH "%lld.csv", SH_TRACE_DIR,
            (long long)time(NULL) - SH_TRACE_THIN_S - 10);
    FILE *cf = fopen(path, "w");
    if (cf)
        fclose(cf);
    sh_trace_begin(0x02, 0);
    seconds(&now, 10);
    CHECK(count(file(SH_TRACE_CUR), "\n") >= 10, "right after a start every second");
    seconds(&now, SH_TRACE_ROTATE); /* the next file */
    int lines = count(file(SH_TRACE_CUR), "\n"), grew = 0;
    for (int i = 0; i < 180; i++) {
        seconds(&now, 1);
        int l2 = count(file(SH_TRACE_CUR), "\n");
        grew += l2 != lines;
        lines = l2;
    }
    CHECK(grew == 3, "then 3 writes in 3 minutes (%d)", grew);
    CHECK(lines > 150, "no line lost (%d)", lines);
    CHECK(write(w, "4,900,1;late warning\n", 21) == 21, "a kernel warning");
    seconds(&now, 1);
    CHECK(strstr(file(SH_TRACE_CUR), "late warning"), "a kernel warning goes to the flash at once");
    snprintf(path, sizeof path, "%s/" SH_TRACE_CRASH "%lld.csv", SH_TRACE_DIR,
            (long long)time(NULL));
    cf = fopen(path, "w");
    if (cf)
        fclose(cf);
    sh_trace_begin(0x01, 0);
    seconds(&now, SH_TRACE_ROTATE + 5);
    lines = count(file(SH_TRACE_CUR), "\n");
    seconds(&now, 3);
    CHECK(count(file(SH_TRACE_CUR), "\n") == lines + 3, "after a crash every second again");

    close(w);
    printf("test_sh_trace: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
