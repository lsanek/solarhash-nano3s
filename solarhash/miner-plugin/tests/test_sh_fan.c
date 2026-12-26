// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – unit test of the sh-fan logic (sh_fan.c).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test logiky ventilátoru (příkazy, uložení, noc, pojistky).
 */
#include "sh_fan.h"

#include <stdio.h>
#include <string.h>

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        printf((cond) ? "  ok: " : "  FAIL: "); \
        if (!(cond)) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

static int parses(const char *a, int kind, int mode, int value)
{
    sh_fan_req r;
    return sh_fan_parse_args(a, &r) == 0 && r.kind == kind && r.mode == mode && r.value == value;
}

static const char *g_store[][2] = { { "fan_target_2", "90" }, { "fan_fixed", "0" },
    { "fan_night_cap", "35" }, { "fan_night_from", "21" }, { NULL, NULL } };
static const char *fake_get(void *ctx, const char *key, char *buf, size_t cap)
{
    (void)ctx;
    for (int i = 0; g_store[i][0]; i++)
        if (!strcmp(g_store[i][0], key)) {
            snprintf(buf, cap, "%s", g_store[i][1]);
            return buf;
        }
    return NULL;
}

static int refused(const char *a)
{
    sh_fan_req r;
    return sh_fan_parse_args(a, &r) != 0;
}

int main(void)
{
    printf("== sh-fan: parsing\n");
    CHECK(parses("target-0-80", SH_FAN_TARGET, 0, 80), "target-0-80");
    CHECK(parses("target-2-105", SH_FAN_TARGET, 2, 105), "target-2-105 (top of range)");
    CHECK(parses("target-1-70", SH_FAN_TARGET, 1, 70), "target-1-70 (bottom of range)");
    CHECK(parses("target-all-85", SH_FAN_TARGET, SH_FAN_ALL, 85), "target-all-85");
    CHECK(parses("target-all-0", SH_FAN_TARGET, SH_FAN_ALL, 0),
            "target-all-0 = calibration default");
    CHECK(parses("fixed-25", SH_FAN_FIXED, 0, 25), "fixed-25 (bottom)");
    CHECK(parses("fixed-100", SH_FAN_FIXED, 0, 100), "fixed-100");
    CHECK(parses("fixed-auto", SH_FAN_FIXED, 0, SH_FAN_AUTO), "fixed-auto");
    const char *bad[] = { "", "target-0-69", "target-0-106", "target-3-80", "target-0-",
        "target--80", "target-0-80x", "target-0-+80", "target-0-080x", "target-all", "fixed-24",
        "fixed-101", "fixed-0", "fixed-", "fixed-AUTO", "fixed--5", "fan-50", "fixed-50;reboot",
        "target-0-1000", "target-00000000000000000000000000000000-80" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(refused(bad[i]), "refused \"%s\"", bad[i]);
    CHECK(refused(NULL), "refused NULL");
    CHECK(parses("test-90", SH_FAN_TEST, 0, 90) &&
                    parses("test-off", SH_FAN_TEST, 0, SH_FAN_DEFAULT),
            "0.7.1 test-90, test-off (temporary target of the Boost autotest)");
    CHECK(parses("testfix-50", SH_FAN_TESTFIX, 0, 50) &&
                    parses("testfix-off", SH_FAN_TESTFIX, 0, SH_FAN_AUTO),
            "0.7.10 testfix-50, testfix-off (temporary duty of Použít)");
    {
        sh_fan_req r;
        char       back[32];
        CHECK(sh_fan_parse_args("use-65-def", &r) == 0 && r.kind == SH_FAN_USE && r.value == 65 &&
                        r.to == SH_FAN_DEFAULT && sh_fan_format(&r, back, sizeof back) == 0 &&
                        !strcmp(back, "use-65-def"),
                "krok 78 use-65-def");
        CHECK(sh_fan_parse_args("use-auto-92", &r) == 0 && r.value == SH_FAN_AUTO && r.to == 92 &&
                        sh_fan_format(&r, back, sizeof back) == 0 && !strcmp(back, "use-auto-92"),
                "use-auto-92");
        const char *ub[] = { "use-", "use-65", "use-0-def", "use-24-def", "use-65-69", "use-65-106",
            "use-AUTO-def", "use-auto-DEF", "use-65-def-1", "use--def" };
        for (size_t i = 0; i < sizeof ub / sizeof ub[0]; i++)
            CHECK(refused(ub[i]), "refused \"%s\"", ub[i]);
    }
    {
        const char *fb[] = { "testfix-24", "testfix-101", "testfix-", "testfix-0", "testfix-OFF",
            "testfix-50x", "testfix--50" };
        for (size_t i = 0; i < sizeof fb / sizeof fb[0]; i++)
            CHECK(refused(fb[i]), "refused \"%s\"", fb[i]);
    }
    {
        const char *tb[] = { "test-0", "test-69", "test-106", "test-", "test-OFF", "test--90",
            "test-90x" };
        for (size_t i = 0; i < sizeof tb / sizeof tb[0]; i++)
            CHECK(refused(tb[i]), "refused \"%s\"", tb[i]);
    }

    printf("== sh-fan: format is the inverse of parse\n");
    const char *round[] = { "target-0-80", "target-all-0", "fixed-auto", "fixed-60", "test-90",
        "test-off" };
    for (size_t i = 0; i < sizeof round / sizeof round[0]; i++) {
        sh_fan_req r;
        char       b[32] = "";
        sh_fan_parse_args(round[i], &r);
        sh_fan_format(&r, b, sizeof b);
        CHECK(!strcmp(b, round[i]), "%s -> %s", round[i], b);
    }

    printf("== sh-fan: stored settings\n");
    sh_fan_cfg c = { { 0, 0, 0 }, 0, 0, 22, 7, 0, 22, 7 };
    sh_fan_req r;
    sh_fan_parse_args("target-all-85", &r);
    CHECK(sh_fan_cfg_apply(&c, &r) == 0 && c.target[0] == 85 && c.target[1] == 85 &&
                    c.target[2] == 85,
            "target-all-85 sets every mode");
    sh_fan_parse_args("target-2-92", &r);
    CHECK(sh_fan_cfg_apply(&c, &r) == 0 && c.target[0] == 85 && c.target[2] == 92,
            "target-2-92 sets mode 2 only");
    sh_fan_parse_args("fixed-40", &r);
    CHECK(sh_fan_cfg_apply(&c, &r) == 0 && c.fixed == 40, "fixed-40 stored");
    sh_fan_req evil = { SH_FAN_TARGET, 7, 80, 0 };
    CHECK(sh_fan_cfg_apply(&c, &evil) != 0 && c.target[0] == 85, "a bad payload changes nothing");
    sh_fan_req evil2 = { SH_FAN_FIXED, 0, 10, 0 };
    CHECK(sh_fan_cfg_apply(&c, &evil2) != 0 && c.fixed == 40, "fixed 10 %% refused in mm too");
    CHECK(sh_fan_cfg_target_value("90") == 90 && sh_fan_cfg_target_value(NULL) == 0 &&
                    sh_fan_cfg_target_value("50") == 0 && sh_fan_cfg_target_value("x") == 0,
            "stored target text: valid kept, missing/out of range/garbage -> default");
    CHECK(sh_fan_cfg_fixed_value("60") == 60 && sh_fan_cfg_fixed_value("5") == 0 &&
                    sh_fan_cfg_fixed_value(NULL) == 0,
            "stored duty text: valid kept, else auto");
    char       d[128];
    sh_fan_cfg c2 = { { 0, 85, 92 }, 40, 0, 22, 7, 0, 22, 7 };
    sh_fan_cfg_describe(&c2, d, sizeof d);
    CHECK(!strcmp(d, "FIXED[40] TARGET[0:def 1:85 2:92] NIGHT[off] NMODE[off 22-7]"),
            "describe: %s", d);
    c2.night_cap = 35;
    sh_fan_cfg_describe(&c2, d, sizeof d);
    CHECK(strstr(d, "NIGHT[35 22-7]") != NULL, "describe with night: %s", d);
    {
        sh_fan_cfg wc = { { 105, 105, 105 }, 100, 100, 22, 23, 2, 22, 23 };
        char       wd[160];
        sh_fan_cfg_describe(&wc, wd, sizeof wd);
        CHECK(strlen("ASC 0 set info: ") + strlen(wd) + strlen(" CLOCK[23:59]") < 128,
                "worst case fits the 128-byte API reason: %s", wd);
    }
    CHECK(strlen(d) + strlen(" CLOCK[23:59]") < 100,
            "describe + clock fits the 128-byte API reason with its prefix (%zu)", strlen(d));

    printf("== sh-fan: night quiet mode (Změna C)\n");
    sh_fan_req nr;
    CHECK(sh_fan_parse_args("night-35-22-7", &nr) == 0 && nr.kind == SH_FAN_NIGHT &&
                    nr.value == 35 && nr.mode == 22 && nr.to == 7,
            "night-35-22-7");
    CHECK(parses("night-off", SH_FAN_NIGHT, 0, SH_FAN_NIGHT_OFF), "night-off");
    const char *nbad[] = { "night-24-22-7", "night-101-22-7", "night-35-24-7", "night-35-22-24",
        "night-35-22-22", "night-35-22", "night-35", "night-", "night-35-22-7-1", "night-x-1-2",
        "night-OFF" };
    for (size_t i = 0; i < sizeof nbad / sizeof nbad[0]; i++)
        CHECK(refused(nbad[i]), "refused \"%s\"", nbad[i]);
    {
        const char *nround[] = { "night-35-22-7", "night-off", "night-100-0-23" };
        for (size_t i = 0; i < sizeof nround / sizeof nround[0]; i++) {
            char b[32] = "";
            sh_fan_parse_args(nround[i], &nr);
            sh_fan_format(&nr, b, sizeof b);
            CHECK(!strcmp(b, nround[i]), "%s -> %s", nround[i], b);
        }
    }
    sh_fan_cfg n = { { 0, 0, 0 }, 0, 0, 22, 7, 0, 22, 7 };
    sh_fan_parse_args("night-40-21-6", &nr);
    CHECK(sh_fan_cfg_apply(&n, &nr) == 0 && n.night_cap == 40 && n.night_from == 21 &&
                    n.night_to == 6,
            "night-40-21-6 stored");
    sh_fan_parse_args("night-off", &nr);
    CHECK(sh_fan_cfg_apply(&n, &nr) == 0 && n.night_cap == 0 && n.night_from == 21 &&
                    n.night_to == 6,
            "night-off keeps the window for next time");
    sh_fan_req nevil = { SH_FAN_NIGHT, 30, 35, 7 };
    CHECK(sh_fan_cfg_apply(&n, &nevil) != 0 && n.night_cap == 0,
            "bad night payload changes nothing");

    sh_fan_cfg w = { { 0, 0, 0 }, 0, 35, 22, 7, 0, 22, 7 };
    CHECK(sh_fan_is_night(&w, 22) && sh_fan_is_night(&w, 23) && sh_fan_is_night(&w, 0) &&
                    sh_fan_is_night(&w, 6) && !sh_fan_is_night(&w, 7) && !sh_fan_is_night(&w, 21) &&
                    !sh_fan_is_night(&w, 12),
            "window 22-7 over midnight: 22..6 night, 7..21 day");
    CHECK(!sh_fan_is_night(&w, -1), "clock not set -> never night");
    sh_fan_cfg w2 = { { 0, 0, 0 }, 0, 35, 1, 5, 0, 1, 5 };
    CHECK(sh_fan_is_night(&w2, 1) && sh_fan_is_night(&w2, 4) && !sh_fan_is_night(&w2, 5) &&
                    !sh_fan_is_night(&w2, 0),
            "window 1-5 inside one day");
    w2.night_cap = 0;
    CHECK(!sh_fan_is_night(&w2, 2), "night off -> never night");

    int tg, fl, ce, lift = 0;
    CHECK(sh_fan_plan2(&w, 0, 12, 95, &lift, &tg, &fl, &ce) == 0 && ce == 100,
            "factory settings by day -> SDK PID");
    CHECK(sh_fan_plan2(&w, 0, 23, 95, &lift, &tg, &fl, &ce) == 1 && tg == SH_FAN_NIGHT_TGT &&
                    fl == 25 && ce == 35 && !lift,
            "factory settings at night -> own control, target %d, fan 25..35 %%", tg);
    CHECK(sh_fan_plan2(&w, 0, 23, 102, &lift, &tg, &fl, &ce) == 1 && ce == 100 && lift,
            "hottest 102 degC at night -> cap lifted");
    CHECK(sh_fan_plan2(&w, 0, 23, 100, &lift, &tg, &fl, &ce) == 1 && ce == 100 && lift,
            "cooling to 100 degC -> still lifted (hysteresis)");
    CHECK(sh_fan_plan2(&w, 0, 23, 99, &lift, &tg, &fl, &ce) == 1 && ce == 35 && !lift,
            "99 degC -> night cap back");
    CHECK(sh_fan_plan2(&w, 0, 23, -273, &lift, &tg, &fl, &ce) == 1 && ce == 35 && !lift,
            "no temperature does not lift the cap (SDK failsafe owns that)");
    sh_fan_cfg wf = { { 0, 0, 88 }, 60, 35, 22, 7, 0, 22, 7 };
    CHECK(sh_fan_plan2(&wf, 2, 23, 90, &lift, &tg, &fl, &ce) == 1 && tg == 88 && fl == 35 &&
                    ce == 35,
            "fixed 60 %% + target 88 at night -> target 88, floor and cap 35 (quiet first)");
    CHECK(sh_fan_plan2(&wf, 2, 23, 103, &lift, &tg, &fl, &ce) == 1 && tg == 100 && fl == 35 &&
                    ce == 100 && lift,
            "lifted at night: no cap, target raised to 100 (no louder than needed)");
    lift = 1;
    CHECK(sh_fan_plan2(&wf, 2, 12, 90, &lift, &tg, &fl, &ce) == 1 && ce == 100 && !lift,
            "by day the cap and its lift state are gone");

    printf("== sh-fan: controller ceiling\n");
    sh_fan_ctl k   = { 0 };
    int        dty = sh_fan_ctl_step2(&k, 95, 88, 60, 35, 500, 0);
    CHECK(dty == 35, "fixed 60 %% under a 35 %% cap -> cap wins (%d)", dty);
    for (int i = 1; i < 50; i++)
        dty = sh_fan_ctl_step2(&k, 104, 88, 25, 35, 0, (uint64_t)i * 2000);
    CHECK(dty == 35, "hot chip with cap -> never above 35 (%d)", dty);
    dty = sh_fan_ctl_step2(&k, 104, 88, 25, 100, 0, 200000);
    CHECK(dty > 35 && dty <= 45, "cap lifted -> rises by at most 10 %% per step (%d)", dty);
    sh_fan_ctl_stop(&k);

    printf("== sh-fan: loading stored settings\n");
    sh_fan_cfg lc;
    sh_fan_cfg_load(&lc, fake_get, NULL);
    CHECK(lc.target[0] == 0 && lc.target[2] == 90 && lc.fixed == 0 &&
                    lc.night_cap == SH_FAN_NIGHT_OFF && lc.night_from == 21 && lc.night_to == 7 &&
                    lc.nm_from == 21 && lc.nm_to == 7,
            "stored keys + defaults (to missing -> 7); 0.6.4: stored cap 35 ignored, its hours "
            "become the night power hours");
    sh_fan_cfg_load(&lc, NULL, NULL);
    CHECK(lc.target[2] == 0 && lc.fixed == 0 && lc.night_cap == 0 && lc.night_from == 22 &&
                    lc.night_to == 7,
            "nothing stored -> factory, night off 22-7 (0.4.0 settings stay exactly as they were)");

    printf("== sh-fan: stored keys of a request\n");
    char       ks[SH_FAN_MAX_KEYS][24], vs[SH_FAN_MAX_KEYS][8];
    sh_fan_cfg kc = { { 0, 0, 90 }, 45, 35, 22, 7, 0, 22, 7 };
    sh_fan_parse_args("night-35-22-7", &nr);
    CHECK(sh_fan_cfg_keys(&kc, &nr, ks, vs) == 3 && !strcmp(ks[0], "fan_night_cap") &&
                    !strcmp(vs[0], "35") && !strcmp(ks[1], "fan_night_from") &&
                    !strcmp(vs[1], "22") && !strcmp(ks[2], "fan_night_to") && !strcmp(vs[2], "7"),
            "night -> 3 keys");
    sh_fan_parse_args("target-all-90", &nr);
    CHECK(sh_fan_cfg_keys(&kc, &nr, ks, vs) == 3 && !strcmp(vs[2], "90"), "target-all -> 3 keys");
    sh_fan_parse_args("fixed-45", &nr);
    CHECK(sh_fan_cfg_keys(&kc, &nr, ks, vs) == 1 && !strcmp(vs[0], "45"), "fixed -> 1 key");

    printf("== sh-fan: guard (fixed duty yields to the PID when hot)\n");
    int g = 0;
    CHECK(sh_fan_effective_fixed(0, 99, 90, &g) == -1 && g == 0, "auto -> PID");
    CHECK(sh_fan_effective_fixed(40, 90, 90, &g) == 40 && g == 0, "fixed 40, TMax = target -> 40");
    CHECK(sh_fan_effective_fixed(40, 94, 90, &g) == 40 && g == 0, "TMax target+4 -> still fixed");
    CHECK(sh_fan_effective_fixed(40, 95, 90, &g) == -1 && g == 1, "TMax target+5 -> PID");
    CHECK(sh_fan_effective_fixed(40, 92, 90, &g) == -1 && g == 1,
            "cooling, TMax target+2 -> PID (hysteresis)");
    CHECK(sh_fan_effective_fixed(40, 90, 90, &g) == 40 && g == 0,
            "TMax back at target -> fixed again");
    CHECK(sh_fan_effective_fixed(40, -273, 90, &g) == 40 && g == 0,
            "unknown temperature keeps fixed (SDK failsafe takes over after 90 s)");
    CHECK(sh_fan_effective_fixed(40, 120, 90, NULL) == 40, "no guard state -> fixed (no crash)");

    printf("== 0.6.1 night power: parse and decision\n");
    {
        sh_fan_req r;
        CHECK(sh_fan_parse_args("nightmode-1", &r) == 0 && r.kind == SH_FAN_NMODE && r.value == 2,
                "nightmode-1 = Mid");
        CHECK(sh_fan_parse_args("nightmode-0", &r) == 0 && r.value == 1, "nightmode-0 = Low");
        CHECK(sh_fan_parse_args("nightmode-off", &r) == 0 && r.value == SH_FAN_NMODE_OFF,
                "nightmode-off");
        CHECK(sh_fan_parse_args("nightmode-4", &r) != 0 &&
                        sh_fan_parse_args("nightmode-x", &r) != 0,
                "mode 4 / junk refused");
        CHECK(sh_fan_parse_args("nightmode-2", &r) == 0 && r.value == 3 &&
                        sh_fan_parse_args("nightmode-3-1-5", &r) == 0 && r.value == 4 &&
                        r.mode == 1,
                "0.8.11: nightmode-2 = High, nightmode-3-1-5 = Standby 1-5");
        CHECK(sh_fan_parse_args("nightmode-1-23-6", &r) == 0 && r.value == 2 && r.mode == 23 &&
                        r.to == 6,
                "0.6.2: nightmode-1-23-6 = Mid 23-6 (own hours)");
        CHECK(sh_fan_parse_args("nightmode-1-5-5", &r) != 0 &&
                        sh_fan_parse_args("nightmode-1-24-6", &r) != 0 &&
                        sh_fan_parse_args("nightmode-1-23", &r) != 0,
                "empty / bad windows refused");
        {
            sh_fan_cfg o = { { 0, 0, 0 }, 0, 35, 22, 7, 0, 22, 7 };
            sh_fan_parse_args("nightmode-0-23-6", &r);
            int  rc = sh_fan_cfg_apply(&o, &r);
            char d2[160];
            sh_fan_cfg_describe(&o, d2, sizeof d2);
            CHECK(rc == 0 && strstr(d2, "NIGHT[35 22-7] NMODE[0 23-6]"),
                    "own hours beside the fan night: %s", d2);
            sh_fan_parse_args("nightmode-1", &r);
            sh_fan_cfg_apply(&o, &r);
            sh_fan_cfg_describe(&o, d2, sizeof d2);
            CHECK(strstr(d2, "NMODE[1 23-6]") != NULL, "mode only keeps the hours: %s", d2);
            char   kk[SH_FAN_MAX_KEYS][24], vv[SH_FAN_MAX_KEYS][8];
            size_t n = sh_fan_cfg_keys(&o, &r, kk, vv);
            CHECK(n == 3 && !strcmp(kk[1], "night_mode_from") && !strcmp(vv[1], "23") &&
                            !strcmp(vv[2], "6"),
                    "stored keys night_mode, night_mode_from, night_mode_to");
        }
        char b[24];
        sh_fan_parse_args("nightmode-1", &r);
        CHECK(sh_fan_format(&r, b, sizeof b) == 0 && !strcmp(b, "nightmode-1"),
                "format round trip: %s", b);
        sh_fan_parse_args("nightmode-0-23-6", &r);
        CHECK(sh_fan_format(&r, b, sizeof b) == 0 && !strcmp(b, "nightmode-0-23-6"),
                "format round trip: %s", b);
        sh_fan_cfg nm = { { 0, 0, 0 }, 0, 0, 22, 7, 2, 22, 7 };
        char       d[160];
        sh_fan_cfg_describe(&nm, d, sizeof d);
        CHECK(strstr(d, " NIGHT[off] NMODE[1 22-7]") != NULL, "describe: %s", d);
        int seen = 0, to = -1, a;
        /* CHECK evaluates its condition twice: the decisions go through a first */
        a = sh_fan_nmode_step(&nm, 21, 2, -1, &seen, &to);
        CHECK(a == SH_NMODE_NONE, "21 h: nothing");
        a = sh_fan_nmode_step(&nm, 22, 2, -1, &seen, &to);
        CHECK(a == SH_NMODE_TO_NIGHT && to == 1, "22 h: to Mid");
        a = sh_fan_nmode_step(&nm, 23, 2, 2, &seen, &to);
        CHECK(a == SH_NMODE_NONE, "same night again: nothing");
        a = sh_fan_nmode_step(&nm, 6, 1, 2, &seen, &to);
        CHECK(a == SH_NMODE_NONE, "6 h still night");
        a = sh_fan_nmode_step(&nm, 7, 1, 2, &seen, &to);
        CHECK(a == SH_NMODE_RESTORE && to == 2, "7 h: back to 2");
        seen = 0;
        a    = sh_fan_nmode_step(&nm, 3, 2, 2, &seen, &to);
        CHECK(a == SH_NMODE_NONE, "restart at 3 h with a saved day mode: no new switch");
        a = sh_fan_nmode_step(&nm, -1, 2, -1, &seen, &to);
        CHECK(a == SH_NMODE_NONE, "clock not set: nothing");
        /* 0.8.11: any mode, also up and Standby */
        seen = 0;
        a    = sh_fan_nmode_step(&nm, 22, 0, -1, &seen, &to);
        CHECK(a == SH_NMODE_TO_NIGHT && to == 1, "0.8.11: Low by day, Mid at night: up to Mid");
        nm.night_mode = 3;
        seen          = 0;
        a             = sh_fan_nmode_step(&nm, 22, 1, -1, &seen, &to);
        CHECK(a == SH_NMODE_TO_NIGHT && to == 2, "0.8.11: High at night");
        nm.night_mode = 4;
        seen          = 0;
        a             = sh_fan_nmode_step(&nm, 22, 2, -1, &seen, &to);
        CHECK(a == SH_NMODE_TO_STANDBY && to == 2, "0.8.11: Standby, the day mode 2 is kept");
        a = sh_fan_nmode_step(&nm, 7, 2, 2, &seen, &to);
        CHECK(a == SH_NMODE_RESTORE && to == 2, "0.8.11: morning after Standby: restore 2");
        nm.night_mode = 3;
        sh_fan_cfg_describe(&nm, d, sizeof d);
        CHECK(strstr(d, "NMODE[2 22-7]") != NULL, "describe High: %s", d);
    }

    printf("test_sh_fan: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
