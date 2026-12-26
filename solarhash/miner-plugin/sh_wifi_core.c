// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – "ascset|0,sh-wifi,usb-reset" in core_miner
 * (0.6.5, ADR-0014): checks the argument and forwards the op to mm_miner (sh_wifi_mm.c).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Hlídač Wi-Fi v core_miner: příkaz sh-wifi usb-reset (kontrola a předání do mm_miner).
 */
#include "api_plugin_cmds.h"
#include "core_ascset_internal.h"
#include "sh_wifi.h"

#include <stdio.h>

int sh_wifi_reads(const char *args)
{
    (void)args;
    return 0; /* write only */
}

mc_set_result sh_wifi_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    sh_wifi_req r;

    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    if (sh_wifi_parse_args(args, &r) != 0) {
        snprintf(msg, msgcap, "sh-wifi: use usb-reset");
        return MC_SET_ERR_ARG;
    }
    return core_ascset_forward(CTRL_OP_SH_WIFI, args, msg, msgcap, "sh-wifi");
}
