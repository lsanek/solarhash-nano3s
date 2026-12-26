// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – unit test of sh-net parsing.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test čtení kvality Wi-Fi (sh-net).
 */
#include "api_plugin_cmds.h"

#include <stdio.h>
#include <string.h>

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        int ok_ = (cond); \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        if (!ok_) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

int main(void)
{
    const char *w =
            "Inter-| sta-|   Quality        |   Discarded packets               | Missed | WE\n"
            " face | tus | link level noise |  nwid  crypt   frag  retry   misc | beacon | 22\n"
            " wlan0: 0000   54.  -56.  -256        0      0      0     12    345        7        "
            "0\n";
    sh_net_link l;
    printf("== sh-net\n");
    CHECK(sh_net_parse_wireless(w, "wlan0", &l) == 0 && l.qual == 54 && l.level == -56 &&
                    l.noise == -256 && l.retry == 12 && l.misc == 345 && l.beacon == 7,
            "/proc/net/wireless: qual %d level %d noise %d retry %lu misc %lu beacon %lu", l.qual,
            l.level, l.noise, l.retry, l.misc, l.beacon);
    CHECK(sh_net_parse_wireless(w, "eth0", &l) != 0, "missing interface -> error");
    CHECK(sh_net_parse_wireless("", "wlan0", &l) != 0 &&
                    sh_net_parse_wireless(NULL, "wlan0", &l) != 0,
            "empty / NULL -> error");
    CHECK(sh_net_parse_ps("Power save: on\n") == 1 && sh_net_parse_ps("Power save: off\n") == 0 &&
                    sh_net_parse_ps("command failed: Operation not supported (-95)") == -1 &&
                    sh_net_parse_ps(NULL) == -1,
            "iw power_save: on / off / unsupported / none");
    printf("test_sh_net: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
