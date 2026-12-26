// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the hash chip watchdog (sh_chip.c, sh_chip_core.c,
 * 0.7.2, ADR-0018). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test hlídače čipů: případ 4. 12. (čip 12), mrtvý čip, 11 čipů, Pohotovost, test Boost.
 *
 * Replays 4. 12.: chip 12 enumerated but without one valid nonce for 8 h (estats 07:08:
 * MW0 [688 671 692 716 689 708 678 721 670 690 698 0]). The core part runs against stubs of
 * core_miner (api_snapshot, the control channel) with Canaan's real op parser.
 */
#include "api_plugin_cmds.h"
#include "ctrl_cmds.h"
#include "sh_chip.h"
#include "sh_health.h"

#include "osif.h"

#include <stdio.h>
#include <string.h>

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        int ok_ = !!(cond); \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        if (!ok_) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

/* ---- the Nano: 12 chips, ~1.5 valid nonces per chip and minute (MW0 after 8.3 h ~700) ---- */
static struct {
    int      chips, dead, in_work, softoff, busy;
    uint64_t mw[SH_CHIP_MAX];
    uint64_t t; /* ms */
    int      offs, ons, refuse_on, refuse_off;
    int      cured_by_restart; /* a restart brings the dead chip back */
} N;

void api_snapshot(mc_api_stats *s, void *ctx)
{
    (void)ctx;
    memset(s, 0, sizeof *s);
    s->telem.in_work     = N.in_work && !N.softoff;
    s->telem.softoff_rsn = N.softoff ? 4 : 0;
    s->telem.chip_n[0]   = N.in_work && !N.softoff ? N.chips : 0;
    for (int i = 0; i < SH_CHIP_MAX; i++)
        s->telem.chip_mw[0][i] = N.mw[i];
}
int sh_auto_core_busy(void)
{
    return N.busy;
}
uint64_t osif_now_ms(void)
{
    return N.t;
}
void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}
int core_ctrl_send(mc_ctrl_cmd *cmd, mc_ctrl_ack *ack) /* not used: sh_chip_soft below */
{
    (void)cmd;
    (void)ack;
    return -1;
}

/* time passes: every chip but the dead one finds nonces */
static void run_ms(uint64_t ms)
{
    for (uint64_t x = 0; x < ms; x += 4000) {
        N.t += 4000;
        if (!N.in_work || N.softoff)
            continue;
        for (int i = 0; i < N.chips; i++)
            if (i + 1 != N.dead)
                N.mw[i] += (N.t / 4000 + (uint64_t)i) % 10 == 0 ? 1 : 0; /* 1.5 per minute */
    }
}
unsigned sh_chip_sleep(unsigned s)
{
    run_ms((uint64_t)s * 1000);
    return 0;
}
int sh_chip_soft(uint16_t op)
{
    if (op == CTRL_OP_SOFTOFF) {
        if (N.refuse_off)
            return -1;
        N.offs++;
        N.softoff = 1;
        return 0;
    }
    if (N.refuse_on) {
        N.refuse_on--;
        return -1;
    }
    N.ons++;
    N.softoff = 0;
    memset(N.mw, 0, sizeof N.mw); /* asic_miner starts anew */
    if (N.cured_by_restart)
        N.dead = 0;
    return 0;
}

/* the watchdog for ms of time, a look every 10 s */
static void watch(uint64_t ms)
{
    for (uint64_t x = 0; x < ms; x += SH_CHIP_PERIOD_MS) {
        run_ms(SH_CHIP_PERIOD_MS);
        sh_chip_core_tick(N.t);
    }
}
static const char *state(void)
{
    static char b[64];
    sh_chip_core_state(b, sizeof b);
    return b;
}
static void fresh(void)
{
    sh_health_clear(); /* every scenario on a day of its own */
    sh_chip_core_reset();
    memset(&N, 0, sizeof N);
    N.chips   = 12;
    N.in_work = 1;
    N.t       = 1000;
    for (int i = 0; i < 12; i++)
        N.mw[i] = 600 + (uint64_t)i;
}

int main(void)
{
    sh_chip_st st;
    uint64_t   mw[12];

    printf("== pure logic\n");
    memset(&st, 0, sizeof st);
    for (int i = 0; i < 12; i++)
        mw[i] = 700;
    CHECK(sh_chip_step(&st, 1000, 1, 12, mw) == SH_CHIP_NONE && st.n == 12,
            "first look: a window starts");
    for (int i = 0; i < 12; i++)
        mw[i] += 14;
    CHECK(sh_chip_step(&st, 2000, 1, 12, mw) == SH_CHIP_NONE,
            "14 nonces each: window not full yet");
    for (int i = 0; i < 12; i++)
        mw[i] += 1;
    CHECK(sh_chip_step(&st, 3000, 1, 12, mw) == SH_CHIP_NONE && st.base[0] == 715,
            "15 each, all working: a new window");
    for (int i = 0; i < 11; i++)
        mw[i] += 20;
    CHECK(sh_chip_step(&st, 4000, 1, 12, mw) == SH_CHIP_RESTART && st.bad_chip == 12 &&
                    st.restarts == 1,
            "chip 12 without a nonce while the others got 20: restart, chip 12");
    CHECK(sh_chip_step(&st, 5000, 1, 12, mw) == SH_CHIP_NONE, "right after: nothing (new window)");
    for (int i = 0; i < 11; i++)
        mw[i] += 20;
    CHECK(sh_chip_step(&st, 6000, 1, 12, mw) == SH_CHIP_NONE,
            "still dead within 10 min: no second restart yet");
    memset(&st, 0, sizeof st);
    for (int i = 0; i < 12; i++)
        mw[i] = 700;
    sh_chip_step(&st, 1000, 1, 12, mw);
    for (int i = 0; i < 12; i++)
        mw[i] = i == 3 ? 700 : 710;
    CHECK(sh_chip_step(&st, 2000, 1, 12, mw) == SH_CHIP_NONE,
            "chip 4 at 0 while the others got only 10: no verdict");
    for (int i = 0; i < 12; i++)
        mw[i] = 100;
    CHECK(sh_chip_step(&st, 3000, 1, 12, mw) == SH_CHIP_NONE && st.base[0] == 100,
            "counters restarted: new window");
    CHECK(sh_chip_step(&st, 4000, 0, 0, mw) == SH_CHIP_NONE && st.n == 0,
            "not mining: nothing judged");
    memset(&st, 0, sizeof st);
    CHECK(sh_chip_step(&st, 1000, 1, 11, mw) == SH_CHIP_NONE, "11 chips: waiting");
    CHECK(sh_chip_step(&st, 1000 + SH_CHIP_SHORT_MS - 1, 1, 11, mw) == SH_CHIP_NONE,
            "11 chips 30 s - 1 ms: waiting");
    CHECK(sh_chip_step(&st, 1000 + SH_CHIP_SHORT_MS, 1, 11, mw) == SH_CHIP_RESTART &&
                    st.bad_chip == 0,
            "11 chips for 30 s: restart (krok 90, was 3 min)");
    char d[48];
    CHECK(sh_chip_describe(&st, d, sizeof d) == 0 && !strcmp(d, " CHIPS[restart 1 chip 0]"),
            "describe: %s", d);

    printf("== 4. 12.: chip 12 enumerated, no nonce – a restart brings it back\n");
    fresh();
    N.dead             = 12;
    N.cured_by_restart = 1;
    watch(20 * 60000);
    CHECK(N.offs == 1 && N.ons == 1, "one restart: standby and back (%d / %d)", N.offs, N.ons);
    CHECK(!strcmp(state(), " CHIPS[ok]"), "all 12 work again: %s", state());

    printf("== the chip stays dead: 3 restarts 10 min apart, then the page asks to unplug\n");
    fresh();
    N.dead = 12;
    watch(15 * 60000);
    CHECK(N.offs == 1 && !strcmp(state(), " CHIPS[restart 1 chip 12]"),
            "first restart within 15 min: %s", state());
    watch(60 * 60000);
    CHECK(N.offs == 3 && N.ons == 3, "3 restarts in all (%d)", N.offs);
    CHECK(!strcmp(state(), " CHIPS[gave-up chip 12]"), "%s", state());
    watch(120 * 60000);
    CHECK(N.offs == 3, "no more restarts in 2 h (%d)", N.offs);

    printf("== nothing happens on a healthy Nano, in standby, during a Boost test\n");
    fresh();
    watch(6 * 3600000ull);
    CHECK(N.offs == 0 && !strcmp(state(), " CHIPS[ok]"), "6 h healthy: no restart (%d)", N.offs);
    fresh();
    N.dead    = 5;
    N.softoff = 1;
    watch(60 * 60000);
    CHECK(N.offs == 0, "standby (Libor's own): nothing judged");
    fresh();
    N.dead = 5;
    N.busy = 1;
    watch(60 * 60000);
    CHECK(N.offs == 0, "Boost test running: nothing judged");
    N.busy = 0;
    watch(15 * 60000);
    CHECK(N.offs == 1, "after the test: restart (%d)", N.offs);

    printf("== soft-on refused (cool-down): repeated until mm takes it\n");
    fresh();
    N.dead      = 12;
    N.refuse_on = 4;
    watch(15 * 60000);
    CHECK(N.offs == 1 && N.ons == 1 && N.refuse_on == 0 && !N.softoff,
            "on again after 4 refusals, mining");
    fresh();
    N.dead       = 12;
    N.refuse_off = 1;
    watch(15 * 60000);
    CHECK(N.offs == 0 && N.ons == 0 && !N.softoff,
            "standby refused: nothing switched, mining goes on");

    printf("== 11 chips after a start\n");
    fresh();
    N.chips            = 11;
    N.cured_by_restart = 0;
    watch(5 * 60000);
    CHECK(N.offs == 1, "restart after 3 min (%d)", N.offs);

    printf("== 0.7.3 (ADR-0021): the restarts are in the health record, 12 a day at most, also "
           "over restarts of the Nano\n");
    fresh();
    N.dead = 12;
    watch(80 * 60000);
    {
        sh_health h;
        sh_health_load(&h);
        CHECK(h.e[SH_H_CHIP].total == 3 && h.e[SH_H_CHIP_GAVE].total == 1 &&
                        strstr(h.e[SH_H_CHIP].detail, "chip 12"),
                "3 restarts and the give-up written (%ld, %ld: %s)", h.e[SH_H_CHIP].total,
                h.e[SH_H_CHIP_GAVE].total, h.e[SH_H_CHIP].detail);
    }
    for (int boot = 0; boot < 3; boot++) { /* the Nano restarted 3x: a new core_miner each */
        sh_chip_core_reset();
        watch(80 * 60000);
    }
    CHECK(N.offs == 12 && sh_health_count_today(SH_H_CHIP) == 12,
            "4 series of 3: 12 restarts today (%d)", N.offs);
    sh_chip_core_reset(); /* one more start of the Nano */
    watch(80 * 60000);
    CHECK(N.offs == 12 && strstr(state(), "gave-up"),
            "the 13th is not done: %s, the page asks to unplug", state());
    {
        char m[128]; /* 0.7.5: what mc_api_setter_run gives a setter (MC_API_SET_REASON_CAP) */
        CHECK(sh_health_setter(0, NULL, NULL, m, sizeof m, NULL) == MC_SET_INFO &&
                        strstr(m, " HEALTH[") && strstr(m, "chip 12/12") &&
                        strstr(m, " LAST[gave "),
                "sh-health read: %s", m);
        CHECK(sh_health_setter(0, "nonsense", NULL, m, sizeof m, NULL) == MC_SET_ERR_ARG,
                "sh-health nonsense: refused");
        CHECK(sh_health_setter(0, "clear", NULL, m, sizeof m, NULL) == MC_SET_OK &&
                        sh_health_count_today(SH_H_CHIP) == 0 && !strcmp(state(), " CHIPS[ok]"),
                "sh-health clear: counts 0, the watchdog starts anew (%s)", state());
        watch(15 * 60000);
        CHECK(N.offs == 13, "and restarts again (%d)", N.offs);
        CHECK(sh_health_reads(NULL) && sh_health_reads("") && !sh_health_reads("clear"),
                "read without an argument (port 4028 too), clear only over REST");
    }

    printf("== 0.8.19 krok 95: what asic_miner logged about the chips\n");
    {
        char        f[96];
        const char *log =
                "[..] asic_miner: enumerate -> 12 chip(s) (try 0)\n"
                "[..] asic_miner: CRC m:0 a:3 fsm_to:1 di_to:0 check_fail:0 start:0 glitch:0\n"
                "[..] asic_miner: enumerate -> 11 chip(s) (try 2)\n"
                "[..] asic_miner: board 0: 11 chips found, chip link running at 3125000 baud\n"
                "[..] asic_miner: CRC m:0 a:11 fsm_to:0 di_to:0 check_fail:16 start:0 glitch:0\n"
                "[..] asic_miner: CRC m:0 a:5 fsm_to:1 di_to:0 check_fail:0 start:0 glitch:0\n"
                "[..] asic_miner: ri error m:0 a:011\n";
        CHECK(sh_chip_log_facts(log, f, sizeof f) == 0 &&
                        !strcmp(f, " | enum 11 try 2 | crc c12x16 | ri c12"),
                "since the last enumeration: \"%s\"", f);
        CHECK(sh_chip_log_facts("nothing about chips\n", f, sizeof f) == 0 && !f[0],
                "nothing logged: \"\"");
        CHECK(sh_chip_log_facts(NULL, f, sizeof f) == 0 && !f[0], "no log: \"\"");
    }
    printf("test_sh_chip: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
