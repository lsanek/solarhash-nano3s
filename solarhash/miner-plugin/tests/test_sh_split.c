// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – test of the split among pools, the logic and
 * the command (ADR-0068). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test rozdělení těžby: čtení procent, příkaz sh-split a jestli pooly dostanou, co mají.
 */
#include "api_plugin_cmds.h"
#include "sh_split.h"

#include "osif.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail;
#define CHECK(c, ...) \
    do { \
        int ok_ = (c); \
        g_fail += !ok_; \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

int sh_split_pct(const char *url, const char *user);

void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}
static uint64_t t_now = 1000;
uint64_t        osif_now_ms(void)
{
    return t_now;
}
int core_split_state(int pool, uint32_t *ping_ms)
{
    *ping_ms = 30 + (uint32_t)pool;
    return pool < 2;
}

/* a step every second; got: seconds each pool had */
static void run(sh_split_sched *s, const int *w, int secs, int *cur, double *got, int *changes)
{
    for (int t = 0; t < secs; t++) {
        int n = sh_split_next(s, w, 3, *cur, t_now);
        if (n != *cur && changes)
            (*changes)++;
        *cur = n;
        if (n >= 0)
            got[n]++;
        t_now += 1000;
    }
}

static void test_parse(void)
{
    static const char *const bad[] = { "", "70", "70-0000000a", "99-0000000a",
        "70-0000000a-20-0000000b", "70-0000000a-30-0000000a", "70-0000000A-30-0000000b",
        "0-0000000a-99-0000000b", "70-0000000a-30-0000000b-", "70-0000000a-30-000000b",
        "25-0000000a-25-0000000b-25-0000000c-25-0000000d", "070-0000000a-30-0000000b" };
    sh_split_cfg             c;
    char                     buf[SH_SPLIT_TEXT_CAP];
    int                      ok = 1;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        ok &= sh_split_parse(bad[i], &c) != 0 && c.n == 0;
    CHECK(ok, "refused: wrong sums, one pool, the same one twice, garbage");
    CHECK(sh_split_parse("off", &c) == 0 && !c.n, "off");
    CHECK(sh_split_parse("70-1a2b3c4d-30-0000000b", &c) == 0 && c.n == 2 &&
                    sh_split_of(&c, 0x1a2b3c4d) == 70 && sh_split_of(&c, 0xb) == 30 &&
                    !sh_split_of(&c, 5) && sh_split_format(&c, buf, sizeof buf) == 0 &&
                    !strcmp(buf, "70-1a2b3c4d-30-0000000b"),
            "70 / 30 there and back");
    CHECK(sh_split_parse("34-1a2b3c4d-33-0000000b-33-ffffffff", &c) == 0 &&
                    sh_split_format(&c, buf, sizeof buf) == 0,
            "three pools fit the text");
    /* the page counts the same number (web/tests/test_sh_cockpit.js) */
    uint32_t id = sh_split_id("stratum+tcp://pool.example:3333", "w1");
    CHECK(id == 0xee3da2e3u, "the id %08x", id);
}

static void test_sched(void)
{
    static const int w[4][3] = { { 70, 30, 0 }, { 99, 1, 0 }, { 34, 33, 33 }, { 50, 0, 50 } };
    for (int k = 0; k < 4; k++) {
        sh_split_sched s;
        double         got[3] = { 0 };
        int            cur = -1, ch = 0, ok = 1;
        memset(&s, 0, sizeof s);
        run(&s, w[k], 3600, &cur, got, &ch);
        for (int i = 0; i < 3; i++)
            ok &= got[i] / 36 > w[k][i] - 0.5 && got[i] / 36 < w[k][i] + 0.5;
        CHECK(ok && ch < 3600 / 5 + 2, "an hour of %d/%d/%d: %.1f %.1f %.1f %%, %d changes",
                w[k][0], w[k][1], w[k][2], got[0] / 36, got[1] / 36, got[2] / 36, ch);
        int r = sh_split_real(&s, 0, t_now);
        CHECK(r > w[k][0] * 10 - 15 && r < w[k][0] * 10 + 15, "the last 10 minutes: %d of 1000", r);
    }
    sh_split_sched s;
    double         got[3]  = { 0 };
    int            cur     = -1;
    const int      both[3] = { 70, 30, 0 }, one[3] = { 0, 30, 0 }, none[3] = { 0, 0, 0 };
    memset(&s, 0, sizeof s);
    run(&s, both, 60, &cur, got, NULL);
    CHECK(got[0] > 37 && got[0] < 47, "already in the first minute: %.0f / %.0f s", got[0], got[1]);
    while (cur != 0)
        run(&s, both, 1, &cur, got, NULL);
    memset(got, 0, sizeof got);
    run(&s, one, 600, &cur, got, NULL);
    CHECK(got[1] == 600, "the first pool fails: the other has all at once (%.0f s)", got[1]);
    memset(got, 0, sizeof got);
    run(&s, both, 600, &cur, got, NULL);
    CHECK(got[0] > 410 && got[0] < 430, "it is back: 70 %% again, nothing is caught up (%.0f s)",
            got[0]);
    run(&s, none, 5, &cur, got, NULL);
    CHECK(cur == -1, "no pool at all");
}

static void test_cmd(void)
{
    char         msg[128], a[SH_SPLIT_TEXT_CAP];
    mc_api_stats st;
    memset(&st, 0, sizeof st);
    st.npools       = 2;
    st.pool[0].url  = "stratum+tcp://a:1";
    st.pool[0].user = "x";
    st.pool[1].url  = "stratum+tcp://b:2";
    st.pool[1].user = "y";
    unlink(SH_SPLIT_FILE);
    CHECK(sh_split_setter(0, "", &st, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    !strcmp(msg, "SPLIT[off] P[0 -1 1 30;0 -1 1 31]"),
            "nothing set: %s", msg);
    CHECK(sh_split_setter(0, "60-00000001-30-00000002", &st, msg, sizeof msg, NULL) ==
                    MC_SET_ERR_ARG,
            "a wrong sum: %s", msg);
    snprintf(a, sizeof a, "70-%08x-30-%08x", sh_split_id("stratum+tcp://a:1", "x"),
            sh_split_id("stratum+tcp://b:2", "y"));
    CHECK(sh_split_setter(0, a, &st, msg, sizeof msg, NULL) == MC_SET_OK &&
                    access(SH_SPLIT_FILE, F_OK) == 0 &&
                    sh_split_pct("stratum+tcp://b:2", "y") == 30 &&
                    sh_split_pct("stratum+tcp://b:2", "z") == 0,
            "stored, the percent belongs to the address and the worker");
    sh_split_setter(0, NULL, &st, msg, sizeof msg, NULL);
    CHECK(!strcmp(msg, "SPLIT[on] P[70 -1 1 30;30 -1 1 31]"), "read: %s", msg);
    CHECK(!strpbrk(msg, ",\"\\|"), "nothing the API changes to \"?\" (mc_api_msg_safe): %s", msg);
    st.pool[1].user = "other";
    sh_split_setter(0, NULL, &st, msg, sizeof msg, NULL);
    CHECK(strstr(msg, "SPLIT[wait]") != NULL, "the pools of it do not run yet: %s", msg);
    CHECK(sh_split_setter(0, "off", &st, msg, sizeof msg, NULL) == MC_SET_OK &&
                    access(SH_SPLIT_FILE, F_OK) != 0 && !sh_split_pct("stratum+tcp://a:1", "x"),
            "off: %s", msg);
}

int main(void)
{
    test_parse();
    test_sched();
    test_cmd();
    printf("test_sh_split: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
