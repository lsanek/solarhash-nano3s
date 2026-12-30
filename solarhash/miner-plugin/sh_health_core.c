// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – "sh-health" in core_miner (0.7.3,
 * ADR-0021, record in sh_health.h). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Příkaz sh-health: čtení záznamu o zdraví Nana pro stránku, „clear“ vynuluje počty
 *     a pustí hlídač čipů znovu.
 *
 *   ascset 0,sh-health          " HEALTH[start 1/5 unclean 0/1 ...] LAST[..]" (also port 4028)
 *   ascset 0,sh-health,clear    every count back to 0, the chip watchdog starts anew (REST)
 */
#include "api_plugin_cmds.h"
#include "sh_health.h"
#include "sh_quiet.h"

#include "osif.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

int sh_health_reads(const char *args)
{
    return !args || !*args;
}

mc_set_result sh_health_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    if (!args || !*args) {
        sh_health h;
        if (sh_health_load(&h) != 0) {
            snprintf(msg, msgcap, "sh-health: the health record cannot be read");
            return MC_SET_ERR_HW;
        }
        if (sh_health_describe(&h, time(NULL), msg,
                    msgcap < SH_HEALTH_REPLY_CAP ? msgcap : SH_HEALTH_REPLY_CAP) != 0)
            msg[0] = '\0';
        sh_read_quiet(); /* a read, not an operator event */
        return MC_SET_INFO;
    }
    if (strcmp(args, "clear")) {
        snprintf(msg, msgcap, "sh-health: use clear (no argument: read)");
        return MC_SET_ERR_ARG;
    }
    if (sh_health_clear() != 0) {
        snprintf(msg, msgcap, "sh-health: the health record cannot be written");
        return MC_SET_ERR_HW;
    }
    sh_chip_core_reset(); /* a watchdog that gave up may try again */
    osif_log(OSIF_LOG_OP, "SolarHash health: counts cleared from the page");
    snprintf(msg, msgcap, "sh-health: cleared");
    return MC_SET_OK;
}
