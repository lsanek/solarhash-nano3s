// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the status light in mm_miner (sh_light_mm.c, 0.8.14,
 * ADR-0047). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test kreslení světla: stav od core_miner, Tma, vypnuto, starý soubor, 155 W hned, čtení
 *     souboru nejvýš 2× za sekundu.
 */
#include "ctrl_plugin_cmds.h"
#include "sh_light.h"

#include "osif.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}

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

static uint64_t g_osms = 100000;
uint64_t        osif_now_ms(void)
{
    return g_osms;
}

static int g_pover;
int        sh_pover_active(void)
{
    return g_pover;
}

static void put_d(int state, int on, long long t, int dark, int exc)
{
    char  line[96];
    FILE *f = fopen(SH_LIGHT_FILE, "w");
    if (!f)
        return;
    sh_light_line(state, on, dark, exc, t, line, sizeof line);
    fputs(line, f);
    fclose(f);
}
static void put(int state, int on, long long t)
{
    put_d(state, on, t, 0, 0);
}

int main(void)
{
    uint32_t  fr[9];
    uint64_t  ms  = 100000;
    long long now = (long long)time(NULL);

    remove(SH_LIGHT_FILE);
    sh_light_mm_reset();
    printf("== no state file yet\n");
    CHECK(!sh_light_frame(ms, 0, fr, 9), "the user's colour");
    g_pover = 1;
    CHECK(sh_light_frame(ms += 20, 0, fr, 9) && (fr[0] == 0xFF0000 || fr[0] == 0),
            "155 W countdown shows even before core_miner wrote");
    g_pover = 0;

    printf("== state from core_miner\n");
    put(SH_LIGHT_CAUT, 1, now);
    ms += 600;
    CHECK(sh_light_frame(ms, 0, fr, 9) && fr[0] == 0xFF4000 && fr[8] == 0xFF4000, "POZOR: amber");
    CHECK(!sh_light_frame(ms + 20, 1, fr, 9), "dark mode: nothing (Libor: tma je tma)");
    put(SH_LIGHT_WARN, 1, now);
    CHECK(sh_light_frame(ms += 20, 0, fr, 9) && fr[0] == 0xFF4000, "read at most every 500 ms");
    CHECK(sh_light_frame(ms += 500, 0, fr, 9) && fr[0] == 0xFF0000, "then VÝSTRAHA: red");
    g_pover = 1;
    ms      = 1000000; /* 1000000 % 500 = 0: the red half */
    CHECK(sh_light_frame(ms, 0, fr, 9) && fr[0] == 0xFF0000, "155 W over VÝSTRAHA: blinks red");
    CHECK(sh_light_frame(ms + 260, 0, fr, 9) && fr[0] == 0, "... and dark");
    put(SH_LIGHT_BLOCK, 1, now);
    CHECK(sh_light_frame(ms += 1120, 0, fr, 9) && fr[0] == 0xFFFFFF, "a block over 155 W: strobe");
    g_pover = 0;

    printf("== switched off, stale file\n");
    put(SH_LIGHT_CAUT, 0, now);
    CHECK(!sh_light_frame(ms += 600, 0, fr, 9), "off on the page: the user's colour");
    g_pover = 1;
    CHECK(!sh_light_frame(ms += 20, 0, fr, 9), "off: not even 155 W");
    g_pover = 0;
    put(SH_LIGHT_CAUT, 1, now - 60);
    CHECK(!sh_light_frame(ms += 600, 0, fr, 9), "a minute old (core_miner stopped): nothing");
    g_pover = 1;
    CHECK(sh_light_frame(ms = 2000000, 0, fr, 9) && fr[0] == 0xFF0000, "but 155 W still shows");
    g_pover = 0;
    put(SH_LIGHT_NONE, 1, now);
    CHECK(!sh_light_frame(ms += 600, 0, fr, 9), "all fine: the user's colour");

    printf("== krok 75: dark hours\n");
    put_d(SH_LIGHT_NONE, 1, now, 1, 0);
    CHECK(sh_light_frame(ms += 600, 0, fr, 9) && fr[0] == 0 && fr[8] == 0, "dark hours: all off");
    g_pover = 1;
    CHECK(sh_light_frame(ms = 3000000, 0, fr, 9) && fr[0] == 0, "155 W without the exception: off");
    put_d(SH_LIGHT_NONE, 1, now, 1, 1);
    CHECK(sh_light_frame(ms += 1000, 0, fr, 9) && fr[0] == 0xFF0000, "with the exception: red");
    g_pover = 0;
    put_d(SH_LIGHT_CAUT, 1, now, 1, 1);
    CHECK(sh_light_frame(ms += 600, 0, fr, 9) && fr[0] == 0, "POZOR in the dark hours: off");
    CHECK(!sh_light_frame(ms += 20, 1, fr, 9), "Tma mode: Canaan's dark, the hook draws nothing");
    printf("== 0.8.15: firmware upload\n");
    put_d(SH_LIGHT_CAUT, 1, now, 1, 0);
    g_osms = 5000000;
    sh_light_ota(0);
    CHECK(sh_light_frame(ms = 5000000, 0, fr, 9) && fr[0] == 0xFFB000,
            "upload starts: the yellow band, over POZOR and the dark hours");
    CHECK(!sh_light_frame(ms += 20, 1, fr, 9), "Tma mode: dark");
    sh_light_ota(40);
    {
        int lit = 0, dim = 0;
        sh_light_frame(ms = 5000000 + 9 * SH_LIGHT_OTA_STEP_MS, 0, fr, 9);
        for (int k = 0; k < 9; k++) {
            lit += fr[k] == 0xFFB000;
            dim += fr[k] && fr[k] != 0xFFB000;
        }
        CHECK(lit >= 1 && lit <= 3 && !dim, "40 %%: only the band (krok 87: no dim fill), %d lit",
                lit);
    }
    sh_light_ota(-1);
    CHECK(sh_light_frame(ms += 600, 0, fr, 9) && fr[0] == 0, "failed: back to the dark hours");
    sh_light_ota(30);
    g_osms += SH_LIGHT_OTA_STALE_MS + 1;
    CHECK(sh_light_frame(ms = g_osms, 0, fr, 9) && fr[0] == 0, "no progress for a minute: gone");
    sh_light_ota(100);
    g_osms += 10 * SH_LIGHT_OTA_STALE_MS;
    CHECK(sh_light_frame(ms = g_osms, 0, fr, 9) && fr[0] == 0xFFB000 && fr[8] == 0xFFB000,
            "succeeded: all yellow until the reboot");
    remove(SH_LIGHT_FILE);

    printf(g_fail ? "test_sh_light_mm: %d FAIL\n" : "test_sh_light_mm: OK\n", g_fail);
    return g_fail ? 1 : 0;
}
