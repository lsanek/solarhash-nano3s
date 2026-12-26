// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware for the Avalon Nano 3S – tests of the supply test (ADR-0056).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Zkouška zdroje bez PD: silný zdroj, jen Střední, pokles napětí, proud, výpadek během zkoušky,
 *     nový zdroj, uložení na flash a přepnutí režimu – proti napodobenému Nanu.
 */
#include "mm_cfgstore.h"
#include "mm_power.h"
#include "mm_telem.h"
#include "mm_vf.h"
#include "osif.h"
#include "sh_src.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int g_fail;
#define CHECK(c, what) \
    do { \
        int ok_ = (c); \
        printf("  %s: %s\n", ok_ ? "ok" : "FAIL", what); \
        g_fail += !ok_; \
    } while (0)

/* ---- the stub Nano: power grows with the rail, the supply sags over its own limit ---- */
static uint64_t st_now = 1000000;
static char     st_rec[32], st_meas[96];
static int      st_meas_commits;
static int      st_commits, st_budget, st_mode = -1, st_tune = 1, st_rail = 3300;
static int      st_idle = 27300, st_vin = 27300, st_tmax = 70, st_work = 1;
static int      st_limit_w = 200;    /* over it the input sags */
static int      st_max_w, st_dead_w; /* the most drawn; over st_dead_w the Nano goes off */

static int pin_w(void)
{
    if (st_mode == 1)
        return 95 + (st_rail - 3300) / 10; /* 26 mV = 2.6 W */
    if (st_mode == 2)
        return 133 + (st_rail - 3450) / 10;
    return 55;
}
static int vin_now(void)
{
    return pin_w() > st_limit_w ? st_idle * 90 / 100 : st_vin;
}

int mm_cfgstore_get(const char *sec, const char *key, char *buf, size_t cap)
{
    if (strcmp(sec, "solarhash"))
        return -1;
    const char *v = !strcmp(key, SH_SRC_KEY) ? st_rec
            : !strcmp(key, SH_SRC_MEAS_KEY)  ? st_meas
                                             : "";
    if (!v[0])
        return -1;
    snprintf(buf, cap, "%s", v);
    return 0;
}
int mm_cfgstore_commit(const char *sec, const char *const *keys, const char *const *vals, size_t n)
{
    if (n != 1 || strcmp(sec, "solarhash"))
        return -1;
    if (!strcmp(keys[0], SH_SRC_MEAS_KEY)) {
        snprintf(st_meas, sizeof st_meas, "%s", vals[0]);
        st_meas_commits++;
        return 0;
    }
    if (strcmp(keys[0], SH_SRC_KEY))
        return -1;
    snprintf(st_rec, sizeof st_rec, "%s", vals[0]);
    st_commits++;
    return 0;
}
void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    va_list a;
    (void)lvl;
    va_start(a, fmt);
    printf("     log: ");
    vprintf(fmt, a);
    printf("\n");
    va_end(a);
}
uint64_t osif_now_ms(void)
{
    return st_now;
}
void mm_power_sh_budget(uint16_t w)
{
    st_budget = w;
}
void mm_power_sh_mode(int m)
{
    st_mode = m;
    st_rail = m == 2 ? 3450 : 3300;
}
void mm_vf_set_volt_tune(uint8_t on)
{
    st_tune = on;
}
int mm_vf_set_volt(uint16_t v)
{
    st_rail = v;
    return 0;
}
void mm_vf_snapshot(mm_periph *p)
{
    memset(p, 0, sizeof *p);
    p->rail_mv    = (uint16_t)st_rail;
    p->ps_vout_mv = vin_now();
}
void mm_telem_get(mm_telem_t *t)
{
    memset(t, 0, sizeof *t);
    t->tmax    = st_tmax;
    t->pout_w  = pin_w();
    t->in_work = st_work;
    t->ghs_spd = st_work ? 3000.0 : 0.0;
}

static void source(const char *text)
{
    FILE *f = fopen(SH_SOURCE_FILE, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static const char *state(void)
{
    static char buf[256];
    FILE       *f = fopen(SH_SRC_STATE_FILE, "r");
    size_t      n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
    if (f)
        fclose(f);
    buf[n] = '\0';
    return buf;
}
static int in_state(const char *s)
{
    char want[32];
    snprintf(want, sizeof want, "\"state\":\"%s\"", s);
    return strstr(state(), want) != NULL;
}

static void run_s(int s)
{
    for (int i = 0; i < s; i++) {
        st_now += 1000;
        sh_src_tick();
        if (pin_w() > st_max_w)
            st_max_w = pin_w();
        if (st_dead_w && pin_w() > st_dead_w)
            return;
    }
}

/* seconds until the page says the state (and, for the test's own states, the level) */
static int run_to(const char *want, int level, int max_s)
{
    char n[16];
    snprintf(n, sizeof n, "\"n\":%d", level);
    for (int i = 0; i < max_s; i++) {
        run_s(1);
        if (in_state(want) && strstr(state(), n))
            return 1;
        if (st_dead_w && pin_w() > st_dead_w)
            return 0;
    }
    return 0;
}
#define LEVEL_S ((SH_SRC_WARM_MS + SH_SRC_SETTLE_MS + SH_SRC_HOLD_MS) / 1000 + 700)

/* as a start of the Nano: nothing held, the record stays */
static void start_nano(void)
{
    st_budget = 0;
    st_mode   = -1;
    st_tune   = 1;
    st_work   = 1;
    sh_src_restart();
}

static void supply_v(int mv, int limit_w, const char *rec)
{
    char line[32];
    st_idle = st_vin = mv;
    st_limit_w       = limit_w;
    snprintf(line, sizeof line, "plain %d\n", mv);
    source(line);
    snprintf(st_rec, sizeof st_rec, "%s", rec);
    start_nano();
}

int main(void)
{
    printf("== ADR-0056: a PD supply is left alone\n");
    source("pd 27800\n");
    run_s(600);
    CHECK(st_commits == 0 && st_mode == -1 && st_budget == 0 && !state()[0] && !sh_src_full(),
            "nothing happens");

    printf("== a strong supply without PD: both levels\n");
    supply_v(27300, 200, "");
    run_s(2);
    CHECK(in_state("warm") && st_mode == -1 && st_commits == 0, "3 minutes in Low first");
    run_s(SH_SRC_WARM_MS / 1000);
    CHECK(!strcmp(st_rec, "27300 try") && st_commits == 1, "\"try\" on the flash before the load");
    CHECK(st_mode == 1 && st_budget == SH_SRC_MID_BUDGET && st_tune == 1, "Mid for the test");
    run_s(SH_SRC_SETTLE_MS / 1000 + 2);
    CHECK(in_state("load") && st_tune == 0, "then the rail is ours");
    st_tune = 1;
    run_s(1);
    CHECK(st_tune == 0, "given back by someone else -> taken again on the next tick");
    run_s(8 * SH_SRC_STEP_MS / 1000);
    CHECK(in_state("hold") && pin_w() >= SH_SRC_LOAD_W && pin_w() < SH_SRC_LOAD_W + 4,
            "up to 111 W in steps and held");
    CHECK(run_to("settle", 2, LEVEL_S), "Mid passed: on to High");
    CHECK(!strcmp(st_rec, "27300 try2") && st_mode == 2 && st_budget == SH_SRC_FULL_BUDGET &&
                    st_tune == 1 && !sh_src_full(),
            "\"try2\" on the flash, High with the budget of a PD source");
    CHECK(run_to("hold", 2, LEVEL_S) && pin_w() >= SH_SRC_FULL_LOAD_W &&
                    pin_w() < SH_SRC_FULL_LOAD_W + 4,
            "up to 153 W and held");
    CHECK(run_to("full", 2, LEVEL_S) && !strcmp(st_rec, "27300 full") && st_commits == 3,
            "passed: stored, three writes in all");
    CHECK(sh_src_full() && st_budget == SH_SRC_FULL_BUDGET && st_mode == -1 && st_tune == 1,
            "everything as with PD: the user's mode, the PD budget, the regulation back");

    int idle, w1, v1, a1, r1, w2, v2, a2, r2;
    CHECK(sscanf(st_meas, "%d %d %d %d %d %d %d %d %d", &idle, &w1, &v1, &a1, &r1, &w2, &v2, &a2,
                  &r2) == 9 &&
                    idle == 27300 && r1 == 1 && r2 == 1 && w1 >= SH_SRC_PASS_W &&
                    w1 < SH_SRC_LOAD_W + 4 && w2 >= SH_SRC_FULL_PASS_W &&
                    w2 < SH_SRC_FULL_LOAD_W + 4 && v1 == 27300 && v2 == 27300 && a1 > 3900 &&
                    a1 < 4200 && a2 > 5500 && a2 < 5700,
            "both levels measured: W, lowest V, most A, passed");
    CHECK(st_meas_commits == 3, "values written three times: start, level 1, level 2");
    CHECK(strstr(state(), "\"m\":[[") && strstr(state(), ",27300,"), "the page gets them");

    printf("== the next start: the stored result, marked until it has run\n");
    start_nano();
    run_s(5);
    CHECK(strstr(state(), ",27300,") && strstr(state(), "\"m\":[["), "the values are back");
    CHECK(sh_src_full() && st_budget == SH_SRC_FULL_BUDGET && !strcmp(st_rec, "27300 fullb"),
            "everything at once, \"fullb\" meanwhile");
    st_work = 0;
    run_s(SH_SRC_CONFIRM_MS / 1000 + 5);
    st_work = 1;
    run_s(SH_SRC_CONFIRM_MS / 1000 - 5);
    CHECK(!strcmp(st_rec, "27300 fullb"), "standby does not prove it");
    run_s(10);
    CHECK(!strcmp(st_rec, "27300 full") && st_commits == 5, "15 min of mining: \"full\" again");

    printf("== switched off after 6 min (Libor 23. 12. 23:33): no new test, the values stay\n");
    supply_v(27300, 200, "27300 full");
    run_s(352);
    start_nano();
    run_s(5);
    CHECK(sh_src_full() && !strcmp(st_rec, "27300 fullc") && strstr(state(), ",27300,"),
            "everything at once, with the values");
    run_s(SH_SRC_CONFIRM_MS / 1000 + 5);
    CHECK(!strcmp(st_rec, "27300 full"), "15 min: \"full\" again");
    printf("== a restart the software asked for never counts\n");
    for (int i = 0; i < 5; i++) {
        sh_src_boot(0x0D);
        start_nano();
        run_s(60);
    }
    CHECK(sh_src_full() && !strcmp(st_rec, "27300 fullb"), "5 updates in a row: no test");
    supply_v(27300, 200, "27300 try");
    run_s(3);
    CHECK(in_state("warm"), "an update during the test: the test again, not Low");
    sh_src_boot(1);
    printf("== off twice before that (another, weaker supply of the same voltage): tested again\n");
    supply_v(27300, 200, "27300 fullc");
    run_s(2);
    CHECK(in_state("warm") && !sh_src_full() && st_budget == 0, "the test from the start");

    printf("== holds Mid, not High\n");
    supply_v(27300, 140, "");
    st_meas[0] = '\0';
    CHECK(run_to("mid", 2, 2 * LEVEL_S) && !strcmp(st_rec, "27300 mid"), "sags in High: Mid stays");
    CHECK(st_budget == SH_SRC_MID_BUDGET && st_mode == -1 && st_tune == 1 && !sh_src_full(),
            "the Mid budget, the rest given back");
    CHECK(sscanf(st_meas, "%d %d %d %d %d %d %d %d %d", &idle, &w1, &v1, &a1, &r1, &w2, &v2, &a2,
                  &r2) == 9 &&
                    r1 == 1 && r2 == 2 && v2 == 27300 * 90 / 100,
            "High failed on the sag, the lowest voltage kept");
    start_nano();
    run_s(5);
    CHECK(in_state("mid") && st_budget == SH_SRC_MID_BUDGET && !strcmp(st_rec, "27300 midb"),
            "the next start: Mid at once, no test");

    printf("== another supply (idle voltage 1 V off): tested again, and it is weak\n");
    st_idle = st_vin = 28300;
    source("plain 28300\n");
    st_limit_w = 100;
    start_nano();
    CHECK(run_to("low", 1, LEVEL_S) && !strcmp(st_rec, "28300 low"), "the input sags: Low only");
    CHECK(st_budget == 0 && st_mode == -1 && st_tune == 1, "everything given back");

    printf("== the Nano goes off during the Mid test\n");
    supply_v(28300, 200, "");
    st_dead_w = 100;
    run_to("low", 1, LEVEL_S);
    CHECK(!strcmp(st_rec, "28300 try"), "off with \"try\" on the flash");
    st_dead_w = 0;
    start_nano();
    run_s(3);
    CHECK(in_state("low") && !strcmp(st_rec, "28300 low") && st_budget == 0,
            "after the start that counts as a fail");

    printf("== the Nano goes off during the High test\n");
    supply_v(28300, 200, "");
    st_dead_w = 140;
    run_to("full", 2, 2 * LEVEL_S);
    CHECK(!strcmp(st_rec, "28300 try2"), "off with \"try2\" on the flash");
    st_dead_w = 0;
    start_nano();
    run_s(3);
    CHECK(in_state("mid") && !strcmp(st_rec, "28300 midb") && st_budget == SH_SRC_MID_BUDGET,
            "after the start: Mid, no second try of High");

    printf("== the button: again\n");
    sh_src_again();
    run_s(2);
    CHECK(in_state("warm"), "the test starts over");

    printf("== 24 V: Mid is tested, High would need more than the connector takes\n");
    supply_v(24000, 200, "");
    CHECK(run_to("mid", 1, LEVEL_S) && !strcmp(st_rec, "24000 mid"), "Mid, no High level");

    printf("== under 22.5 V: not tried\n");
    supply_v(20000, 200, "");
    int commits = st_commits;
    run_s(SH_SRC_WARM_MS / 1000 + 100);
    CHECK(in_state("weak") && st_budget == 0 && st_mode == -1 && st_commits == commits,
            "Low, nothing written");

    printf("== standby in the middle: no verdict\n");
    supply_v(27300, 200, "");
    run_s(SH_SRC_WARM_MS / 1000 + 100);
    st_work = 0;
    run_s(SH_SRC_LOST_MS / 1000 + 2);
    CHECK(in_state("aborted") && !strcmp(st_rec, "-") && st_budget == 0 && st_mode == -1,
            "interrupted: the record is cleared");
    supply_v(27300, 200, "");
    CHECK(run_to("load", 2, 2 * LEVEL_S), "(in the High test)");
    st_work = 0;
    run_s(SH_SRC_LOST_MS / 1000 + 2);
    CHECK(in_state("mid") && !strcmp(st_rec, "-") && st_budget == SH_SRC_MID_BUDGET &&
                    st_mode == -1 && st_tune == 1,
            "in the High test: Mid stays for now, both levels again after the next start");

    printf("== chip temperatures are not the test's business\n");
    supply_v(27300, 200, "");
    run_s((SH_SRC_WARM_MS + SH_SRC_SETTLE_MS) / 1000 + 60);
    st_tmax = 105; /* the factory's own thermal soft-off is at 113 */
    run_s(5);
    CHECK(in_state("load"), "Mid test goes on with hot chips");
    CHECK(run_to("full", 2, 2 * LEVEL_S), "both levels pass as with cool chips");
    st_tmax = 70;

    printf("== close to the current limit: no further step\n");
    supply_v(27000, 200, "");
    CHECK(run_to("load", 2, 2 * LEVEL_S), "(in the High test)");
    st_vin  = 26800; /* 151 W at 26.8 V is 5.63 A, the load target 153 W */
    st_rail = 3630;
    run_s(2);
    CHECK(in_state("hold") && st_rail == 3630, "151 W near 5.7 A: held, the rail stays");
    st_vin = 27300;

    printf("== asic_miner restarted during the test\n");
    supply_v(27300, 200, "");
    run_s(SH_SRC_WARM_MS / 1000 + 30);
    sh_src_respawn();
    CHECK(in_state("aborted") && st_mode == -1 && st_budget == 0, "Mid test: given back");
    supply_v(27300, 200, "");
    CHECK(run_to("settle", 2, 2 * LEVEL_S), "(in the High test)");
    sh_src_respawn();
    CHECK(in_state("mid") && st_mode == -1 && st_budget == SH_SRC_MID_BUDGET,
            "High test: Mid stays");

    printf("== over 5.7 A\n");
    sh_src     st;
    sh_src_out o;
    sh_src_start(&st, 27300, "", 0, &o);
    st.phase     = SH_SRC_HOLD;
    st.level     = 2;
    sh_src_in in = { .idle_mv = 27300,
        .vin_mv               = 26100,
        .pin_w                = 151,
        .mining               = 1,
        .rail_mv              = 3600 };
    for (int i = 1; i <= SH_SRC_BAD_TICKS; i++)
        sh_src_step(&st, &in, (uint64_t)i * 1000, &o);
    CHECK(st.phase == SH_SRC_DONE_MID && o.store == 'm', "151 W at 26.1 V: Mid stays");
    CHECK(o.store_meas && st.m[1].res == 2 && st.m[1].amax_ma == 5785 && st.m[1].vmin_mv == 26100,
            "... and the values say why");
    sh_src_meas_load(&st, "26000 1 2 3 1 4 5 6 1");
    CHECK(st.m[1].res == 2, "values of another supply are not taken");

    unlink(SH_SOURCE_FILE);
    unlink(SH_SRC_STATE_FILE);
    printf("test_sh_src: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
