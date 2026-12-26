// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test příkonu v mW (sh-power).
 *
 * Host test of the sh-power setting.
 */
#include "api_plugin_cmds.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

static mc_api_stats g_s;

int main(void)
{
    char          msg[MC_API_SET_MSG_CAP];
    mc_set_result r;

    /* Liborův kus 21. 11.: 27494 mV, 4840 mA, 6332 GH/s (hodnoty z estats) */
    memset(&g_s, 0, sizeof g_s);
    g_s.telem.ps[2]        = 27494;
    g_s.telem.pin_mw       = (int)((uint64_t)27494 * 4840 / 1000);
    g_s.telem.ghs_spd_chip = 6332.0;
    r                      = sh_power_setter(0, "", &g_s, msg, sizeof msg, NULL);
    CHECK(r == MC_SET_INFO, "sh-power answers as information, not as a write");
    CHECK(strstr(msg, "PMW[133070]") != NULL, "PMW keeps the mW: %s", msg);
    CHECK(strstr(msg, "VIN[27494]") != NULL, "VIN is the input voltage: %s", msg);
    CHECK(strstr(msg, "JTH[21.015]") != NULL, "JTH = mW / GH/s = 21.015 J/TH: %s", msg);

    memset(&g_s, 0, sizeof g_s);
    g_s.telem.ghs_spd_chip = 6332.0;
    r                      = sh_power_setter(0, "", &g_s, msg, sizeof msg, NULL);
    CHECK(strstr(msg, "PMW[0] VIN[0]") && strstr(msg, "JTH[0.000]"),
            "no power reading -> zeros, no division: %s", msg);

    memset(&g_s, 0, sizeof g_s);
    g_s.telem.pin_mw = 5000;
    r                = sh_power_setter(0, "", &g_s, msg, sizeof msg, NULL);
    CHECK(strstr(msg, "JTH[0.000]") != NULL, "no hashrate -> J/TH 0, no division: %s", msg);

    r = sh_power_setter(0, "", NULL, msg, sizeof msg, NULL);
    CHECK(r == MC_SET_ERR_ARG, "no stats snapshot is refused");

    char tiny[8];
    memset(&g_s, 0, sizeof g_s);
    g_s.telem.pin_mw = 133070;
    sh_power_setter(0, "", &g_s, tiny, sizeof tiny, NULL);
    CHECK(tiny[sizeof tiny - 1] == '\0', "a short Msg buffer stays terminated");

    CHECK(sh_power_reads("") && sh_power_reads("x"), "sh-power only reads (port 4028 allowed)");

    /* ADR-0045: the 155 W countdown of mm_miner (SH_POVER_FILE, monotonic ms of the restart) */
    {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        long long now = (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
        FILE     *f;
        unlink(SH_POVER_FILE);
        memset(&g_s, 0, sizeof g_s);
        unlink(SH_POVER_LAST_FILE);
        sh_power_setter(0, "", &g_s, msg, sizeof msg, NULL);
        CHECK(strstr(msg, " POVER[0]") != NULL && !strstr(msg, "PLAST"),
                "no file: POVER[0], no PLAST: %s", msg);
        f = fopen(SH_POVER_FILE, "w");
        fprintf(f, "%lld\n", now + 12500);
        fclose(f);
        sh_power_setter(0, "", &g_s, msg, sizeof msg, NULL);
        CHECK(strstr(msg, " POVER[13]") != NULL, "restart in 12.5 s: POVER[13]: %s", msg);
        f = fopen(SH_POVER_FILE, "w");
        fprintf(f, "0\n");
        fclose(f);
        sh_power_setter(0, "", &g_s, msg, sizeof msg, NULL);
        CHECK(strstr(msg, " POVER[0]") != NULL, "back under the limit: POVER[0]: %s", msg);
        g_s.telem.pin_mw       = 160000;
        g_s.telem.ps[2]        = 27000;
        g_s.telem.ghs_spd_chip = 7000.0;
        f                      = fopen(SH_POVER_FILE, "w");
        fprintf(f, "%lld\n", now + 30000);
        fclose(f);
        sh_power_setter(0, "", &g_s, msg, sizeof msg, NULL);
        f = fopen(SH_POVER_LAST_FILE, "w");
        fprintf(f, "1797523200 158\n");
        fclose(f);
        sh_power_setter(0, "", &g_s, msg, sizeof msg, NULL);
        CHECK(strlen(msg) + 1 < MC_API_SET_MSG_CAP &&
                        strstr(msg, " POVER[30] PLAST[1797523200 158]"),
                "the longest reply fits the Msg: %s", msg);
        f = fopen(SH_POVER_LAST_FILE, "w");
        fprintf(f, "garbage\n");
        fclose(f);
        sh_power_setter(0, "", &g_s, msg, sizeof msg, NULL);
        CHECK(!strstr(msg, "PLAST"), "a broken file: no PLAST: %s", msg);
        unlink(SH_POVER_FILE);
        unlink(SH_POVER_LAST_FILE);
    }

    printf("test_sh_power: %d FAIL\n", g_fail);
    return g_fail ? EXIT_FAILURE : EXIT_SUCCESS;
}
