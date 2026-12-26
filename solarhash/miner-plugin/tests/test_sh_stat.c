// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – unit test of the hashrate history and the pool's statistics
 * (sh_stat.c, 0.8.7, ADR-0035). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test historie po hodinách (vzorky, energie, 48 h, soubor tam a zpět), dnů (energie,
 *     starty, 62 dní, 0.8.12) a statistik ckpool (adresa, odpověď HTTP, soubor pro stránku).
 */
#include "sh_stat.h"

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

#define H0 1796911200LL /* 2026-12-11 14:00 CET */

int main(void)
{
    static sh_stat_hist h, r;
    static char         js[SH_STAT_JSON_CAP];

    printf("== hours: samples, averages, energy\n");
    for (int m = 0; m < 60; m++)
        sh_stat_add(&h, H0, 60, 6550.0, 147.0, m == 30 ? 99 : 95);
    CHECK(h.count == 1 && h.h[0].n == 60 && h.h[0].tmax == 99,
            "one hour of 60 samples, hottest 99");
    CHECK(h.h[0].wh > 146.9 && h.h[0].wh < 147.1, "147 W for an hour = 147 Wh (%.2f)", h.h[0].wh);
    sh_stat_add(&h, H0 + 3600, 600, 6000.0, 140.0, 90);
    CHECK(h.count == 2 && h.h[1].wh > 4.66 && h.h[1].wh < 4.67,
            "a 10 min gap counts as 2 min, no energy out of nothing (%.2f Wh)", h.h[1].wh);
    sh_stat_add(&h, H0, 60, 1.0, 1.0, 1);
    CHECK(h.count == 2 && h.h[0].n == 60, "the clock went back: the past hour is not touched");
    sh_stat_add(&h, H0 + 2 * 3600, 60, -5.0, -1.0, 0);
    CHECK(h.count == 3 && h.h[2].ghs == 0 && h.h[2].wh == 0, "a bad reading counts as 0");

    printf("== 48 hours kept\n");
    memset(&h, 0, sizeof h);
    for (int i = 0; i < 60; i++)
        sh_stat_add(&h, H0 + (int64_t)i * 3600, 60, 6500.0 + i, 140.0, 90);
    CHECK(h.count == SH_STAT_HOURS && h.h[0].t == H0 + 12 * 3600 &&
                    h.h[SH_STAT_HOURS - 1].t == H0 + 59 * 3600,
            "60 hours in: the last 48 kept, oldest first");
    sh_stat_add(&h, H0 + 200 * 3600LL, 60, 6500.0, 140.0, 90);
    CHECK(h.count == 1 && h.h[0].t == H0 + 200 * 3600LL, "after a long off: only the new hour");

    printf("== the file: there and back\n");
    memset(&h, 0, sizeof h);
    for (int m = 0; m < 30; m++)
        sh_stat_add(&h, H0, 60, 6553.0, 147.3, 96);
    sh_stat_add(&h, H0 + 3600, 60, 6400.0, 146.0, 94);
    /* 0.8.8: 30 min at 6.55 TH/s seen by the pool = 30 x 60 x 6.55e12 / 2^32 difficulty */
    sh_stat_add_da(&h, 0);
    h.h[0].da = 30 * 60 * 6.55e12 / 4294967296.0;
    sh_stat_add_da(&h, 1490.0);
    CHECK(h.h[1].da == 1490.0 && h.h[0].sec == 1800 && h.h[1].sec == 60,
            "accepted difficulty goes into the current hour");
    CHECK(sh_stat_json(&h, H0 + 3660, js, sizeof js) == 0 &&
                    !strcmp(js,
                            "{\"v\":1,\"now\":1796914860,\"step\":60,\"h\":[[1796911200,30,"
                            "6553,1473,736,96,1800,6550],[1796914800,1,6400,1460,24,94,60,107]]}"
                            "\n"),
            "json: %s", js);
    CHECK(sh_stat_parse(js, &r) == 0 && r.count == 2 && r.h[0].n == 30 &&
                    (long)(r.h[0].ghs / 30) == 6553 && r.h[1].tmax == 94 && r.h[0].sec == 1800 &&
                    (long)(sh_stat_pool_ghs(&r.h[0]) + 0.5) == 6550,
            "parsed back, the pool's view too");
    sh_stat_hist old;
    CHECK(sh_stat_parse("{\"v\":1,\"now\":1,\"step\":60,\"h\":[[1796911200,30,6553,1473,736,96]]}",
                  &old) == 0 &&
                    old.count == 1 && old.h[0].sec == 0 && sh_stat_pool_ghs(&old.h[0]) == 0,
            "0.8.8 reads the file of 0.8.7 (no pool view for those hours)");
    sh_stat_add(&r, H0 + 3600, 60, 6400.0, 146.0, 94);
    CHECK(r.count == 2 && r.h[1].n == 2, "after a restart the hour goes on");
    const char *bad[] = { "", "garbage", "{\"v\":2,\"h\":[]}", "{\"v\":1,\"h\":[[1,2]]}",
        "{\"v\":1,\"h\":[[1796914800,1,1,1,1,1],[1796911200,1,1,1,1,1]]}", "{\"v\":1,\"h\":[" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        sh_stat_hist x = h;
        CHECK(sh_stat_parse(bad[i], &x) != 0 && x.count == h.count, "refused \"%s\"", bad[i]);
    }
    memset(&h, 0, sizeof h);
    for (int i = 0; i < SH_STAT_HOURS; i++)
        for (int m = 0; m < 60; m++) {
            sh_stat_add(&h, H0 + (int64_t)i * 3600, 60, 99999.0, 9999.0, 110);
            sh_stat_add_da(&h, 9e9);
        }
    CHECK(sh_stat_json(&h, H0, js, sizeof js) == 0 && strlen(js) < SH_STAT_JSON_CAP,
            "48 full hours with the largest numbers fit (%zu B)", strlen(js));
    CHECK(sh_stat_json(&h, H0, js, 100) != 0, "too small refused");

    printf("== 0.8.12: days – energy and starts\n");
#define D0 1796857200LL /* 2026-12-11 00:00 CET */
    memset(&h, 0, sizeof h);
    double e = sh_stat_add(&h, H0, 60, 6550.0, 147.0, 95);
    CHECK(e > 2.44 && e < 2.46, "sh_stat_add returns the energy it added (%.3f Wh)", e);
    CHECK(sh_stat_add(&h, H0 - 3600, 60, 1.0, 1.0, 1) == 0, "nothing taken -> 0 Wh");
    sh_stat_day_add(&h, D0, 0, 1);
    sh_stat_day_add(&h, D0, 147.0, 0);
    sh_stat_day_add(&h, D0, 3.5, 0);
    sh_stat_day_add(&h, D0 + 86400, 10.0, 1);
    sh_stat_day_add(&h, D0 + 86400, 0, 1);
    CHECK(h.dcount == 2 && h.d[0].starts == 1 && h.d[0].wh > 150.49 && h.d[0].wh < 150.51 &&
                    h.d[1].starts == 2 && h.d[1].wh == 10.0,
            "two days: energy summed, starts counted");
    sh_stat_day_add(&h, D0, 99.0, 5);
    CHECK(h.dcount == 2 && h.d[0].starts == 1, "the clock went back: the past day is not touched");
    sh_stat_day_add(&h, 0, 5.0, 1);
    sh_stat_day_add(&h, D0 + 86400, -5.0, -1);
    CHECK(h.dcount == 2 && h.d[1].wh == 10.0 && h.d[1].starts == 2, "bad input ignored");
    CHECK(sh_stat_json(&h, H0 + 60, js, sizeof js) == 0 &&
                    strstr(js, "]],\"d\":[[1796857200,1505,1],[1796943600,100,2]]}\n"),
            "json with days: %s", strstr(js, "\"d\"") ? strstr(js, "\"d\"") : js);
    CHECK(sh_stat_parse(js, &r) == 0 && r.count == 1 && r.dcount == 2 && r.d[0].t == D0 &&
                    r.d[0].starts == 1 && r.d[0].wh == 150.5 && r.d[1].starts == 2,
            "days parsed back");
    CHECK(sh_stat_parse("{\"v\":1,\"now\":1,\"step\":60,\"h\":[[1796911200,30,6553,1473,736,96,1800,6550]]}\n",
                  &r) == 0 && r.dcount == 0 && r.count == 1,
            "a file of 0.8.11 (no days) is read: no days");
    const char *badd[] = {
        "{\"v\":1,\"h\":[],\"d\":[[1796857200,1,1],[1796857200,1,1]]}",
        "{\"v\":1,\"h\":[],\"d\":[[1796857200,-1,1]]}",
        "{\"v\":1,\"h\":[],\"d\":[[1796857200,1]]}",
        "{\"v\":1,\"h\":[],\"d\":[[1796857200,1,1]]",
        "{\"v\":1,\"h\":[],\"d\":[[0,1,1]]}" };
    for (size_t i = 0; i < sizeof badd / sizeof badd[0]; i++) {
        sh_stat_hist x = h;
        CHECK(sh_stat_parse(badd[i], &x) != 0 && x.dcount == h.dcount, "refused \"%s\"", badd[i]);
    }
    memset(&h, 0, sizeof h);
    for (int i = 0; i < 70; i++)
        sh_stat_day_add(&h, D0 + (int64_t)i * 86400, 100.0 + i, 1);
    CHECK(h.dcount == SH_STAT_DAYS && h.d[0].t == D0 + 8 * 86400LL &&
                    h.d[SH_STAT_DAYS - 1].t == D0 + 69 * 86400LL,
            "70 days in: the last %d kept, oldest first", SH_STAT_DAYS);
    sh_stat_day_add(&h, D0 + 200 * 86400LL, 1.0, 1);
    CHECK(h.dcount == 1, "after a long off: only the new day");
    memset(&h, 0, sizeof h);
    for (int i = 0; i < SH_STAT_HOURS; i++)
        for (int m = 0; m < 60; m++) {
            sh_stat_add(&h, H0 + (int64_t)i * 3600, 60, 99999.0, 9999.0, 110);
            sh_stat_add_da(&h, 9e9);
        }
    for (int i = 0; i < SH_STAT_DAYS; i++)
        sh_stat_day_add(&h, D0 + (int64_t)i * 86400, 999999.0, 99999);
    CHECK(sh_stat_json(&h, H0, js, sizeof js) == 0 && strlen(js) < SH_STAT_JSON_CAP &&
                    sh_stat_parse(js, &r) == 0 && r.dcount == SH_STAT_DAYS,
            "48 full hours and %d full days fit and read back (%zu B of %d)", SH_STAT_DAYS,
            strlen(js), SH_STAT_JSON_CAP);

    printf("== the pool: ckpool address\n");
    char p[128];
    CHECK(sh_stat_ckpool_path("stratum+tcp://stratum.ckpool.org:3333",
                  "bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh.NanoDoma_2", p, sizeof p) == 0 &&
                    !strcmp(p, "/users/bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh"),
            "stratum.ckpool.org, address.worker -> %s", p);
    CHECK(sh_stat_ckpool_path("stratum+tcp://eusolo.ckpool.org:3333",
                  "bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh", p, sizeof p) == 0,
            "eusolo, address without a worker");
    CHECK(sh_stat_ckpool_path("ckpool.org:3333", "1BvBMSEYstWetqTFn5Au4m4GFg7xJaNVN2", p,
                  sizeof p) == 0,
            "a bare host and a legacy address");
    const char *nu[][2] = {
        { "stratum+tcp://pool.example:3333", "bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh" },
        { "stratum+tcp://evilckpool.org:3333", "bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh" },
        { "stratum+tcp://ckpool.org.evil.com:3333", "bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh" },
        { "stratum+tcp://stratum.ckpool.org:3333", "short.w" },
        { "stratum+tcp://stratum.ckpool.org:3333", "bc1q/../../etc/passwd" },
        { "stratum+tcp://stratum.ckpool.org:3333", "bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh x" }
    };
    for (size_t i = 0; i < sizeof nu / sizeof nu[0]; i++)
        CHECK(sh_stat_ckpool_path(nu[i][0], nu[i][1], p, sizeof p) != 0, "refused %s / %s",
                nu[i][0], nu[i][1]);

    printf("== the pool: HTTP answer\n");
    const char *ok = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n"
                     "{\n \"hashrate1m\": \"6.61T\",\n \"hashrate1hr\": \"6.5T\",\n \"lastshare\": "
                     "1796914800,\n \"workers\": 1,\n \"bestever\": 1234567,\n \"worker\": [{\n "
                     "\"workername\": \"bc1q.NanoDoma_2\"}]\n}\n";
    const char *b;
    size_t      bl;
    int         code;
    CHECK(sh_stat_http_body(ok, strlen(ok), &b, &bl, &code) == 0 && code == 200 && b[0] == '{' &&
                    b[bl - 1] == '}',
            "200 + JSON: body %zu B", bl);
    const char *nf = "HTTP/1.1 404 Not Found\r\n\r\nnope";
    CHECK(sh_stat_http_body(nf, strlen(nf), &b, &bl, &code) == -2 && code == 404, "404");
    const char *html = "HTTP/1.1 200 OK\r\n\r\n<html>{}</html>";
    CHECK(sh_stat_http_body(html, strlen(html), &b, &bl, &code) == -3, "HTML refused");
    const char *two = "HTTP/1.1 200 OK\r\n\r\n{\"a\":1}{\"b\":2}";
    CHECK(sh_stat_http_body(two, strlen(two), &b, &bl, &code) == -3, "two objects refused");
    const char *cut = "HTTP/1.1 200 OK\r\n\r\n{\"a\":\"x";
    CHECK(sh_stat_http_body(cut, strlen(cut), &b, &bl, &code) == -3, "cut answer refused");
    CHECK(sh_stat_http_body("garbage", 7, &b, &bl, &code) == -1, "no HTTP refused");

    printf("== the pool: the file for the page\n");
    static char out[SH_STAT_BODY_MAX + 512];
    char        wk[96];
    CHECK(sh_stat_worker("bc1qabc.NanoDoma_2", wk, sizeof wk) == 0 &&
                    !strcmp(wk, "bc1qabc.NanoDoma_2") &&
                    sh_stat_worker("bc1q-x_y.z", wk, sizeof wk) == 0,
            "0.8.8: this Nano's worker name");
    CHECK(sh_stat_worker("a\"b", wk, sizeof wk) != 0 && !wk[0] &&
                    sh_stat_worker("", wk, sizeof wk) != 0 &&
                    sh_stat_worker("a b", wk, sizeof wk) != 0,
            "0.8.8: a worker name with a quote, empty or with a space refused");
    CHECK(sh_stat_pool_json(SH_STAT_STATS_HOST, "bc1qabc", "bc1qabc.NanoDoma_2", 100, 160, "",
                  "{\"a\":1}", 7, out, sizeof out) == 0 &&
                    !strcmp(out,
                            "{\"v\":1,\"host\":\"eusolo.ckpool.org\",\"user\":\"bc1qabc\","
                            "\"worker\":\"bc1qabc.NanoDoma_2\","
                            "\"at\":100,\"try\":160,\"err\":\"\",\"data\":{\"a\":1}}\n"),
            "%s", out);
    CHECK(sh_stat_pool_json(SH_STAT_STATS_HOST, "", "", 0, 160, "not ckpool", NULL, 0, out,
                  sizeof out) == 0 &&
                    strstr(out, "\"err\":\"not ckpool\",\"data\":null}"),
            "not ckpool: data null");
    CHECK(sh_stat_pool_json(SH_STAT_STATS_HOST, "u", "", 0, 0, "", "{\"a\":", 5, out, sizeof out) ==
                            0 &&
                    strstr(out, "\"data\":null"),
            "a broken body is never put in the file");

    printf("== 0.8.10: redirect to https on ckpool.org only\n");
    {
        char        rh[64], rp[160];
        const char *r301 = "HTTP/1.1 301 Moved Permanently\r\nServer: nginx\r\n"
                           "Location: https://frsolo.ckpool.org/users/bc1qabc\r\n\r\n<html>";
        CHECK(sh_stat_redirect(r301, strlen(r301), rh, sizeof rh, rp, sizeof rp) == 0 &&
                        !strcmp(rh, "frsolo.ckpool.org") && !strcmp(rp, "/users/bc1qabc"),
                "12. 12.: eusolo -> https://frsolo.ckpool.org/users/.. (%s %s)", rh, rp);
        const char *low = "HTTP/1.0 302 Found\r\nlocation:https://ckpool.org/users/x\r\n\r\n";
        CHECK(sh_stat_redirect(low, strlen(low), rh, sizeof rh, rp, sizeof rp) == 0 &&
                        !strcmp(rh, "ckpool.org"),
                "header name in any case, no space, the bare domain");
        const char *bad[] = {
            "HTTP/1.1 301 X\r\nLocation: http://frsolo.ckpool.org/users/x\r\n\r\n",
            "HTTP/1.1 301 X\r\nLocation: https://evil.example/users/x\r\n\r\n",
            "HTTP/1.1 301 X\r\nLocation: https://ckpool.org.evil.example/users/x\r\n\r\n",
            "HTTP/1.1 301 X\r\nLocation: https://xckpool.org/users/x\r\n\r\n",
            "HTTP/1.1 301 X\r\nLocation: https://frsolo.ckpool.org:8443/users/x\r\n\r\n",
            "HTTP/1.1 301 X\r\nLocation: https://frsolo.ckpool.org/users/x?y=\"1\"\r\n\r\n",
            "HTTP/1.1 301 X\r\nLocation: https://frsolo.ckpool.org\r\n\r\n",
            "HTTP/1.1 200 OK\r\nLocation: https://frsolo.ckpool.org/users/x\r\n\r\n{}",
            "HTTP/1.1 301 X\r\nServer: n\r\n\r\nLocation: https://frsolo.ckpool.org/users/x\r\n",
            "HTTP/1.1 301 X\r\nLocation: https://FRSOLO.ckpool.org/users/x\r\n\r\n",
        };
        int refused = 0;
        for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
            refused +=
                    sh_stat_redirect(bad[i], strlen(bad[i]), rh, sizeof rh, rp, sizeof rp) == -1 &&
                    !rh[0];
        CHECK(refused == (int)(sizeof bad / sizeof bad[0]),
                "refused: plain http, other host, look-alike, port, quotes, no path, 200, "
                "Location in the body, upper case (%d/%zu)",
                refused, sizeof bad / sizeof bad[0]);
        CHECK(sh_stat_ckpool_host("eusolo.ckpool.org") && sh_stat_ckpool_host("ckpool.org") &&
                        !sh_stat_ckpool_host(".ckpool.org") &&
                        !sh_stat_ckpool_host("a..ckpool.org") &&
                        !sh_stat_ckpool_host("ckpool.org.") && !sh_stat_ckpool_host(NULL),
                "ckpool host names");
    }
    printf("test_sh_stat: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
