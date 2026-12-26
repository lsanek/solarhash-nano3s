// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: sh-net: kvalita Wi-Fi spojení a úspora energie Wi-Fi (jen čte).
 *
 * sh-net (0.4.0): Wi-Fi link of the Nano, read only. Written after 26. 11. 2026:
 * web requests got lost for 7-15 s (TCP retransmission) while the firmware answered
 * every request that arrived within ms. Shows whether Wi-Fi power saving is on and
 * how good the link is, so a change can be decided on numbers.
 *
 * Reply Msg: "IF[wlan0] QUAL[<0-70>] LEVEL[<dBm>] NOISE[<dBm>] RETRY[<n>] MISC[<n>]
 *             BEACON[<missed>] PS[on|off|?]"
 *   from /proc/net/wireless and "iw dev wlan0 get power_save" (iw is in the Debug image)
 */
#include "api_plugin_cmds.h"
#include "sh_quiet.h"

#include <stdio.h>
#include <string.h>

#define SH_NET_IF "wlan0"

int sh_net_reads(const char *args)
{
    (void)args;
    return 1;
}

int sh_net_parse_wireless(const char *text, const char *ifname, sh_net_link *out)
{
    char        pat[24];
    const char *p;

    memset(out, 0, sizeof *out);
    snprintf(pat, sizeof pat, "%s:", ifname);
    if (!text || !(p = strstr(text, pat)))
        return -1;
    p += strlen(pat);
    unsigned status;
    double   q, l, n;
    if (sscanf(p, " %x %lf %lf %lf %lu %lu %lu %lu %lu %lu", &status, &q, &l, &n, &out->nwid,
                &out->crypt, &out->frag, &out->retry, &out->misc, &out->beacon) != 10)
        return -1;
    out->qual  = (int)q;
    out->level = (int)l;
    out->noise = (int)n;
    return 0;
}

int sh_net_parse_ps(const char *text)
{
    if (!text)
        return -1;
    const char *p = strstr(text, "Power save:");
    if (!p)
        return -1;
    p += strlen("Power save:");
    while (*p == ' ')
        p++;
    if (!strncmp(p, "on", 2))
        return 1;
    if (!strncmp(p, "off", 3))
        return 0;
    return -1;
}

mc_set_result sh_net_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    (void)args;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;

    char        buf[1024] = "";
    sh_net_link l;
    FILE       *f = fopen("/proc/net/wireless", "r");
    if (f) {
        size_t n = fread(buf, 1, sizeof buf - 1, f);
        buf[n]   = '\0';
        fclose(f);
    }
    int have = sh_net_parse_wireless(buf, SH_NET_IF, &l) == 0;

    int   ps = -1;
    FILE *p  = popen("iw dev " SH_NET_IF " get power_save 2>/dev/null", "r");
    if (p) {
        char line[128] = "";
        if (fgets(line, sizeof line, p))
            ps = sh_net_parse_ps(line);
        pclose(p);
    }
    const char *pst = ps == 1 ? "on" : ps == 0 ? "off" : "?";
    if (have)
        snprintf(msg, msgcap,
                "IF[%s] QUAL[%d] LEVEL[%d] NOISE[%d] RETRY[%lu] MISC[%lu] BEACON[%lu] PS[%s]",
                SH_NET_IF, l.qual, l.level, l.noise, l.retry, l.misc, l.beacon, pst);
    else
        snprintf(msg, msgcap, "IF[%s] QUAL[?] PS[%s]", SH_NET_IF, pst);
    sh_read_quiet(); /* 0.7.3: a read, not an operator event */
    return MC_SET_INFO;
}
