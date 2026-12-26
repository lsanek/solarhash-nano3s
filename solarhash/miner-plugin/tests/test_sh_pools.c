// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – unit test of the list of pools kept in the Nano (sh_pools.c,
 * 0.8.9, ADR-0036).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test seznamu poolů – pole, příkazy set/del, soubor tam a zpět, největší soubor.
 */
#include "sh_pools.h"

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

static void hex(const char *s, char *out)
{
    for (; *s; s++, out += 2)
        sprintf(out, "%02x", (unsigned char)*s);
    *out = '\0';
}

static int setcmd(char *buf, size_t cap, int i, const char *u, const char *w, const char *p)
{
    char hu[600], hw[300], hp[300];
    hex(u, hu), hex(w, hw), hex(p, hp);
    return snprintf(buf, cap, "set-%d-%s-%s-%s", i, hu, hw, hp);
}

int main(void)
{
    static sh_pool_ent list[SH_POOLS_MAX], r[SH_POOLS_MAX];
    static char        cmd[1200], js[SH_POOLS_JSON_CAP];
    sh_pool_ent        e;
    int                op, idx;

    printf("== fields\n");
    CHECK(sh_pools_field_ok("stratum+tcp://stratum.ckpool.org:3333", 256) &&
                    sh_pools_field_ok("bc1qxy2.NanoDoma_2", 128) && sh_pools_field_ok("x", 128),
            "ordinary address, worker, password");
    const char *bad[] = { "", "a b", "a,b", "a'b", "a\"b", "a<b", "a>b", "a\\b", "a\tb", "é" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(!sh_pools_field_ok(bad[i], 128), "refused \"%s\"", bad[i]);

    printf("== commands\n");
    CHECK(sh_pools_parse_args("", &op, &idx, &e) == 0 && op == SH_POOLS_READ, "no args: read");
    setcmd(cmd, sizeof cmd, 4, "stratum+tcp://stratum.ckpool.org:3333", "bc1qtest.NanoDoma_2", "x");
    CHECK(sh_pools_parse_args(cmd, &op, &idx, &e) == 0 && op == SH_POOLS_SET && idx == 4 &&
                    !strcmp(e.url, "stratum+tcp://stratum.ckpool.org:3333") &&
                    !strcmp(e.user, "bc1qtest.NanoDoma_2") && !strcmp(e.pass, "x"),
            "set-4: %zu characters", strlen(cmd));
    CHECK(sh_pools_parse_args("del-8", &op, &idx, &e) == 0 && op == SH_POOLS_DEL && idx == 8,
            "del-8");
    char longu[300] = "stratum+tcp://";
    memset(longu + 14, 'a', 242);
    longu[256] = '\0';
    char longw[129], longp[129];
    memset(longw, 'w', 128), longw[128] = '\0';
    memset(longp, 'p', 128), longp[128] = '\0';
    setcmd(cmd, sizeof cmd, 1, longu, longw, longp);
    CHECK(sh_pools_parse_args(cmd, &op, &idx, &e) == 0 && strlen(e.url) == 256,
            "the longest entry (%zu characters of args, the API takes 4096)", strlen(cmd));
    const char *badc[] = { "del-0", "del-9", "del-1x", "set-1", "set-1-", "put-1", "set-9-41-41-41",
        "set-1-zz-41-41", "set-1-41-41-41" /* "A" is not stratum+tcp:// */ };
    for (size_t i = 0; i < sizeof badc / sizeof badc[0]; i++)
        CHECK(sh_pools_parse_args(badc[i], &op, &idx, &e) != 0, "refused %s", badc[i]);
    setcmd(cmd, sizeof cmd, 1, "stratum+tls://pool:443", "w", "x");
    CHECK(sh_pools_parse_args(cmd, &op, &idx, &e) != 0, "stratum+tls refused (the Nano cannot)");
    setcmd(cmd, sizeof cmd, 1,
            "stratum2+tcp://stratum.ckpool.org:3336/"
            "9anrRNhBh7869XtNnFcCuGBRZP51E635qGbu457J5kHdszhfRc3",
            "w", "x");
    CHECK(sh_pools_parse_args(cmd, &op, &idx, &e) == 0, "Stratum V2 with a key taken (0.10.0)");
    setcmd(cmd, sizeof cmd, 1, "stratum2+tcp://stratum.ckpool.org:3336", "w", "x");
    CHECK(sh_pools_parse_args(cmd, &op, &idx, &e) != 0, "Stratum V2 without a key refused");
    setcmd(cmd, sizeof cmd, 1, "stratum+tcp://pool:3333", "a,b", "x");
    CHECK(sh_pools_parse_args(cmd, &op, &idx, &e) != 0 && !e.url[0],
            "a comma in the worker refused");
    setcmd(cmd, sizeof cmd, 1, "stratum+tcp://pool:3333", "w", "");
    CHECK(sh_pools_parse_args(cmd, &op, &idx, &e) != 0, "no password refused (x will do)");
    CHECK(sh_pools_parse_args("set-1-737472-00-41", &op, &idx, &e) != 0, "a zero byte refused");

    printf("== the file\n");
    CHECK(sh_pools_json(list, js, sizeof js) == 0 &&
                    !strcmp(js, "{\"v\":1,\"p\":[null,null,null,null,null,null,null,null]}\n"),
            "empty: %s", js);
    snprintf(list[0].url, sizeof list[0].url, "stratum+tcp://stratum.ckpool.org:3333");
    snprintf(list[0].user, sizeof list[0].user, "bc1q.A");
    snprintf(list[0].pass, sizeof list[0].pass, "x");
    list[5] = list[0];
    snprintf(list[5].url, sizeof list[5].url, "stratum+tcp://eu.braiins.com:3333");
    CHECK(sh_pools_json(list, js, sizeof js) == 0 && sh_pools_parse(js, r) == 0 &&
                    !strcmp(r[5].url, "stratum+tcp://eu.braiins.com:3333") &&
                    !strcmp(r[0].user, "bc1q.A") && !r[1].url[0] && sh_pools_count(r) == 2,
            "there and back: %s", js);
    for (int i = 0; i < SH_POOLS_MAX; i++) {
        snprintf(list[i].url, sizeof list[i].url, "%s", longu);
        snprintf(list[i].user, sizeof list[i].user, "%s", longw);
        snprintf(list[i].pass, sizeof list[i].pass, "%s", longp);
    }
    CHECK(sh_pools_json(list, js, sizeof js) == 0 && sh_pools_parse(js, r) == 0 &&
                    sh_pools_count(r) == 8,
            "8 longest entries fit (%zu B)", strlen(js));
    const char *badf[] = { "", "garbage", "{\"v\":2,\"p\":[]}", "{\"v\":1,\"p\":[null]}",
        "{\"v\":1,\"p\":[{\"url\":\"x\",\"user\":\"w\",\"pass\":\"x\"},null,null,null,null,null,"
        "null,null]}" };
    for (size_t i = 0; i < sizeof badf / sizeof badf[0]; i++)
        CHECK(sh_pools_parse(badf[i], r) != 0 && sh_pools_count(r) == 0,
                "garbage: empty list (%zu)", i);
    printf("test_sh_pools: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
