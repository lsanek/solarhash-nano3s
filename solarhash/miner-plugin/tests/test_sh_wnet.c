// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the change of the Wi-Fi (sh_wnet.c, sh_wnet_core.c,
 * 0.8.18, krok 92). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test změny Wi-Fi: příkaz, časovač 45 s a 2 min, potvrzení uloží, jinak návrat; wpa_cli
 *     je napodobené, heslo se nikde neobjeví.
 */
#include "api_plugin_cmds.h"
#include "sh_wnet.h"

#include "osif.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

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

static char     g_log[8192];
static uint64_t g_now = 1000000;
void            osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    va_list ap;
    (void)lvl;
    va_start(ap, fmt);
    size_t n = strlen(g_log);
    vsnprintf(g_log + n, sizeof g_log - n, fmt, ap);
    va_end(ap);
    strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
}
uint64_t osif_now_ms(void)
{
    return g_now;
}
int sh_wnet_thread_start(void)
{
    return 0; /* the test ticks by hand */
}

/* the supplicant */
static char g_cmds[8192];
static int  g_connected, g_saved, g_reconf, g_nets = 1;
int         sh_wnet_cli(const char *const argv[], char *out, size_t cap)
{
    char line[256] = "";
    for (int i = 3; argv[i]; i++) {
        strncat(line, argv[i], sizeof line - strlen(line) - 2);
        strcat(line, " ");
    }
    strncat(g_cmds, line, sizeof g_cmds - strlen(g_cmds) - 2);
    strcat(g_cmds, "\n");
    const char *a = argv[3];
    if (!strcmp(a, "add_network"))
        snprintf(out, cap, "%d\n", g_nets++);
    else if (!strcmp(a, "status"))
        snprintf(out, cap,
                g_connected ? "bssid=x\nwpa_state=COMPLETED\nip_address=192.168.1.57\n"
                            : "wpa_state=SCANNING\n");
    else if (!strcmp(a, "list_networks"))
        snprintf(out, cap,
                "network id / ssid / bssid / "
                "flags\n0\told\tany\t[DISABLED]\n1\tnew\tany\t[CURRENT]\n");
    else {
        if (!strcmp(a, "save_config"))
            g_saved++;
        if (!strcmp(a, "reconfigure"))
            g_reconf++;
        if (out && cap)
            snprintf(out, cap, "OK\n");
    }
    return 0;
}

static mc_set_result cmd(const char *a, char *msg)
{
    return sh_wnet_setter(0, a, NULL, msg, 112, NULL);
}

void sh_wnet_core_reset(void);
void sh_wnet_tick(uint64_t now_ms);

int main(void)
{
    char ssid[40], psk[80], msg[128];
    printf("== the command\n");
    /* "Domaci" = 446f6d616369, "tajne heslo" = 74616a6e6520686573 6c6f */
    CHECK(sh_wnet_args("join-446f6d616369-74616a6e652068657a6c6f", ssid, sizeof ssid, psk,
                  sizeof psk) == SH_WNET_OP_JOIN &&
                    !strcmp(ssid, "Domaci") && !strcmp(psk, "tajne hezlo"),
            "join: SSID and password from hex");
    CHECK(sh_wnet_args("join-446f6d616369-", ssid, sizeof ssid, psk, sizeof psk) ==
                            SH_WNET_OP_JOIN &&
                    !psk[0],
            "join without a password: an open network");
    CHECK(sh_wnet_args("join-446f6d616369-61626364", ssid, sizeof ssid, psk, sizeof psk) < 0,
            "password of 4 characters: refused (WPA needs 8-63)");
    CHECK(sh_wnet_args("join--6161616161616161", ssid, sizeof ssid, psk, sizeof psk) < 0 &&
                    sh_wnet_args("join-41004243-6161616161616161", ssid, sizeof ssid, psk,
                            sizeof psk) < 0 &&
                    sh_wnet_args("join-4G-6161616161616161", ssid, sizeof ssid, psk, sizeof psk) <
                            0 &&
                    sh_wnet_args("join-41-61616161616161610a", ssid, sizeof ssid, psk, sizeof psk) <
                            0,
            "no SSID, a NUL in it, bad hex, a control character in the password: refused");
    CHECK(sh_wnet_args(NULL, NULL, 0, NULL, 0) == SH_WNET_OP_READ &&
                    sh_wnet_args("keep", NULL, 0, NULL, 0) == SH_WNET_OP_KEEP &&
                    sh_wnet_args("back", NULL, 0, NULL, 0) == SH_WNET_OP_BACK &&
                    sh_wnet_args("nope", NULL, 0, NULL, 0) < 0,
            "read, keep, back; nonsense refused");

    printf("== a new network that connects and is confirmed\n");
    sh_wnet_core_reset();
    CHECK(cmd(NULL, msg) == MC_SET_INFO && !strcmp(msg, "WNET[idle]"), "%s", msg);
    CHECK(cmd("keep", msg) == MC_SET_ERR_STATE && cmd("back", msg) == MC_SET_ERR_STATE,
            "keep / back without a change: refused");
    CHECK(cmd("join-446f6d616369-74616a6e652068657a6c6f", msg) == MC_SET_OK &&
                    !strcmp(msg, "WNET[join 45]"),
            "join: %s", msg);
    CHECK(strstr(g_cmds, "add_network") && strstr(g_cmds, "set_network 1 ssid 446f6d616369") &&
                    strstr(g_cmds, "set_network 1 key_mgmt WPA-PSK") &&
                    strstr(g_cmds, "set_network 1 psk \"tajne hezlo\"") &&
                    strstr(g_cmds, "select_network 1") && !g_saved,
            "wpa_cli: a new network, hex SSID, quoted passphrase, selected, NOT saved");
    CHECK(!strstr(g_log, "tajne") && !strstr(g_log, "Domaci"),
            "neither the SSID nor the password in the log");
    CHECK(cmd("join-446f6d616369-74616a6e652068657a6c6f", msg) == MC_SET_ERR_STATE,
            "a second join meanwhile: refused");
    g_now += 5000;
    sh_wnet_tick(g_now);
    CHECK(cmd(NULL, msg) == MC_SET_INFO && !strcmp(msg, "WNET[join 40]"), "not connected yet: %s",
            msg);
    g_connected = 1;
    g_now += 5000;
    sh_wnet_tick(g_now);
    CHECK(cmd(NULL, msg) == MC_SET_INFO && !strcmp(msg, "WNET[keep 120 192.168.1.57]"),
            "connected with an address: 2 min for the confirmation, the new address: %s", msg);
    g_now += 60000;
    sh_wnet_tick(g_now);
    CHECK(cmd("keep", msg) == MC_SET_OK && !strcmp(msg, "WNET[kept]") && g_saved == 1 &&
                    strstr(g_cmds, "remove_network 0") && !strstr(g_cmds, "remove_network 1") &&
                    !g_reconf,
            "keep within 2 min: the old one removed, saved: %s", msg);

    printf("== not confirmed in 2 min: back\n");
    memset(g_cmds, 0, sizeof g_cmds);
    CHECK(cmd("join-446f6d616369-", msg) == MC_SET_OK && strstr(g_cmds, "key_mgmt NONE"),
            "an open network");
    g_now += 1000;
    sh_wnet_tick(g_now);
    g_now += SH_WNET_KEEP_MS;
    sh_wnet_tick(g_now);
    CHECK(cmd(NULL, msg) == MC_SET_INFO && !strcmp(msg, "WNET[back time]") && g_reconf == 1 &&
                    g_saved == 1,
            "no keep: reconfigure = the saved network back, nothing saved: %s", msg);

    printf("== the new one does not connect in 45 s: back\n");
    g_connected = 0;
    cmd("join-446f6d616369-74616a6e652068657a6c6f", msg);
    g_now += SH_WNET_JOIN_MS - 1000;
    sh_wnet_tick(g_now);
    CHECK(cmd(NULL, msg) == MC_SET_INFO && !strcmp(msg, "WNET[join 1]"), "44 s: still trying");
    g_now += 1000;
    sh_wnet_tick(g_now);
    CHECK(cmd(NULL, msg) == MC_SET_INFO && !strcmp(msg, "WNET[back fail]") && g_reconf == 2,
            "45 s: back: %s", msg);

    printf("== back by the user\n");
    cmd("join-446f6d616369-74616a6e652068657a6c6f", msg);
    CHECK(cmd("back", msg) == MC_SET_OK && !strcmp(msg, "WNET[back user]") && g_reconf == 3,
            "back: %s", msg);
    CHECK(!strstr(g_log, "tajne") && !strstr(g_log, "Domaci"), "still nothing private in the log");
    printf("test_sh_wnet: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
