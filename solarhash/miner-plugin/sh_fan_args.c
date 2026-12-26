// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ventilátor – převod textu příkazu sh-fan na data pro mm_miner a zpět do logu.
 *
 * Změna B – the sh-fan control op on the wire: argument text -> payload
 * (core_miner, before forwarding) and payload -> log text (mm_miner).
 * Linked into mc_ctrl_args, which both processes use.
 */
#include "ctrl_cmds.h"
#include "sh_fan.h"

#include <string.h>

int sh_fan_parse(uint16_t op, const char *args, struct mc_ctrl_cmd *out)
{
    sh_fan_req r;

    if (op != CTRL_OP_SH_FAN || !out || sh_fan_parse_args(args, &r) != 0)
        return -1;
    out->v.sh_fan = r;
    return 0;
}

int sh_fan_describe(const struct mc_ctrl_cmd *c, char *buf, size_t cap)
{
    if (!c || c->op != CTRL_OP_SH_FAN)
        return 0;
    sh_fan_format(&c->v.sh_fan, buf, cap);
    return 1;
}
