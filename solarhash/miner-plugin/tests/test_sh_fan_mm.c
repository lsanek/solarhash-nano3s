// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – integration test of the mm_miner side of sh-fan.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test ventilátoru v mm_miner proti skutečnému úložišti nastavení SDK.
 *
 * Runs the real sh_fan_mm.c against the REAL SDK settings store (app/mm_cfgstore.c,
 * common/ini) writing a real systemcfg.ini in a temp directory, and reads the
 * file back the way core_miner does (ini_load). Only the fan driver, telemetry,
 * work mode and calibration are stubs. Written after 0.3.0 showed old values
 * in the web: the store only changed its RAM copy.
 */
#include "ctrl_cmds.h"
#include "ctrl_args.h"
#include "sh_fan.h"
#include "ini.h"
#include "mm_cfgstore.h"
#include "mm_telem.h"
#include "cali.h"
#include "board_desc.h"
#include "osif.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* ---- stubs of the mm_miner parts the plugin calls ---------------------------- */
board_desc_t    g_board;
static int      st_target = -1, st_fixed = -99, st_mode = 2, st_tmax = 90, st_fixed_calls;
static int      st_duty_x10 = 300;     /* duty the fan runs at, 0.1 % */
static uint64_t st_now      = 1000000; /* osif_now_ms */
int             fan_dev_last_duty_x10(void)
{
    return st_duty_x10;
}
uint64_t osif_now_ms(void)
{
    return st_now;
}
static int st_hour = 12; /* local hour the plugin sees */
int        sh_fan_local_hour(void)
{
    return st_hour;
}
void mm_fan_target_set_manual(uint16_t t)
{
    st_target = t;
}
void mm_fan_pid_fixed(int d)
{
    st_fixed = d;
    st_fixed_calls++;
    if (d >= 0)
        st_duty_x10 = d * 10;
}
static void ticks(int n) /* n controller periods */
{
    for (int i = 0; i < n; i++) {
        st_now += SH_FAN_CTL_MS;
        sh_fan_tick();
    }
}
uint8_t mm_workmode_running(void)
{
    return (uint8_t)st_mode;
}
static int    st_wm_calls, st_wm_refuse;
static int    st_soft_off, st_soft_calls, st_soft_refuse; /* 0.8.11 standby */
mc_set_result mm_apply_soft(uint16_t op, const mc_ctrl_cmd *c)
{
    st_soft_calls++;
    if (st_soft_refuse || !c->v.soft.immediate)
        return MC_SET_ERR_STATE;
    st_soft_off = op == CTRL_OP_SOFTOFF;
    return MC_SET_OK;
}
mc_set_result mm_apply_workmode(uint16_t op, const mc_ctrl_cmd *c)
{
    (void)op;
    st_wm_calls++;
    if (st_wm_refuse)
        return MC_SET_ERR_ARG; /* e.g. aging running */
    st_mode = c->v.workmode.mode;
    return MC_SET_OK;
}
void mm_telem_get(mm_telem_t *t)
{
    memset(t, 0, sizeof *t);
    t->tmax = st_tmax;
}
int cali_resolve(const char *p, uint16_t n, uint8_t mode, int8_t l, cali_param *out, uint8_t *aged)
{
    (void)p;
    (void)n;
    (void)l;
    memset(out, 0, sizeof *out);
    out->temp = (uint16_t)(80 + 5 * mode); /* 80 / 85 / 90 as the Nano 3S calibration */
    if (aged)
        *aged = 1;
    return 0;
}
static char g_dropped[300];
void        osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    va_list a;
    (void)lvl;
    va_start(a, fmt);
    { /* krok 231: kept for the test (sh_log.h sends the whole text as one "%s") */
        char    text[400];
        va_list b;
        va_copy(b, a);
        vsnprintf(text, sizeof text, fmt, b);
        va_end(b);
        if (strstr(text, "APPLY setting"))
            snprintf(g_dropped, sizeof g_dropped, "%.299s", text);
    }
    printf("     log: ");
    vprintf(fmt, a);
    printf("\n");
    va_end(a);
}

/* ---- test ------------------------------------------------------------------- */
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

static char g_path[256];

/* what core_miner sees: the file on disk */
static const char *file_val(const char *key)
{
    static char buf[32];
    ini_t      *ini = ini_load(g_path);
    const char *v   = ini ? ini_get(ini, SH_FAN_SECT, key) : NULL;
    snprintf(buf, sizeof buf, "%s", v ? v : "(none)");
    if (ini)
        ini_free(ini);
    return buf;
}

static void whole_file(char *buf, size_t cap)
{
    FILE  *f = fopen(g_path, "r");
    size_t n = f ? fread(buf, 1, cap - 1, f) : 0;
    if (f)
        fclose(f);
    buf[n] = '\0';
}

static mc_set_result send(const char *args)
{
    mc_ctrl_cmd c;
    if (ctrl_parse_cmd(CTRL_OP_SH_FAN, args, &c) != 0)
        return MC_SET_ERR_ARG;
    return sh_fan_route(CTRL_OP_SH_FAN, &c);
}

int main(void)
{
    char dir[] = "/tmp/sh_fan_mm_XXXXXX";
    if (!mkdtemp(dir))
        return 2;
    snprintf(g_path, sizeof g_path, "%s/systemcfg.ini", dir);
    FILE *f = fopen(g_path, "w");
    fputs("[work]\nworkmode = 2\n", f);
    fclose(f);
    if (mm_cfgstore_open(g_path) != 0) {
        printf("cannot open store\n");
        return 2;
    }

    printf("== sh-fan in mm_miner with the real SDK settings store\n");
    sh_fan_tick();
    CHECK(st_target == 90 && st_fixed == -1,
            "nothing set: factory control, calibration target 90 on the average (%d, %d)",
            st_target, st_fixed);

    CHECK(send("target-2-85") == MC_SET_OK, "target-2-85 accepted");
    CHECK(!strcmp(file_val("fan_target_2"), "85"),
            "IN THE FILE at once (core_miner reads it): fan_target_2 = %s",
            file_val("fan_target_2"));
    CHECK(st_fixed == 30, "own control starts bumpless at the duty the fan runs at (%d %%)",
            st_fixed);
    st_tmax = 95;
    ticks(10);
    CHECK(st_fixed > 30, "hottest chip 95 > target 85: fan goes up within 20 s (%d %%)", st_fixed);
    int up  = st_fixed;
    st_tmax = 85;
    ticks(5);
    CHECK(st_fixed >= up - 15 && st_fixed <= up, "at target: fan settles, slow descent (%d %%)",
            st_fixed);
    CHECK(!strcmp(file_val("fan_target_0"), "(none)"), "other modes untouched in the file");

    printf("== fixed duty = floor, raised only when hot\n");
    st_tmax = 80;
    CHECK(send("fixed-60") == MC_SET_OK && !strcmp(file_val("fan_fixed"), "60") && st_fixed == 60,
            "fixed-60: in the file (%s) and on the fan AT ONCE (%d %%)", file_val("fan_fixed"),
            st_fixed);
    ticks(30);
    CHECK(st_fixed == 60, "cool chips (80 < target 85): stays exactly 60 %% (%d)", st_fixed);
    st_tmax = 92;
    ticks(10);
    CHECK(st_fixed > 60, "hottest 92 > target 85: raised above 60 (%d %%)", st_fixed);
    st_tmax = 75;
    ticks(60);
    CHECK(st_fixed == 60, "cool again: back down to the fixed 60, never below (%d %%)", st_fixed);
    CHECK(send("fixed-25") == MC_SET_OK && st_fixed == 25, "fixed-25: 25 %% at once (%d)",
            st_fixed);
    ticks(80);
    CHECK(st_fixed == 25, "cool chips: stays 25 (%d %%)", st_fixed);
    CHECK(send("fixed-100") == MC_SET_OK && st_fixed == 100, "fixed-100: 100 %% at once (%d)",
            st_fixed);

    printf("== back to factory\n");
    CHECK(send("fixed-auto") == MC_SET_OK && !strcmp(file_val("fan_fixed"), "0") && st_fixed == 100,
            "fixed-auto with target 85 kept: still own control (%d %%)", st_fixed);
    CHECK(send("target-all-0") == MC_SET_OK && st_fixed == -1 && st_target == 90,
            "target-all-0: SDK PID again, calibration 90 (%d, %d)", st_fixed, st_target);
    {
        ini_t *ini = ini_load(g_path);
        CHECK(ini && ini_get(ini, "work", "workmode") &&
                        !strcmp(ini_get(ini, "work", "workmode"), "2"),
                "existing SDK section [work] still in the file");
        if (ini)
            ini_free(ini);
    }

    printf("== work mode switch and restart\n");
    CHECK(send("target-1-88") == MC_SET_OK, "target-1-88");
    st_mode = 1;
    sh_fan_tick();
    CHECK(st_fixed >= 25, "mode 1 has a target: own control (%d %%)", st_fixed);
    st_mode = 2;
    sh_fan_tick();
    CHECK(st_fixed == -1 && st_target == 90, "mode 2 has none: factory control (%d, %d)", st_fixed,
            st_target);
    sh_fan_respawn();
    sh_fan_tick();
    CHECK(st_fixed == -1 && st_target == 90, "after asic_miner restart: same (%d, %d)", st_fixed,
            st_target);

    printf("== 0.6.4: quiet night fan removed (Libor 28. 11.), night = the power mode\n");
    {
        /* a 0.4.1-0.6.2 store with a night cap: the cap is ignored from now on */
        const char *k[3] = { "fan_night_cap", "fan_night_from", "fan_night_to" },
                   *v[3] = { "35", "22", "7" };
        mm_cfgstore_commit(SH_FAN_SECT, k, v, 3);
        sh_fan_respawn();
        sh_fan_reload_for_test();
    }
    st_duty_x10 = 600;
    st_tmax     = 96;
    st_hour     = 23;
    ticks(3);
    CHECK(st_fixed == -1 && st_target == 90,
            "stored cap 35 %% at 23 h: no cap, factory control (%d, %d)", st_fixed, st_target);
    CHECK(send("night-35-22-7") == MC_SET_ERR_ARG, "night-35-22-7 refused");
    CHECK(send("night-off") == MC_SET_OK && !strcmp(file_val("fan_night_cap"), "0"),
            "night-off still accepted (old scripts), stores 0");
    st_hour = 12;
    st_tmax = 90;

    printf("== 0.6.1 night power (Low/Mid at night, day mode back in the morning)\n");
    send("night-off");
    st_hour = 12;
    st_mode = 2;
    CHECK(send("nightmode-1") == MC_SET_OK && !strcmp(file_val("night_mode"), "1"),
            "nightmode-1 stored");
    CHECK(send("nightmode-4") == MC_SET_ERR_ARG, "0.8.11: mode 4 does not exist: refused");
    st_wm_calls = 0;
    ticks(2);
    CHECK(st_mode == 2 && st_wm_calls == 0, "noon: nothing switched");
    st_hour = 22;
    ticks(1);
    CHECK(st_mode == 1 && !strcmp(file_val("night_day_mode"), "2"),
            "22 h: Mid, day mode 2 kept in the store (%d, %s)", st_mode,
            file_val("night_day_mode"));
    st_mode = 2; /* the user wants High at 23 h */
    st_hour = 23;
    ticks(3);
    CHECK(st_mode == 2 && st_wm_calls == 1, "a manual change at night stays (%d calls)",
            st_wm_calls);
    st_mode = 1;
    st_hour = 7;
    ticks(1);
    CHECK(st_mode == 2 && !strcmp(file_val("night_day_mode"), "-1"),
            "7 h: day mode 2 back, nothing left to restore");
    ticks(3);
    CHECK(st_wm_calls == 2, "day: no more switching (%d)", st_wm_calls);
    st_hour      = 22;
    st_wm_refuse = 1;
    ticks(1);
    CHECK(st_mode == 2 && st_wm_calls == 3, "refused (aging): stays in mode 2");
    ticks(5);
    CHECK(st_wm_calls == 3, "...not retried at once (%d)", st_wm_calls);
    st_wm_refuse = 0;
    st_now += SH_FAN_NMODE_RETRY_MS;
    ticks(1);
    CHECK(st_mode == 1 && st_wm_calls == 4, "retried after 5 min: Mid (%d)", st_mode);
    CHECK(send("nightmode-off") == MC_SET_OK, "night power off at night");
    ticks(1);
    CHECK(st_mode == 2 && !strcmp(file_val("night_day_mode"), "-1"), "...day mode back at once");
    send("nightmode-0");
    st_mode     = 0;
    st_wm_calls = 0;
    ticks(2);
    CHECK(st_wm_calls == 0, "already Low at night: nothing to do");
    st_hour = -1;
    st_mode = 2;
    ticks(2);
    CHECK(st_wm_calls == 0 && st_mode == 2, "clock not set: never switches");
    printf("== 0.6.2 own night power hours\n");
    CHECK(send("nightmode-1-1-5") == MC_SET_OK && !strcmp(file_val("night_mode_from"), "1") &&
                    !strcmp(file_val("night_mode_to"), "5"),
            "nightmode-1-1-5 stored with its hours");
    st_mode     = 2;
    st_wm_calls = 0;
    st_hour     = 23;
    ticks(2);
    CHECK(st_mode == 2 && st_wm_calls == 0, "23 h: not night power (1-5)");
    st_hour = 1;
    ticks(1);
    CHECK(st_mode == 1, "1 h: Mid");
    st_hour = 5;
    ticks(1);
    CHECK(st_mode == 2, "5 h: back to 2");
    send("nightmode-off");
    CHECK(!strcmp(file_val("night_mode_from"), "1"), "off keeps the hours for next time");

    printf("== 0.8.11 time mode also High and Standby (Libor 12. 12.)\n");
    {
        CHECK(send("nightmode-2-1-5") == MC_SET_OK && !strcmp(file_val("night_mode"), "2"),
                "nightmode-2 (High) stored");
        st_mode     = 0; /* Low by day */
        st_wm_calls = 0;
        st_hour     = 1;
        ticks(1);
        CHECK(st_mode == 2 && !strcmp(file_val("night_day_mode"), "0"),
                "1 h: up to High (0.6.1 only went down), Low kept (%d)", st_mode);
        st_hour = 5;
        ticks(1);
        CHECK(st_mode == 0 && !strcmp(file_val("night_day_mode"), "-1"), "5 h: Low back");
        CHECK(send("nightmode-3-1-5") == MC_SET_OK && !strcmp(file_val("night_mode"), "3"),
                "nightmode-3 (Standby) stored");
        st_mode       = 2;
        st_wm_calls   = 0;
        st_soft_calls = 0;
        st_hour       = 1;
        ticks(1);
        CHECK(st_soft_off && st_mode == 2 && st_wm_calls == 0 &&
                        !strcmp(file_val("night_day_mode"), "2") &&
                        !strcmp(file_val("night_standby"), "1"),
                "1 h: standby (soft-off), work mode 2 untouched, kept");
        ticks(3);
        CHECK(st_soft_calls == 1, "...once, not again every tick (%d)", st_soft_calls);
        st_hour = 5;
        ticks(1);
        CHECK(!st_soft_off && st_mode == 2 && st_wm_calls == 0 &&
                        !strcmp(file_val("night_standby"), "0") &&
                        !strcmp(file_val("night_day_mode"), "-1"),
                "5 h: soft-on, mining in mode 2 again, nothing left");
        st_mode = 1; /* Mid by day */
        st_hour = 1;
        ticks(1);
        st_hour = 5;
        ticks(1);
        CHECK(!st_soft_off && st_mode == 1, "Mid by day: soft-on, Mid stays (%d)", st_mode);
        /* the morning soft-on refused (cooling): retried after 5 min, then the work mode */
        st_hour = 1;
        ticks(1);
        st_soft_refuse = 1;
        st_hour        = 5;
        st_soft_calls  = 0;
        ticks(2);
        CHECK(st_soft_off && st_soft_calls == 1 && !strcmp(file_val("night_standby"), "1"),
                "morning soft-on refused: still standby, flag kept, not retried at once");
        st_soft_refuse = 0;
        st_now += SH_FAN_NMODE_RETRY_MS;
        ticks(1);
        CHECK(!st_soft_off && !strcmp(file_val("night_standby"), "0"),
                "...retried after 5 min: on");
        send("nightmode-off");
    }

    printf("== 0.7.1 temporary target of the Boost autotest (RAM only, ADR-0016)\n");
    {
        char before[2048], after[2048];
        st_hour = 12;
        st_mode = 2;
        st_tmax = 92;
        ticks(1);
        CHECK(st_fixed == -1 && st_target == 90, "before: factory control in mode 2 (%d, %d)",
                st_fixed, st_target);
        whole_file(before, sizeof before);
        CHECK(send("test-90") == MC_SET_OK && st_fixed >= 25,
                "test-90: own control on the hottest chip at once (%d %%)", st_fixed);
        ticks(20);
        CHECK(st_fixed > 30, "hottest 92 > 90: fan up (%d %%)", st_fixed);
        whole_file(after, sizeof after);
        CHECK(!strcmp(before, after),
                "systemcfg.ini not touched (a restart gives the stored settings back)");
        st_now += SH_FAN_TEST_MS - 60000;
        CHECK(send("test-90") == MC_SET_OK, "refreshed after 14 min");
        st_now += SH_FAN_TEST_MS - 60000;
        ticks(1);
        CHECK(st_fixed >= 25, "still own control 14 min after the refresh (%d %%)", st_fixed);
        st_now += 61000;
        ticks(1);
        CHECK(st_fixed == -1 && st_target == 90,
                "15 min without a refresh: factory control again (%d, %d)", st_fixed, st_target);
        send("test-90");
        CHECK(send("test-off") == MC_SET_OK && st_fixed == -1 && st_target == 90,
                "test-off: factory control at once");
        CHECK(send("test-69") == MC_SET_ERR_ARG && send("test-0") == MC_SET_ERR_ARG,
                "test-69, test-0 refused");

        CHECK(send("target-2-85") == MC_SET_OK, "Libor's stored target 85");
        whole_file(before, sizeof before);
        send("test-95");
        st_tmax = 92;
        ticks(60);
        int low = st_fixed;
        CHECK(low <= 40, "test-95 over his 85: 92 degC is below the test target, fan down (%d %%)",
                low);
        send("test-off");
        ticks(15);
        CHECK(st_fixed > low, "test-off: his 85 again, 92 degC is above it, fan up (%d %%)",
                st_fixed);
        whole_file(after, sizeof after);
        CHECK(!strcmp(before, after) && !strcmp(file_val("fan_target_2"), "85"),
                "his 85 stays stored, file untouched");
        send("target-all-0");
    }

    printf("== 0.7.10 temporary fixed duty of Použít (RAM only, ADR-0027)\n");
    {
        char before[2048], after[2048];
        st_mode = 2;
        st_tmax = 92;
        ticks(2);
        whole_file(before, sizeof before);
        CHECK(send("testfix-50") == MC_SET_OK && st_fixed == 50,
                "testfix-50: 50 %% at once (%d %%)", st_fixed);
        send("test-85");
        st_tmax = 80;
        ticks(30);
        CHECK(st_fixed >= 50, "chips cool (80 under 85): stays at least 50 %% (%d %%)", st_fixed);
        st_tmax = 92;
        ticks(30);
        CHECK(st_fixed > 50, "hottest 92 over the target 85: more than 50 %% (%d %%)", st_fixed);
        whole_file(after, sizeof after);
        CHECK(!strcmp(before, after), "systemcfg.ini not touched");
        st_mode = 1;
        ticks(2);
        CHECK(st_fixed != 50 || st_target != 0, "Mid: the temporary duty is only for High");
        st_mode = 2;
        CHECK(send("testfix-off") == MC_SET_OK, "testfix-off");
        send("test-off");
        ticks(2);
        CHECK(st_fixed == -1 && st_target == 90, "both off: factory control (%d, %d)", st_fixed,
                st_target);
        send("testfix-60");
        st_now += SH_FAN_TEST_MS + 1000;
        ticks(2);
        CHECK(st_fixed == -1, "15 min without a refresh: ends by itself (%d)", st_fixed);
        CHECK(send("testfix-24") == MC_SET_ERR_ARG && send("testfix-101") == MC_SET_ERR_ARG,
                "testfix-24, testfix-101 refused");
    }

    printf("== ADR-0046: a running profile's fan (RAM, its work mode only)\n");
    {
        char before[4096], after[4096];
        int  f = -1, t = -1;
        st_mode = 0;
        ticks(2);
        whole_file(before, sizeof before);
        sh_fan_profile_get(0, &f, &t);
        CHECK(f == 0 && t == 0, "Low as stored: auto, calibration target (%d, %d)", f, t);
        sh_fan_profile_set(1, 0, 40, 0);
        ticks(2);
        CHECK(st_fixed >= 40, "Low's profile: fixed 40 %% (%d %%)", st_fixed);
        sh_fan_profile_get(0, &f, &t);
        CHECK(f == 40 && t == 0, "get gives what runs (40 %%, for a profile stored again)");
        whole_file(after, sizeof after);
        CHECK(!strcmp(before, after), "systemcfg.ini not touched");
        st_mode = 1;
        ticks(2);
        CHECK(st_fixed == -1, "Mid: not Low's fan (%d)", st_fixed);
        st_mode = 0;
        ticks(2);
        sh_fan_profile_set(0, 0, 0, 0);
        ticks(2);
        CHECK(st_fixed == -1, "profile ends: the stored settings again (factory PID)");
        sh_fan_profile_set(1, 0, 0, 80);
        ticks(2);
        CHECK(st_fixed >= 0, "auto with a target of its own (80 degC): own control (%d %%)",
                st_fixed);
        CHECK(send("fixed-55") == MC_SET_OK && st_fixed == 55,
                "the user sets 55 %% on the Teploty page: it wins at once");
        sh_fan_profile_get(0, &f, &t);
        CHECK(f == 55, "...and the profile's fan ended (%d)", f);
        send("fixed-auto");
        st_mode = 2;
        ticks(2);
    }

    printf("== krok 78: sh-fan use – the running mode's fan now (RAM), a profile keeps it\n");
    {
        char before[4096], after[4096];
        int  f = -1, t = -1;
        whole_file(before, sizeof before);
        st_mode = 2;
        CHECK(send("use-65-def") == MC_SET_OK && st_fixed == 65,
                "use-65-def in High: 65 %% at once");
        sh_fan_profile_get(2, &f, &t);
        CHECK(f == 65 && t == 0, "a profile stored now takes it (65 %%, default target)");
        sh_fan_profile_get(0, &f, &t);
        CHECK(f != 65, "not Low's");
        whole_file(after, sizeof after);
        CHECK(!strcmp(before, after), "systemcfg.ini not touched (not stored)");
        FILE *uf     = fopen(SH_FAN_USE_FILE, "r");
        char  ul[64] = "";
        if (uf) {
            if (!fgets(ul, sizeof ul, uf))
                ul[0] = '\0';
            fclose(uf);
        }
        CHECK(!strcmp(ul, "on=1 mode=2 fixed=65 target=0\n"), "for core_miner's read: %s", ul);
        CHECK(send("use-auto-92") == MC_SET_OK, "use-auto-92");
        ticks(2);
        sh_fan_profile_get(2, &f, &t);
        CHECK(f == 0 && t == 92 && st_fixed >= 0, "auto with 92 degC (%d %%)", st_fixed);
        CHECK(send("use-24-def") == MC_SET_ERR_ARG && send("use-auto-69") == MC_SET_ERR_ARG,
                "out of range refused");
        sh_fan_profile_set(0, 0, 0, 0);
        ticks(2);
        CHECK(strstr(g_dropped, "your APPLY setting (automatic, target 92 degC) is dropped") !=
                        NULL,
                "krok 231: the dropped APPLY is said: %s", g_dropped);
    }

    unlink(g_path);
    rmdir(dir);
    printf("test_sh_fan_mm: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
