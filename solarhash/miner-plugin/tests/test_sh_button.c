// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – test of the round button held for 3 s
 * (ADR-0074) with Canaan's soft-off logic. Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test podržení tlačítka: těžba, pohotovost, porucha napájení a chlazení po přehřátí.
 */
#include "sh_plugin_mm.c"

#include "softonoff.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int g_fail;
#define CHECK(c, ...) \
    do { \
        int ok_ = (c); \
        g_fail += !ok_; \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

softonoff_state_t g_softonoff;
_Atomic int       g_fault_off;
uint32_t          g_bootby_reason, g_bootby_sub;
static int        g_calls, g_op, g_now;
static char       g_log[200];

/* mm_softoff.c for "now": the same check, then the main loop makes the step */
mc_set_result mm_apply_soft(uint16_t op, const mc_ctrl_cmd *c)
{
    int on = op == CTRL_OP_SOFTON;
    g_calls++;
    g_op  = op;
    g_now = c->v.soft.immediate;
    switch (softonoff_api_check(&g_softonoff, g_fault_off, on)) {
    case SOFTONOFF_API_IGNORED:
    case SOFTONOFF_API_FAULT_HELD:
        return MC_SET_ERR_STATE;
    default:
        break;
    }
    if (on)
        g_fault_off = 0;
    softonoff_api_step(&g_softonoff, on);
    return MC_SET_OK;
}
#undef osif_log /* sh_log.h of the included source: the stub is the function */
void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    va_list ap;
    (void)lvl;
    va_start(ap, fmt);
    vsnprintf(g_log, sizeof g_log, fmt, ap);
    va_end(ap);
}
void sh_fan_tick(void)
{
}
void sh_src_boot(uint32_t r)
{
    (void)r;
}
void sh_src_tick(void)
{
}
void sh_tune_tick(void)
{
}
void sh_pover_tick(void)
{
}
void sh_light_tick(void)
{
}
void sh_fan_respawn(void)
{
}
void sh_tune_respawn(void)
{
}
void sh_src_respawn(void)
{
}
void sh_health_boot(void)
{
}
void sh_health_boot_reason(uint32_t r)
{
    (void)r;
}
void sh_wifi_rule(void *ctx, uint64_t now_ms)
{
    (void)ctx, (void)now_ms;
}
void sh_trace_tick(uint32_t r, uint32_t s)
{
    (void)r, (void)s;
}

static int hold(void)
{
    g_calls = 0;
    return sh_button_standby() == 0 && g_calls == 1 && g_now == 1;
}

/* krok 211: the diary */
static char g_ev[32];
int         sh_diary_event(const char *kind, const char *detail)
{
    snprintf(g_ev, sizeof g_ev, "%s %s", kind, detail);
    return 0;
}

int main(void)
{
    CHECK(hold() && g_op == CTRL_OP_SOFTOFF && g_softonoff.api_softoff == 1 &&
                    strstr(g_log, "standby on"),
            "it mines: standby on");
    CHECK(hold() && g_op == CTRL_OP_SOFTON && !g_softonoff.api_softoff &&
                    strstr(g_log, "standby off"),
            "in standby: it mines again");
    g_fault_off = 1;
    CHECK(hold() && g_op == CTRL_OP_SOFTOFF && g_softonoff.api_softoff && g_fault_off,
            "stopped by a power fault: first standby");
    CHECK(hold() && g_op == CTRL_OP_SOFTON && !g_softonoff.api_softoff && !g_fault_off,
            "then the fault is let go and it mines");
    g_softonoff.thermal_until = 1000;
    CHECK(hold() && g_op == CTRL_OP_SOFTOFF && g_softonoff.api_softoff,
            "cooling down after the heat: standby on");
    CHECK(hold() && g_op == CTRL_OP_SOFTON && g_softonoff.api_softoff == 1 &&
                    strstr(g_log, "cannot start now"),
            "no start before it cools down, the Nano is not switched off either");
    g_softonoff.thermal_until = 0;
    CHECK(hold() && !g_softonoff.api_softoff, "cool again: it mines");
    CHECK(!strncmp(g_ev, "button o", 8), "in the diary: %s", g_ev);
    printf("test_sh_button: %d FAIL\n", g_fail);
    return g_fail != 0;
}
