// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the list of pools kept in the Nano, pure
 * logic (0.8.9, ADR-0036, sh_pools.h).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Seznam poolů – kontrola polí, příkaz set/del, soubor JSON tam a zpět (testovaná logika).
 */
#include "sh_pools.h"
#include "sh_sv2.h"

#include <stdio.h>
#include <string.h>

int sh_pools_field_ok(const char *s, size_t max)
{
    size_t n = s ? strlen(s) : 0;
    if (!n || n > max)
        return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c <= 0x20 || c >= 0x7f || strchr(",'\"<>\\", (int)c))
            return 0;
    }
    return 1;
}

int sh_pools_ent_ok(const sh_pool_ent *e)
{
    sh_sv2_addr v2;
    return e && sh_pools_field_ok(e->url, SH_POOLS_URL_MAX) &&
            ((!strncmp(e->url, "stratum+tcp://", 14) && e->url[14]) ||
                    sh_sv2_url(e->url, &v2) == 1) &&
            sh_pools_field_ok(e->user, SH_POOLS_USER_MAX) &&
            sh_pools_field_ok(e->pass, SH_POOLS_PASS_MAX);
}

static int hexval(char c)
{
    return c >= '0' && c <= '9'    ? c - '0'
            : c >= 'a' && c <= 'f' ? c - 'a' + 10
            : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                   : -1;
}

/* hex up to the next '-' or the end -> out; returns the position after it, NULL on error */
static const char *unhex(const char *p, char *out, size_t cap)
{
    size_t n = 0;
    while (*p && *p != '-') {
        int h = hexval(p[0]), l = p[1] ? hexval(p[1]) : -1;
        if (h < 0 || l < 0 || n + 1 >= cap)
            return NULL;
        out[n++] = (char)(h << 4 | l);
        p += 2;
    }
    out[n] = '\0';
    return memchr(out, '\0', n) ? NULL : p;
}

int sh_pools_parse_args(const char *args, int *op, int *idx, sh_pool_ent *e)
{
    if (!op || !idx || !e)
        return -1;
    memset(e, 0, sizeof *e);
    *idx = 0;
    if (!args || !*args) {
        *op = SH_POOLS_READ;
        return 0;
    }
    int set = !strncmp(args, "set-", 4), del = !strncmp(args, "del-", 4);
    if ((!set && !del) || args[4] < '1' || args[4] > '0' + SH_POOLS_MAX)
        return -1;
    *idx = args[4] - '0';
    if (del) {
        *op = SH_POOLS_DEL;
        return args[5] ? -1 : 0;
    }
    *op           = SH_POOLS_SET;
    const char *p = args + 5;
    if (*p++ != '-' || !(p = unhex(p, e->url, sizeof e->url)) || *p++ != '-' ||
            !(p = unhex(p, e->user, sizeof e->user)) || *p++ != '-' ||
            !(p = unhex(p, e->pass, sizeof e->pass)) || *p || !sh_pools_ent_ok(e)) {
        memset(e, 0, sizeof *e);
        return -1;
    }
    return 0;
}

int sh_pools_json(const sh_pool_ent *list, char *buf, size_t cap)
{
    size_t o = 0;
    int    n;
    if (!list || !buf || !cap)
        return -1;
    n = snprintf(buf, cap, "{\"v\":1,\"p\":[");
    if (n < 0 || (size_t)n >= cap)
        return -1;
    o = (size_t)n;
    for (int i = 0; i < SH_POOLS_MAX; i++) {
        const sh_pool_ent *e = &list[i];
        /* the fields passed sh_pools_ent_ok: no quote, backslash nor control character */
        if (sh_pools_ent_ok(e))
            n = snprintf(buf + o, cap - o, "%s{\"url\":\"%s\",\"user\":\"%s\",\"pass\":\"%s\"}",
                    i ? "," : "", e->url, e->user, e->pass);
        else
            n = snprintf(buf + o, cap - o, "%snull", i ? "," : "");
        if (n < 0 || (size_t)n >= cap - o)
            return -1;
        o += (size_t)n;
    }
    n = snprintf(buf + o, cap - o, "]}\n");
    return n < 0 || (size_t)n >= cap - o ? -1 : 0;
}

/* "key":"value" from p on, value without quotes (as written by sh_pools_json) */
static const char *field(const char *p, const char *key, char *out, size_t cap)
{
    char k[16];
    snprintf(k, sizeof k, "\"%s\":\"", key);
    if (strncmp(p, k, strlen(k)))
        return NULL;
    p += strlen(k);
    const char *q = strchr(p, '"');
    if (!q || (size_t)(q - p) >= cap)
        return NULL;
    memcpy(out, p, (size_t)(q - p));
    out[q - p] = '\0';
    return q + 1;
}

int sh_pools_parse(const char *text, sh_pool_ent *list)
{
    sh_pool_ent r[SH_POOLS_MAX];
    const char *p;
    if (!list)
        return -1;
    memset(list, 0, sizeof *list * SH_POOLS_MAX);
    if (!text || strncmp(text, "{\"v\":1,\"p\":[", 12))
        return -1;
    memset(r, 0, sizeof r);
    p = text + 12;
    for (int i = 0; i < SH_POOLS_MAX; i++) {
        if (i && *p++ != ',')
            return -1;
        if (!strncmp(p, "null", 4)) {
            p += 4;
            continue;
        }
        if (*p++ != '{' || !(p = field(p, "url", r[i].url, sizeof r[i].url)) || *p++ != ',' ||
                !(p = field(p, "user", r[i].user, sizeof r[i].user)) || *p++ != ',' ||
                !(p = field(p, "pass", r[i].pass, sizeof r[i].pass)) || *p++ != '}' ||
                !sh_pools_ent_ok(&r[i]))
            return -1;
    }
    if (strncmp(p, "]}", 2))
        return -1;
    memcpy(list, r, sizeof r);
    return 0;
}

int sh_pools_count(const sh_pool_ent *list)
{
    int n = 0;
    for (int i = 0; list && i < SH_POOLS_MAX; i++)
        n += list[i].url[0] != '\0';
    return n;
}
