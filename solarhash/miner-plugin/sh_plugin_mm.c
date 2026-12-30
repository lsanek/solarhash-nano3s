// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Háčky v mm_miner, které běží každý takt: ventilátor, pojistky ladění a ochrana 155 W; pravidlo každé 2 s:
 *     záznam startu do zdraví Nana (jednou) a hlídač Wi-Fi. Podržení tlačítka = pohotovost.
 *
 * V/F hooks of the plugin (mm_miner only): fan control and tuning safety.
 * Own file so core_miner, which links mc_ctrl_args too, never pulls the mm_* code.
 */
#include "ctrl_cmds.h"
#include "mm_internal.h"
#include "osif.h"
#include "sh_diary.h"
#include "sh_health.h"
#include "sh_src.h"
#include "sh_trace.h"
#include "sh_log.h" /* krok 231: kept in the black box too */

void sh_diary_tail_start(void) __attribute__((weak)); /* sh_diary.c */

void sh_plugin_tick(void)
{
    if (sh_diary_tail_start)
        sh_diary_tail_start();                    /* krok 232: Canaan's log into the black box */
    sh_trace_tick(g_bootby_reason, g_bootby_sub); /* ADR-0057: starts its writer once */
    sh_fan_tick();
    sh_src_boot(g_bootby_reason);
    sh_src_tick(); /* ADR-0056, before the profiles look at the supply */
    sh_tune_tick();
    sh_pover_tick(); /* ADR-0045 */
    sh_light_tick(); /* ADR-0047: draws from the LED thread (mm_led.c hook) */
}

/* the mm rule every 2 s: the start goes to the health record once (ADR-0021), then the Wi-Fi
 * dongle watchdog (ADR-0014) */
void sh_plugin_rule(void *ctx, uint64_t now_ms)
{
    sh_health_boot_reason(g_bootby_reason); /* 0.8.4: a planned restart is no "unclean" end */
    sh_health_boot();
    sh_wifi_rule(ctx, now_ms);
}

void sh_plugin_respawn(void)
{
    sh_fan_respawn();
    sh_tune_respawn();
    sh_src_respawn();
}

/* ADR-0074: the round button held for 3 s (mm_ui_glue.c, main thread), as the page does it. In this
 * file because the hook is weak and does not pull an own one out of the library */
int sh_button_standby(void)
{
    int         on     = !g_softonoff.api_softoff; /* it mines, or a fault or the heat stopped it */
    mc_ctrl_cmd c      = { .op = on ? CTRL_OP_SOFTOFF : CTRL_OP_SOFTON };
    c.v.soft.immediate = 1;
    if (mm_apply_soft(c.op, &c) != MC_SET_OK) {
        osif_log(OSIF_LOG_OP, "SolarHash button: held 3 s, standby stays, mining cannot start now");
        return 0;
    }
    osif_log(OSIF_LOG_OP, "SolarHash button: held 3 s, standby %s", on ? "on" : "off");
    (void)sh_diary_event("button", on ? "on" : "off"); /* krok 211 */
    return 0;
}
