// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – the mm_miner side of sh-tune (sh_tune_mm.c) against stubs of
 * the SDK V/F calls it uses. Checks what reaches the SDK and that every safety path gives
 * the factory behaviour back (regulation on, calibration PLL, no chip offsets).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test ladění v mm_miner: co dojde do SDK a návrat do továrního stavu po každé pojistce.
 */
#include "ctrl_cmds.h"
#include "ctrl_args.h"
#include "sh_lic.h"
#include "sh_tune.h"
#include "miner_ipc.h"
#include "mm_telem.h"
#include "cali.h"
#include "board_desc.h"
#include "osif.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

board_desc_t    g_board;
osif_ipc_t     *g_ipc_asic_mm;
static int      st_tune = 1, st_volt, st_volt_rc, st_mode = 2, st_tmax = 90, st_pout = 120;
static int      st_mv, st_ma; /* krok 232: the meter in mV and mA, 0 = only whole watts */
static int      st_pd = 140, st_hold_n, st_ipc_n;
static uint16_t st_hold[ASIC_PLL_POINTS];
static int16_t  st_off[MINER_MAX_CHIPS];
static uint64_t st_now        = 1000000;
static char     st_store[160] = ""; /* [solarhash] tune_profile */
static int      st_commits, st_in_work = 1;
static char     st_boost[160]  = "";                    /* [solarhash] tune_boost */
static char     st_active[160] = "";                    /* 0.8.5 [solarhash] tune_active */
static char     st_slot[SH_TUNE_SLOTS + 1][160];        /* 0.8.5 [solarhash] tune_prof_1..5 */
static char     st_supply[160] = "strong";              /* ADR-0070 [solarhash] supply */
static char     st_limit[160];                          /* ADR-0084 [solarhash] boost_w */
static int      st_commit_rc;                           /* 0.8.5: != 0 = the flash write fails */
static char     st_set[3][SH_TUNE_SLOTS + 1][160];      /* ADR-0046 tune_p<set>_<n> */
static char     st_sact[3][160];                        /* ADR-0046 tune_act<set> */
static char     st_tuned[4][SH_TUNE_SLOTS + 1][6][160]; /* ADR-0051 tuned_<set>_<n>[_<2..5>] */
static char    *cfg_value(const char *key)
{
    if (!strncmp(key, "tuned_", 6) && key[6] >= '0' && key[6] <= '3' && key[7] == '_' &&
            key[8] >= '0' && key[8] <= '5' && !key[9])
        return st_tuned[key[6] - '0'][key[8] - '0'][1];
    if (!strncmp(key, "tuned_", 6) && key[7] == '_' && key[9] == '_' && key[10] >= '2' &&
            key[10] <= '5' && !key[11])
        return st_tuned[key[6] - '0'][key[8] - '0'][key[10] - '0'];
    if (!strncmp(key, "tune_p", 6) && key[6] >= '0' && key[6] <= '2' && key[7] == '_' &&
            key[8] >= '1' && key[8] <= '5' && !key[9])
        return st_set[key[6] - '0'][key[8] - '0'];
    if (!strncmp(key, "tune_act", 8) && key[8] >= '0' && key[8] <= '2' && !key[9])
        return st_sact[key[8] - '0'];
    if (!strcmp(key, "tune_profile"))
        return st_store;
    if (!strcmp(key, "tune_boost"))
        return st_boost;
    if (!strcmp(key, "tune_active"))
        return st_active;
    if (!strcmp(key, "supply"))
        return st_supply;
    if (!strcmp(key, "boost_w"))
        return st_limit;
    if (!strncmp(key, "tune_prof_", 10) && key[10] >= '1' && key[10] <= '5' && !key[11])
        return st_slot[key[10] - '0'];
    return NULL;
}
int mm_cfgstore_get(const char *sec, const char *key, char *buf, size_t cap)
{
    const char *v = cfg_value(key);
    if (strcmp(sec, "solarhash") || !v || !v[0])
        return -1;
    snprintf(buf, cap, "%s", v);
    return 0;
}
/* one commit = all its keys or none (as mm_cfgstore: one rename) */
int mm_cfgstore_commit(const char *sec, const char *const *keys, const char *const *vals, size_t n)
{
    if (st_commit_rc || !n || strcmp(sec, "solarhash"))
        return -1;
    for (size_t i = 0; i < n; i++)
        if (!cfg_value(keys[i]))
            return -1;
    for (size_t i = 0; i < n; i++)
        snprintf(cfg_value(keys[i]), 160, "%s", vals[i]);
    st_commits++;
    return 0;
}
static int st_src_again; /* ADR-0056: "src-test" reached the supply test */
static int st_src_full;  /* the supply without PD passed everything */
int        sh_src_full(void)
{
    return st_src_full;
}
void sh_src_again(void)
{
    st_src_again++;
}
uint64_t osif_now_ms(void)
{
    return st_now;
}
void mm_vf_set_volt_tune(uint8_t on)
{
    st_tune = on;
}
int mm_vf_set_volt(uint16_t v)
{
    if (st_volt_rc)
        return st_volt_rc;
    st_volt = v;
    return 0;
}
int mm_vf_hold_freq(uint16_t pll[ASIC_PLL_POINTS])
{
    memcpy(st_hold, pll, sizeof st_hold);
    st_hold_n++;
    return 1;
}
static int st_rail = 3632; /* 0.7.11: rail the factory regulation left (mm_vf_snapshot) */
void       mm_vf_snapshot(mm_periph *p)
{
    memset(p, 0, sizeof *p);
    p->rail_mv = (uint16_t)st_rail;
    p->ps_valid   = st_mv > 0;
    p->ps_vout_mv = (uint16_t)st_mv;
    p->ps_iout_ma = (uint16_t)st_ma;
}
uint8_t mm_workmode_running(void)
{
    return (uint8_t)st_mode;
}
uint16_t mm_power_budget(void)
{
    return (uint16_t)st_pd;
}
void mm_telem_get(mm_telem_t *t)
{
    memset(t, 0, sizeof *t);
    t->tmax    = st_tmax;
    t->pout_w  = st_pout;
    t->in_work = st_in_work;
    t->ghs_spd = st_in_work ? 6400.0 : 0.0;
}
int cali_resolve(const char *p, uint16_t n, uint8_t mode, int8_t l, cali_param *out, uint8_t *aged)
{
    (void)p;
    (void)n;
    (void)l;
    static const uint16_t start[3] = { 174, 302, 396 };
    memset(out, 0, sizeof *out);
    out->pll_start    = start[mode % 3];
    out->pll_interval = 20;
    out->max_pout     = (uint16_t)(mode == 0 ? 62 : mode == 1 ? 95 : 133);
    if (aged)
        *aged = 1;
    return 0;
}
osif_status_t osif_ipc_send(osif_ipc_t *h, uint32_t type, const void *data, int len)
{
    (void)h;
    if (type == MSG_ASIC_VF_CHIP && len == (int)sizeof(mc_asic_vf_chip)) {
        const mc_asic_vf_chip *v = data;
        memcpy(st_off, v->off_mhz, sizeof st_off);
        st_ipc_n++;
    }
    return OSIF_OK;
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

/* ADR-0046: the fan side (sh_fan_mm.c) */
static int st_pf_on, st_pf_mode, st_pf_fixed, st_pf_target; /* a running profile's fan */
static int st_fan_fixed, st_fan_target;                     /* the stored settings */
void       sh_fan_profile_get(uint8_t mode, int *fixed, int *target)
{
    int pf  = st_pf_on && st_pf_mode == mode;
    *fixed  = pf ? st_pf_fixed : st_fan_fixed;
    *target = pf ? st_pf_target : st_fan_target;
}
void sh_fan_profile_set(int on, uint8_t mode, int fixed, int target)
{
    st_pf_on     = on;
    st_pf_mode   = mode;
    st_pf_fixed  = fixed;
    st_pf_target = target;
}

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

static mc_set_result send(const char *args)
{
    struct mc_ctrl_cmd c;
    memset(&c, 0, sizeof c);
    c.op = CTRL_OP_SH_TUNE;
    if (ctrl_parse_cmd(CTRL_OP_SH_TUNE, args, &c) != 0)
        return MC_SET_ERR_ARG;
    return sh_tune_route(CTRL_OP_SH_TUNE, &c);
}
/* 0.7.1: settings right after a trip are refused for SH_TUNE_COOLDOWN_MS; the older checks
 * below send settings later than that */
static int cool(void)
{
    st_now += SH_TUNE_COOLDOWN_MS;
    return 0;
}
static int stamp(sh_tune_stamp *st)
{
    char  line[160];
    FILE *f = fopen(SH_TUNE_STAMP_FILE, "r");
    if (!f)
        return -1;
    int ok = fgets(line, sizeof line, f) != NULL;
    fclose(f);
    return ok ? sh_tune_stamp_parse(line, st) : -1;
}
/* a trip of 105 degC; the V/F tick runs every second, so the next tick follows at once */
static void trip105(void)
{
    st_tmax = 105;
    sh_tune_tick();
    st_tmax = 90;
    st_now += 1000;
    sh_tune_tick();
}
static int factory(void)
{
    for (int i = 0; i < MINER_MAX_CHIPS; i++)
        if (st_off[i])
            return 0;
    return st_tune == 1;
}

static int profiles_has(const char *what)
{
    char  buf[8192] = "";
    FILE *f         = fopen(SH_TUNE_PROFILES_FILE, "r");
    if (!f)
        return 0;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    return strstr(buf, what) != NULL;
}
/* ticks every second for s seconds */
static void run_s(int s)
{
    for (int i = 0; i < s; i++) {
        st_now += 1000;
        sh_tune_tick();
    }
}

/* 0.8.33: the paid mode as core_miner publishes it */
static void paid(int on)
{
    FILE *f = fopen(SH_LIC_FILE, "w");
    if (f) {
        fprintf(f, "{\"v\":1,\"unlocked\":%s,\"state\":\"idle\"}\n", on ? "true" : "false");
        fclose(f);
    }
}
/* ADR-0055: the power driver's note about the supply, NULL = none */
static void supply(const char *line)
{
    if (!line) {
        unlink(SH_SOURCE_FILE);
        return;
    }
    FILE *f = fopen(SH_SOURCE_FILE, "w");
    if (f) {
        fprintf(f, "%s\n", line);
        fclose(f);
    }
}
static int offsets_are(int chip12)
{
    return st_off[11] == chip12;
}

/* ADR-0067 (Libor 24. 12. 8:47: "chci aby bylo možno mít vice laděných pod jedním profilem") */
static void test_more_tuned(void)
{
    printf("== ADR-0067: more tuned ones under one profile\n");
    st_mode = 2;
    st_rail = 3650;
    st_tmax = 90;
    st_pout = 120;
    supply("pd 27800");
    paid(1);
    send("off");
    send("boost-on");
    cool();
    CHECK(send("volt-3730") == MC_SET_OK && send("freq-430") == MC_SET_OK &&
                    send("slot-store-4-t-41") == MC_SET_OK,
            "a profile");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(send("tuned-new") == MC_SET_OK &&
                    profiles_has("\"b4\":[1,0,0,0,0,0,0,0,0,0,0,0,0,3730]") && offsets_are(0),
            "a tuning starts: a new one that runs as the profile does");
    CHECK(send("tuned-done") == MC_SET_OK && !profiles_has("\"b4"), "it changed nothing: gone");
    send("tuned-new");
    CHECK(send("chip-12-8") == MC_SET_OK && send("tuned-keep") == MC_SET_OK &&
                    send("tuned-done") == MC_SET_OK && send("tuned-back") == MC_SET_OK &&
                    profiles_has("\"b4\":[1,0,0,0,0,0,0,0,0,0,0,0,8,3730]"),
            "it found something: stays");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(send("tuned-new") == MC_SET_OK &&
                    profiles_has("\"b4\":[0,0,0,0,0,0,0,0,0,0,0,0,8,3730],\"b4-2\":[1,") &&
                    offsets_are(8),
            "a second tuning: the first one stays, what runs does not change");
    CHECK(send("tuned-done") == MC_SET_OK &&
                    profiles_has("\"b4\":[1,0,0,0,0,0,0,0,0,0,0,0,8,3730]"),
            "nothing better: the first one is on again");
    send("tuned-new");
    CHECK(send("chip-12-0") == MC_SET_OK && send("chip-3-6") == MC_SET_OK &&
                    send("tuned-keep") == MC_SET_OK && send("tuned-done") == MC_SET_OK &&
                    profiles_has("\"b4\":[0,0,0,0,0,0,0,0,0,0,0,0,8,3730],"
                                 "\"b4-2\":[1,0,0,6,0,0,0,0,0,0,0,0,0,3730]") &&
                    profiles_has("\"nth\":2,\"on\":1") && st_tuned[3][4][2][0],
            "two of them, the second runs");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(send("tuned-on-b4-1") == MC_SET_OK, "the first one again");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(offsets_are(8) && st_off[2] == 0 && profiles_has("\"b4\":[1,") &&
                    profiles_has("\"b4-2\":[0,"),
            "it runs, the other is off");
    CHECK(send("tuned-off-b4-2") == MC_SET_OK && profiles_has("\"b4\":[1,") && offsets_are(8),
            "off for the one that is off: nothing");
    CHECK(send("tuned-off-b4-1") == MC_SET_OK, "off");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(offsets_are(0) && st_off[2] == 0 && profiles_has("\"b4\":[0,") &&
                    profiles_has("\"b4-2\":[0,"),
            "the profile as it was saved, both stay");
    CHECK(send("tuned-new") == MC_SET_OK && send("tuned-new") == MC_SET_OK &&
                    send("tuned-new") == MC_SET_OK && send("tuned-new") == MC_SET_ERR_STATE &&
                    profiles_has("\"b4-5\":[1,"),
            "five at most");
    CHECK(send("tuned-done") == MC_SET_OK && !profiles_has("\"b4-5\""),
            "the same one twice: one goes");
    CHECK(send("tuned-drop-b4-2") == MC_SET_OK && !profiles_has("\"b4-2\"") &&
                    profiles_has("\"b4\":[0,") && !strcmp(st_tuned[3][4][2], "none"),
            "deleted alone, the numbers of the others stay");
    CHECK(send("tuned-on-b4-2") == MC_SET_ERR_ARG && send("tuned-on-b5-1") == MC_SET_ERR_ARG,
            "one that is not there");
    st_commit_rc = 1;
    CHECK(send("tuned-on-b4-1") == MC_SET_ERR_HW && !profiles_has("\"b4\":[1,"), "a flash error");
    st_commit_rc = 0;
    CHECK(send("slot-drop-4") == MC_SET_OK && !profiles_has("\"b4") &&
                    !strcmp(st_tuned[3][4][1], "none"),
            "a deleted profile takes all of them with it");
    send("off");
}

/* ADR-0101 (Libor 29. 12. 23:29: Low took 145 W): Low's tuned profile ran the point of the Boost's
 * tuned one, the two shared one copy */
static void test_own_tuned(void)
{
    printf("== ADR-0101: every mode runs its own tuned profile\n");
    supply("pd 27800");
    paid(1);
    st_tmax = 80;
    st_pout = 60;
    st_mode = 0;
    st_rail = 3300;
    send("off");
    cool();
    sh_tune_tick();
    CHECK(send("volt-3340") == MC_SET_OK && send("freq-200") == MC_SET_OK, "manual tuning in Low");
    run_s(30);
    CHECK(send("slot-store-1-t-4c") == MC_SET_OK, "Low: a profile, 3340 mV 200 MHz");
    run_s(30);
    CHECK(send("tuned-new") == MC_SET_OK && send("chip-3-6") == MC_SET_OK &&
                    send("tuned-keep") == MC_SET_OK && send("tuned-done") == MC_SET_OK,
            "Low: its tuned chips");
    st_mode = 2;
    st_rail = 3650;
    st_pout = 120;
    sh_tune_tick();
    send("boost-on");
    cool();
    CHECK(send("volt-3756") == MC_SET_OK && send("freq-408") == MC_SET_OK, "manual tuning, Boost");
    run_s(300);
    CHECK(send("slot-store-4-t-42") == MC_SET_OK, "Boost: a profile, 3756 mV 408 MHz");
    run_s(30);
    CHECK(send("tuned-new") == MC_SET_OK && send("chip-12-8") == MC_SET_OK &&
                    send("tuned-keep") == MC_SET_OK && send("tuned-done") == MC_SET_OK,
            "Boost: its tuned chips");
    run_s(30);
    st_mode = 0;
    st_rail = 3300;
    st_pout = 60;
    CHECK(send("slot-store-2-t-58") == MC_SET_ERR_STATE,
            "Low was just chosen, the Boost's point still runs: not stored into Low");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 900);
    CHECK(st_volt == 3340 && st_hold[0] == 200 && st_off[2] == 6 && st_off[11] == 0,
            "Boost -> Low: Low's own point (%d mV, %d MHz, chip 3 %+d, chip 12 %+d)", st_volt,
            st_hold[0], st_off[2], st_off[11]);
    st_mode = 2;
    st_rail = 3650;
    st_pout = 120;
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 900);
    CHECK(st_volt == 3756 && st_hold[0] == 408 && st_off[2] == 0 && st_off[11] == 8,
            "Low -> Boost: the Boost's own point (%d mV, %d MHz, chip 3 %+d, chip 12 %+d)", st_volt,
            st_hold[0], st_off[2], st_off[11]);
    send("slot-l-drop-1");
    send("slot-drop-4");
    send("off");
    st_rail = 3632;
}

/* ADR-0101 (Libor 30. 12.): Low, Mid, High and the Boost, each with its tuned chips on or off, every
 * one switched to every other, also through a third one that did not get to its profile */
static const struct {
    int  mode, boost, volt, mhz, chip, off;
    char letter;
} g_mx[4] = { { 0, 1, 3340, 200, 3, 6, 'l' }, { 1, 1, 3470, 300, 5, 4, 'm' },
    { 2, 0, 3650, 390, 7, -6, 'h' }, { 2, 1, 3756, 408, 12, 8, 'b' } };

static void mx_go(int i)
{
    st_mode = (uint8_t)g_mx[i].mode;
    st_rail = 3300;
    if (g_mx[i].mode == 2)
        send(g_mx[i].boost ? "boost-on" : "boost-off");
    run_s(2);
}

static int mx_runs(int i, int tuned)
{
    int ok = st_tune == 0 && st_volt == g_mx[i].volt && st_hold[0] == g_mx[i].mhz;
    for (int c = 0; c < SH_TUNE_CHIPS; c++)
        ok = ok && st_off[c] == (tuned && c == g_mx[i].chip - 1 ? g_mx[i].off : 0);
    return ok;
}

static void test_matrix(void)
{
    char a[48];
    int  bad = 0, n = 0, made = 1;
    printf("== ADR-0101: every mode to every other, tuned on and off\n");
    supply("pd 27800");
    paid(1);
    st_tmax = 80;
    st_pout = 60;
    for (int i = 0; i < 4; i++) {
        mx_go(i);
        send("off");
        cool();
        snprintf(a, sizeof a, "volt-%d", g_mx[i].volt);
        made = made && send(a) == MC_SET_OK;
        snprintf(a, sizeof a, "freq-%d", g_mx[i].mhz);
        made = made && send(a) == MC_SET_OK;
        run_s(400);
        made = made && send("slot-store-5-t-4d") == MC_SET_OK;
        run_s(30);
        snprintf(a, sizeof a, "chip-%d-%d", g_mx[i].chip, g_mx[i].off);
        made = made && send("tuned-new") == MC_SET_OK && send(a) == MC_SET_OK &&
                send("tuned-keep") == MC_SET_OK && send("tuned-done") == MC_SET_OK;
    }
    CHECK(made, "a profile and its tuned chips in Low, Mid, High and the Boost");
    for (int mask = 0; mask < 16; mask++) {
        for (int i = 0; i < 4; i++) {
            mx_go(i);
            run_s(1200);
            snprintf(a, sizeof a, "tuned-%s-%c5-1", mask >> i & 1 ? "on" : "off", g_mx[i].letter);
            send(a);
            run_s(1200);
        }
        for (int from = 0; from < 4; from++)
            for (int to = 0; to < 4; to++)
                for (int via = -1; via < 4; via++) {
                    if (from == to || via == from || via == to)
                        continue;
                    mx_go(from);
                    run_s(1200);
                    int ok = mx_runs(from, mask >> from & 1);
                    if (via >= 0)
                        mx_go(via);
                    mx_go(to);
                    run_s(1200);
                    ok = ok && mx_runs(to, mask >> to & 1);
                    n++;
                    bad += !ok;
                    if (!ok && bad < 6)
                        printf("     tuned %x, %d -> (%d) -> %d: %d mV %d MHz\n", (unsigned)mask,
                                from, via, to, st_volt, st_hold[0]);
                }
    }
    CHECK(!bad && n == 16 * 12 * 3, "%d switches, %d ran a point of another mode", n, bad);
    for (int i = 0; i < 4; i++) {
        mx_go(i);
        send("slot-drop-5");
    }
    send("off");
    st_mode = 2;
    st_rail = 3632;
}

/* 0.8.33 (Libor 22. 12.: "v neplaceném režimu může jet buď tovární nastavení nebo nějaký uložený
 * automatický boost") */
static void test_free(void)
{
    printf("== 0.8.33: without the paid mode no manual profile runs or is listed\n");
    st_mode = 2;
    st_rail = 3650;
    st_tmax = 90;
    st_pout = 120;
    send("off");
    send("boost-on");
    cool();
    CHECK(send("volt-3730") == MC_SET_OK && send("freq-430") == MC_SET_OK &&
                    send("chip-12-20") == MC_SET_OK && send("slot-store-1-g-41") == MC_SET_OK &&
                    !strcmp(st_active, "1") && offsets_are(20),
            "paid: a manual profile with a chip offset is stored and runs");
    CHECK(profiles_has("\"active\":1") && !profiles_has("\"locked\""), "the page gets it");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(send("tuned-keep") == MC_SET_OK && profiles_has("\"tuned\":{\"set\":3,\"slot\":1,") &&
                    profiles_has("]}}\n"),
            "its tuned chips are in the list for the page (lost until 0.8.32)");
    CHECK(send("chip-3-12") == MC_SET_OK && send("tuned-keep") == MC_SET_OK &&
                    profiles_has("\"toff\":{\"1\":[0,0,12,0,0,0,0,0,0,0,0,20]},") &&
                    profiles_has("\"tall\":{\"b1\":[1,0,0,12,0,0,0,0,0,0,0,0,20,3730]}}\n"),
            "0.8.48: and what an edit of the place starts with");
    CHECK(send("slot-edit-1") == MC_SET_OK && profiles_has("\"toff\":{\"1\":[0,0,12,"),
            "also while it is edited");
    CHECK(send("chip-4-6") == MC_SET_OK && send("tuned-keep") == MC_SET_OK &&
                    profiles_has("\"tall\":{\"b1\":[1,0,0,12,6,") && profiles_has("\"edit\":0") &&
                    !strncmp(st_slot[1], "2", 1),
            "the edit is saved into the tuned one, the profile stays");
    CHECK(send("tuned-off") == MC_SET_OK && profiles_has("\"tall\":{\"b1\":[0,0,0,12,6,"),
            "switched off it stays in the list");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    send("tuned-on");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(send("slot-edit-1") == MC_SET_OK && send("volt-3756") == MC_SET_OK &&
                    send("tuned-keep") == MC_SET_OK &&
                    profiles_has("\"tall\":{\"b1\":[1,0,0,12,6,0,0,0,0,0,0,0,20,3756]}"),
            "ADR-0064: an edit with another voltage goes into the tuned one with it");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(st_volt == 3756 && st_slot[1][0] == '2', "it runs with its own rail");
    send("tuned-off");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(st_volt == 3730, "off: the rail of the profile");
    send("tuned-on");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(st_volt == 3756, "on: its own again");
    send("slot-edit-1");
    send("volt-3730");
    CHECK(send("tuned-off") != MC_SET_OK || !profiles_has("\"toff\""),
            "tuned off: the edit starts as saved");
    send("chip-3-0");
    send("slot-use-1");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    send("tuned-drop");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(send("tuned-keep") == MC_SET_OK && !profiles_has("\"toff\":{\"1\":[0,0,12,"),
            "back as it was");
    paid(0);
    run_s(1);
    CHECK(factory() && offsets_are(0), "the paid mode ends: factory settings at once");
    CHECK(profiles_has("\"locked\":1") && profiles_has("\"active\":0") &&
                    profiles_has("\"boost\":null") && !profiles_has("\"name\":\"A\""),
            "the page gets no manual profile");
    CHECK(!profiles_has("\"tuned\"") && !profiles_has("\"tall\""), "and no tuned chips");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(factory() && offsets_are(0), "and it is never applied again");
    CHECK(!strcmp(st_active, "1") && st_slot[1][0] == '2', "it stays stored");
    paid(1);
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(st_tune == 0 && offsets_are(20) && profiles_has("\"active\":1"),
            "after the payment it is back and runs");

    printf("== 0.8.33: the Boost of the search runs without the paid mode\n");
    send("off");
    cool();
    CHECK(send("chip-all-0") == MC_SET_OK && send("volt-3730") == MC_SET_OK &&
                    send("freq-430") == MC_SET_OK && send("save") == MC_SET_OK,
            "the search saves its point as the Boost");
    paid(0);
    run_s(1);
    CHECK(st_tune == 0 && profiles_has("\"locked\":1") && profiles_has("\"boost\":{"),
            "it runs on and is listed");
    send("off");
    cool();
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(st_tune == 0 && offsets_are(0), "and is applied again by itself");
    paid(1);
    send("off");
    cool();
}

/* ADR-0082 (Libor 26. 12.: "proc se nepridal jako ladeny pod automaticky ulozeny profil?") */
static void test_auto_tuned(void)
{
    printf("== ADR-0082: tuned chips of the search's Boost stay with their result\n");
    send("off");
    cool();
    send("boost-on");
    CHECK(send("chip-all-0") == MC_SET_OK && send("volt-3730") == MC_SET_OK &&
                    send("freq-430") == MC_SET_OK && send("save") == MC_SET_OK,
            "result A is the Boost");
    run_s(120);
    CHECK(send("tuned-new") == MC_SET_OK && send("chip-12-12") == MC_SET_OK &&
                    send("tuned-keep") == MC_SET_OK && send("tuned-done") == MC_SET_OK &&
                    profiles_has("\"tauto\":{\"1\":[1,") && st_tuned[3][0][1][0],
            "its tuning is listed with the point it was made from");
    send("off");
    cool();
    send("boost-on");
    CHECK(send("chip-all-0") == MC_SET_OK && send("volt-3730") == MC_SET_OK &&
                    send("freq-442") == MC_SET_OK &&
                    send("save") == MC_SET_OK && profiles_has("\"tauto\":{\"1\":[1,") &&
                    offsets_are(0),
            "result B takes the place: the tuned one of A stays and does not run");
    CHECK(send("tuned-on-b0-1") == MC_SET_ERR_ARG, "it cannot run on B");
    run_s(120);
    CHECK(send("tuned-new") == MC_SET_OK && send("chip-12-6") == MC_SET_OK &&
                    send("tuned-keep") == MC_SET_OK && send("tuned-done") == MC_SET_OK &&
                    profiles_has("\"1\":[0,") && profiles_has(",\"2\":[1,"),
            "B's tuning has its own place, A's is not overwritten");
    send("off");
    cool();
    send("boost-on");
    CHECK(send("chip-all-0") == MC_SET_OK && send("volt-3730") == MC_SET_OK &&
                    send("freq-430") == MC_SET_OK &&
                    send("save") == MC_SET_OK && send("tuned-on-b0-1") == MC_SET_OK,
            "back on A its tuned one can be turned on");
    run_s(120);
    CHECK(offsets_are(12), "and it runs");
    CHECK(send("tuned-off-b0-1") == MC_SET_OK, "off");
    run_s(120);
    CHECK(offsets_are(0), "plain A again");
    CHECK(send("tuned-drop-b0-2") == MC_SET_OK && !profiles_has(",\"2\":["),
            "one of another result can be deleted");
    CHECK(send("tuned-on-m0") == MC_SET_ERR_ARG && send("tuned-drop-b0-1") == MC_SET_OK &&
                    !profiles_has("\"tauto\""),
            "only the Boost has a search; deleted, nothing is listed");
    send("off");
    cool();
}

/* ADR-0055 (Libor 22. 12.): a supply without PD runs the factory Low only */
/* ADR-0070 (Libor 24. 12. 9:57): a supply over 140 W only when the owner says so */
static void test_supply(void)
{
    char b[8] = "";
    printf("== ADR-0070: the original supply, 140 W, unless confirmed\n");
    st_mode = 2, st_rail = 3650, st_tmax = 90, st_pout = 120;
    paid(1);
    cool();
    CHECK(send("volt-3730") == MC_SET_OK && send("freq-430") == MC_SET_OK &&
                    send("guard-0") == MC_SET_OK && send("slot-store-2-t-41") == MC_SET_OK &&
                    sh_tune_only_temp() && profiles_has("\"strong\":1"),
            "confirmed: a profile with only 105 degC runs so");
    run_s(200);
    int base = st_hold[0];
    st_pout  = 158;
    run_s(120);
    CHECK(st_hold[0] == base && st_tune == 0, "at 158 W nothing goes down");
    CHECK(send("supply-orig") == MC_SET_OK && !strcmp(st_supply, "orig") &&
                    profiles_has("\"strong\":0") && !sh_tune_only_temp(),
            "supply-orig: stored, the page knows, the guard is on");
    FILE *f = fopen(SH_TUNE_SUPPLY_FILE, "r");
    CHECK(f && fgets(b, sizeof b, f) && b[0] == '0', "core_miner knows");
    if (f)
        fclose(f);
    st_pout = 140;
    run_s(120);
    CHECK(st_hold[0] == base, "ADR-0092: a manual profile may take 140 W, there it stays");
    st_pout = 142; /* at 158 W the 150 W fuse would act too; the steps are what is measured here */
    run_s(120);
    int low = base - st_hold[0];
    CHECK(low > 0 && st_tune == 0, "at 142 W it goes down in steps: %d MHz in 2 min", low);
    run_s(700);
    CHECK(base - st_hold[0] > SH_TUNE_LOW_MAX, "further than the 20 MHz of the Boost guard: %d MHz",
            base - st_hold[0]);
    st_pout = 140;
    run_s(20); /* the average of the last 15 s still holds readings of 142 W */
    low = st_hold[0];
    run_s(120);
    CHECK(st_hold[0] == low, "at 140 W it stays");
    st_pout = 120;
    CHECK(send("supply-strong") == MC_SET_OK && !strcmp(st_supply, "strong"), "confirmed again");
    run_s(600);
    CHECK(st_hold[0] == base && sh_tune_only_temp(), "the profile is back at its own point");
    send("slot-drop-2");
    send("off");

    printf("== ADR-0092 (Libor 27. 12. 19:46): the original supply, over 140 W is not possible\n");
    st_pout = 120;
    cool();
    CHECK(send("supply-orig") == MC_SET_OK && send("volt-3730") == MC_SET_OK &&
                    send("slot-store-3-t-41") == MC_SET_OK,
            "a profile without its own frequency");
    run_s(300);
    base    = st_hold[0];
    st_pout = 140;
    run_s(300);
    CHECK(st_tune == 0 && st_hold[0] == base, "at 140 W it stays: %d MHz", st_hold[0]);
    st_pout = 141, st_mv = 28000, st_ma = 5029; /* krok 232: 140.8 W reads 141 */
    run_s(300);
    CHECK(st_tune == 0 && st_hold[0] == base, "krok 232: at 140.8 W it stays: %d MHz", st_hold[0]);
    st_ma = 5036; /* 141.0 W */
    run_s(17);
    CHECK(st_hold[0] < base && st_hold[0] >= base - 2, "krok 232: at 141.0 W 1 MHz lower: %d MHz",
            st_hold[0]);
    st_mv   = 0;
    st_pout = 142;
    run_s(300);
    low = base - st_hold[0];
    CHECK(low >= 20 && st_tune == 0, "at 142 W it goes down: %d MHz in 5 min", low);
    st_pout = 138;
    run_s(1300);
    CHECK(st_hold[0] > base - low && st_hold[0] <= base, "at 138 W slowly back: %d MHz", st_hold[0]);
    send("slot-drop-3");
    send("off");
    st_pout = 120;
    cool();
    CHECK(send("volt-3730") == MC_SET_OK && send("freq-430") == MC_SET_OK, "manual tuning");
    run_s(200);
    base    = st_hold[0];
    st_pout = 144;
    run_s(60);
    CHECK(st_hold[0] < base - 20 && st_tune == 0,
            "manual, 144 W: 1 MHz at once, again and again: %d", st_hold[0]);
    low     = st_hold[0];
    st_pout = 130;
    run_s(300);
    CHECK(st_hold[0] == low, "it never goes back up by itself, the owner sets that");
    CHECK(send("mark-7") == MC_SET_OK, "a search begins");
    st_pout = 144;
    run_s(60);
    CHECK(st_hold[0] == low, "a search has its own limit, nothing is taken from it");
    send("off");
    st_pout = 120;
    cool();
    CHECK(send("volt-3730") == MC_SET_OK && send("freq-430") == MC_SET_OK &&
                    send("slot-store-3-t-41") == MC_SET_OK,
            "a profile for the chip tuning");
    run_s(300);
    CHECK(send("tuned-base") == MC_SET_OK && send("tuned-new") == MC_SET_OK &&
                    send("chip-5-4") == MC_SET_OK,
            "the chip tuning tries");
    base    = st_hold[0];
    st_pout = 143;
    run_s(60);
    CHECK(st_hold[0] == base, "the chip tuning has its own limit too");
    CHECK(send("tuned-back") == MC_SET_OK, "its end");
    run_s(300);
    CHECK(st_hold[0] < base, "what runs then is guarded: %d MHz", st_hold[0]);
    st_pout = 120;
    send("supply-strong");
    send("slot-drop-3");
    send("off");
}

static int core_limit(void) /* what core_miner reads */
{
    char  l[24] = "";
    int   w     = 0;
    FILE *f     = fopen(SH_TUNE_SUPPLY_FILE, "r");
    if (f && !fgets(l, sizeof l, f))
        l[0] = 0;
    if (f)
        fclose(f);
    sh_tune_supply_line(l, &w);
    return w;
}

/* ADR-0084 (Libor 27. 12.: "zvysovani vykonu chci po krocich ... urcim si to sam") */
static void test_limit(void)
{
    printf("== ADR-0084: the owner's limit of the Boost of the search\n");
    st_mode = 2, st_rail = 3650, st_tmax = 90, st_pout = 120;
    paid(1);
    send("supply-strong");
    send("off");
    cool();
    CHECK(profiles_has("\"lim\":140") && core_limit() == 140, "nobody raised it: 140 W");
    CHECK(send("limit-139") != MC_SET_OK && send("limit-170") != MC_SET_OK &&
                    send("limit-138") != MC_SET_OK && core_limit() == 140,
            "only 140 to 168 in steps of 2");
    send("boost-on");
    CHECK(send("volt-3730") == MC_SET_OK && send("freq-430") == MC_SET_OK &&
                    send("save") == MC_SET_OK,
            "a Boost of the search");
    run_s(200);
    int base = st_hold[0];
    CHECK(send("limit-150") == MC_SET_OK && !strcmp(st_limit, "150") && core_limit() == 150 &&
                    profiles_has("\"lim\":150") && st_hold[0] == base,
            "150 W: stored, core and the page know, what runs does not jump up");
    st_pout = 151; /* krok 233, ADR-0100: the 0.8 W are for the original supply only */
    run_s(120);
    CHECK(st_hold[0] == base && st_tune == 0, "a stronger supply, 150 W: at 151 W it runs");
    st_pout = 152;
    run_s(40);
    CHECK(st_hold[0] < base && st_tune == 0, "from 152 W it goes down");
    CHECK(send("limit-168") == MC_SET_OK, "168 W");
    st_pout = 120;
    run_s(13000);
    CHECK(st_hold[0] == base, "back at its point");
    st_pout = 168;
    run_s(300);
    CHECK(st_hold[0] == base && st_tune == 0 && sh_tune_only_temp(),
            "at 168 W no fuse of 150 W, no 165 W and no restart over 155 W");
    CHECK(send("limit-140") == MC_SET_OK, "lowered while it runs at 168 W");
    run_s(60);
    CHECK(st_tune == 0 && base - st_hold[0] > SH_TUNE_LOW_MAX,
            "the guard brings it down in steps (%d MHz in a minute), no fall to the factory",
            base - st_hold[0]);
    st_pout = 151;
    run_s(330);
    CHECK(st_tune == 1, "later the 150 W fuse holds again");
    st_pout = 120;
    send("off");
    cool();
    /* a tuning by hand from the factory: the old fuse */
    CHECK(send("limit-168") == MC_SET_OK && send("boost-off") == MC_SET_OK, "168 W, no Boost");
    send("off");
    cool();
    CHECK(send("volt-3730") == MC_SET_OK, "manual tuning");
    st_pout = 152;
    run_s(12);
    CHECK(st_tune == 1, "a guarded manual tuning keeps the 150 W fuse");
    cool();
    /* a search: it sends its mark first */
    st_pout = 120;
    send("off");
    CHECK(send("mark-7") == MC_SET_OK && send("volt-3730") == MC_SET_OK, "a search");
    st_pout = 169;
    run_s(300);
    CHECK(st_tune == 0, "may go to its limit");
    st_pout = 174;
    run_s(2);
    CHECK(st_tune == 1, "174 W: factory at once, before the cut over 175 W");
    st_pout = 120;
    cool();
    CHECK(send("supply-orig") == MC_SET_OK && core_limit() == 140 && !strcmp(st_limit, "140"),
            "the original supply: 140 W again");
    CHECK(send("limit-150") == MC_SET_ERR_STATE, "and not more on it");
    CHECK(send("supply-strong") == MC_SET_OK && core_limit() == 140,
            "a new confirmation starts at 140 W");
    CHECK(send("limit-160") == MC_SET_OK, "160 W");
    paid(0);
    send("ping");
    CHECK(profiles_has("\"lim\":140") && send("limit-160") == MC_SET_ERR_STATE,
            "without the paid mode 140 W");
    paid(1);
    CHECK(send("limit-140") == MC_SET_OK, "back");
    send("off");
    cool();
    printf("== ADR-0095 (Libor 28. 12. 8:32): the tuned Boost of the search on a stronger supply\n");
    CHECK(send("volt-3730") == MC_SET_OK && send("freq-430") == MC_SET_OK && send("save") == MC_SET_OK,
            "a Boost of the search, the owner's limit 140 W");
    run_s(300);
    base = st_hold[0];
    CHECK(send("tuned-new") == MC_SET_OK && send("chip-5-4") == MC_SET_OK, "more TH/s is on its way");
    st_pout = 160;
    run_s(120);
    CHECK(st_tune == 0 && st_hold[0] == base, "a trial at 160 W: no 150 W fuse");
    CHECK(send("tuned-keep") == MC_SET_OK && send("tuned-done") == MC_SET_OK, "kept");
    run_s(600);
    CHECK(st_tune == 0 && st_hold[0] == base && sh_tune_only_temp(), "its result stays at 160 W");
    CHECK(profiles_has("\"lim\":140") && core_limit() == 140, "a new search still has 140 W");
    st_pout = 171;
    run_s(60);
    CHECK(st_tune == 0 && st_hold[0] < base, "from 170 W the guard lowers it");
    st_pout = 145;
    CHECK(send("volt-3730") == MC_SET_OK && send("freq-430") == MC_SET_OK && send("chip-5-4") == MC_SET_OK,
            "the next tuning");
    st_pout = 160;
    CHECK(send("volt-3782") == MC_SET_OK, "its rail up by two steps at 160 W");
    run_s(60);
    CHECK(st_volt == 3782 && st_tune == 0, "ADR-0096: it gets there (%d mV), over 149 W it waited forever", st_volt);
    CHECK(send("tuned-back") == MC_SET_OK, "back to what is stored");
    run_s(120);
    st_pout = 145;
    CHECK(send("tuned-off") == MC_SET_OK, "the tuned one off");
    run_s(120);
    CHECK(st_tune == 0 && st_hold[0] < base, "the Boost itself: 140 W again");
    st_pout = 120;
    send("tuned-drop");
    send("off");
    send("boost-off");
    cool();
}

/* the first start of 0.9.1, each in a mm_miner of its own (before anything is loaded here) */
static void test_supply_first(void)
{
    char            t[160];
    sh_tune_profile p;
    for (int old = 0; old < 2; old++) { /* 1: with a manual profile (ADR-0096), all of them are 't' */
        fflush(stdout);
        pid_t c = fork();
        if (!c) {
            st_supply[0] = '\0';
            memset(&p, 0, sizeof p);
            p.valid = 1, p.mode = 2, p.volt_mv = 3782, p.base_mhz = 455, p.unguarded = old;
            if (sh_tune_profile_format(&p, t, sizeof t) != 0)
                _exit(9);
            snprintf(st_slot[1], sizeof st_slot[1], "%s", t);
            paid(1);
            run_s(2);
            _exit(!(profiles_has("\"strong\":0") && !st_supply[0]));
        }
        int st = -1;
        waitpid(c, &st, 0);
        CHECK(st == 0,
                old ? "ADR-0096: nobody answered: a manual profile does not make the supply a stronger one"
                    : "a new Nano: the original supply");
    }
}

static void test_plain_supply(void)
{
    printf("== ADR-0055: no tuning and no profile on a supply without PD\n");
    st_mode = 2;
    st_rail = 3650;
    st_tmax = 90;
    st_pout = 120;
    paid(1);
    send("off");
    send("boost-on");
    cool();
    CHECK(send("volt-3730") == MC_SET_OK && send("freq-430") == MC_SET_OK &&
                    send("save") == MC_SET_OK,
            "with a PD supply a profile is saved and runs");
    CHECK(send("slot-store-1-g-41") == MC_SET_OK, "in the first place");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(send("chip-12-12") == MC_SET_OK && send("tuned-keep") == MC_SET_OK &&
                    profiles_has("\"tall\":{\"b1\":[1,"),
            "with a tuned one");
    supply("plain 24000");
    run_s(1);
    CHECK(factory(), "the supply has no PD: factory settings at once");
    /* 0.8.51 (Libor 23. 12. 23:56): switched while the test runs */
    CHECK(send("tuned-off") == MC_SET_ERR_STATE, "not named: the mode of the test, refused");
    CHECK(send("tuned-off-b1") == MC_SET_OK && profiles_has("\"tall\":{\"b1\":[0,") && factory(),
            "named: stored at once, nothing runs yet");
    CHECK(send("tuned-off-b2") == MC_SET_ERR_ARG && send("tuned-on-m1") == MC_SET_ERR_ARG,
            "a place without a tuned one: refused");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(factory(), "and the stored profile is not applied");
    cool();
    CHECK(send("volt-3730") == MC_SET_ERR_STATE && send("freq-430") == MC_SET_ERR_STATE &&
                    send("save") == MC_SET_ERR_STATE && send("slot-use-1") == MC_SET_ERR_STATE &&
                    send("boost-on") == MC_SET_ERR_STATE && factory(),
            "nothing that raises the power is taken");
    CHECK(send("off") == MC_SET_OK, "off is taken");
    CHECK(send("src-test") == MC_SET_OK && st_src_again == 1, "ADR-0056: src-test starts over");
    st_src_full = 1;
    cool();
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(st_tune == 0 && offsets_are(0),
            "a supply that passed everything: the stored profile runs as with PD, the original");
    CHECK(send("volt-3730") == MC_SET_OK && send("src-test") == MC_SET_OK && st_src_again == 2,
            "... tuning is taken and the test can start over");
    st_src_full = 0;
    run_s(1);
    CHECK(factory(), "while it is tested again: factory settings at once");
    supply("pd 27800");
    CHECK(send("src-test") == MC_SET_ERR_STATE && st_src_again == 2,
            "... but not with a PD supply");
    cool();
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 200);
    CHECK(st_tune == 0, "back on PD the stored profile runs again");
    send("off");
    supply(NULL);
    cool();
}

/* ADR-0046 (Libor 17. 12.): profiles by mode – Low, Mid, High and Boost on their own */
static void test_046(void)
{
    printf("== ADR-0046: a profile of Low, stored and run in Low only\n");
    st_mode = 0;
    st_rail = 3300;
    send("off");
    cool();
    sh_tune_tick();
    CHECK(send("freq-200") == MC_SET_OK && send("chip-3-6") == MC_SET_OK &&
                    send("volt-3320") == MC_SET_OK,
            "manual tuning in Low (200 MHz, chip 3 +6, 3320 mV)");
    run_s(1);
    char boost0[160], slot0[160];
    snprintf(boost0, sizeof boost0, "%s", st_store);
    snprintf(slot0, sizeof slot0, "%s", st_slot[2]);
    st_fan_fixed  = 40; /* the fan as Libor set it for the night */
    st_fan_target = 0;
    CHECK(send("slot-store-2-g-4c6f77") == MC_SET_OK &&
                    !strcmp(st_set[0][2], "0 3320 200 0,0,6,0,0,0,0,0,0,0,0,0 n=4c6f77 f40-0") &&
                    !strcmp(st_sact[0], "2") && st_tune == 0,
            "slot-store-2 in Low: Low's place 2 (%s), its active place, running", st_set[0][2]);
    CHECK(!strcmp(st_store, boost0) && !strcmp(st_slot[2], slot0),
            "the Boost and its places untouched");
    CHECK(st_pf_on && st_pf_mode == 0 && st_pf_fixed == 40,
            "the profile's fan runs with it (fixed 40 %%)");
    st_fan_fixed = 0; /* by day: auto */
    CHECK(profiles_has("\"run\":0,") && profiles_has("\"sets\":[{\"active\":2,") &&
                    profiles_has("\"name\":\"Low\",\"t\":0,\"mode\":0,\"v\":3320"),
            "the list for the page has the sets and the mode that runs");
    st_mode = 2;
    sh_tune_tick();
    CHECK(factory() && !st_pf_on, "work mode 2: factory at once, Low's chip shift and fan gone");
    st_mode = 0;
    sh_tune_tick();
    CHECK(factory(), "back in Low: factory until mining 2 min");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 2);
    CHECK(st_tune == 0 && st_hold[0] == 200 && st_off[2] == 6 && st_pf_on && st_pf_mode == 0 &&
                    st_pf_fixed == 40,
            "Low's own profile applied (200 MHz, chip 3 +6) with its fan 40 %%");
    run_s(10);
    CHECK(st_volt == 3320, "rail of Low's profile (%d)", st_volt);
    CHECK(send("slot-use-0") == MC_SET_OK && factory() && !strcmp(st_sact[0], "0") && !st_pf_on,
            "slot-use-0: Low runs factory (fan as stored), nothing active");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 2);
    CHECK(factory(), "...and stays factory");
    CHECK(send("slot-l-use-2") == MC_SET_OK && !strcmp(st_sact[0], "2"),
            "slot-l-use-2: active again");
    run_s(SH_TUNE_BOOST_SOON_MS / 1000 + 1);
    CHECK(st_tune == 0 && st_hold[0] == 200, "applied within 10 s (Low runs)");
    CHECK(send("slot-l-edit-2") == MC_SET_OK && st_tune == 0, "edit of Low in Low: manual tuning");
    CHECK(send("slot-b-edit-1") == MC_SET_ERR_STATE, "edit of the Boost in Low: refused");
    CHECK(send("slot-b-store-1-g-41") == MC_SET_ERR_STATE, "store into the Boost in Low: refused");
    send("off");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 2);
    CHECK(st_tune == 0 && st_hold[0] == 200, "after off Low's profile comes back (2 min)");
    CHECK(send("boost-on") == MC_SET_OK && send("boost-off") == MC_SET_OK && st_tune == 0 &&
                    st_hold[0] == 200 && st_off[2] == 6,
            "Boost on / off at night (Low runs): Low's profile goes on");
    run_s(30);
    CHECK(st_tune == 0 && st_hold[0] == 200, "...and keeps running");
    send("off");

    printf("== ADR-0046: High (work mode 2, Boost off) has its own places\n");
    send("boost-off");
    st_mode = 2;
    st_rail = 3632;
    sh_tune_tick();
    cool();
    send("freq-400");
    send("volt-3650");
    run_s(1);
    CHECK(send("slot-store-1-t-48") == MC_SET_OK && !strncmp(st_set[2][1], "2 3650 400 ", 11) &&
                    !strcmp(st_sact[2], "1") && !strcmp(st_store, boost0) &&
                    !strcmp(st_boost, "off"),
            "High: its place 1 (%s), the Boost untouched, Boost stays off", st_set[2][1]);
    CHECK(send("boost-on") == MC_SET_OK && factory(), "boost-on: High's tuning goes at once");
    run_s(SH_TUNE_BOOST_SOON_MS / 1000 + 1);
    CHECK(!(st_hold[0] == 400 && st_tune == 0), "the Boost never runs High's profile");
    CHECK(send("boost-off") == MC_SET_OK && factory(), "boost-off: factory at once");
    run_s(SH_TUNE_BOOST_SOON_MS / 1000 + 1);
    CHECK(st_tune == 0 && st_hold[0] == 400, "High's own profile within 10 s (400 MHz)");
    CHECK(send("slot-l-use-0") == MC_SET_OK && !strcmp(st_sact[0], "0") && st_tune == 0 &&
                    st_hold[0] == 400,
            "Low's active place changed while High runs: High goes on");
    CHECK(send("slot-l-name-2-4e6f63") == MC_SET_OK && !strncmp(st_set[0][2], "0 3320 200", 10) &&
                    strstr(st_set[0][2], "n=4e6f63"),
            "rename a place of Low while High runs");
    CHECK(send("slot-h-drop-1") == MC_SET_OK && !strcmp(st_set[2][1], "off") &&
                    !strcmp(st_sact[2], "0") && factory(),
            "High's running place deleted: factory at once");
    CHECK(send("slot-m-use-3") == MC_SET_ERR_ARG, "an empty place of Mid: refused");
    CHECK(send("slot-b-use-0") == MC_SET_ERR_ARG, "the Boost has no use-0 (boost-off, clear)");
    st_commit_rc = -1;
    CHECK(send("slot-l-use-2") == MC_SET_ERR_HW && !strcmp(st_sact[0], "0"),
            "flash error: nothing changes");
    st_commit_rc = 0;
    send("slot-l-drop-2");
    send("boost-on");
    st_rail = 3632;
}

/* 0.8.5 Ruční Boost (ADR-0034) */
static void test_085(void)
{
    printf("== 0.8.5: manual rail in steps (26 mV / 10 s, down at once)\n");
    st_rail = 3632;
    st_pout = 120;
    cool();
    CHECK(send("volt-3730") == MC_SET_OK && st_tune == 0 && st_volt == 3658,
            "volt-3730 from 3632: first step 3658 at once");
    run_s(9);
    CHECK(st_volt == 3658, "not before 10 s");
    run_s(1);
    CHECK(st_volt == 3684, "10 s: 3684");
    run_s(20);
    CHECK(st_volt == 3730, "...3710, 3730: reached");
    CHECK(send("volt-3650") == MC_SET_OK && st_volt == 3650, "down: 3650 at once");
    run_s(30);
    CHECK(st_volt == 3650, "and no ramp after it");
    CHECK(send("volt-3676") == MC_SET_OK && st_volt == 3676, "one step up: at once (the search)");
    send("volt-3780");
    st_pout = 149;
    run_s(30);
    CHECK(st_volt == 3702, "guarded manual tuning at 149 W: the ramp waits (%d)", st_volt);
    CHECK(send("guard-0") == MC_SET_OK, "guard-0: only 105 degC now");
    run_s(SH_TUNE_SLOW_RAMP_MS * 4 / 1000);
    CHECK(st_volt == 3780, "krok 116: only 105 degC: goes on at 149 W to its target (%d)", st_volt);
    send("volt-3700");
    send("volt-3780");
    st_pout = 156;
    run_s(30);
    CHECK(st_volt == 3726, "krok 122: at 156 W the next step waits for the chips (%d)", st_volt);
    run_s(SH_TUNE_SLOW_RAMP_MS / 1000);
    CHECK(st_volt == 3752, "...90 s later it comes, no limit stops it (%d)", st_volt);
    run_s(2 * SH_TUNE_SLOW_RAMP_MS / 1000);
    CHECK(st_volt == 3780 && sh_tune_only_temp(), "...the target reached (%d)", st_volt);
    st_pout = 149;
    st_pout = 158;
    run_s(60);
    CHECK(st_tune == 0, "unguarded: 158 W for a minute, still tuned");
    st_pout = 120;
    trip105();
    CHECK(factory(), "105 degC: factory");
    CHECK(send("guard-0") == MC_SET_ERR_STATE, "guard-0 with nothing tuned: refused");
    cool();
    send("volt-3650");
    send("off");

    printf("== 0.8.5: slots (store = saved as it runs and the Boost at once)\n");
    st_commits = 0;
    CHECK(send("slot-store-2-t-4cc3a9746f") == MC_SET_ERR_STATE && st_commits == 0,
            "slot-store with nothing tuned: refused");
    st_rail = 3700;
    cool();
    send("freq-426");
    send("chip-1-22");
    send("chip-12-18");
    send("volt-3730");
    send("guard-0");
    CHECK(send("slot-store-2-t-4cc3a9746f") == MC_SET_OK && st_commits == 1 &&
                    !strcmp(st_slot[2],
                            "2 3730 426 22,0,0,0,0,0,0,0,0,0,0,18 g0 n=4cc3a9746f f0-0") &&
                    !strcmp(st_store, st_slot[2]) && !strcmp(st_active, "2") &&
                    !strcmp(st_boost, "on"),
            "slot 2 \"Léto\" stored in one commit, it is the Boost: %s", st_slot[2]);
    CHECK(profiles_has("\"active\":2,\"edit\":0") && profiles_has("\"name\":\"Léto\",\"t\":1"),
            "the list for the page has it");
    st_pout = 158;
    run_s(1800);
    CHECK(st_tune == 0 && st_volt == 3730 && st_hold[0] == 426,
            "30 min, 158 W: running unchanged (no watchdog, no power guard, no fuse)");
    st_pout = 140;
    trip105();
    CHECK(factory(), "105 degC: factory");
    run_s(SH_TUNE_RETRY_MS / 1000 - 5);
    CHECK(factory(), "not before 10 min");
    run_s(10);
    CHECK(st_tune == 0 && st_hold[0] == 426 && st_off[0] == 22,
            "after 10 min again, unchanged (426 MHz, chip 1 +22: not lower)");
    trip105();
    run_s(SH_TUNE_RETRY_MS / 1000 + 5);
    CHECK(st_tune == 0 && st_hold[0] == 426, "2nd trip: again unchanged");
    trip105();
    run_s(SH_TUNE_RETRY_MS / 1000 + 5);
    CHECK(factory(), "3rd trip: it waits (boost-on, a save or a restart)");

    printf("== 0.8.5: a second slot, use, edit, store back\n");
    cool();
    send("freq-420");
    send("volt-3700");
    CHECK(send("slot-store-1-g-41") == MC_SET_OK &&
                    !strcmp(st_slot[1], "2 3700 420 0,0,0,0,0,0,0,0,0,0,0,0 n=41 f0-0") &&
                    !strcmp(st_active, "1"),
            "slot 1 \"A\" with the power guard: %s", st_slot[1]);
    CHECK(!strcmp(st_slot[2], "2 3730 426 22,0,0,0,0,0,0,0,0,0,0,18 g0 n=4cc3a9746f f0-0"),
            "slot 2 kept");
    st_rail     = 3650;
    int vbefore = st_volt;
    CHECK(send("slot-use-2") == MC_SET_OK && !strcmp(st_active, "2") &&
                    !strcmp(st_store, st_slot[2]) && st_tune == 0,
            "krok 114: slot-use-2 while slot 1 runs: no factory, it glides");
    st_pout = 156;
    run_s(60);
    CHECK(st_tune == 0 && st_volt <= vbefore + SH_TUNE_RAMP_MV,
            "at 156 W at most one rail step in the first minute (%d -> %d)", vbefore, st_volt);
    st_pout = 140;
    run_s(90);
    CHECK(st_volt == 3730 && st_hold[0] == 426 && st_off[0] == 22 && st_off[11] == 18,
            "room: rail 3730, PLL 426, shifts +22 / +18 (%d mV, %d MHz)", st_volt, st_hold[0]);
    CHECK(send("slot-use-4") == MC_SET_ERR_ARG, "an empty slot: refused");
    st_mode = 1;
    CHECK(send("slot-b-edit-1") == MC_SET_ERR_STATE, "edit of the Boost in mode 1: refused");
    CHECK(send("slot-edit-1") == MC_SET_ERR_ARG, "ADR-0046: in mode 1 place 1 is Mid's (empty)");
    st_mode = 2;
    st_rail = 3730;
    CHECK(send("slot-edit-1") == MC_SET_OK && st_tune == 0, "slot-edit-1 while slot 2 runs");
    run_s(90);
    CHECK(st_tune == 0 && st_hold[0] == 420 && st_volt == 3700 && profiles_has("\"edit\":1"),
            "slot-edit-1: slot 1 as manual tuning (3700 mV, 420 MHz)");
    run_s(2 * SH_TUNE_WATCHDOG_MS / 1000);
    CHECK(!factory() && st_volt == 3700 && profiles_has("\"edit\":1"),
            "krok 77: edit left alone 30 min: stays as it is (Libor 18. 12.)");
    send("chip-3-2");
    run_s(2 * SH_TUNE_WATCHDOG_MS / 1000);
    CHECK(!factory() && st_off[2] == 2, "a change while editing: still no watchdog");
    CHECK(send("off") == MC_SET_OK && factory() && profiles_has("\"edit\":0"),
            "Zrušit (off): factory");
    run_s(SH_TUNE_APPLY_DELAY_MS / 1000 + 2);
    CHECK(st_tune == 0 && st_hold[0] == 426, "...and the Boost (slot 2) back after 2 min");
    /* 0.8.15 (Libor 19. 12. 11:14): Zrušit of an edit = the mode's profile at once, no factory */
    cool();
    send("slot-edit-1");
    send("chip-3-4");
    int fac = 0;
    CHECK(send("slot-use-2") == MC_SET_OK && st_tune == 0 && profiles_has("\"edit\":0"),
            "0.8.15: edit, then slot-use-2: no factory (krok 114: it glides)");
    for (int i = 0; i < 90; i++) {
        run_s(1);
        fac |= factory();
    }
    CHECK(st_hold[0] == 426 && st_off[2] == 0 && st_off[11] == 18,
            "...the Boost reached, the edit's shift gone (%d MHz)", st_hold[0]);
    CHECK(!fac && st_hold[0] == 426 && st_volt == 3730, "...and it stays (no factory, %d mV)",
            st_volt);
    cool();
    send("slot-edit-1");
    send("chip-3-4");
    CHECK(send("slot-store-1-g-41") == MC_SET_OK &&
                    !strcmp(st_slot[1], "2 3700 420 0,0,4,0,0,0,0,0,0,0,0,0 n=41 f0-0") &&
                    !strcmp(st_active, "1"),
            "edit, +4 MHz on chip 3, stored back into slot 1: %s", st_slot[1]);
    run_s(SH_TUNE_WATCHDOG_MS / 1000 + 2);
    CHECK(st_tune == 0 && st_off[2] == 4, "stored: no watchdog any more");

    printf("== 0.8.5: rename, delete, flash errors, the search save\n");
    CHECK(send("slot-name-2-4c") == MC_SET_OK &&
                    !strcmp(st_slot[2], "2 3730 426 22,0,0,0,0,0,0,0,0,0,0,18 g0 n=4c f0-0") &&
                    !strcmp(st_active, "1") && st_tune == 0,
            "slot-name-2: renamed, the Boost runs on");
    CHECK(send("slot-name-5-41") == MC_SET_ERR_ARG, "rename an empty slot: refused");
    st_commit_rc = -1;
    CHECK(send("slot-drop-2") == MC_SET_ERR_HW && st_slot[2][0] == '2',
            "flash write fails: error, nothing deleted");
    st_commit_rc = 0;
    CHECK(send("slot-drop-2") == MC_SET_OK && !strcmp(st_slot[2], "off") &&
                    !strcmp(st_active, "1") && st_tune == 0,
            "drop slot 2 (not the Boost): gone, the Boost runs on");
    CHECK(send("slot-drop-1") == MC_SET_OK && !strcmp(st_slot[1], "off") &&
                    !strcmp(st_store, "off") && !strcmp(st_active, "0") && factory(),
            "drop slot 1 = the Boost: deleted with it, factory");
    cool();
    send("volt-3680");
    send("slot-store-3-t-");
    CHECK(!strcmp(st_active, "3"), "slot 3 without a name");
    send("off");
    cool();
    send("volt-3700");
    CHECK(send("save") == MC_SET_OK && !strcmp(st_active, "0") &&
                    !strcmp(st_store, "2 3700 0 0,0,0,0,0,0,0,0,0,0,0,0") &&
                    !strncmp(st_slot[3], "2 3680", 6),
            "the search's save: ADR-0052: the Boost from no slot with its power guard, slot 3 "
            "kept");
    CHECK(send("clear") == MC_SET_OK && !strcmp(st_active, "0") && st_slot[3][0] == '2',
            "clear: the Boost off, the slots stay");
    send("slot-drop-3");
    send("off");
}

#if SH_TUNE_FRAMP_MHZ < 100
/* krok 114: run a glide to its end and check every tick: no chip moves more than one PLL step,
 * the rail up only with the PLL at the factory start (396), never the factory; 1 ok */
static int glide(int hold, int volt, const int16_t *off, int rail_up)
{
    int ok = 1, low_seen = 0;
    for (int s = 0; s < 400; s++) {
        int ph = st_hold[0], pv = st_volt, po[MINER_MAX_CHIPS];
        for (int i = 0; i < SH_TUNE_CHIPS; i++)
            po[i] = st_off[i];
        run_s(1);
        for (int i = 0; i < SH_TUNE_CHIPS; i++) {
            int d = (st_hold[0] + st_off[i]) - (ph + po[i]);
            if (d > SH_TUNE_FRAMP_MHZ || d < -SH_TUNE_FRAMP_MHZ) {
                printf("     chip %d moved %+d MHz in a tick\n", i + 1, d);
                ok = 0;
            }
        }
        if (st_volt > pv && st_hold[0] != 396) {
            printf("     the rail went up %d -> %d with the PLL at %d\n", pv, st_volt, st_hold[0]);
            ok = 0;
        }
        low_seen |= st_hold[0] == 396;
        if (st_tune != 0) {
            printf("     factory during the glide\n");
            return 0;
        }
        int done = st_hold[0] == hold && st_volt == volt;
        for (int i = 0; i < SH_TUNE_CHIPS; i++)
            done &= st_off[i] == off[i];
        if (done)
            return ok && (!rail_up || low_seen);
    }
    printf("     not reached: %d MHz, %d mV, chip 1 %+d, chip 12 %+d\n", st_hold[0], st_volt,
            st_off[0], st_off[11]);
    return 0;
}

/* 0.8.15 (Libor 19. 12.: "nesmí dělat špičky"): a profile's PLL base goes up in steps after the
 * rail; built on its own (run_tests.sh), the other checks run with the base at once */
int main(void)
{
    paid(1);
    printf("== 0.8.15 PLL base in steps\n");
    st_rail = 3650;
    snprintf(st_slot[2], sizeof st_slot[2], "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,18 g0 n=42 f0-0");
    snprintf(st_slot[3], sizeof st_slot[3], "2 3730 440 0,0,0,0,0,0,0,0,0,0,0,0 g0 n=43 f0-0");
    /* krok 112: two more for the switch below (the slots are read once) */
    snprintf(st_slot[4], sizeof st_slot[4], "2 3808 426 0,0,0,0,0,0,0,0,0,0,0,18 g0 n=44 f0-0");
    snprintf(st_slot[5], sizeof st_slot[5], "2 3730 430 -10,0,0,0,0,0,0,0,0,0,0,20 g0 n=45 f0-0");
    CHECK(send("slot-use-2") == MC_SET_OK, "slot-use-2");
    run_s(SH_TUNE_BOOST_SOON_MS / 1000 + 1);
    CHECK(st_tune == 0 && st_volt == 3650 && st_hold[0] == 396 && st_hold[1] == 416 &&
                    st_off[11] == 18,
            "applied at the rail it found (3650) and the factory PLL (396), offsets at once");
    int held = 1;
    for (int i = 0; i < 60 && st_volt < 3730; i++) {
        run_s(1);
        held &= st_hold[0] == 396;
    }
    CHECK(st_volt == 3730 && held, "rail up first (%d mV), the PLL stays 396 meanwhile", st_volt);
    run_s(SH_TUNE_FRAMP_MS / 1000 + 1);
    CHECK(st_hold[0] > 396 && st_hold[0] <= 396 + 2 * SH_TUNE_FRAMP_MHZ, "then PLL steps (%d)",
            st_hold[0]);
    st_pout = -1;
    int at  = st_hold[0];
    run_s(3 * SH_TUNE_FRAMP_MS / 1000);
    CHECK(st_hold[0] == at, "no power reading: no step (%d)", st_hold[0]);
    st_pout  = 140;
    int last = st_hold[0], ok = 1;
    for (int i = 0; i < 60 && st_hold[0] < 426; i++) {
        run_s(1);
        ok &= st_hold[0] - last <= SH_TUNE_FRAMP_MHZ;
        last = st_hold[0];
    }
    CHECK(ok && st_hold[0] == 426 && st_hold[3] == 486, "up in steps of at most %d MHz to 426",
            SH_TUNE_FRAMP_MHZ);
    run_s(30);
    CHECK(st_hold[0] == 426, "and stays at 426");
    /* 0.8.26 krok 114 (Libor 20. 12. 08:15: a switch 2 -> 3 cut the adapter at 146 W): every
     * switch glides – no chip moves more than SH_TUNE_FRAMP_MHZ in a tick, the rail goes up only
     * with the PLL at the factory start, nothing goes up at the guard, never the factory */
    printf("== 0.8.26 krok 114: a switch between profiles glides\n");
    cool();
    st_rail = 3730; /* where the rail is now */
    CHECK(send("slot-edit-2") == MC_SET_OK && st_volt == 3730, "slot-edit-2 at the rail it runs");
    CHECK(st_tune == 0 && st_hold[0] == 426, "...from what runs: no factory, still 426 (%d)",
            st_hold[0]);
    send("chip-3-4");
    static const int16_t o3[SH_TUNE_CHIPS] = { 0 };
    CHECK(send("slot-use-3") == MC_SET_OK && st_tune == 0, "edit, then slot 3: no factory");
    CHECK(glide(440, 3730, o3, 0), "edit -> slot 3 (3730 mV, 440 MHz) glided");
    static const int16_t o4[SH_TUNE_CHIPS] = { [11] = 18 };
    CHECK(send("slot-use-4") == MC_SET_OK && st_tune == 0, "slot 3 runs, slot 4 (3808 mV)");
    CHECK(glide(426, 3808, o4, 1), "slot 3 -> slot 4: PLL down to 396 first, rail up, PLL up");
    static const int16_t o5[SH_TUNE_CHIPS] = { [0] = -10, [11] = 20 };
    CHECK(send("slot-use-5") == MC_SET_OK && st_tune == 0, "slot 4 runs, slot 5 (3730 mV, shifts)");
    CHECK(glide(430, 3730, o5, 0), "slot 4 -> slot 5: rail down, shifts in steps");
    /* Libor 07:38 "z 2 na 3": the same rail, other shifts – slow at 156 W, then glides on */
    CHECK(send("slot-use-3") == MC_SET_OK && st_tune == 0, "slot 5 runs, slot 3 (same rail)");
    st_pout = 156;
    int ups = 0;
    for (int i = 0; i < 120; i++) {
        int ph = st_hold[0], po = st_off[11];
        run_s(1);
        ups += st_hold[0] > ph || st_off[11] > po;
    }
    CHECK(st_tune == 0 && ups >= 1 && ups <= 11, "krok 122: at 156 W it goes on slowly (%d ups)",
            ups);
    st_pout = 140;
    CHECK(glide(440, 3730, o3, 0), "room: slot 3 reached in steps");
    printf("== 0.8.27 krok 116: a change during a glide is kept\n");
    static const int16_t o4c[SH_TUNE_CHIPS] = { [2] = 10, [11] = 18 };
    CHECK(send("slot-use-4") == MC_SET_OK, "slot 3 -> 4 (3808 mV)");
    run_s(5);
    CHECK(send("chip-3-10") == MC_SET_OK && st_tune == 0, "chip-3-10 in the middle of it");
    CHECK(glide(426, 3808, o4c, 1), "...slot 4 with the change of chip 3 reached");
    CHECK(send("slot-use-5") == MC_SET_OK, "back to a running profile (slot 5)");
    run_s(cool() + 130);
    CHECK(send("slot-use-4") == MC_SET_OK, "slot 5 -> 4");
    run_s(10);
    CHECK(send("slot-store-4-t-44") == MC_SET_OK && strstr(st_slot[4], "2 3808 426 ") == st_slot[4],
            "stored during the switch: where it goes, not where it passes: %s", st_slot[4]);
    CHECK(glide(426, 3808, o4, 1), "...and the switch goes on to it");
    CHECK(send("slot-use-5") == MC_SET_OK, "slot 4 -> 5");
    run_s(6);
    CHECK(send("slot-edit-3") == MC_SET_OK, "slot-edit-3 in the middle of it");
    CHECK(glide(440, 3730, o3, 0), "...the edited place reached, not slot 5");
    run_s(120);
    CHECK(st_hold[0] == 440 && st_volt == 3730, "...and it stays (%d MHz, %d mV)", st_hold[0],
            st_volt);
    printf("test_sh_tune_mm (PLL steps): %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
#else
static void test_053(void)
{
    printf("== ADR-0053: factory mode kept as the profile \"Tovarni\" for the chip tuning\n");
    st_mode = 1;
    st_tmax = 90;
    st_pout = 100;
    st_rail = 3450;
    send("off");
    cool();
    sh_tune_tick();
    CHECK(send("slot-m-use-0") == MC_SET_OK && factory(), "Mid runs factory");
    CHECK(send("volt-3424") == MC_SET_OK && send("tuned-base") == MC_SET_ERR_STATE,
            "manual tuning: not kept behind the user's back");
    send("off");
    cool();
    sh_tune_tick();
    st_rail = 3450;
    CHECK(send("tuned-base") == MC_SET_OK, "tuned-base accepted");
    CHECK(!strncmp(st_set[1][1], "1 3450 ", 7) && !strcmp(st_sact[1], "1"),
            "kept in place 1 of Mid and chosen (%s)", st_set[1][1]);
    run_s(SH_TUNE_BOOST_SOON_MS / 1000 + 30);
    CHECK(!st_tune && st_volt == 3450, "and it runs at that rail (%d mV)", st_volt);
    CHECK(send("tuned-base") == MC_SET_OK && !st_set[1][2][0], "a second time: nothing new");
    send("slot-drop-1");
    st_mode = 2;
}

int main(void)
{
    test_supply_first();
    printf("== sh-tune in mm_miner\n");
    paid(1);
    CHECK(!cool() && send("volt-3400") == MC_SET_OK && st_tune == 0 && st_volt == 3400,
            "volt-3400: Canaan power regulation off, rail 3400 mV");
    CHECK(!cool() && send("freq-422") == MC_SET_OK && st_hold[0] == 422 && st_hold[3] == 482,
            "freq-422: PLL points 422/442/462/482 held");
    CHECK(!cool() && send("chip-4--20") == MC_SET_OK && st_off[3] == -20 && st_ipc_n == 1,
            "chip-4--20: offset sent to asic_miner (chip 4 = index 3)");
    CHECK(!cool() && send("chip-1-20") == MC_SET_OK && st_off[0] == 20 && st_off[3] == -20,
            "chip-1-20: all offsets sent together");
    CHECK(!cool() && send("volt-3100") == MC_SET_ERR_ARG && st_volt == 3400,
            "volt-3100 refused, rail kept");

    printf("== safety gives the factory behaviour back\n");
    st_tmax = 105;
    sh_tune_tick();
    CHECK(factory() && st_hold[0] == 396,
            "105 degC: regulation on, offsets 0, calibration PLL 396 MHz");
    st_tmax = 90;

    st_rail = 3730; /* 0.8.5: one rail step up (more goes in steps, see below) */
    cool(), send("volt-3756");
    st_rail = 3632;
    st_pout = 152; /* 27. 11. 18:14: one reading over 150 W right after the rail step */
    sh_tune_tick();
    CHECK(st_tune == 0, "0.5.3: one tick at 152 W after the rail step: still tuned");
    st_now += 2000;
    st_pout = 143;
    sh_tune_tick();
    CHECK(st_tune == 0 && st_volt == 3756, "settles at 143 W: 3756 mV kept");
    st_pout = 151;
    for (int i = 0; i < 5; i++) {
        sh_tune_tick();
        st_now += 2000;
    }
    sh_tune_tick();
    CHECK(factory(), "over 150 W for 10 s: back to factory");
    cool(), send("volt-3756");
    st_pout = 165;
    sh_tune_tick();
    CHECK(factory(), "165 W: back to factory at once (155 W before ADR-0045)");
    st_pout = 150;
    cool(), send("volt-3700");
    sh_tune_tick();
    CHECK(st_tune == 0, "150 W with a 140 W PD source: allowed (no reserve), still tuned");

    st_mode = 1;
    sh_tune_tick();
    CHECK(factory(), "work mode change: back to factory");
    st_mode = 2;

    cool(), send("volt-3500");
    cool(), send("chip-2-20");
    st_now += SH_TUNE_WATCHDOG_MS / 2;
    send("ping");
    st_now += SH_TUNE_WATCHDOG_MS / 2 + 1;
    sh_tune_tick();
    CHECK(st_tune == 0, "ping keeps it alive (7.5 + 7.5 min)");
    st_now += SH_TUNE_WATCHDOG_MS;
    sh_tune_tick();
    CHECK(factory(), "no command for 15 min: back to factory");

    cool(), send("volt-3500");
    sh_tune_respawn();
    CHECK(factory(), "asic_miner restart: back to factory");

    cool(), send("volt-3500");
    CHECK(send("off") == MC_SET_OK && factory(), "off: back to factory");

    st_volt_rc = -2; /* aging running */
    CHECK(!cool() && send("volt-3300") == MC_SET_ERR_HW && st_tune == 1,
            "rail refused (aging): error, Canaan regulation stays on");
    st_volt_rc = 0;

    printf("== 0.5.2 stored profile\n");
    /* the rail is already at or over the profile here: applied at once (a step down is safe);
     * the steps up from a lower rail are checked in the 0.7.11 part */
    st_rail = 3900;
    CHECK(send("save") == MC_SET_ERR_ARG && st_commits == 0, "save with nothing tuned: refused");
    cool(), send("freq-422");
    cool(), send("volt-3756");
    cool(), send("chip-5--20");
    CHECK(send("save") == MC_SET_OK && !strcmp(st_store, "2 3756 422 0,0,0,0,-20,0,0,0,0,0,0,0"),
            "save stores the tuning: \"%s\"", st_store);
    st_now += 2 * SH_TUNE_WATCHDOG_MS;
    sh_tune_tick();
    CHECK(st_tune == 0 && st_volt == 3756,
            "a saved profile has no watchdog (still tuned after 30 min)");
    sh_tune_respawn();
    CHECK(factory(), "asic_miner restart: factory first");
    st_volt    = 0;
    st_hold[0] = 0;
    sh_tune_tick();
    st_now += SH_TUNE_APPLY_DELAY_MS - 1000;
    sh_tune_tick();
    CHECK(st_tune == 1 && st_volt == 0, "not applied before %d s of mining",
            SH_TUNE_APPLY_DELAY_MS / 1000);
    st_now += 2000;
    sh_tune_tick();
    CHECK(st_tune == 0 && st_volt == 3756 && st_hold[0] == 422 && st_off[4] == -20,
            "applied again after the delay: 3756 mV, 422 MHz, chip 5 -20");
    st_pout = 140;
    run_s(300);
    CHECK(st_hold[0] == 422, "ADR-0093 (Libor 28. 12.): the search's Boost has 140 W, there it stays");
    st_pout = 144;
    run_s(4);
    int hot = st_hold[0];
    CHECK(st_tune == 0 && st_volt == 3756 && hot >= 420 && hot < 422,
            "ADR-0099: the search's Boost over 143 W: 1 MHz lower at a time (%d MHz)", hot);
    st_pout = 140;
    run_s(SH_TUNE_GUARD_UP_MS / 1000 + 60);
    CHECK(st_hold[0] == hot, "140 W: stays where it is (back up only under 140 W)");
    st_pout = 120;
    run_s(2 * SH_TUNE_GUARD_UP_MS / 1000 + 60);
    CHECK(st_hold[0] == 422, "120 W for 10 min and more: up again (%d MHz)", st_hold[0]);
    CHECK(send("slot-store-1-g-41") == MC_SET_OK, "from here a place with the power guard");
    trip105();
    CHECK(factory(), "105 degC with a profile: factory");
    /* 0.7.11 (ADR-0028): again after 10 min, 4 MHz lower; after 20 MHz it stays off */
    st_now += SH_TUNE_RETRY_MS - 2000;
    sh_tune_tick();
    CHECK(factory(), "0.7.11: not again before 10 min");
    st_now += 2000;
    sh_tune_tick();
    CHECK(st_tune == 0 && st_volt == 3756 && st_hold[0] == 418 && st_off[4] == -20,
            "0.7.11: after 10 min again, 4 MHz lower (418 MHz), chip 5 -20 kept");
    for (int k = 2; k <= 5; k++) {
        trip105();
        st_now += SH_TUNE_RETRY_MS;
        sh_tune_tick();
    }
    CHECK(st_tune == 0 && st_hold[0] == 402, "0.7.11: 5th trip: again at 402 MHz (20 under 422)");
    for (int k = 6; k <= 9; k++) {
        trip105();
        CHECK(factory(), "trip %d: factory", k);
        st_now += SH_TUNE_RETRY_MS;
        sh_tune_tick();
        CHECK(st_tune == 0 && st_hold[0] == 402,
                "krok 117: ...and after 10 min again at 402 MHz, never off until a restart");
    }
    st_mode = 1;
    sh_tune_tick();
    st_now += 2 * SH_TUNE_APPLY_DELAY_MS;
    sh_tune_tick();
    CHECK(factory(), "profile of mode 2 is not applied in mode 1");
    st_mode = 2;
    sh_tune_tick();
    st_now += SH_TUNE_APPLY_DELAY_MS + 1000;
    sh_tune_tick();
    CHECK(st_tune == 0 && st_hold[0] == 422,
            "ADR-0046: another mode and back re-arms the Boost (from its own point, 422 MHz)");
    send("off");
    /* a fresh profile, then the user switches the work mode and back */
    cool(), send("volt-3700");
    CHECK(send("save") == MC_SET_OK && st_tune == 0, "save re-arms the profile (3700 mV)");
    send("slot-drop-1");
    st_mode = 1;
    sh_tune_tick();
    CHECK(factory(), "user switches to mode 1: factory");
    st_mode = 2;
    sh_tune_tick();
    st_now += SH_TUNE_APPLY_DELAY_MS + 1000;
    sh_tune_tick();
    CHECK(st_tune == 0 && st_volt == 3700, "back in mode 2: profile applied again (not suspended)");

    printf("== 0.6.0 boost on / off (High = factory, Boost = profile)\n");
    CHECK(send("boost-off") == MC_SET_OK && !strcmp(st_boost, "off") && factory(),
            "boost-off: stored off, profile running -> factory at once");
    CHECK(!strcmp(st_store, "2 3700 0 0,0,0,0,0,0,0,0,0,0,0,0"), "boost-off keeps the profile");
    st_now += 3 * SH_TUNE_APPLY_DELAY_MS;
    sh_tune_tick();
    sh_tune_tick();
    CHECK(factory(), "boost off: the profile is not applied (mode 2 = factory High)");
    sh_tune_respawn();
    sh_tune_tick();
    st_now += 2 * SH_TUNE_APPLY_DELAY_MS;
    sh_tune_tick();
    CHECK(factory(), "boost off survives an asic_miner restart");
    CHECK(send("boost-on") == MC_SET_OK && !strcmp(st_boost, "on"), "boost-on: stored on");
    st_now += SH_TUNE_BOOST_SOON_MS - 1000;
    sh_tune_tick();
    CHECK(factory(), "boost-on: not before 10 s");
    st_now += 2000;
    sh_tune_tick();
    CHECK(st_tune == 0 && st_volt == 3700, "boost-on while mining in mode 2: profile within 10 s");
    send("boost-off");
    st_mode = 1;
    sh_tune_tick();
    CHECK(send("boost-on") == MC_SET_OK, "boost-on in mode 1 accepted");
    st_now += 2 * SH_TUNE_APPLY_DELAY_MS;
    sh_tune_tick();
    CHECK(factory(), "boost-on in mode 1: the mode 2 profile waits");
    st_mode = 2;
    sh_tune_tick();
    st_now += SH_TUNE_APPLY_DELAY_MS - 1000;
    sh_tune_tick();
    CHECK(factory(), "then mode 2: the usual 2 min after the switch");
    st_now += 2000;
    sh_tune_tick();
    CHECK(st_tune == 0 && st_volt == 3700, "...and applied");
    st_tmax = 105;
    sh_tune_tick();
    st_tmax = 90;
    st_now += 3 * SH_TUNE_APPLY_DELAY_MS;
    sh_tune_tick();
    CHECK(factory(), "safety trip suspends the profile");
    send("boost-on");
    st_now += SH_TUNE_BOOST_SOON_MS + 1000;
    sh_tune_tick();
    CHECK(st_tune == 0 && st_volt == 3700, "boost-on re-arms a suspended profile");
    send("boost-off");
    cool(), send("volt-3720");
    CHECK(send("save") == MC_SET_OK && !strcmp(st_boost, "on"), "save turns boost on again");
    CHECK(send("clear") == MC_SET_OK && !strcmp(st_store, "off") && factory(),
            "clear: stored off, factory");

    printf("== 0.7.1 stamp for the Boost autotest (ADR-0016)\n");
    {
        sh_tune_stamp a, b;
        CHECK(stamp(&a) == 0 && a.id[0], "stamp file written (r=%s why=%s)", a.id, a.why);
        CHECK(send("mark-5") == MC_SET_OK && stamp(&b) == 0 && b.mark == 5 && !strcmp(a.id, b.id),
                "mark-5 answered, id unchanged");
        CHECK(send("mark-0") == MC_SET_ERR_ARG, "mark-0 refused");
        send("off");
        CHECK(stamp(&b) == 0 && !strcmp(a.id, b.id), "off with nothing tuned: id unchanged");
        cool(), send("volt-3600");
        CHECK(stamp(&b) == 0 && !strcmp(a.id, b.id), "a setting: id unchanged");
        st_tmax = 105;
        sh_tune_tick();
        st_tmax = 90;
        CHECK(stamp(&b) == 0 && strcmp(a.id, b.id) && !strcmp(b.why, "hottest chip at the limit") &&
                        b.mark == 5,
                "safety trip: new id %s, why \"%s\", mark kept", b.id, b.why);
        a = b;
        cool(), send("volt-3600");
        st_mode = 1;
        sh_tune_tick();
        st_mode = 2;
        CHECK(stamp(&b) == 0 && strcmp(a.id, b.id) && !strcmp(b.why, "work mode changed"),
                "mode change: %s", b.why);
        a = b;
        cool(), send("volt-3600");
        sh_tune_respawn();
        CHECK(stamp(&b) == 0 && strcmp(a.id, b.id) && !strcmp(b.why, "asic_miner restarted"),
                "asic_miner restart: %s", b.why);
        a = b;
        cool(), send("volt-3600");
        send("off");
        CHECK(stamp(&b) == 0 && strcmp(a.id, b.id) && !strcmp(b.why, "sh-tune off"),
                "off while tuned: %s", b.why);
    }
    printf("== 0.7.1 a setting still queued when a safety trips is refused for 5 s\n");
    cool();
    send("volt-3700");
    st_tmax = 105;
    sh_tune_tick();
    st_tmax = 90;
    CHECK(send("volt-3790") == MC_SET_ERR_STATE && factory(),
            "volt right after the trip: refused, factory stays");
    CHECK(send("freq-432") == MC_SET_ERR_STATE && send("chip-3-20") == MC_SET_ERR_STATE,
            "freq and chip too");
    CHECK(send("ping") == MC_SET_OK && send("off") == MC_SET_OK && send("mark-9") == MC_SET_OK,
            "ping, off, mark go through");
    st_now += SH_TUNE_COOLDOWN_MS - 100;
    CHECK(send("volt-3700") == MC_SET_ERR_STATE, "4.9 s after: still refused");
    st_now += 200;
    CHECK(send("volt-3700") == MC_SET_OK && st_tune == 0, "5 s after: accepted");
    {
        sh_tune_stamp a, b;
        stamp(&a);
        st_volt_rc = -2; /* aging */
        CHECK(send("volt-3720") == MC_SET_ERR_HW && stamp(&b) == 0 && strcmp(a.id, b.id) &&
                        !strcmp(b.why, "setting refused: volt-3720"),
                "a refused setting changes the stamp (why \"%s\")", b.why);
        st_volt_rc = 0;
        a          = b;
        CHECK(send("freq-700") != MC_SET_OK, "freq-700 refused");
        stamp(&b);
        CHECK(!strcmp(a.id, b.id),
                "(refused already by the parser: never reaches mm_miner, stamp unchanged)");
        send("off");
        cool();
        send("volt-3700");
    }
    sh_tune_respawn();
    CHECK(send("volt-3700") == MC_SET_ERR_STATE, "after an asic_miner restart: refused too");
    cool();
    send("volt-3700");
    send("off");
    CHECK(send("volt-3650") == MC_SET_OK, "after the user's own off: no wait");
    send("off");
    test_085();
    test_046();
    test_053();
    test_free();
    test_auto_tuned();
    test_more_tuned();
    test_own_tuned();
    test_matrix();
    test_supply();
    test_limit();
    test_plain_supply();
    unlink(SH_SOURCE_FILE);
    unlink(SH_LIC_FILE);
    unlink(SH_TUNE_STAMP_FILE);
    unlink(SH_TUNE_PROFILES_FILE);

    printf("test_sh_tune_mm: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
#endif
