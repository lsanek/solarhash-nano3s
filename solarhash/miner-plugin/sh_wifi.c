// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – Wi-Fi dongle watchdog, pure logic
 * (0.6.5, ADR-0014). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Hlídač Wi-Fi – logika: kdy vypnout a zapnout dongle, kdy restart; nalezení donglu na USB.
 */
#include "sh_wifi.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int sh_wifi_step(sh_wifi_st *st, uint64_t now_ms, int present)
{
    if (!st)
        return SH_WIFI_NONE;
    if (!st->start_ms)
        st->start_ms = now_ms ? now_ms : 1;

    /* a power cycle in progress always ends with power on */
    if (st->off_until) {
        if (now_ms < st->off_until)
            return SH_WIFI_NONE;
        st->off_until = 0;
        st->next_ms   = now_ms +
                (st->rebooted && st->cycles >= SH_WIFI_CYCLES ? SH_WIFI_LATE_MS
                                                              : SH_WIFI_SETTLE_MS);
        return SH_WIFI_POWER_ON;
    }
    if (st->manual) {
        st->manual    = 0;
        st->cycles    = 1; /* counted, so "back" is logged when wlan0 returns */
        st->hard      = 1;
        st->off_until = now_ms + SH_WIFI_HARD_MS;
        return SH_WIFI_POWER_OFF;
    }
    if (present) {
        int back        = st->rebooted || (st->was_missing && st->cycles);
        st->was_missing = 0;
        st->cycles      = 0;
        st->next_ms     = 0;
        if (back) {
            st->rebooted = 0;
            return SH_WIFI_BACK;
        }
        return SH_WIFI_NONE;
    }
    st->was_missing = 1;
    if (now_ms - st->start_ms < SH_WIFI_GRACE_MS || now_ms < st->next_ms)
        return SH_WIFI_NONE;
    if (st->cycles < (st->rebooted ? SH_WIFI_AGAIN : SH_WIFI_CYCLES)) {
        st->cycles++;
        st->hard      = st->cycles > 1 || st->rebooted;
        st->off_until = now_ms + (st->hard ? SH_WIFI_HARD_MS : SH_WIFI_OFF_MS);
        return SH_WIFI_POWER_OFF;
    }
    st->rebooted = 1;
    return SH_WIFI_REBOOT;
}

int sh_wifi_hosts(const char *dir, char out[][SH_WIFI_HOST_CAP], int max)
{
    DIR           *d = opendir(dir);
    struct dirent *e;
    int            n = 0;
    while (d && n < max && (e = readdir(d))) {
        size_t k = strlen(e->d_name);
        /* "91500000.usb": the devices are links beside bind, unbind, uevent, module */
        if (k > 4 && k < SH_WIFI_HOST_CAP && !strcmp(e->d_name + k - 4, ".usb"))
            memcpy(out[n++], e->d_name, k + 1);
    }
    if (d)
        closedir(d);
    return n;
}

int sh_wifi_host_set(const char *dir, const char *name, int on)
{
    char path[160];
    if (!name || !*name || strchr(name, '/') ||
            snprintf(path, sizeof path, "%s/%s", dir, on ? "bind" : "unbind") >= (int)sizeof path)
        return -1;
    /* only for writing: both files are 0200 and sysfs refuses root too when it asks to read (1.0.1);
     * never made when it is not there */
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    size_t n  = strlen(name);
    int    ok = write(fd, name, n) == (ssize_t)n;
    return close(fd) == 0 && ok ? 0 : -1;
}

int sh_wifi_parse_args(const char *args, sh_wifi_req *out)
{
    if (!args || !out)
        return -1;
    memset(out, 0, sizeof *out);
    if (!strcmp(args, "usb-reset")) {
        out->kind = SH_WIFI_USB_RESET;
        return 0;
    }
    return -1;
}

int sh_wifi_format(const sh_wifi_req *r, char *buf, size_t cap)
{
    if (!r || !buf || !cap || r->kind != SH_WIFI_USB_RESET)
        return -1;
    snprintf(buf, cap, "usb-reset");
    return 0;
}

/* first line of a small file, without the newline; 0 read */
static int read_line(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "re");
    if (!f)
        return -1;
    int ok = fgets(buf, (int)cap, f) != NULL;
    fclose(f);
    if (!ok)
        return -1;
    buf[strcspn(buf, "\r\n")] = '\0';
    return 0;
}

int sh_wifi_usb_find(const char *base, char *dev, size_t cap)
{
    char           path[512], v[16], p[16];
    struct dirent *e;
    DIR           *d     = base ? opendir(base) : NULL;
    int            found = -1;

    if (!d || !dev || !cap) {
        if (d)
            closedir(d);
        return -1;
    }
    while (found && (e = readdir(d))) {
        /* devices are "<bus>-<port>[.<port>..]"; interfaces have a ':' and no IDs */
        if (e->d_name[0] == '.' || strchr(e->d_name, ':'))
            continue;
        snprintf(path, sizeof path, "%s/%s/idVendor", base, e->d_name);
        if (read_line(path, v, sizeof v) || strcmp(v, SH_WIFI_USB_VENDOR))
            continue;
        snprintf(path, sizeof path, "%s/%s/idProduct", base, e->d_name);
        if (read_line(path, p, sizeof p) || strcmp(p, SH_WIFI_USB_PRODUCT))
            continue;
        if (strlen(e->d_name) >= cap)
            continue;
        snprintf(dev, cap, "%s", e->d_name);
        found = 0;
    }
    closedir(d);
    return found;
}

int sh_wifi_usb_authorize(const char *base, const char *dev, int on)
{
    char path[512];
    if (!base || !dev || !*dev || strchr(dev, '/'))
        return -1;
    snprintf(path, sizeof path, "%s/%s/authorized", base, dev);
    FILE *f = fopen(path, "we");
    if (!f)
        return -1;
    int ok = fputs(on ? "1" : "0", f) >= 0;
    if (fclose(f) != 0)
        ok = 0;
    return ok ? 0 : -1;
}

/* ---- the connection (0.8.51, ADR-0065) ------------------------------------------------------ */
int sh_wlink_due(const sh_wlink_st *st, uint64_t now_ms, int watch, int state)
{
    return watch && state != SH_WLINK_OK && st->down_ms &&
            now_ms - st->down_ms >= SH_WLINK_DOWN_MS && now_ms >= st->next_ms;
}

int sh_wlink_step(sh_wlink_st *st, uint64_t now_ms, int watch, int state, int air)
{
    if (!watch) {
        if (!st->steps)
            st->down_ms = 0; /* while the dongle resets wlan0 is away: keep counting */
        return SH_WLINK_NONE;
    }
    if (state == SH_WLINK_OK) {
        int back = st->steps || st->rebooted;
        memset(st, 0, sizeof *st);
        return back ? SH_WLINK_BACK : SH_WLINK_NONE;
    }
    if (!st->down_ms)
        st->down_ms = now_ms ? now_ms : 1;
    if (!sh_wlink_due(st, now_ms, watch, state))
        return SH_WLINK_NONE;
    st->steps++;
    if (state == SH_WLINK_NO_CARRIER && air == SH_WLINK_AIR_OTHERS) {
        st->next_ms = now_ms + SH_WLINK_LATE_MS;
        return SH_WLINK_JOIN;
    }
    if (!st->joined) {
        st->joined  = 1;
        st->next_ms = now_ms + SH_WLINK_JOIN_MS;
        return SH_WLINK_JOIN;
    }
    if (st->resets < SH_WLINK_RESETS || st->rebooted) {
        st->resets++;
        st->next_ms = now_ms +
                (st->resets < SH_WLINK_RESETS  ? SH_WLINK_RESET_MS
                                : st->rebooted ? SH_WLINK_LATE_MS
                                               : SH_WLINK_RESET_MS);
        return SH_WLINK_RESET;
    }
    st->rebooted = 1;
    st->next_ms  = now_ms + SH_WLINK_LATE_MS; /* when the reboot is refused */
    return SH_WLINK_REBOOT;
}

const char *sh_wlink_text(int state)
{
    static const char *const t[] = { "connected", "not joined", "no address", "router silent" };
    return state >= 0 && state <= SH_WLINK_NO_ROUTER ? t[state] : "-";
}

/* the n-th tab separated field of the line at s; its length, -1 none */
static int field(const char *s, int n, const char **out)
{
    size_t end = strcspn(s, "\r\n");
    while (n--) {
        size_t k = strcspn(s, "\t\r\n");
        if (k >= end)
            return -1;
        s += k + 1;
        end -= k + 1;
    }
    *out = s;
    return (int)strcspn(s, "\t\r\n");
}

static const char *next_line(const char *s)
{
    s = strchr(s, '\n');
    return s ? s + 1 : NULL;
}

int sh_wlink_air(const char *scan, const char *nets)
{
    int others = 0;
    /* bssid / frequency / signal level / flags / ssid */
    for (const char *s = scan ? next_line(scan) : NULL; s && *s; s = next_line(s)) {
        const char *a, *b;
        int         la = field(s, 4, &a);
        if (la < 0)
            continue;
        others = 1;
        /* network id / ssid / bssid / flags */
        for (const char *n = nets ? next_line(nets) : NULL; la && n && *n; n = next_line(n)) {
            int lb = field(n, 1, &b);
            if (lb == la && !memcmp(a, b, (size_t)la))
                return SH_WLINK_AIR_OURS;
        }
    }
    return others ? SH_WLINK_AIR_OTHERS : SH_WLINK_AIR_NONE;
}

uint32_t sh_wlink_gateway(const char *route, const char *ifname)
{
    for (const char *s = route ? next_line(route) : NULL; s && *s; s = next_line(s)) {
        char     name[32];
        unsigned dst, gw, flags;
        if (sscanf(s, "%31s %x %x %x", name, &dst, &gw, &flags) == 4 && !strcmp(name, ifname) &&
                !dst && gw)
            return gw;
    }
    return 0;
}

int sh_wlink_arp_ok(const char *arp, uint32_t addr, const char *ifname)
{
    for (const char *s = arp ? next_line(arp) : NULL; s && *s; s = next_line(s)) {
        char           ip[48], hw[32], mask[32], dev[32];
        unsigned       type, flags;
        struct in_addr a;
        if (sscanf(s, "%47s %x %x %31s %31s %31s", ip, &type, &flags, hw, mask, dev) == 6 &&
                !strcmp(dev, ifname) && inet_pton(AF_INET, ip, &a) == 1 && a.s_addr == addr)
            return (flags & 2) != 0; /* ATF_COM */
    }
    return 0;
}
