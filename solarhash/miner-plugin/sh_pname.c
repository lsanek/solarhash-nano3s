// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – long profile names, pure logic (0.8.14,
 * krok 76). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Dlouhá jména profilů: příkaz, kontrola UTF-8 a délky, soubor JSON.
 */
#include "sh_pname.h"

#include <stdio.h>
#include <string.h>

static const char SETS[] = "lmhb";

int sh_pname_ok(const char *s)
{
    int chars = 0;
    if (!s || !*s)
        return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; chars++) {
        int n = *p < 0x80             ? 1
                : (*p & 0xE0) == 0xC0 ? 2
                : (*p & 0xF0) == 0xE0 ? 3
                : (*p & 0xF8) == 0xF0 ? 4
                                      : 0;
        if (!n || (n == 1 && (*p < 0x20 || *p == 0x7F)) || (n == 2 && *p < 0xC2))
            return 0;
        for (int i = 1; i < n; i++)
            if ((p[i] & 0xC0) != 0x80)
                return 0;
        p += n;
    }
    return chars <= SH_PNAME_CHARS;
}

static int hexv(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* "b2" or "b2t1"; -> its length, 0 no key */
static int key(const char *p, int *idx)
{
    const char *s = p[0] ? strchr(SETS, p[0]) : NULL;
    if (!s || p[1] < '1' || p[1] > '0' + SH_PNAME_SLOTS)
        return 0;
    *idx = (int)(s - SETS) * SH_PNAME_SLOTS + (p[1] - '1');
    if (p[2] != 't')
        return 2;
    if (p[3] < '1' || p[3] > '0' + SH_PNAME_TUNED)
        return 0;
    *idx = SH_PNAME_PLACES + *idx * SH_PNAME_TUNED + (p[3] - '1');
    return 4;
}

int sh_pname_args(const char *args, int *idx, char *name, size_t cap)
{
    int i = 0, k = 0;
    if (!args || !*args)
        return SH_PNAME_READ;
    if (strlen(args) < 6)
        return -1;
    if (!strncmp(args, "del-", 4) && strlen(args) == 7 && args[6] == 't') {
        char one[5] = { args[4], args[5], 't', '1', 0 };
        if (!key(one, &i))
            return -1;
        if (idx)
            *idx = i;
        return SH_PNAME_DELT;
    }
    k = key(args + 4, &i);
    if (!strncmp(args, "del-", 4) && k && strlen(args) == 4 + (size_t)k) {
        if (idx)
            *idx = i;
        return SH_PNAME_DEL;
    }
    if (strncmp(args, "set-", 4) || !k || args[4 + k] != '-' || !name || !cap)
        return -1;
    const char *h = args + 5 + k;
    size_t      n = strlen(h);
    if (!n || n % 2 || n / 2 > SH_PNAME_BYTES || n / 2 >= cap)
        return -1;
    for (size_t j = 0; j < n / 2; j++) {
        int a = hexv(h[2 * j]), b = hexv(h[2 * j + 1]);
        if (a < 0 || b < 0)
            return -1;
        name[j] = (char)(a * 16 + b);
    }
    name[n / 2] = '\0';
    if (strlen(name) != n / 2 || !sh_pname_ok(name))
        return -1;
    if (idx)
        *idx = i;
    return SH_PNAME_SET;
}

int sh_pname_count(const sh_pname_list *l)
{
    int c = 0;
    for (int i = 0; l && i < SH_PNAME_N; i++)
        c += l->n[i][0] != '\0';
    return c;
}

void sh_pname_id(int i, char *out, size_t cap)
{
    int t = i - SH_PNAME_PLACES, p = t < 0 ? i : t / SH_PNAME_TUNED;
    int n = snprintf(out, cap, "%c%d", SETS[p / SH_PNAME_SLOTS % SH_PNAME_SETS],
            p % SH_PNAME_SLOTS + 1);
    if (t >= 0 && n > 0 && (size_t)n < cap)
        snprintf(out + n, cap - (size_t)n, "t%d", t % SH_PNAME_TUNED + 1);
}

int sh_pname_json(const sh_pname_list *l, char *buf, size_t cap)
{
    size_t m;
    int    first = 1;
    if (!l || !buf || cap < 32)
        return -1;
    m = (size_t)snprintf(buf, cap, "{\"v\":1,\"n\":{");
    for (int i = 0; i < SH_PNAME_N; i++) {
        char id[8];
        if (!l->n[i][0])
            continue;
        sh_pname_id(i, id, sizeof id);
        if (m + 10 >= cap)
            return -1;
        m += (size_t)snprintf(buf + m, cap - m, "%s\"%s\":\"", first ? "" : ",", id);
        first = 0;
        for (const char *p = l->n[i]; *p; p++) {
            if (m + 3 >= cap)
                return -1;
            if (*p == '"' || *p == '\\')
                buf[m++] = '\\';
            buf[m++] = *p;
        }
        if (m + 2 >= cap)
            return -1;
        buf[m++] = '"';
        buf[m]   = '\0';
    }
    if (m + 3 >= cap)
        return -1;
    snprintf(buf + m, cap - m, "}}");
    return 0;
}

int sh_pname_parse(const char *json, sh_pname_list *l)
{
    if (!l)
        return -1;
    memset(l, 0, sizeof *l);
    const char *p = json ? strstr(json, "\"n\":{") : NULL;
    if (!json || strncmp(json, "{\"v\":1,", 7) || !p)
        return -1;
    p += 5;
    while (*p == '"') {
        int  i;
        char tmp[SH_PNAME_BYTES + 1];
        int  w = key(p + 1, &i);
        if (!w || p[1 + w] != '"' || p[2 + w] != ':' || p[3 + w] != '"')
            goto junk;
        p += 4 + w;
        size_t k = 0;
        while (*p && *p != '"') {
            if (*p == '\\' && (p[1] == '"' || p[1] == '\\'))
                p++;
            if (k >= SH_PNAME_BYTES)
                goto junk;
            tmp[k++] = *p++;
        }
        if (*p != '"')
            goto junk;
        tmp[k] = '\0';
        if (!sh_pname_ok(tmp))
            goto junk;
        memcpy(l->n[i], tmp, k + 1);
        p++;
        if (*p == ',')
            p++;
    }
    if (strncmp(p, "}}", 2))
        goto junk;
    return 0;
junk:
    memset(l, 0, sizeof *l);
    return -1;
}
