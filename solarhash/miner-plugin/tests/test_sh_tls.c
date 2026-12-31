// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the HTTPS client for the pool's statistics against a local
 * TLS server (sh_tls.c, 0.8.10, ADR-0037). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test klienta https proti místnímu serveru: projde jen s důvěryhodným certifikátem na
 *     správné jméno, cizí certifikát a jiné jméno odmítne.
 *
 * run_tests.sh makes a test CA and a certificate for "localhost", starts openssl s_server -WWW
 * on PORT and runs: test_sh_tls PORT ca.pem other-ca.pem
 */
#include "sh_tls.h"

#include <stdio.h>
#include <stdlib.h>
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

static char *slurp(const char *p)
{
    static char buf[2][8192];
    static int  k;
    FILE       *f = fopen(p, "r");
    char       *b = buf[k++ & 1];
    size_t      n = f ? fread(b, 1, sizeof buf[0] - 1, f) : 0;
    if (f)
        fclose(f);
    b[n] = '\0';
    return b;
}

int main(int argc, char **argv)
{
    static char resp[20000];
    size_t      len = 0;
    const char *err = "";
    if (argc != 4) {
        fprintf(stderr, "usage: %s PORT ca.pem other-ca.pem\n", argv[0]);
        return 2;
    }
    int   port  = atoi(argv[1]);
    char *ca    = slurp(argv[2]);
    char *other = slurp(argv[3]);

    printf("== 0.8.10: HTTPS for the pool's statistics\n");
    int r = sh_tls_get("localhost", port, "/users/bc1qtest", ca, resp, sizeof resp, &len, &err);
    CHECK(r == 0 && !strncmp(resp, "HTTP/1.0 200", 12) && strstr(resp, "\"hashrate1m\""),
            "trusted certificate for localhost: the answer comes (%d %s, %zu B)", r, err, len);
    r = sh_tls_get("localhost", port, "/users/bc1qtest", NULL, resp, sizeof resp, &len, &err);
    CHECK(r == -1 && !strcmp(err, "tls verify"),
            "only the built-in roots: a test CA is not trusted (%s)", err);
    r = sh_tls_get("localhost", port, "/users/bc1qtest", other, resp, sizeof resp, &len, &err);
    CHECK(r == -1 && !strcmp(err, "tls verify"), "another CA: refused (%s)", err);
    r = sh_tls_get("127.0.0.1", port, "/users/bc1qtest", ca, resp, sizeof resp, &len, &err);
    CHECK(r == -1 && !strcmp(err, "tls verify"),
            "trusted CA but the certificate names another host: refused (%s)", err);
    r = sh_tls_get("localhost", 1, "/x", ca, resp, sizeof resp, &len, &err);
    CHECK(r == -1 && !strcmp(err, "connect"), "nobody listening: connect (%s)", err);
    r = sh_tls_get("nonexistent.invalid", port, "/x", ca, resp, sizeof resp, &len, &err);
    CHECK(r == -1 && !strcmp(err, "dns"), "unknown name: dns (%s)", err);
    r = sh_tls_get("localhost", port, "/users/bc1qtest", ca, resp, 64, &len, &err);
    CHECK(r == 0 && len == 63 && resp[63] == '\0',
            "a long answer is cut at the buffer, never past it");
    char longp[2100];
    snprintf(longp, sizeof longp, "/%02000d", 7); /* krok 242: a message to Signal is in the path */
    r = sh_tls_get("localhost", port, longp, ca, resp, sizeof resp, &len, &err);
    CHECK(r == 0 && len > 0, "a path of 2000 characters is sent whole (%s)", err);
    char toolong[4000];
    snprintf(toolong, sizeof toolong, "/%03900d", 7);
    r = sh_tls_get("localhost", port, toolong, ca, resp, sizeof resp, &len, &err);
    CHECK(r == -1 && !strcmp(err, "send"), "a longer one is refused, not cut (%s)", err);
    printf("test_sh_tls: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
