// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the status light logic (sh_light.c, 0.8.14, ADR-0047).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test světla podle stavu: výstrahy jako kokpit, potvrzení, pořadí, blok, efekty, příkaz.
 */
#include "sh_light.h"

#include <stdio.h>
#include <string.h>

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

#define NOW 1797600000LL /* 18. 12. 2026 */

/* a healthy Nano: 12 chips mining, 1.5 % errors, 80 degC, pool and Wi-Fi fine */
static sh_light_in healthy(void)
{
    sh_light_in in;
    memset(&in, 0, sizeof in);
    in.now         = NOW;
    in.guard_low   = -1;
    in.chips       = 12;
    in.softoff_api = 4;
    in.pool_ok     = 1;
    in.wifi_q      = 60;
    for (int i = 0; i < 12; i++) {
        in.temp[i] = 80;
        in.pass[i] = 2000000;
        in.fail[i] = 30000;
        in.mw[i]   = 700;
    }
    return in;
}

static int has(const sh_light_keys *k, const char *key)
{
    for (int i = 0; i < k->n; i++)
        if (!strcmp(k->k[i], key))
            return 1;
    return 0;
}

int main(void)
{
    sh_light_keys w, c, aw, ac;
    sh_light_in   in = healthy();

    printf("== alerts like the cockpit (C.alerts)\n");
    sh_light_eval(&in, &w, &c);
    CHECK(w.n == 0 && c.n == 0, "a healthy Nano: nothing (%d, %d)", w.n, c.n);
    /* 17. 12. 22:57: chip 6 4.69 %, chip 9 4.81 % errors */
    in.fail[5] = 98400;
    in.fail[8] = 101000;
    sh_light_eval(&in, &w, &c);
    CHECK(w.n == 0 && c.n == 2 && has(&c, "err6") && has(&c, "err9"),
            "chips 6 and 9: POZOR err6 err9");
    in         = healthy();
    in.pass[2] = 1000000;
    in.fail[2] = 25640; /* 2.50 % exactly: not over */
    sh_light_eval(&in, &w, &c);
    CHECK(c.n == 0, "2.50 %% is not over 2.5 %%");
    in         = healthy();
    in.temp[3] = 105;
    sh_light_eval(&in, &w, &c);
    CHECK(w.n == 1 && has(&w, "hot"), "105 degC: VÝSTRAHA hot");
    in         = healthy();
    in.softoff = 3; /* MC_SOFTOFF_ASIC_OVERHOT */
    sh_light_eval(&in, &w, &c);
    CHECK(w.n == 1 && has(&w, "stopped"),
            "mining stopped by a fault: stopped (no chips key in soft-off)");
    in         = healthy();
    in.softoff = 4;
    for (int i = 0; i < 12; i++)
        in.mw[i] = in.pass[i] = 0;
    sh_light_eval(&in, &w, &c);
    CHECK(w.n == 0, "the user's standby: no VÝSTRAHA");
    in        = healthy();
    in.mw[11] = in.pass[11] = 0;
    sh_light_eval(&in, &w, &c);
    CHECK(w.n == 1 && has(&w, "chips"), "chip 12 without a nonce: chips");
    in       = healthy();
    in.chips = 0;
    sh_light_eval(&in, &w, &c);
    CHECK(w.n == 0, "no chips read (as the cockpit): no chips key");
    in           = healthy();
    in.guard_low = 20;
    in.guard_st  = 1;
    sh_light_eval(&in, &w, &c);
    CHECK(has(&w, "fuse-stop") && c.n == 0, "the guard stopped the Boost: fuse-stop");
    in.guard_st   = 0;
    in.guard_wait = 1;
    sh_light_eval(&in, &w, &c);
    CHECK(has(&w, "fuse-wait") && c.n == 0, "waits for the next try: fuse-wait, not low");
    in.guard_wait = 0;
    sh_light_eval(&in, &w, &c);
    CHECK(w.n == 0 && has(&c, "low"), "took 20 MHz: POZOR low");
    in.guard_low = 10;
    sh_light_eval(&in, &w, &c);
    CHECK(c.n == 0, "10 MHz: not over 10");
    in.guard_low = 30;
    in.guard_st  = 2;
    sh_light_eval(&in, &w, &c);
    CHECK(w.n == 0 && c.n == 0, "the rail is being raised (ramp): nothing");
    in         = healthy();
    in.plast_t = NOW - 3600;
    sh_light_eval(&in, &w, &c);
    CHECK(w.n == 1 && !strcmp(w.k[0], "plast1797596400"), "155 W restart an hour ago: %s", w.k[0]);
    in.plast_t = NOW - 86400;
    sh_light_eval(&in, &w, &c);
    CHECK(w.n == 0, "a day ago: gone");
    in            = healthy();
    in.chip_state = 1;
    sh_light_eval(&in, &w, &c);
    CHECK(has(&c, "restart") && w.n == 0, "chip restart: POZOR");
    in.chip_state = 2;
    sh_light_eval(&in, &w, &c);
    CHECK(has(&w, "gave"), "restarts given up: VÝSTRAHA");
    in         = healthy();
    in.pool_ok = 0;
    in.wifi_q  = 25;
    sh_light_eval(&in, &w, &c);
    CHECK(c.n == 2 && has(&c, "pool") && has(&c, "wifi"), "pool down, Wi-Fi 25 %%: POZOR");
    in.pool_ok = -1;
    in.wifi_q  = -1;
    sh_light_eval(&in, &w, &c);
    CHECK(c.n == 0, "not known: nothing");

    printf("== POTVRDIT: lit until acknowledged, a new key lights again\n");
    in         = healthy();
    in.fail[5] = 98400;
    sh_light_eval(&in, &w, &c);
    ac.n = 0;
    CHECK(sh_light_lit(&c, &ac), "err6 lit");
    ac = c;
    CHECK(!sh_light_lit(&c, &ac), "acknowledged: dark");
    in.fail[8] = 101000;
    sh_light_eval(&in, &w, &c);
    CHECK(sh_light_lit(&c, &ac), "chip 9 too: lit again");
    in = healthy();
    sh_light_eval(&in, &w, &c);
    aw.n = 0;
    CHECK(!sh_light_lit(&c, &ac) && !sh_light_lit(&w, &aw), "all fine: dark");
    CHECK(!sh_light_lit(NULL, NULL), "no keys");

    printf("== which state shows\n");
    CHECK(sh_light_pick(1, 1, 1, 1, 1, 1) == SH_LIGHT_BLOCK, "a block over everything");
    CHECK(sh_light_pick(0, 1, 1, 1, 1, 1) == SH_LIGHT_POVER, "155 W over VÝSTRAHA");
    CHECK(sh_light_pick(0, 0, 1, 1, 1, 1) == SH_LIGHT_WARN, "VÝSTRAHA over POZOR");
    CHECK(sh_light_pick(0, 0, 0, 1, 1, 1) == SH_LIGHT_CAUT, "POZOR over the search");
    CHECK(sh_light_pick(0, 0, 0, 0, 1, 1) == SH_LIGHT_SEARCH, "search over standby");
    CHECK(sh_light_pick(0, 0, 0, 0, 2, 0) == SH_LIGHT_TUNE &&
                    sh_light_pick(0, 0, 0, 1, 2, 0) == SH_LIGHT_CAUT &&
                    !strcmp(sh_light_name(SH_LIGHT_TUNE), "tune"),
            "the chip tuning has its own state, POZOR over it");
    CHECK(sh_light_pick(0, 0, 0, 0, 0, 1) == SH_LIGHT_STANDBY, "standby");
    CHECK(sh_light_pick(0, 0, 0, 0, 0, 0) == SH_LIGHT_NONE, "the user's colour");

    printf("== block: a new best share at the network difficulty\n");
    double last = -1;
    CHECK(!sh_light_block(2e14, 1e14, &last), "the first look never (best of before)");
    CHECK(!sh_light_block(2e14, 1e14, &last), "same best: no");
    CHECK(!sh_light_block(3e12, 1e14, &last) && last == 3e12, "a restart: best smaller, no");
    CHECK(!sh_light_block(5e13, 1e14, &last), "under the network difficulty: no");
    CHECK(sh_light_block(1.2e14, 1e14, &last), "over: a block");
    CHECK(!sh_light_block(1.3e14, 18446744073709551616.0, &last), "no job yet (2^64): no");
    CHECK(!sh_light_block(2e14, 0, &last), "no difficulty: no");

    printf("== file core -> mm\n");
    char      line[96];
    int       st = -1, on = -1, dk = -1, ex = -1;
    long long t = 0;
    CHECK(sh_light_line(SH_LIGHT_CAUT, 1, 1, 0, NOW, line, sizeof line) == 0 &&
                    !strcmp(line, "state=4 on=1 t=1797600000 dark=1 exc=0\n"),
            "state=4 on=1 t=1797600000 dark=1 exc=0");
    CHECK(sh_light_parse(line, &st, &on, &dk, &ex, &t) == 0 && st == SH_LIGHT_CAUT && on == 1 &&
                    dk == 1 && ex == 0 && t == NOW,
            "read back");
    CHECK(sh_light_parse("state=9 on=1 t=1 dark=0 exc=0", &st, &on, &dk, &ex, &t) != 0,
            "unknown state refused");
    CHECK(sh_light_parse("state=1 on=2 t=1 dark=0 exc=0", &st, &on, &dk, &ex, &t) != 0 &&
                    sh_light_parse("state=1 on=1 t=1 dark=3 exc=0", &st, &on, &dk, &ex, &t) != 0,
            "flags 0/1 only");
    CHECK(sh_light_parse("state=1 on=1 t=1", &st, &on, &dk, &ex, &t) != 0,
            "the line before krok 75");
    CHECK(sh_light_parse("x", &st, &on, &dk, &ex, &t) != 0 &&
                    sh_light_parse(NULL, &st, &on, &dk, &ex, &t) != 0,
            "junk");
    CHECK(sh_light_line(SH_LIGHT_STATES, 1, 0, 0, 0, line, sizeof line) != 0, "no more states");

    printf("== krok 75: dark hours\n");
    sh_light_cfg cf;
    CHECK(sh_light_cfg_parse(NULL, &cf) != 0 && cf.on == 1 && cf.sch == 0 && cf.from == 1320 &&
                    cf.to == 420 && cf.exc == 0,
            "no file: on, no dark hours, 22:00-07:00 offered");
    CHECK(sh_light_cfg_parse("0\n", &cf) == 0 && cf.on == 0 && cf.sch == 0,
            "file of 0.8.14 before krok 75: 0");
    CHECK(sh_light_cfg_parse("1", &cf) == 0 && cf.on == 1, "... and 1");
    cf.on = 1, cf.sch = 1, cf.from = 1350, cf.to = 375, cf.exc = 1;
    CHECK(sh_light_cfg_line(&cf, line, sizeof line) == 0 &&
                    !strcmp(line, "on=1 sch=1 from=1350 to=375 exc=1\n"),
            "kept as: on=1 sch=1 from=1350 to=375 exc=1");
    sh_light_cfg back;
    CHECK(sh_light_cfg_parse(line, &back) == 0 && !memcmp(&back, &cf, sizeof cf), "read back");
    CHECK(sh_light_cfg_parse("on=1 sch=1 from=1440 to=0 exc=0", &back) != 0 && back.sch == 0,
            "24:00 refused, defaults");
    CHECK(sh_light_cfg_parse("on=1 sch=2 from=1 to=0 exc=0", &back) != 0, "flags 0/1 only");
    CHECK(sh_light_in_window(1320, 420, 1320) && sh_light_in_window(1320, 420, 0) &&
                    sh_light_in_window(1320, 420, 419) && !sh_light_in_window(1320, 420, 420) &&
                    !sh_light_in_window(1320, 420, 1319),
            "22:00-07:00 over midnight: 22:00 dark, 6:59 dark, 7:00 lit, 21:59 lit");
    CHECK(sh_light_in_window(60, 120, 60) && !sh_light_in_window(60, 120, 120), "1:00-2:00");
    CHECK(!sh_light_in_window(1320, 420, -1), "clock not set: never dark");
    uint32_t g[9];
    CHECK(sh_light_draw(SH_LIGHT_NONE, 1, 1, 0, 0, 0, g, 9) && g[0] == 0 && g[8] == 0,
            "dark hours: the user's colour off too");
    CHECK(sh_light_draw(SH_LIGHT_WARN, 1, 1, 1, 0, 0, g, 9) && g[0] == 0,
            "VÝSTRAHA stays dark, exc or not");
    CHECK(sh_light_draw(SH_LIGHT_NONE, 1, 1, 0, 1, 100, g, 9) && g[0] == 0,
            "155 W without exc: dark");
    CHECK(sh_light_draw(SH_LIGHT_NONE, 1, 1, 1, 1, 100, g, 9) && g[0] == 0xFF0000,
            "155 W with exc: red");
    CHECK(sh_light_draw(SH_LIGHT_BLOCK, 1, 1, 1, 0, 20, g, 9) && g[0] == 0xFFFFFF,
            "a block with exc: strobe");
    CHECK(sh_light_draw(SH_LIGHT_BLOCK, 0, 1, 1, 0, 20, g, 9) && g[0] == 0,
            "status light off: dark hours still dark, no exception");
    CHECK(!sh_light_draw(SH_LIGHT_NONE, 1, 0, 0, 0, 0, g, 9), "day, all fine: the user's colour");
    CHECK(!sh_light_draw(SH_LIGHT_CAUT, 0, 0, 0, 1, 0, g, 9),
            "day, status light off: the user's colour");
    CHECK(sh_light_draw(SH_LIGHT_CAUT, 1, 0, 0, 0, 0, g, 9) && g[0] == 0xFF4000,
            "day: POZOR amber");
    CHECK(sh_light_draw(SH_LIGHT_CAUT, 1, 0, 0, 1, 100, g, 9) && g[0] == 0xFF0000,
            "day: 155 W over POZOR");

    printf("== LED frames\n");
    uint32_t f[9];
    CHECK(!sh_light_frame_of(SH_LIGHT_NONE, 0, f, 9), "none: the user's colour stays");
    CHECK(sh_light_frame_of(SH_LIGHT_BLOCK, 20, f, 9) && f[0] == 0xFFFFFF && f[8] == 0xFFFFFF,
            "strobe flash");
    CHECK(sh_light_frame_of(SH_LIGHT_BLOCK, 60, f, 9) && f[0] == 0, "strobe dark");
    CHECK(sh_light_frame_of(SH_LIGHT_POVER, 100, f, 9) && f[4] == 0xFF0000, "155 W: red");
    CHECK(sh_light_frame_of(SH_LIGHT_POVER, 300, f, 9) && f[4] == 0, "155 W: off");
    CHECK(sh_light_frame_of(SH_LIGHT_WARN, 12345, f, 9) && f[0] == 0xFF0000, "VÝSTRAHA red");
    CHECK(sh_light_frame_of(SH_LIGHT_CAUT, 12345, f, 9) && f[0] == 0xFF4000, "POZOR amber");
    CHECK(sh_light_frame_of(SH_LIGHT_TUNE, 1500, f, 9) && f[0] == 0x9000FF &&
                    sh_light_frame_of(SH_LIGHT_TUNE, 0, f, 9) && f[0] < 0x9000FF && f[0] &&
                    sh_light_draw(SH_LIGHT_TUNE, 1, 0, 0, 1, 100, f, 9) && f[0] == 0xFF0000,
            "chip tuning breathes violet, the 155 W countdown over it");
    CHECK(sh_light_frame_of(SH_LIGHT_SEARCH, 1000, f, 9) && f[0] == 0xFFB000,
            "search: full at 1 s");
    CHECK(sh_light_frame_of(SH_LIGHT_SEARCH, 0, f, 9) && f[0] == 0x0C0800,
            "search: 5 %% at 0 (%06X)", f[0]);
    CHECK(sh_light_frame_of(SH_LIGHT_STANDBY, 2000, f, 9) && f[0] == 0x0000FF, "standby: blue");

    printf("== 0.8.15 / 0.8.17: firmware upload – a yellow band from the left to the right\n");
    /* krok 87 (Libor 19. 12. 15:47): on the Nano the last pixel is the left one */
    CHECK(!sh_light_ota_frame(-1, 0, f, 9), "no upload: nothing");
    CHECK(sh_light_ota_frame(0, 0, f, 9) && f[8] == 0xFFB000 && f[7] == 0 && f[0] == 0,
            "start: the band enters at the left (the last pixel)");
    CHECK(sh_light_ota_frame(40, 4 * SH_LIGHT_OTA_STEP_MS, f, 9) && f[6] == 0xFFB000 &&
                    f[5] == 0xFFB000 && f[4] == 0xFFB000 && f[8] == 0 && f[3] == 0,
            "later: further right (pixels 7-5 = LEDs 3-5 from the left)");
    int dim = 0, lit = 0;
    for (int k = 0; k < 9; k++) {
        dim += f[k] && f[k] != 0xFFB000;
        lit += f[k] == 0xFFB000;
    }
    CHECK(dim == 0 && lit == 3, "only the band: 3 LEDs, nothing dim beside it (%d dim)", dim);
    int right = 1, prev = -1;
    for (int k = 0; k <= 9; k++) {
        sh_light_ota_frame(50, (uint64_t)k * SH_LIGHT_OTA_STEP_MS, f, 9);
        int leftmost = -1;
        for (int p = 8; p >= 0; p--)
            if (f[p]) {
                leftmost = 8 - p;
                break;
            }
        if (leftmost >= 0 && prev >= 0)
            right &= leftmost >= prev;
        if (leftmost >= 0)
            prev = leftmost;
    }
    CHECK(right, "it only moves to the right, one LED a step");
    CHECK(sh_light_ota_frame(100, 777, f, 9) && f[0] == 0xFFB000 && f[8] == 0xFFB000,
            "100 %%: all yellow until the reboot");

    printf("== command\n");
    int fr = -1, to = -1;
    CHECK(sh_light_args(NULL, NULL, NULL) == SH_LIGHT_OP_READ &&
                    sh_light_args("", NULL, NULL) == SH_LIGHT_OP_READ,
            "read");
    CHECK(sh_light_args("ack-w", NULL, NULL) == SH_LIGHT_OP_ACK_W &&
                    sh_light_args("ack-c", NULL, NULL) == SH_LIGHT_OP_ACK_C,
            "ack");
    CHECK(sh_light_args("on", NULL, NULL) == SH_LIGHT_OP_ON &&
                    sh_light_args("off", NULL, NULL) == SH_LIGHT_OP_OFF,
            "on/off");
    CHECK(sh_light_args("sched-2230-0615", &fr, &to) == SH_LIGHT_OP_SCHED && fr == 1350 &&
                    to == 375,
            "sched-2230-0615: 22:30-6:15");
    CHECK(sh_light_args("sched-off", NULL, NULL) == SH_LIGHT_OP_SCHED_OFF &&
                    sh_light_args("exc-on", NULL, NULL) == SH_LIGHT_OP_EXC_ON &&
                    sh_light_args("exc-off", NULL, NULL) == SH_LIGHT_OP_EXC_OFF,
            "sched-off, exc-on, exc-off");
    CHECK(sh_light_args("sched-2400-0600", &fr, &to) == -1 &&
                    sh_light_args("sched-2260-0600", &fr, &to) == -1 &&
                    sh_light_args("sched-2200-2200", &fr, &to) == -1 &&
                    sh_light_args("sched-220-0600", &fr, &to) == -1 &&
                    sh_light_args("sched-2200-06000", &fr, &to) == -1 &&
                    sh_light_args("sched-22a0-0600", &fr, &to) == -1,
            "bad times refused (24:00, :60, from = to, short, long, letter)");
    CHECK(sh_light_args("ack", NULL, NULL) == -1 && sh_light_args("on-1", NULL, NULL) == -1,
            "junk refused");
    char d[112];
    in            = healthy();
    in.temp[0]    = 106;
    in.chip_state = 2;
    in.pool_ok    = 0;
    for (int i = 0; i < 12; i++)
        in.fail[i] = 90000;
    sh_light_eval(&in, &w, &c);
    cf.on = 1, cf.sch = 1, cf.from = 1320, cf.to = 420, cf.exc = 1;
    CHECK(sh_light_describe(&cf, 1, SH_LIGHT_WARN, &w, &c, d, sizeof d) == 0 && strlen(d) <= 111 &&
                    !strncmp(d, "LIGHT[on] SCH[2200-0700 exc dark] STATE[warn] W[hot,gave] C[err1,",
                            65) &&
                    strstr(d, "+]") != NULL,
            "fits 111, cut with +: %s", d);
    w.n = c.n = 0;
    cf.on = 0, cf.sch = 0, cf.exc = 0;
    CHECK(sh_light_describe(&cf, 0, SH_LIGHT_NONE, &w, &c, d, sizeof d) == 0 &&
                    !strcmp(d, "LIGHT[off] SCH[off] STATE[none] W[] C[]"),
            "%s", d);

    printf(g_fail ? "test_sh_light: %d FAIL\n" : "test_sh_light: OK\n", g_fail);
    return g_fail ? 1 : 0;
}
