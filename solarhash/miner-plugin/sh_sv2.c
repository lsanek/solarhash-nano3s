// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – Stratum V2 pools, the logic (ADR-0072,
 * sh_sv2.h). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Čistá logika Stratum V2: rozbor adresy, nastavení programu sh-sv2 a čtení jeho hlášení.
 */
#include "sh_sv2.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 34 bytes of key with 4 of checksum are 48 to 52 characters of base58 */
#define KEY_MIN 44
#define KEY_LEN 60

static int name_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
            c == '-' || c == '_';
}

int sh_sv2_url(const char *url, sh_sv2_addr *a)
{
    static const char b58[] = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
    size_t            n     = strlen(SH_SV2_SCHEME);
    memset(a, 0, sizeof *a);
    if (!url || strncmp(url, SH_SV2_SCHEME, n))
        return 0;
    const char *p = url + n;
    size_t      h = 0;
    while (name_char(p[h]))
        h++;
    if (!h || h > SH_SV2_HOST_MAX)
        return -1;
    memcpy(a->host, p, h);
    p += h;
    a->port = SH_SV2_PORT;
    if (*p == ':') {
        char *e = NULL;
        long  v = p[1] >= '0' && p[1] <= '9' ? strtol(p + 1, &e, 10) : 0;
        if (v < 1 || v > 65535)
            return -1;
        a->port = (int)v;
        p       = e;
    }
    if (*p++ != '/')
        return -1;
    size_t k = strcspn(p, "#");
    if (k && p[k - 1] == '/')
        k--;
    if (k < KEY_MIN || k > KEY_LEN)
        return -1;
    for (size_t i = 0; i < k; i++)
        if (!strchr(b58, p[i]))
            return -1;
    memcpy(a->key, p, k);
    return 1;
}

int sh_sv2_conf(const sh_sv2_addr *a, const char *user, int lport, char *buf, size_t cap)
{
    if (!user || !*user)
        return -1;
    for (const char *p = user; *p; p++)
        if ((unsigned char)*p <= 0x20 || (unsigned char)*p >= 0x7f || *p == '"' || *p == '\\')
            return -1;
    /* no vardiff here: the pool sets the difficulty */
    int n = snprintf(buf, cap,
            "downstream_address = \"127.0.0.1\"\n"
            "downstream_port = %d\n"
            "max_supported_version = 2\n"
            "min_supported_version = 2\n"
            "downstream_extranonce2_size = 4\n"
            "verify_payout = false\n"
            "aggregate_channels = false\n"
            "supported_extensions = []\n"
            "[downstream_difficulty_config]\n"
            "min_individual_miner_hashrate = " SH_SV2_RATE "\n"
            "shares_per_minute = 6.0\n"
            "enable_vardiff = false\n"
            "job_keepalive_interval_secs = 60\n"
            "[[upstreams]]\n"
            "address = \"%s\"\n"
            "port = %d\n"
            "authority_pubkey = \"%s\"\n"
            "user_identity = \"%s\"\n",
            lport, a->host, a->port, a->key, user);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* the word behind "error_code", in the display (=, :) of all three messages */
static void refusal(const char *text, char *out, size_t cap)
{
    const char *p = strstr(text, "error_code");
    size_t      n = 0;
    if (p)
        for (p += 10; *p && strchr(" =:\"", *p); p++)
            ;
    for (; p && n + 1 < cap && *p != '.' && name_char(*p); p++)
        out[n++] = *p;
    out[n] = '\0';
}

int sh_sv2_read(const char *text, sh_sv2_line *l)
{
    static const struct {
        const char *text;
        int         why;
    } fail[] = {
        { "DnsResolutionFailed", SH_SV2_NO_NAME },
        { "InvalidCertificate", SH_SV2_BAD_KEY },
        { "InvalidKey", SH_SV2_BAD_KEY },
        { "HandshakeTimeout", SH_SV2_NOT_V2 },
        { "CodecError", SH_SV2_NOT_V2 },
        { "SocketClosed", SH_SV2_NOT_V2 },
    };
    const char *p;
    memset(l, 0, sizeof *l);
    if (strstr(text, "listening on 127.0.0.1:"))
        return SH_SV2_L_READY;
    if (strstr(text, "forwarding it to upstream"))
        return SH_SV2_L_SENT;
    if (strstr(text, "proxy config error")) {
        l->why = SH_SV2_BAD_ADDR;
        return SH_SV2_L_FAIL;
    }
    if (strstr(text, "Attempt ") && strstr(text, " failed for ")) {
        l->why = SH_SV2_NO_CONN;
        for (size_t i = 0; i < sizeof fail / sizeof *fail; i++)
            if (strstr(text, fail[i].text)) {
                l->why = fail[i].why;
                break;
            }
        return SH_SV2_L_FAIL;
    }
    if (strstr(text, "Reader error")) {
        l->why = SH_SV2_ENDED;
        return SH_SV2_L_FAIL;
    }
    if (!(p = strstr(text, "Received: ")))
        return SH_SV2_L_NONE;
    p += strlen("Received: ");
    if (!strncmp(p, "SubmitSharesSuccess(", 20)) {
        const char *c = strstr(p, "new_submits_accepted_count=");
        l->n          = c ? (unsigned)strtoul(c + 27, NULL, 10) : 1;
        return SH_SV2_L_ACCEPT;
    }
    if (!strncmp(p, "SubmitSharesError(", 18)) {
        refusal(p, l->code, sizeof l->code);
        return SH_SV2_L_REFUSE;
    }
    if (!strncmp(p, "OpenMiningChannelError(", 23) || !strncmp(p, "SetupConnectionError(", 21)) {
        l->why = SH_SV2_REFUSED;
        refusal(p, l->code, sizeof l->code);
        return SH_SV2_L_FAIL;
    }
    return SH_SV2_L_HEARD;
}
