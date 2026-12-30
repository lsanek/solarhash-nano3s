// SPDX-License-Identifier: Elastic-2.0
/*
 * Tests of the power limit with and without the paid mode (krok 212, ADR-0080).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test meze příkonu: zdarma 155 W jako od výrobce a bez restartu, placená verze 175 W.
 */
#include <string.h>
#include <time.h>

static long long g_ms = 1000;
static int       fake_clock(clockid_t c, struct timespec *t)
{
    (void)c;
    t->tv_sec  = g_ms / 1000;
    t->tv_nsec = g_ms % 1000 * 1000000;
    return 0;
}
#define clock_gettime fake_clock
#include "sh_pover_mm.c"

#include <stdarg.h>

static int g_fail, g_paid, g_only, g_w, g_boots;
#define CHECK(c, ...) \
    do { \
        printf((c) ? "  ok: " : "  FAIL: "); \
        g_fail += !(c); \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

int sh_tune_paid(void)
{
    return g_paid;
}
int sh_tune_only_temp(void)
{
    return g_only;
}
void mm_telem_get(mm_telem_t *t)
{
    memset(t, 0, sizeof *t);
    t->pout_w = g_w;
}
int mm_system_reboot(uint8_t reason, uint32_t sub)
{
    (void)reason;
    (void)sub;
    g_boots++;
    return 0;
}
int sh_health_event(int kind, const char *detail)
{
    (void)kind;
    (void)detail;
    return 0;
}
#undef osif_log /* sh_log.h of the included source: the stub is the function */
void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}

static void seconds(int n)
{
    for (int i = 0; i < n; i++) {
        g_ms += 1000;
        sh_pover_tick();
    }
}

int main(void)
{
    g_w = 160;
    CHECK(sh_pout_limit() == 155, "not paid: 155 W as from Canaan");
    seconds(60);
    CHECK(!g_boots && !sh_pover_active(), "not paid: no countdown and no restart of ours");
    g_paid = 1;
    CHECK(sh_pout_limit() == 175, "paid: 175 W");
    seconds(10);
    CHECK(sh_pover_active() && !g_boots, "paid, 160 W: the countdown runs");
    seconds(30);
    CHECK(g_boots == 1, "and restarts the Nano once");
    g_only = 1;
    seconds(60);
    CHECK(g_boots == 1, "a profile with only 105 °C: no restart");
    g_paid = 0;
    CHECK(sh_pout_limit() == 175, "the paid mode just ended: time for the rail to go down");
    seconds(181);
    CHECK(sh_pout_limit() == 155, "3 minutes later the factory limit");
    printf("test_sh_pout: %d FAIL\n", g_fail);
    return g_fail != 0;
}
