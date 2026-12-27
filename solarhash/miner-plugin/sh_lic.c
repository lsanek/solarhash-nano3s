// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the paid mode, the pure part (0.8.32,
 * ADR-0054). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Placený režim: rozbor faktury (bolt11), SHA-256, čtení JSON a seznam placených povelů.
 */
#include "sh_lic.h"

#include <stdio.h>
#include <string.h>

/* ---- SHA-256 (FIPS 180-4) --------------------------------------------------- */

static uint32_t rotr(uint32_t x, int n)
{
    return x >> n | x << (32 - n);
}

static void sha_block(uint32_t h[8], const uint8_t *p)
{
    static const uint32_t k[64] = { 0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b,
        0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
        0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6,
        0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d,
        0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585,
        0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
        0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa,
        0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    uint32_t              w[64], v[8];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 |
                (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t a = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ w[i - 15] >> 3;
        uint32_t b = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ w[i - 2] >> 10;
        w[i]       = w[i - 16] + a + w[i - 7] + b;
    }
    memcpy(v, h, sizeof v);
    for (int i = 0; i < 64; i++) {
        uint32_t s1 = rotr(v[4], 6) ^ rotr(v[4], 11) ^ rotr(v[4], 25);
        uint32_t ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
        uint32_t t1 = v[7] + s1 + ch + k[i] + w[i];
        uint32_t s0 = rotr(v[0], 2) ^ rotr(v[0], 13) ^ rotr(v[0], 22);
        uint32_t mj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
        memmove(v + 1, v, 7 * sizeof v[0]);
        v[4] += t1;
        v[0] = t1 + s0 + mj;
    }
    for (int i = 0; i < 8; i++)
        h[i] += v[i];
}

void sh_lic_sha256(const void *data, size_t n, uint8_t out[32])
{
    uint32_t       h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c,
              0x1f83d9ab, 0x5be0cd19 };
    const uint8_t *p    = data;
    uint8_t        tail[128];
    size_t         left = n;
    for (; left >= 64; left -= 64, p += 64)
        sha_block(h, p);
    size_t t = left < 56 ? 64 : 128;
    memset(tail, 0, sizeof tail);
    memcpy(tail, p, left);
    tail[left]    = 0x80;
    uint64_t bits = (uint64_t)n * 8;
    for (int i = 0; i < 8; i++)
        tail[t - 1 - i] = (uint8_t)(bits >> (8 * i));
    sha_block(h, tail);
    if (t == 128)
        sha_block(h, tail + 64);
    for (int i = 0; i < 32; i++)
        out[i] = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

int sh_lic_preimage_ok(const char *hex, const uint8_t hash[32])
{
    uint8_t pre[32], got[32];
    if (!hex || strlen(hex) != 64)
        return 0;
    for (int i = 0; i < 32; i++) {
        int a = hexval(hex[2 * i]), b = hexval(hex[2 * i + 1]);
        if (a < 0 || b < 0)
            return 0;
        pre[i] = (uint8_t)(a << 4 | b);
    }
    sh_lic_sha256(pre, sizeof pre, got);
    return !memcmp(got, hash, 32);
}

/* ---- bolt11 (BOLT #11: bech32 without the length limit) --------------------- */

static const char g_b32[] = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";

static uint32_t polymod(uint32_t c, int v)
{
    static const uint32_t gen[5] = { 0x3b6a57b2, 0x26508e6d, 0x1ea119fa, 0x3d4233dd, 0x2a1462b3 };
    uint32_t              top    = c >> 25;
    c                            = (c & 0x1ffffff) << 5 ^ (uint32_t)v;
    for (int i = 0; i < 5; i++)
        if (top >> i & 1)
            c ^= gen[i];
    return c;
}

/* "lnbc<digits>[munp]" -> msat */
static int hrp_msat(const char *hrp, size_t n, uint64_t *msat)
{
    uint64_t v = 0;
    size_t   i = 4;
    if (n < 5 || memcmp(hrp, "lnbc", 4))
        return -1;
    for (; i < n && hrp[i] >= '0' && hrp[i] <= '9'; i++) {
        if (v > 1000000000u)
            return -1;
        v = v * 10 + (uint64_t)(hrp[i] - '0');
    }
    if (i == 4 || i + 1 < n)
        return -1; /* no amount, or more than a multiplier */
    if (i == n) {
        *msat = v * 100000000000ull; /* whole bitcoins */
        return v <= 1000 ? 0 : -1;
    }
    switch (hrp[i]) {
    case 'm':
        *msat = v * 100000000ull;
        return 0;
    case 'u':
        *msat = v * 100000ull;
        return 0;
    case 'n':
        *msat = v * 100ull;
        return 0;
    case 'p':
        if (v % 10)
            return -1;
        *msat = v / 10;
        return 0;
    default:
        return -1;
    }
}

int sh_lic_bolt11(const char *pr, sh_lic_invoice *out)
{
    static const size_t sig_words = 104;
    uint8_t             w[SH_LIC_PR_CAP];
    char                low[SH_LIC_PR_CAP];
    size_t              n, sep = 0, nw = 0;
    int                 up = 0, lo = 0, have_hash = 0;

    if (!pr || !out || (n = strlen(pr)) < 20 || n >= sizeof low)
        return -1;
    for (size_t i = 0; i < n; i++) {
        char c = pr[i];
        up |= c >= 'A' && c <= 'Z';
        lo |= c >= 'a' && c <= 'z';
        low[i] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
        if (low[i] == '1')
            sep = i; /* the last '1' ends the readable part */
    }
    low[n] = '\0';
    if ((up && lo) || !sep || sep + 7 + sig_words > n)
        return -1;
    uint32_t c = 1;
    for (size_t i = 0; i < sep; i++)
        c = polymod(c, low[i] >> 5);
    c = polymod(c, 0);
    for (size_t i = 0; i < sep; i++)
        c = polymod(c, low[i] & 31);
    for (size_t i = sep + 1; i < n; i++) {
        const char *p = strchr(g_b32, low[i]);
        if (!p)
            return -1;
        w[nw] = (uint8_t)(p - g_b32);
        c     = polymod(c, w[nw++]);
    }
    if (c != 1)
        return -1;
    memset(out, 0, sizeof *out);
    out->expiry = 3600; /* BOLT #11 default */
    if (hrp_msat(low, sep, &out->msat))
        return -1;
    size_t end = nw - 6 - sig_words; /* words before the signature */
    if (end < 7)
        return -1;
    for (int i = 0; i < 7; i++)
        out->created = out->created << 5 | w[i];
    for (size_t i = 7; i + 3 <= end;) {
        int    tag = w[i];
        size_t len = (size_t)w[i + 1] << 5 | w[i + 2];
        i += 3;
        if (i + len > end)
            return -1;
        if (tag == 1 && len == 52) { /* 'p': 256 bits of payment hash */
            uint32_t acc  = 0;
            int      bits = 0, k = 0;
            for (size_t j = 0; j < len; j++) {
                acc = (acc << 5 | w[i + j]) & 0xfff;
                bits += 5;
                if (bits >= 8 && k < 32) {
                    bits -= 8;
                    out->hash[k++] = (uint8_t)(acc >> bits);
                }
            }
            have_hash = 1;
        } else if (tag == 6 && len <= 6) { /* 'x': expiry in seconds */
            uint32_t v = 0;
            for (size_t j = 0; j < len; j++)
                v = v << 5 | w[i + j];
            out->expiry = v;
        }
        i += len;
    }
    return have_hash ? 0 : -1;
}

/* ---- JSON: one member of the top object ------------------------------------- */

static const char *ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    return p;
}

/* past the string that starts at p (a '"'), NULL unfinished */
static const char *skip_str(const char *p)
{
    for (p++; *p; p++) {
        if (*p == '"')
            return p + 1;
        if (*p == '\\' && !*++p)
            break;
    }
    return NULL;
}

/* the value of "key" in the top object, NULL none */
static const char *member(const char *json, const char *key)
{
    size_t      kl    = strlen(key);
    int         depth = 0;
    const char *p     = json;
    if (!p)
        return NULL;
    while (*p) {
        if (*p == '"') {
            const char *e = skip_str(p);
            if (!e)
                return NULL;
            const char *after = ws(e);
            if (depth == 1 && *after == ':' && (size_t)(e - p) == kl + 2 && !memcmp(p + 1, key, kl))
                return ws(after + 1);
            p = e;
            continue;
        }
        if (*p == '{' || *p == '[')
            depth++;
        else if (*p == '}' || *p == ']')
            depth--;
        p++;
    }
    return NULL;
}

int sh_lic_json_str(const char *json, const char *key, char *out, size_t cap)
{
    const char *p = member(json, key);
    size_t      n = 0;
    if (!p || *p != '"' || !cap)
        return -1;
    for (p++; *p && *p != '"'; p++) {
        if (*p == '\\') {
            p++;
            if (*p != '/' && *p != '\\' && *p != '"')
                return -1;
        }
        if (n + 1 >= cap)
            return -1;
        out[n++] = *p;
    }
    if (*p != '"')
        return -1;
    out[n] = '\0';
    return 0;
}

int sh_lic_json_bool(const char *json, const char *key)
{
    const char *p = member(json, key);
    if (p && !strncmp(p, "true", 4))
        return 1;
    if (p && !strncmp(p, "false", 5))
        return 0;
    return -1;
}

int sh_lic_url_path(const char *url, char *path, size_t cap)
{
    static const char pre[] = "https://" SH_LIC_HOST "/";
    if (!url || !path || strncmp(url, pre, sizeof pre - 1))
        return -1;
    const char *p = url + sizeof pre - 2; /* from the '/' */
    size_t      n = strlen(p);
    if (n >= cap ||
            strspn(p, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_.-?=&") != n)
        return -1;
    memcpy(path, p, n + 1);
    return 0;
}

/* ---- the commands ----------------------------------------------------------- */

int sh_lic_args(const char *args, uint32_t *sats)
{
    if (!args || !*args)
        return SH_LIC_ARG_READ;
    if (!strcmp(args, "cancel"))
        return SH_LIC_ARG_CANCEL;
    if (!strcmp(args, "restore"))
        return SH_LIC_ARG_RESTORE;
    if (!strncmp(args, "buy-", 4)) {
        uint64_t    v = 0;
        const char *p = args + 4;
        size_t      n = strlen(p);
        if (!n || n > 9 || strspn(p, "0123456789") != n)
            return SH_LIC_ARG_BAD;
        for (; *p; p++)
            v = v * 10 + (uint64_t)(*p - '0');
        if (v < SH_LIC_MIN_SATS || v > SH_LIC_MAX_SATS)
            return SH_LIC_ARG_BAD;
        if (sats)
            *sats = (uint32_t)v;
        return SH_LIC_ARG_BUY;
    }
    return SH_LIC_ARG_BAD;
}

int sh_lic_paid_cmd(const sh_tune_req *r)
{
    if (!r)
        return 0;
    switch (r->kind) {
    case SH_TUNE_VOLT:
    case SH_TUNE_FREQ:
    case SH_TUNE_SAVE:
    case SH_TUNE_SLOT_STORE:
    case SH_TUNE_SLOT_EDIT:
    case SH_TUNE_SLOT_NAME: /* 0.8.33: the manual profiles are hidden without the paid mode */
    case SH_TUNE_SLOT_DROP:
    case SH_TUNE_TUNED:
    case SH_TUNE_CHIP_START:
        return 1;
    case SH_TUNE_SLOT_USE:
        return r->a != 0; /* "slot-use-0" = back to the factory settings */
    case SH_TUNE_CHIP:
        return r->b != 0; /* putting an offset back to 0 is free */
    case SH_TUNE_LIMIT:   /* ADR-0084: back to 138 W is free */
        return r->a > SH_TUNE_LIMIT_MIN;
    case SH_TUNE_GUARD:
        return r->a == 0; /* switching the power guard off */
    default:
        return 0;
    }
}
