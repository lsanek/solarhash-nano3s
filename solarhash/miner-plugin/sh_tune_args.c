// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Převod textu našich řídicích příkazů (sh-fan, sh-tune, sh-wifi) na data a zpět.
 *
 * The plugin's control ops on the wire (mc_ctrl_args, both processes):
 * one parse / describe entry for every op of the plugin (sh-fan, sh-tune).
 */
#include "ctrl_cmds.h"
#include "sh_fan.h"
#include "sh_tune.h"
#include "sh_wifi.h"

int sh_plugin_parse(uint16_t op, const char *args, struct mc_ctrl_cmd *out)
{
    if (op == CTRL_OP_SH_FAN)
        return sh_fan_parse(op, args, out);
    if (op == CTRL_OP_SH_TUNE) {
        sh_tune_req r;
        if (!out || sh_tune_parse_args(args, &r) != 0)
            return -1;
        out->v.sh_tune = r;
        return 0;
    }
    if (op == CTRL_OP_SH_WIFI) {
        sh_wifi_req w;
        if (!out || sh_wifi_parse_args(args, &w) != 0)
            return -1;
        out->v.sh_wifi = w;
        return 0;
    }
    return -1;
}

int sh_plugin_describe(const struct mc_ctrl_cmd *c, char *buf, size_t cap)
{
    if (!c)
        return 0;
    if (c->op == CTRL_OP_SH_FAN)
        return sh_fan_describe(c, buf, cap);
    if (c->op == CTRL_OP_SH_TUNE) {
        sh_tune_format(&c->v.sh_tune, buf, cap);
        return 1;
    }
    if (c->op == CTRL_OP_SH_WIFI)
        return sh_wifi_format(&c->v.sh_wifi, buf, cap) == 0;
    return 0;
}
