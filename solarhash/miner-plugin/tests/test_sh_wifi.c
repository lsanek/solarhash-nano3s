// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the Wi-Fi dongle watchdog logic (sh_wifi.c, 0.6.5).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test hlídače Wi-Fi (28. 11. bez wlan0, ruční reset, nalezení donglu na USB).
 * Replays 28. 11. 08:27: an upgrade reboot without wlan0; 0.7.2: finding and re-authorizing the
 * dongle in a copy of the Nano's /sys/bus/usb/devices.
 */
#include "sh_wifi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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

/* run the 2 s rule from t0 to t1 with wlan0 present / missing, count the actions */
static int  g_n[5];
static void run(sh_wifi_st *st, uint64_t *t, uint64_t until, int present)
{
    for (; *t < until; *t += 2000)
        g_n[sh_wifi_step(st, *t, present)]++;
}

int main(void)
{
    sh_wifi_st st;
    uint64_t   t;

    printf("== healthy start: wlan0 there, nothing happens\n");
    memset(&st, 0, sizeof st);
    memset(g_n, 0, sizeof g_n);
    t = 1000;
    run(&st, &t, 1000 + 3600000, 1);
    CHECK(g_n[SH_WIFI_NONE] == 1800 && !g_n[SH_WIFI_POWER_OFF] && !g_n[SH_WIFI_REBOOT],
            "1 h with wlan0: no action");

    printf("== 28. 11.: no wlan0 after the reboot\n");
    memset(&st, 0, sizeof st);
    memset(g_n, 0, sizeof g_n);
    t = 1000;
    run(&st, &t, 1000 + SH_WIFI_GRACE_MS, 0);
    CHECK(!g_n[SH_WIFI_POWER_OFF], "first 2 min: grace, no cycle");
    int a = sh_wifi_step(&st, t, 0);
    CHECK(a == SH_WIFI_POWER_OFF && st.cycles == 1, "after 2 min: dongle power off (cycle 1)");
    CHECK(!st.hard, "the first one is the quick one");
    t += 2000;
    a = sh_wifi_step(&st, t, 0);
    CHECK(a == SH_WIFI_POWER_ON, "2 s later: power on");
    memset(g_n, 0, sizeof g_n);
    run(&st, &t, t + 20000, 0);
    run(&st, &t, t + 20000, 1);
    CHECK(!g_n[SH_WIFI_POWER_OFF] && g_n[SH_WIFI_BACK] == 1 && st.cycles == 0,
            "wlan0 back 20 s after power on: logged once, counters reset");

    printf("== the dongle never comes back\n");
    memset(&st, 0, sizeof st);
    memset(g_n, 0, sizeof g_n);
    t = 1000;
    while (!g_n[SH_WIFI_REBOOT] && t < 1000 + 20 * 60000) {
        g_n[sh_wifi_step(&st, t, 0)]++;
        t += 2000;
    }
    CHECK(g_n[SH_WIFI_POWER_OFF] == SH_WIFI_CYCLES && g_n[SH_WIFI_REBOOT] == 1 &&
                    t < 1000 + 6 * 60000,
            "3 power cycles 1 min apart, then one reboot (%d cycles, %d reboots)",
            g_n[SH_WIFI_POWER_OFF], g_n[SH_WIFI_REBOOT]);
    CHECK(st.rebooted == 1, "reboot remembered");

    printf("== after that reboot (mark stored): 24. 12. it stayed off for good; now it goes on\n");
    memset(&st, 0, sizeof st);
    st.rebooted = 1;
    memset(g_n, 0, sizeof g_n);
    t = 1000;
    while (!g_n[SH_WIFI_REBOOT] && t < 1000 + 2 * 3600000) {
        a = sh_wifi_step(&st, t, 0);
        g_n[a]++;
        if (a == SH_WIFI_POWER_OFF && !st.hard)
            g_n[SH_WIFI_REBOOT] = 99;
        t += 2000;
    }
    CHECK(g_n[SH_WIFI_REBOOT] == 1 && g_n[SH_WIFI_POWER_OFF] == SH_WIFI_AGAIN && t > 30 * 60000 &&
                    t < 45 * 60000,
            "%d resets of the whole USB, the next reboot after %d min", g_n[SH_WIFI_POWER_OFF],
            (int)(t / 60000));
    memset(&st, 0, sizeof st);
    st.rebooted = 1;
    t           = 1000;
    CHECK(sh_wifi_step(&st, t, 1) == SH_WIFI_BACK && !st.rebooted &&
                    sh_wifi_step(&st, t + 2000, 1) == SH_WIFI_NONE,
            "wlan0 there at the first look after the reboot: the mark goes, once");
    st.rebooted = 1;
    run(&st, &t, t + 10000, 1);
    CHECK(st.rebooted == 0, "wlan0 back: the reboot mark is cleared (%d)", st.rebooted);

    printf("== manual usb-reset (sh-wifi)\n");
    memset(&st, 0, sizeof st);
    memset(g_n, 0, sizeof g_n);
    t = 1000;
    run(&st, &t, 300000, 1);
    st.manual = 1;
    a         = sh_wifi_step(&st, t, 1);
    CHECK(a == SH_WIFI_POWER_OFF && st.hard,
            "usb-reset: the whole USB at once, wlan0 present or not");
    t += SH_WIFI_HARD_MS;
    CHECK(sh_wifi_step(&st, t, 0) == SH_WIFI_POWER_ON, "10 s later: on");
    memset(g_n, 0, sizeof g_n);
    run(&st, &t, t + 16000, 0);
    run(&st, &t, t + 10000, 1);
    CHECK(!g_n[SH_WIFI_POWER_OFF] && g_n[SH_WIFI_BACK] == 1,
            "re-enumerated within 16 s: back logged, no extra cycle");

    printf("== parse\n");
    sh_wifi_req r;
    char        b[16];
    CHECK(sh_wifi_parse_args("usb-reset", &r) == 0 && r.kind == SH_WIFI_USB_RESET, "usb-reset");
    CHECK(sh_wifi_parse_args("reboot", &r) != 0 && sh_wifi_parse_args("", &r) != 0,
            "anything else refused");
    sh_wifi_parse_args("usb-reset", &r);
    CHECK(sh_wifi_format(&r, b, sizeof b) == 0 && !strcmp(b, "usb-reset"), "format");

    printf("== 0.7.2 software reset over USB (sysfs tree like the Nano's)\n");
    {
        char base[] = "/tmp/sh_wifi_usbXXXXXX", path[600], dev[32], got[8];
        CHECK(mkdtemp(base) != NULL, "temp tree %s", base);
        const char *dirs[] = { "usb1", "1-0:1.0", "1-1", "1-1:1.0", "1-1:1.2", "2-1" };
        for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
            snprintf(path, sizeof path, "%s/%s", base, dirs[i]);
            mkdir(path, 0755);
        }
        struct {
            const char *d, *k, *v;
        } files[] = {
            { "usb1", "idVendor", "1d6b\n" },
            { "usb1", "idProduct", "0002\n" }, /* root hub */
            { "2-1", "idVendor", "0bda\n" },
            { "2-1", "idProduct", "8153\n" }, /* a LAN dongle */
            { "1-1", "idVendor", "0bda\n" },
            { "1-1", "idProduct", "d723\n" }, /* RTL8723DU */
            { "1-1", "authorized", "1\n" },
        };
        for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
            snprintf(path, sizeof path, "%s/%s/%s", base, files[i].d, files[i].k);
            FILE *f = fopen(path, "w");
            if (f) {
                fputs(files[i].v, f);
                fclose(f);
            }
        }
        CHECK(sh_wifi_usb_find(base, dev, sizeof dev) == 0 && !strcmp(dev, "1-1"),
                "found 0bda:d723 at %s (not the LAN dongle 0bda:8153, not an interface)", dev);
        snprintf(path, sizeof path, "%s/1-1/authorized", base);
        CHECK(sh_wifi_usb_authorize(base, "1-1", 0) == 0, "authorized <- 0");
        FILE *f = fopen(path, "r");
        got[0]  = 0;
        if (f) {
            if (!fgets(got, sizeof got, f))
                got[0] = 0;
            fclose(f);
        }
        CHECK(!strcmp(got, "0"), "written \"0\" (%s)", got);
        CHECK(sh_wifi_usb_authorize(base, "1-1", 1) == 0, "authorized <- 1");
        CHECK(sh_wifi_usb_authorize(base, "../1-1", 1) != 0 &&
                        sh_wifi_usb_authorize(base, "", 1) != 0,
                "no path outside the USB devices");
        CHECK(sh_wifi_usb_authorize(base, "9-9", 1) != 0, "a device that is not there: refused");
        snprintf(path, sizeof path, "%s/1-1/idProduct", base);
        unlink(path);
        CHECK(sh_wifi_usb_find(base, dev, sizeof dev) != 0, "dongle gone from USB: not found");
        CHECK(sh_wifi_usb_find("/nonexistent", dev, sizeof dev) != 0, "no USB tree: not found");
        char cmd[640];
        snprintf(cmd, sizeof cmd, "rm -rf %s", base);
        if (system(cmd) != 0)
            printf("  (temp tree left)\n");
    }

    printf("== 1.0.0: the USB host (the driver's folder like the Nano's)\n");
    {
        char base[]  = "/tmp/sh_wifi_hostXXXXXX", path[600], h[SH_WIFI_HOSTS][SH_WIFI_HOST_CAP],
             got[40] = "";
        CHECK(mkdtemp(base) != NULL, "temp tree");
        CHECK(sh_wifi_host_set(base, "91500000.usb", 1) != 0, "no bind file: refused, none made");
        const char *n[] = { "bind", "unbind", "uevent" };
        for (int i = 0; i < 3; i++) {
            snprintf(path, sizeof path, "%s/%s", base, n[i]);
            FILE *f = fopen(path, "w");
            if (f)
                fclose(f);
        }
        CHECK(sh_wifi_hosts(base, h, SH_WIFI_HOSTS) == 0, "nothing bound");
        snprintf(path, sizeof path, "%s/91500000.usb", base);
        CHECK(symlink("/", path) == 0 && sh_wifi_hosts(base, h, SH_WIFI_HOSTS) == 1 &&
                        !strcmp(h[0], "91500000.usb"),
                "one host: %s", h[0]);
        /* as in sysfs: 0200, and nobody may ask to read it (root of the test gives up its rights) */
        snprintf(path, sizeof path, "%s/unbind", base);
        int root = geteuid() == 0;
        if (chmod(path, 0200) != 0 || chmod(base, 0755) != 0 ||
                (root && (chown(path, 65534, 65534) != 0 || seteuid(65534) != 0)))
            CHECK(0, "the test cannot give up its rights");
        CHECK(sh_wifi_host_set(base, h[0], 0) == 0, "let go, the file is only for writing");
        if (root && seteuid(0) != 0)
            CHECK(0, "the test cannot take its rights back");
        chmod(path, 0600);
        snprintf(path, sizeof path, "%s/unbind", base);
        FILE *f = fopen(path, "r");
        CHECK(f && fgets(got, sizeof got, f) && !strcmp(got, "91500000.usb"),
                "its name in unbind: %s", got);
        if (f)
            fclose(f);
        CHECK(sh_wifi_host_set(base, "../x", 0) != 0 && sh_wifi_host_set(base, "", 0) != 0,
                "no path");
        CHECK(sh_wifi_hosts("/nonexistent", h, SH_WIFI_HOSTS) == 0, "no such driver: none");
        char cmd[640];
        snprintf(cmd, sizeof cmd, "rm -rf %s", base);
        if (system(cmd) != 0)
            printf("  (temp tree left)\n");
    }

    printf("== ADR-0065: 23. 12. 23:27, wlan0 there, no connection\n");
    {
        sh_wlink_st l;
        int         n[5] = { 0 }, first = 0;
        uint64_t    n0 = 1000;
        memset(&l, 0, sizeof l);
        for (t = n0; t < n0 + 3600000; t += SH_WLINK_TICK_MS)
            n[sh_wlink_step(&l, t, 1, SH_WLINK_OK, 0)]++;
        CHECK(n[SH_WLINK_NONE] == 720, "connected for an hour: nothing");
        for (n0 = t; t < n0 + 110000; t += SH_WLINK_TICK_MS)
            n[sh_wlink_step(&l, t, 1, SH_WLINK_NO_CARRIER, 0)]++;
        CHECK(n[SH_WLINK_NONE] == 742 && sh_wlink_step(&l, t, 1, SH_WLINK_OK, 0) == SH_WLINK_NONE,
                "110 s without and back by itself: nothing");
        memset(n, 0, sizeof n);
        memset(&l, 0, sizeof l);
        for (n0 = t = 5000; t < n0 + 20 * 60000 && !n[SH_WLINK_REBOOT]; t += SH_WLINK_TICK_MS) {
            int act = sh_wlink_step(&l, t, 1, SH_WLINK_NO_CARRIER, SH_WLINK_AIR_NONE);
            n[act]++;
            first = act && !first ? act : first;
        }
        CHECK(first == SH_WLINK_JOIN && n[SH_WLINK_JOIN] == 1 && n[SH_WLINK_RESET] == 3 &&
                        n[SH_WLINK_REBOOT] == 1 && t - n0 < 9 * 60000,
                "joining, 3 dongle resets, one reboot, within %d s", (int)((t - n0) / 1000));
        memset(n, 0, sizeof n);
        memset(&l, 0, sizeof l);
        l.rebooted = 1;
        for (n0 = t = 5000; t < n0 + 2 * 3600000; t += SH_WLINK_TICK_MS)
            n[sh_wlink_step(&l, t, 1, SH_WLINK_NO_ROUTER, SH_WLINK_AIR_OURS)]++;
        CHECK(!n[SH_WLINK_REBOOT] && n[SH_WLINK_RESET] >= 11 && n[SH_WLINK_RESET] <= 15,
                "after the reboot never again, the dongle every 10 min (%d)", n[SH_WLINK_RESET]);
        CHECK(sh_wlink_step(&l, t, 1, SH_WLINK_OK, 0) == SH_WLINK_BACK && !l.rebooted &&
                        sh_wlink_step(&l, t, 1, SH_WLINK_OK, 0) == SH_WLINK_NONE,
                "connected again: said once, the mark is cleared");
        memset(n, 0, sizeof n);
        memset(&l, 0, sizeof l);
        for (n0 = t = 5000; t < n0 + 8 * 3600000; t += SH_WLINK_TICK_MS)
            n[sh_wlink_step(&l, t, 1, SH_WLINK_NO_CARRIER, SH_WLINK_AIR_OTHERS)]++;
        CHECK(!n[SH_WLINK_REBOOT] && !n[SH_WLINK_RESET] && n[SH_WLINK_JOIN] > 40,
                "the router off for a night: no reset, no reboot, joining %d times",
                n[SH_WLINK_JOIN]);
        memset(n, 0, sizeof n);
        memset(&l, 0, sizeof l);
        for (n0 = t = 5000; t < n0 + 3600000; t += SH_WLINK_TICK_MS)
            n[sh_wlink_step(&l, t, 0, SH_WLINK_OK, 0)]++;
        CHECK(n[SH_WLINK_NONE] == 720, "no saved network or the setup by the phone: left alone");
        /* the dongle reset takes wlan0 away for a while: the count goes on */
        memset(&l, 0, sizeof l);
        for (t = 5000; sh_wlink_step(&l, t, 1, SH_WLINK_NO_CARRIER, 0) != SH_WLINK_RESET;)
            t += SH_WLINK_TICK_MS;
        sh_wlink_step(&l, t + 5000, 0, SH_WLINK_OK, 0);
        CHECK(l.resets == 1 && l.down_ms, "wlan0 away during the reset: still the same outage");
    }
    {
        const char *scan = "bssid / frequency / signal level / flags / ssid\n"
                           "aa:bb:cc:dd:ee:01\t2412\t-50\t[WPA2-PSK-CCMP][ESS]\tSoused\n"
                           "aa:bb:cc:dd:ee:02\t2437\t-60\t[ESS]\t\n"
                           "aa:bb:cc:dd:ee:03\t2462\t-61\t[WPA2-PSK-CCMP][ESS]\tDoma 2\n";
        const char *n1   = "network id / ssid / bssid / flags\n0\tDoma 2\tany\t[CURRENT]\n";
        const char *n2   = "network id / ssid / bssid / flags\n0\tDoma\tany\t\n";
        CHECK(sh_wlink_air(scan, n1) == SH_WLINK_AIR_OURS, "our network among the seen");
        CHECK(sh_wlink_air(scan, n2) == SH_WLINK_AIR_OTHERS,
                "only others (a longer name is not ours)");
        CHECK(sh_wlink_air("bssid / frequency / signal level / flags / ssid\n", n1) ==
                                SH_WLINK_AIR_NONE &&
                        sh_wlink_air("", "") == SH_WLINK_AIR_NONE &&
                        sh_wlink_air(NULL, NULL) == SH_WLINK_AIR_NONE,
                "nothing seen");
        const char *rt = "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\n"
                         "eth0\t00000000\t0100000A\t0003\t0\t0\t0\t00000000\n"
                         "wlan0\t0000A8C0\t00000000\t0001\t0\t0\t0\t00FFFFFF\n"
                         "wlan0\t00000000\t0100A8C0\t0003\t0\t0\t0\t00000000\n";
        uint32_t    gw = sh_wlink_gateway(rt, "wlan0");
        CHECK(gw == 0x0100A8C0u && !sh_wlink_gateway("", "wlan0"), "the router from the routes");
        const char *head =
                "IP address       HW type     Flags       HW address            Mask     "
                "Device\n";
        char arp[400];
        snprintf(arp, sizeof arp,
                "%s192.168.0.10     0x1         0x2         aa:bb:cc:dd:ee:09     *        wlan0\n"
                "192.168.0.1      0x1         0x2         aa:bb:cc:dd:ee:03     *        wlan0\n",
                head);
        CHECK(sh_wlink_arp_ok(arp, gw, "wlan0"), "it answers");
        snprintf(arp, sizeof arp,
                "%s192.168.0.1      0x1         0x0         00:00:00:00:00:00     *        wlan0\n",
                head);
        CHECK(!sh_wlink_arp_ok(arp, gw, "wlan0") && !sh_wlink_arp_ok(head, gw, "wlan0"),
                "it does not, or was never asked");
    }
    printf("test_sh_wifi: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
