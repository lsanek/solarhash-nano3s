// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – change of the Wi-Fi, pure logic (0.8.18,
 * krok 92). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Změna Wi-Fi – kontrola příkazu, časovač připojení a potvrzení, čtení (bez wpa_cli).
 */
#include "sh_wnet.h"

#include <stdio.h>
#include <string.h>

static int hexval(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* hex (lower case) of len chars -> bytes; -1 bad */
static int unhex(const char *h, size_t len, char *out, size_t cap)
{
    if (len % 2 || len / 2 + 1 > cap)
        return -1;
    for (size_t i = 0; i < len; i += 2) {
        int a = hexval(h[i]), b = hexval(h[i + 1]);
        if (a < 0 || b < 0)
            return -1;
        out[i / 2] = (char)(a * 16 + b);
    }
    out[len / 2] = '\0';
    return (int)(len / 2);
}

int sh_wnet_args(const char *args, char *ssid, size_t ssid_cap, char *psk, size_t psk_cap)
{
    if (!args || !*args)
        return SH_WNET_OP_READ;
    if (!strcmp(args, "keep"))
        return SH_WNET_OP_KEEP;
    if (!strcmp(args, "back"))
        return SH_WNET_OP_BACK;
    if (strncmp(args, "join-", 5) || !ssid || !psk)
        return -1;
    const char *s = args + 5, *d = strchr(s, '-');
    if (!d || strchr(d + 1, '-'))
        return -1;
    int ns = unhex(s, (size_t)(d - s), ssid, ssid_cap),
        np = unhex(d + 1, strlen(d + 1), psk, psk_cap);
    if (ns < 1 || ns > SH_WNET_SSID_MAX || (int)strlen(ssid) != ns)
        return -1; /* no NUL inside an SSID either */
    if (np < 0 || (np && (np < SH_WNET_PSK_MIN || np > SH_WNET_PSK_MAX)))
        return -1;
    for (int i = 0; i < np; i++)
        if ((unsigned char)psk[i] < 32 || (unsigned char)psk[i] > 126)
            return -1; /* a WPA passphrase is printable ASCII */
    return SH_WNET_OP_JOIN;
}

int sh_wnet_step(sh_wnet_st *st, uint64_t now_ms, int connected, const char *ip)
{
    if (!st)
        return SH_WNET_ACT_NONE;
    if (st->state == SH_WNET_JOIN) {
        if (connected && ip && *ip) {
            snprintf(st->ip, sizeof st->ip, "%s", ip);
            st->state    = SH_WNET_WAIT;
            st->until_ms = now_ms + SH_WNET_KEEP_MS;
            return SH_WNET_ACT_WAIT;
        }
        if (now_ms >= st->until_ms) {
            st->state = SH_WNET_BACK;
            st->why   = SH_WNET_WHY_FAIL;
            return SH_WNET_ACT_REVERT;
        }
    } else if (st->state == SH_WNET_WAIT && now_ms >= st->until_ms) {
        st->state = SH_WNET_BACK;
        st->why   = SH_WNET_WHY_TIME;
        return SH_WNET_ACT_REVERT;
    }
    return SH_WNET_ACT_NONE;
}

int sh_wnet_describe(const sh_wnet_st *st, uint64_t now_ms, char *buf, size_t cap)
{
    static const char *const why[] = { "?", "fail", "time", "user" };
    if (!st || !buf || !cap)
        return -1;
    long long left = st->until_ms > now_ms ? (long long)((st->until_ms - now_ms + 999) / 1000) : 0;
    int       n;
    switch (st->state) {
    case SH_WNET_JOIN:
        n = snprintf(buf, cap, "WNET[join %lld]", left);
        break;
    case SH_WNET_WAIT:
        n = snprintf(buf, cap, "WNET[keep %lld %s]", left, st->ip);
        break;
    case SH_WNET_KEPT:
        n = snprintf(buf, cap, "WNET[kept]");
        break;
    case SH_WNET_BACK:
        n = snprintf(buf, cap, "WNET[back %s]", why[st->why >= 0 && st->why <= 3 ? st->why : 0]);
        break;
    default:
        n = snprintf(buf, cap, "WNET[idle]");
    }
    return n > 0 && (size_t)n < cap ? 0 : -1;
}
