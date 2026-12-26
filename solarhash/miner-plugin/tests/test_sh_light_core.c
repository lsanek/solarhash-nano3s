// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the status light in core_miner (sh_light_core.c, 0.8.14,
 * ADR-0047). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test světla v core_miner proti stubům: chyby čipů, POTVRDIT, Pohotovost, hledání, 155 W,
 *     výstraha, blok 5 min, vypnutí, soubor pro mm_miner a příkaz sh-light.
 */
#include "api_plugin_cmds.h"
#include "miner_ipc.h"
#include "sh_light.h"
#include "sh_sound.h"

#include "osif.h"

#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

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

/* ---- the Nano ---- */
static struct {
    int      softoff, busy, chip_state, chips, pool_alive;
    int      temp[12];
    uint32_t pass[12], fail[12];
    double   best, net;
    uint64_t t;
    char     log[256];
} N;

void api_snapshot(mc_api_stats *s, void *ctx)
{
    (void)ctx;
    memset(s, 0, sizeof *s);
    s->telem.softoff_rsn = (uint8_t)N.softoff;
    s->telem.chip_n[0]   = N.softoff ? 0 : N.chips;
    for (int i = 0; i < 12; i++) {
        s->telem.chip_pvt_t[0][i] = (int16_t)N.temp[i];
        s->telem.chip_pass[0][i]  = N.pass[i];
        s->telem.chip_fail[0][i]  = N.fail[i];
        s->telem.chip_mw[0][i]    = N.pass[i] ? 700 : 0;
    }
    s->npools                 = 1;
    s->pool[0].stratum_active = 1;
    s->pool[0].status         = N.pool_alive ? "Alive" : "Dead";
    s->best_share             = N.best;
    s->net_difficulty         = N.net;
}
void sh_chip_core_state(char *buf, size_t cap)
{
    snprintf(buf, cap,
            N.chip_state == 2           ? " CHIPS[gave-up chip 3]"
                    : N.chip_state == 1 ? " CHIPS[restart 1 chip 3]"
                                        : " CHIPS[ok]");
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
    va_list ap;
    (void)lvl;
    va_start(ap, fmt);
    vsnprintf(N.log, sizeof N.log, fmt, ap);
    va_end(ap);
}

static void healthy(void)
{
    memset(&N, 0, sizeof N);
    N.chips      = 12;
    N.pool_alive = 1;
    N.net        = 1.1e14;
    N.best       = 2.5e6;
    N.t          = 1000000;
    for (int i = 0; i < 12; i++) {
        N.temp[i] = 80;
        N.pass[i] = 2000000;
        N.fail[i] = 30000;
    }
}

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

static int g_dark, g_exc; /* of the last file_state() */

/* the file mm_miner reads */
static int file_state(int *on)
{
    char      line[96] = "";
    int       st = -1, o = -1;
    long long t = 0;
    FILE     *f = fopen(SH_LIGHT_FILE, "r");
    if (f) {
        if (!fgets(line, sizeof line, f))
            line[0] = '\0';
        fclose(f);
    }
    if (sh_light_parse(line, &st, &o, &g_dark, &g_exc, &t) != 0 ||
            llabs(t - (long long)time(NULL)) > 5)
        return -1;
    if (on)
        *on = o;
    return st;
}

static int tick(uint64_t ms, int *on)
{
    N.t += ms;
    sh_light_core_tick(N.t);
    return file_state(on);
}

static mc_set_result cmd(const char *a, char *msg)
{
    return sh_light_setter(0, a, NULL, msg, 112, NULL);
}

int main(void)
{
    char msg[112];
    int  on = -1;

    remove(SH_LIGHT_CFG_FILE);
    remove(SH_POVER_FILE);
    remove(SH_POVER_LAST_FILE);
    remove(SH_TUNE_GUARD_FILE);
    put(SH_LIGHT_WIRELESS,
            "Inter-| sta-|   Quality        |   Discarded packets               "
            "| Missed | WE\n face | tus | link level noise |  nwid  crypt   frag "
            " retry   misc | beacon | 22\n wlan0: 0000   54.  -56.  -256        0 "
            "     0      0     12    345        7        0\n");
    healthy();
    sh_light_core_reset();

    printf("== a healthy Nano: the user's colour\n");
    CHECK(tick(2000, &on) == SH_LIGHT_NONE && on == 1, "state none, on (no settings file = on)");
    CHECK(cmd(NULL, msg) == MC_SET_INFO && !strcmp(msg, "LIGHT[on] SCH[off] STATE[none] W[] C[]"),
            "%s", msg);

    printf("== chip errors: amber until POTVRDIT\n");
    N.fail[5] = 98400; /* 4.69 %, 17. 12. 22:57 */
    CHECK(tick(2000, NULL) == SH_LIGHT_CAUT, "chip 6 over 2.5 %%: POZOR");
    CHECK(cmd(NULL, msg) == MC_SET_INFO && strstr(msg, "STATE[caut]") && strstr(msg, "C[err6]"),
            "%s", msg);
    CHECK(cmd("ack-c", msg) == MC_SET_OK && strstr(msg, "STATE[none]"),
            "POTVRDIT: dark at once: %s", msg);
    CHECK(tick(2000, NULL) == SH_LIGHT_NONE, "and stays dark");
    N.fail[8] = 101000;
    CHECK(tick(2000, NULL) == SH_LIGHT_CAUT, "chip 9 too: amber again");
    N.fail[5] = N.fail[8] = 30000;
    CHECK(tick(2000, NULL) == SH_LIGHT_NONE, "errors gone: dark");

    printf("== 0.8.18 krok 91: sounds – events counted for mm_miner, sh-sound\n");
    {
        sh_sound_msg sm;
        char         sl[200] = "";
        FILE        *sf      = fopen(SH_SOUND_FILE, "r");
        if (sf) {
            if (!fgets(sl, sizeof sl, sf))
                sl[0] = '\0';
            fclose(sf);
        }
        CHECK(sh_sound_msg_parse(sl, &sm) == 0 && sm.n[SH_SOUND_CAUT] == 2 &&
                        sm.n[SH_SOUND_WARN] == 0 && sm.cfg.on && !sm.quiet,
                "chip 6, then chip 9 appeared: 2 new POZOR for the sound (%s)", sl);
    }
    CHECK(sh_sound_setter(0, NULL, NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    !strcmp(msg, "SOUND[on blk warn pov caut chg] BUZ[tone] OUT[none 0]"),
            "sh-sound: %s", msg);
    CHECK(sh_sound_setter(0, "caut-off", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                    !strcmp(msg, "SOUND[on blk warn pov chg] BUZ[tone] OUT[none 0]"),
            "caut-off: %s", msg);
    CHECK(sh_sound_setter(0, "test-warn", NULL, msg, sizeof msg, NULL) == MC_SET_OK,
            "test-warn accepted");
    CHECK(sh_sound_setter(0, "loud", NULL, msg, sizeof msg, NULL) == MC_SET_ERR_ARG,
            "nonsense refused");
    sh_sound_setter(0, "caut-on", NULL, msg, sizeof msg, NULL);

    printf("== 0.8.20 krok 100: a sound for every change the user makes\n");
    {
        sh_sound_msg sm;
        char         sl[200];
#define LAST_MSG() \
    do { \
        sl[0]     = '\0'; \
        FILE *sf2 = fopen(SH_SOUND_FILE, "r"); \
        if (sf2) { \
            if (!fgets(sl, sizeof sl, sf2)) \
                sl[0] = '\0'; \
            fclose(sf2); \
        } \
        sh_sound_msg_parse(sl, &sm); \
    } while (0)
        LAST_MSG();
        unsigned c0 = sm.n[SH_SOUND_CHG], s0 = sm.n[SH_SOUND_SAVE], r0 = sm.n[SH_SOUND_REJ];
        sh_api_set_done("sh-tune", "use-2", 0, MC_SET_OK);
        LAST_MSG(); /* no tick of the light: written at once */
        CHECK(sm.n[SH_SOUND_CHG] == c0 + 1 && sm.n[SH_SOUND_SAVE] == s0,
                "a change accepted: chg, told mm_miner at once (%s)", sl);
        sh_api_set_done("sh-tune", "slot-save-2", 0, MC_SET_OK);
        LAST_MSG();
        CHECK(sm.n[SH_SOUND_SAVE] == s0 + 1, "a save: save");
        sh_api_set_done("workmode", "9", 0, MC_SET_ERR_ARG);
        LAST_MSG();
        CHECK(sm.n[SH_SOUND_REJ] == r0 + 1, "refused (any command, Canaan's too): rej");
        sh_api_set_done("sh-power", "", 1, MC_SET_INFO);
        sh_api_set_done("ledset", "", 0, MC_SET_INFO);
        sh_api_set_done("sh-sound", "test-warn", 0, MC_SET_OK);
        sh_api_set_done(NULL, "x", 0, MC_SET_OK);
        LAST_MSG();
        CHECK(sm.n[SH_SOUND_CHG] == c0 + 1 && sm.n[SH_SOUND_SAVE] == s0 + 1 &&
                        sm.n[SH_SOUND_REJ] == r0 + 1,
                "reads, an info answer, ZKUSIT: no change sound");
        sh_api_set_done("reboot_web", NULL, 0, MC_SET_OK);
        sh_api_set_done("sh-wifi", "", 0, MC_SET_ERR_ARG);
        LAST_MSG();
        CHECK(sm.n[SH_SOUND_CHG] == c0 + 1 && sm.n[SH_SOUND_REJ] == r0 + 1,
                "no arguments (a poll, reboot_web): silent");
        sh_api_set_done("softoff", "now", 0, MC_SET_OK);
        LAST_MSG();
        CHECK(sm.n[SH_SOUND_CHG] == c0 + 2, "softoff now (Canaan's): a change");
        CHECK(sh_sound_setter(0, "chg-off", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                        strstr(msg, "SOUND[on blk warn pov caut] BUZ[tone]"),
                "chg-off: %s", msg);
        LAST_MSG();
        CHECK(!sm.cfg.ev[SH_SOUND_CHG] && !sm.cfg.ev[SH_SOUND_SAVE] && !sm.cfg.ev[SH_SOUND_REJ],
                "chg-off: one switch for a change, a save and a refusal");
        CHECK(sh_sound_setter(0, "bell", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                        strstr(msg, "BUZ[bell]"),
                "bell: Canaan's beep only (%s)", msg);
        LAST_MSG();
        CHECK(sm.cfg.bell, "bell goes to mm_miner");
        put(SH_SOUND_OUT_FILE, "bell 7\n");
        CHECK(sh_sound_setter(0, NULL, NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                        strstr(msg, " OUT[bell 7]"),
                "what mm_miner played: %s", msg);
        put(SH_SOUND_OUT_FILE, "junk\n");
        sh_sound_setter(0, NULL, NULL, msg, sizeof msg, NULL);
        CHECK(strstr(msg, " OUT[none 0]") != NULL, "junk: OUT[none 0]");
        remove(SH_SOUND_OUT_FILE);
        sh_sound_setter(0, "tone", NULL, msg, sizeof msg, NULL);
        sh_sound_setter(0, "chg-on", NULL, msg, sizeof msg, NULL);
        /* 0.8.22 krok 106: try a pitch */
        unsigned t0 = sm.test;
        CHECK(sh_sound_setter(0, "hz-4000", NULL, msg, sizeof msg, NULL) == MC_SET_OK,
                "hz-4000 accepted");
        LAST_MSG();
        CHECK(sm.test == t0 + 1 && sm.test_kind == SH_SOUND_TEST_HZ && sm.test_hz == 4000,
                "told mm_miner at once: test %u kind %d %d Hz", sm.test, sm.test_kind, sm.test_hz);
        CHECK(sh_sound_setter(0, "hz-500", NULL, msg, sizeof msg, NULL) == MC_SET_ERR_ARG,
                "hz-500 refused (below 2000)");
        unsigned c1 = sm.n[SH_SOUND_CHG];
        sh_api_set_done("sh-sound", "hz-4000", 0, MC_SET_OK);
        LAST_MSG();
        CHECK(sm.n[SH_SOUND_CHG] == c1, "a pitch test: no change sound on top");
        sh_sound_cfg old;
        CHECK(sh_sound_cfg_parse("on=1 blk=1 warn=0 pov=1 caut=1", &old) == 0 &&
                        old.ev[SH_SOUND_CHG] && !old.bell && !old.ev[SH_SOUND_WARN],
                "a settings file of 0.8.19 (no chg): changes sound, the 2 / 3 kHz tones (krok "
                "108)");
        CHECK(sh_sound_cfg_parse("on=1 blk=1 warn=1 pov=1 caut=1 chg=0 bell=1", &old) == 0 &&
                        !old.bell && !old.ev[SH_SOUND_CHG],
                "a file of 0.8.20 (bell=): the tones, chg kept");
        CHECK(sh_sound_cfg_parse("on=1 blk=1 warn=1 pov=1 caut=1 chg=1 tone=0", &old) == 0 &&
                        !old.bell,
                "a file of 0.8.21/22 (tone=0, the beep): the tones now");
        CHECK(sh_sound_cfg_parse("on=1 blk=1 warn=1 pov=1 caut=1 chg=1 beep=1", &old) == 0 &&
                        old.bell,
                "beep=1: Canaan's beep only when chosen");
#undef LAST_MSG
    }

    printf("== pool and Wi-Fi\n");
    N.pool_alive = 0;
    CHECK(tick(2000, NULL) == SH_LIGHT_CAUT, "pool dead: POZOR");
    N.pool_alive = 1;
    put(SH_LIGHT_WIRELESS, "Inter-|\n face |\n wlan0: 0000   25.  -80.  -256 0 0 0 0 0 0\n");
    CHECK(tick(2000, NULL) == SH_LIGHT_CAUT && (cmd(NULL, msg), strstr(msg, "C[wifi]")),
            "Wi-Fi 25: POZOR wifi");
    remove(SH_LIGHT_WIRELESS);
    CHECK(tick(2000, NULL) == SH_LIGHT_NONE, "no Wi-Fi reading: nothing");

    printf("== VÝSTRAHA red, its own POTVRDIT\n");
    N.temp[3] = 105;
    CHECK(tick(2000, NULL) == SH_LIGHT_WARN, "105 degC: red");
    CHECK(cmd("ack-c", msg) == MC_SET_OK && strstr(msg, "STATE[warn]"), "ack-c does not ack it");
    CHECK(cmd("ack-w", msg) == MC_SET_OK && strstr(msg, "STATE[none]"), "ack-w: %s", msg);
    N.temp[3] = 80;
    put(SH_TUNE_GUARD_FILE, "low=20 wait=0 st=1\n");
    CHECK(tick(2000, NULL) == SH_LIGHT_WARN && (cmd(NULL, msg), strstr(msg, "W[fuse-stop]")),
            "the guard stopped the Boost: red again (a new key): %s", msg);
    remove(SH_TUNE_GUARD_FILE);
    put(SH_POVER_LAST_FILE, "1797596400 158\n");
    {
        char t[48];
        snprintf(t, sizeof t, "%lld 158\n", (long long)time(NULL) - 3600);
        put(SH_POVER_LAST_FILE, t);
    }
    CHECK(tick(2000, NULL) == SH_LIGHT_WARN, "a 155 W restart an hour ago: red");
    remove(SH_POVER_LAST_FILE);
    CHECK(tick(2000, NULL) == SH_LIGHT_NONE, "gone: dark");

    printf("== 155 W countdown, search, standby\n");
    {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        char t[32];
        snprintf(t, sizeof t, "%lld\n", (long long)ts.tv_sec * 1000LL + 20000);
        put(SH_POVER_FILE, t);
    }
    N.temp[3] = 106;
    CHECK(tick(2000, NULL) == SH_LIGHT_POVER, "countdown over VÝSTRAHA");
    remove(SH_POVER_FILE);
    N.temp[3] = 80;
    N.busy    = 1;
    CHECK(tick(2000, NULL) == SH_LIGHT_SEARCH, "Najít Boost runs: yellow");
    N.busy    = 0;
    N.softoff = MC_SOFTOFF_API;
    CHECK(tick(2000, NULL) == SH_LIGHT_STANDBY, "the user's standby: blue, pool not judged");
    N.softoff = 0;
    CHECK(tick(2000, NULL) == SH_LIGHT_NONE, "mining again");

    printf("== a block: strobe for 5 minutes\n");
    N.best = 1.2e14;
    CHECK(tick(2000, NULL) == SH_LIGHT_BLOCK && strstr(N.log, "BLOCK!"),
            "share over the network "
            "difficulty: %s",
            N.log);
    N.temp[3] = 106;
    CHECK(tick(2000, NULL) == SH_LIGHT_BLOCK, "over a VÝSTRAHA too");
    N.temp[3] = 80;
    CHECK(tick(SH_LIGHT_BLOCK_MS - 6000, NULL) == SH_LIGHT_BLOCK, "still at 4:58");
    CHECK(tick(4000, NULL) == SH_LIGHT_NONE, "over after 5 min");

    printf("== switched off on the page\n");
    CHECK(cmd("off", msg) == MC_SET_OK && strstr(msg, "LIGHT[off]"), "%s", msg);
    {
        char  t[64] = "";
        FILE *f     = fopen(SH_LIGHT_CFG_FILE, "r");
        if (f) {
            if (!fgets(t, sizeof t, f))
                t[0] = '\0';
            fclose(f);
        }
        CHECK(!strcmp(t, "on=0 sch=0 from=1320 to=420 exc=0\n"), "kept on the flash: %.*s",
                (int)strcspn(t, "\n"), t);
    }
    N.fail[0] = 90000;
    CHECK(tick(2000, &on) == SH_LIGHT_CAUT && on == 0, "the state is still judged, on=0 for mm");
    sh_light_core_reset();
    CHECK(tick(2000, &on) == SH_LIGHT_CAUT && on == 0, "after a restart still off");
    CHECK(cmd("on", msg) == MC_SET_OK && strstr(msg, "LIGHT[on]"), "on again");
    CHECK(tick(2000, &on) >= 0 && on == 1, "on=1");
    printf("== krok 75: dark hours by the Nano's clock\n");
    {
        time_t    now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        int  m = tm.tm_hour * 60 + tm.tm_min, a = (m + 1439) % 1440, b = (m + 3) % 1440;
        int  c = (m + 10) % 1440, e = (m + 20) % 1440;
        char s1[24], s2[24];
        snprintf(s1, sizeof s1, "sched-%02d%02d-%02d%02d", a / 60, a % 60, b / 60, b % 60);
        snprintf(s2, sizeof s2, "sched-%02d%02d-%02d%02d", c / 60, c % 60, e / 60, e % 60);
        CHECK(cmd(s1, msg) == MC_SET_OK && strstr(msg, " dark]"), "%s around now: dark (%s)", s1,
                msg);
        CHECK(tick(2000, NULL) >= 0 && g_dark == 1 && g_exc == 0, "the file for mm: dark=1 exc=0");
        CHECK(cmd("exc-on", msg) == MC_SET_OK && strstr(msg, " exc dark]"), "exc-on: %s", msg);
        CHECK(tick(2000, NULL) >= 0 && g_dark == 1 && g_exc == 1, "dark=1 exc=1");
        CHECK(cmd(s2, msg) == MC_SET_OK && !strstr(msg, "dark]"), "%s later: lit (%s)", s2, msg);
        CHECK(tick(2000, NULL) >= 0 && g_dark == 0, "dark=0");
        sh_light_core_reset();
        CHECK(cmd(NULL, msg) == MC_SET_INFO && strstr(msg, "SCH[") && strstr(msg, " exc]"),
                "kept over a restart: %s", msg);
        CHECK(cmd("sched-off", msg) == MC_SET_OK && strstr(msg, "SCH[off exc]"), "sched-off: %s",
                msg);
        CHECK(cmd(s1, msg) == MC_SET_OK && cmd("sched-off", msg) == MC_SET_OK &&
                        tick(2000, NULL) >= 0 && g_dark == 0,
                "switched off: never dark");
        CHECK(cmd("sched-2500-0100", msg) == MC_SET_ERR_ARG, "25:00 refused");
        cmd("exc-off", msg);
    }
    put(SH_LIGHT_CFG_FILE, "0\n"); /* as 0.8.14 before krok 75 kept it */
    sh_light_core_reset();
    CHECK(cmd(NULL, msg) == MC_SET_INFO && !strncmp(msg, "LIGHT[off] SCH[off]", 19),
            "the old file \"0\": off, no dark hours");
    cmd("on", msg);
    CHECK(cmd("blink", msg) == MC_SET_ERR_ARG && strstr(msg, "use ack-w"), "junk refused: %s", msg);
    CHECK(sh_light_reads(NULL) && sh_light_reads("") && !sh_light_reads("ack-w"),
            "a read only without argument (port 4028)");

    printf("== 0.8.45: the chip tuning, a chip at the limit\n");
    sh_light_core_reset(); /* nothing acknowledged */
    N.softoff = N.busy = N.chip_state = 0;
    N.pool_alive                      = 1;
    for (int i = 0; i < 12; i++) {
        N.temp[i] = 90;
        N.fail[i] = 30000;
    }
    CHECK(tick(2000, NULL) == SH_LIGHT_NONE, "a healthy Nano");
    /* 0.8.45: a chip at 2.5 % must not blink; the tuning has its own light and no POZOR of errors */
    uint32_t p3 = N.pass[3], f3 = N.fail[3];
    N.pass[3] = 97450, N.fail[3] = 2550;
    CHECK(tick(2000, NULL) == SH_LIGHT_CAUT, "2.55 %%: POZOR");
    N.pass[3] = 97600, N.fail[3] = 2400;
    CHECK(tick(2000, NULL) == SH_LIGHT_CAUT, "2.40 %%: still lit");
    N.busy = 2;
    CHECK(tick(2000, NULL) == SH_LIGHT_TUNE, "the chip tuning: violet");
    N.pass[3] = 97000, N.fail[3] = 3000;
    CHECK(tick(2000, NULL) == SH_LIGHT_TUNE, "errors while tuning: no POZOR");
    N.busy = 0;
    CHECK(tick(2000, NULL) == SH_LIGHT_CAUT, "after it they count again");
    N.pass[3] = 97750, N.fail[3] = 2250;
    CHECK(tick(2000, NULL) == SH_LIGHT_NONE, "under 2.3 %%: out");
    N.pass[3] = p3, N.fail[3] = f3;
    CHECK(tick(2000, NULL) == SH_LIGHT_NONE, "as before");

    printf(g_fail ? "test_sh_light_core: %d FAIL\n" : "test_sh_light_core: OK\n", g_fail);
    return g_fail ? 1 : 0;
}
