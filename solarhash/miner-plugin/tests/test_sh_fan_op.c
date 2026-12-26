// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – the sh-fan control op inside the SDK op table.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test příkazu sh-fan v tabulce příkazů SDK.
 *
 * Built with the core_miner compiler flags (CTRL_PLUGIN on, plugin headers),
 * linked with the SDK op table (mc_common) and the plugin parser.
 */
#include "ctrl_cmds.h"
#include "ctrl_args.h"
#include "sh_fan.h"

#include <stdio.h>
#include <string.h>

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        printf((cond) ? "  ok: " : "  FAIL: "); \
        if (!(cond)) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

int main(void)
{
    mc_ctrl_cmd c;
    char        buf[64];

    printf("== sh-fan control op in the SDK table\n");
    CHECK(sizeof(mc_ctrl_cmd) == 48, "wire struct stays 48 bytes with the sh-fan payload");
    CHECK(CTRL_OP_SH_FAN > CTRL_OP_REBOOT && CTRL_OP_SH_FAN < CTRL_OP_COUNT,
            "CTRL_OP_SH_FAN = %d after the SDK ops", (int)CTRL_OP_SH_FAN);
    CHECK(ctrl_cmd_name(CTRL_OP_SH_FAN) && !strcmp(ctrl_cmd_name(CTRL_OP_SH_FAN), "sh-fan"),
            "op name sh-fan");
    CHECK(ctrl_cmd_on_board(CTRL_OP_SH_FAN), "op offered on the Nano 3S board");

    memset(&c, 0, sizeof c);
    c.op = CTRL_OP_SH_FAN;
    CHECK(ctrl_parse_cmd(CTRL_OP_SH_FAN, "target-2-88", &c) == 0 &&
                    c.v.sh_fan.kind == SH_FAN_TARGET && c.v.sh_fan.mode == 2 &&
                    c.v.sh_fan.value == 88,
            "SDK parser hands target-2-88 to the plugin");
    CHECK(ctrl_parse_cmd(CTRL_OP_SH_FAN, "fixed-10", &c) != 0, "SDK parser refuses fixed-10");
    memset(&c, 0, sizeof c);
    c.op = CTRL_OP_SH_FAN;
    CHECK(ctrl_parse_cmd(CTRL_OP_SH_FAN, "test-90", &c) == 0 && c.v.sh_fan.kind == SH_FAN_TEST &&
                    c.v.sh_fan.value == 90,
            "0.7.1: SDK parser hands test-90 to the plugin");
    memset(&c, 0, sizeof c);
    c.op = CTRL_OP_SH_FAN;
    ctrl_parse_cmd(CTRL_OP_SH_FAN, "fixed-auto", &c);
    CHECK(sh_fan_describe(&c, buf, sizeof buf) == 1 && !strcmp(buf, "fixed-auto"),
            "log text of the op: %s", buf);

    printf("== sh-tune control op in the SDK table\n");
    CHECK(CTRL_OP_SH_TUNE > CTRL_OP_SH_FAN && CTRL_OP_SH_TUNE < CTRL_OP_COUNT,
            "CTRL_OP_SH_TUNE = %d after sh-fan", (int)CTRL_OP_SH_TUNE);
    CHECK(ctrl_cmd_name(CTRL_OP_SH_TUNE) && !strcmp(ctrl_cmd_name(CTRL_OP_SH_TUNE), "sh-tune"),
            "op name sh-tune");
    CHECK(ctrl_cmd_on_board(CTRL_OP_SH_TUNE), "op offered on the Nano 3S board");
    memset(&c, 0, sizeof c);
    c.op = CTRL_OP_SH_TUNE;
    CHECK(ctrl_parse_cmd(CTRL_OP_SH_TUNE, "chip-5--20", &c) == 0 &&
                    c.v.sh_tune.kind == SH_TUNE_CHIP && c.v.sh_tune.a == 5 && c.v.sh_tune.b == -20,
            "SDK parser hands chip-5--20 to the plugin");
    CHECK(ctrl_parse_cmd(CTRL_OP_SH_TUNE, "volt-3100", &c) != 0,
            "SDK parser refuses volt-3100 (below the board floor 3200)");
    memset(&c, 0, sizeof c);
    c.op = CTRL_OP_SH_TUNE;
    ctrl_parse_cmd(CTRL_OP_SH_TUNE, "chip-5--20", &c);
    CHECK(sh_plugin_describe(&c, buf, sizeof buf) == 1 && !strcmp(buf, "chip-5--20"),
            "log text of the op: %s", buf);
    memset(&c, 0, sizeof c);
    c.op = CTRL_OP_SH_TUNE;
    CHECK(ctrl_parse_cmd(CTRL_OP_SH_TUNE, "mark-77", &c) == 0 && c.v.sh_tune.kind == SH_TUNE_MARK &&
                    c.v.sh_tune.a == 77,
            "0.7.1: SDK parser hands mark-77 to the plugin");
    memset(&c, 0, sizeof c);
    c.op = CTRL_OP_SH_FAN;
    CHECK(ctrl_parse_cmd(CTRL_OP_SH_FAN, "chip-5--20", &c) != 0,
            "an sh-tune argument is not taken by sh-fan");

    printf("test_sh_fan_op: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
