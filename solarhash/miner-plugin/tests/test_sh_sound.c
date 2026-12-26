// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the sounds (sh_sound.c, sh_sound_mm.c, 0.8.18, krok 91).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test zvuků: nastavení, zpráva core → mm, rytmy, příkaz, přehrání jednou, ticho, test.
 */
#include "sh_sound.h"

#include "osif.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}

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

/* the buzzer: how long it was on (ms of 20 ms steps) and how often it started */
static int g_on, g_on_ms, g_starts, g_lo = 99999, g_hi, g_tones[64], g_nt;
void       sh_sound_out(int hz)
{
    if (hz && hz != g_on && g_nt < 64)
        g_tones[g_nt++] = hz; /* krok 100: the tones in order */
    if (hz && !g_on)
        g_starts++;
    if (hz && hz < g_lo)
        g_lo = hz;
    if (hz > g_hi)
        g_hi = hz;
    g_on = hz;
}

static void put(const sh_sound_msg *m)
{
    char  line[200];
    FILE *f = fopen(SH_SOUND_FILE, "w");
    sh_sound_msg_line(m, line, sizeof line);
    fputs(line, f);
    fclose(f);
}

/* the LED thread for ms, every 20 ms */
static uint64_t g_ms = 1000000;
static void     run(int ms, int pover)
{
    for (int t = 0; t < ms; t += 20) {
        sh_sound_step(g_ms, pover);
        g_on_ms += g_on ? 20 : 0;
        g_ms += 20;
    }
}

int main(void)
{
    sh_sound_cfg c;
    char         b[200];
    printf("== settings and the message\n");
    sh_sound_cfg_default(&c);
    CHECK(c.on && c.ev[0] && c.ev[1] && c.ev[2] && c.ev[3], "default: all on");
    c.ev[SH_SOUND_CAUT] = 0;
    CHECK(sh_sound_cfg_line(&c, b, sizeof b) == 0 &&
                    !strcmp(b, "on=1 blk=1 warn=1 pov=1 caut=0 chg=1 beep=0"),
            "line: %s", b);
    sh_sound_cfg d;
    CHECK(sh_sound_cfg_parse(b, &d) == 0 && !memcmp(&c, &d, sizeof c), "read back");
    CHECK(sh_sound_cfg_parse("junk", &d) < 0 && d.on && d.ev[3], "junk: defaults (all on)");
    sh_sound_msg m, m2;
    memset(&m, 0, sizeof m);
    m.cfg  = c;
    m.n[0] = 3, m.n[1] = 7, m.n[6] = 4, m.test = 2, m.test_kind = 1, m.t = 1766160000, m.quiet = 1;
    m.cfg.bell = 1;
    m.test_hz  = 4000;
    CHECK(sh_sound_msg_line(&m, b, sizeof b) == 0 && sh_sound_msg_parse(b, &m2) == 0 &&
                    !memcmp(&m, &m2, sizeof m),
            "message read back: %s", b);

    printf("== patterns\n");
    /* 0.8.23 krok 108 (Libor 19. 12. 21:01: "2khz", "3khz") */
    CHECK(sh_sound_tone(SH_SOUND_WARN, 0) == 3000 && sh_sound_tone(SH_SOUND_WARN, 699) == 3000 &&
                    sh_sound_tone(SH_SOUND_WARN, 700) == -1,
            "VÝSTRAHA: one long tone of 700 ms at 3 kHz");
    CHECK(sh_sound_tone(SH_SOUND_CHG, 0) == 2000 && sh_sound_tone(SH_SOUND_CHG, 50) == -1,
            "a change: a tick of 50 ms at 2 kHz");
    CHECK(sh_sound_tone(SH_SOUND_SAVE, 0) == 2000 && sh_sound_tone(SH_SOUND_SAVE, 50) == 0 &&
                    sh_sound_tone(SH_SOUND_SAVE, 120) == 3000 &&
                    sh_sound_tone(SH_SOUND_SAVE, 160) == -1,
            "saved: 2 kHz, gap, 3 kHz (up)");
    CHECK(sh_sound_tone(SH_SOUND_REJ, 0) == 3000 && sh_sound_tone(SH_SOUND_REJ, 100) == 0 &&
                    sh_sound_tone(SH_SOUND_REJ, 145) == 2000 &&
                    sh_sound_tone(SH_SOUND_REJ, 544) == 2000 &&
                    sh_sound_tone(SH_SOUND_REJ, 545) == -1,
            "refused: 3 kHz short, gap, 2 kHz long 400 ms (down)");
    CHECK(sh_sound_tone(SH_SOUND_POV, 0) == 2000 && sh_sound_tone(SH_SOUND_POV, 100) == 0 &&
                    sh_sound_tone(SH_SOUND_POV, SH_SOUND_POV_PERIOD_MS) == -1 &&
                    SH_SOUND_POV_PERIOD_MS == 2000,
            "155 W: a tick every 2 s");
    CHECK(sh_sound_tone(SH_SOUND_BLK, 0) == -1 && sh_sound_tone(SH_SOUND_CAUT, 0) == -1,
            "a block and POZOR: silent");
    CHECK(sh_sound_level(SH_SOUND_WARN, 0) == 1 && sh_sound_level(SH_SOUND_WARN, 700) == -1,
            "a buzzer without tones: the same tick on / off");

    printf("== the command\n");
    int tk = -1;
    sh_sound_cfg_default(&c);
    CHECK(sh_sound_args(NULL, &c, &tk) == SH_SOUND_OP_READ && sh_sound_args("", &c, &tk) == 0,
            "read");
    CHECK(sh_sound_args("caut-off", &c, &tk) == SH_SOUND_OP_SET && !c.ev[3] && c.ev[1], "caut-off");
    CHECK(sh_sound_args("off", &c, &tk) == SH_SOUND_OP_SET && !c.on, "off");
    CHECK(sh_sound_args("test-blk", &c, &tk) == SH_SOUND_OP_TEST && tk == 0, "test-blk");
    CHECK(sh_sound_args("test-x", &c, &tk) < 0 && sh_sound_args("blk-maybe", &c, &tk) < 0 &&
                    sh_sound_args("nope", &c, &tk) < 0,
            "nonsense refused");
    CHECK(sh_sound_describe(&c, b, sizeof b) == 0 &&
                    !strcmp(b, "SOUND[off blk warn pov chg] BUZ[tone]"),
            "%s", b);
    CHECK(sh_sound_args("chg-off", &c, &tk) == SH_SOUND_OP_SET && !c.ev[SH_SOUND_CHG] &&
                    !c.ev[SH_SOUND_SAVE] && !c.ev[SH_SOUND_REJ],
            "chg-off: change, save and refusal all off");
    CHECK(sh_sound_args("save-off", &c, &tk) < 0 && sh_sound_args("test-rej", &c, &tk) == 2 &&
                    tk == SH_SOUND_REJ,
            "save has no switch of its own; test-rej plays it");
    CHECK(sh_sound_args("bell", &c, &tk) == SH_SOUND_OP_SET && c.bell &&
                    sh_sound_args("tone", &c, &tk) == SH_SOUND_OP_SET && !c.bell,
            "bell / tone");

    printf("== mm_miner: what core_miner asked for, once\n");
    unlink(SH_SOUND_FILE);
    sh_sound_mm_reset();
    memset(&m, 0, sizeof m);
    sh_sound_cfg_default(&m.cfg);
    m.n[SH_SOUND_WARN] = 5; /* alerts from before the start */
    m.test_kind        = -1;
    m.t                = (long long)time(NULL);
    put(&m);
    run(2000, 0);
    CHECK(g_starts == 0, "the first message is the baseline: nothing from before plays");
    m.n[SH_SOUND_WARN]++;
    m.t = (long long)time(NULL);
    put(&m);
    run(3000, 0);
    CHECK(g_starts == 1 && g_on_ms >= 700 && g_on_ms <= 720 && g_hi == 3000,
            "a new VÝSTRAHA: one tone, once (%d, %d ms, %d Hz)", g_starts, g_on_ms, g_hi);
    run(3000, 0);
    CHECK(g_starts == 1, "and not again");
    g_starts = g_on_ms = 0;
    m.quiet            = 1;
    m.n[SH_SOUND_CAUT] = 1;
    m.t                = (long long)time(NULL);
    put(&m);
    run(2000, 0);
    CHECK(g_starts == 0, "quiet hours: a new POZOR stays quiet");
    run(3000, 1);
    CHECK(g_starts == 0, "quiet hours: the 155 W countdown too (ticho je ticho)");
    m.test++, m.test_kind = SH_SOUND_BLK;
    m.t = (long long)time(NULL);
    put(&m);
    run(6000, 0);
    CHECK(g_starts == 0, "test-blk: a block is silent now (%d)", g_starts);
    g_starts = 0;
    m.quiet  = 0;
    m.t      = (long long)time(NULL);
    put(&m);
    run(1000, 0);
    run(5000, 1);
    CHECK(g_starts >= 2 && g_starts <= 3,
            "the 155 W countdown: a tick every 2 s while it runs (%d)", g_starts);
    g_starts = 0;
    run(3000, 0);
    CHECK(g_starts == 0 && !g_on, "countdown over: quiet, buzzer off");
    m.cfg.ev[SH_SOUND_BLK] = 0;
    m.n[SH_SOUND_BLK]++;
    m.t = (long long)time(NULL);
    put(&m);
    run(4000, 0);
    CHECK(g_starts == 0, "the block sound switched off: nothing");
    m.cfg.on = 0;
    m.n[SH_SOUND_WARN]++;
    m.t = (long long)time(NULL);
    put(&m);
    run(3000, 1);
    CHECK(g_starts == 0, "all sounds off: nothing, the countdown neither");
    m.cfg.on = 1;
    m.t      = (long long)time(NULL) - 60;
    m.n[SH_SOUND_WARN]++;
    put(&m);
    run(3000, 0);
    CHECK(g_starts == 0, "an old message (core_miner silent): nothing");

    printf("== 0.8.20 krok 100: a sound for every change\n");
    unlink(SH_SOUND_OUT_FILE);
    sh_sound_mm_reset();
    memset(&m, 0, sizeof m);
    sh_sound_cfg_default(&m.cfg);
    m.test_kind = -1;
    m.t         = (long long)time(NULL);
    put(&m);
    run(1000, 0);
    g_starts = g_nt = 0;
    m.n[SH_SOUND_CHG]++;
    m.t = (long long)time(NULL);
    put(&m);
    run(1000, 0);
    CHECK(g_starts == 1 && g_nt == 1 && g_tones[0] == 2000, "a change: one tick at 2 kHz (%d)",
            g_starts);
    char  o[32] = "";
    FILE *of    = fopen(SH_SOUND_OUT_FILE, "r");
    if (of) {
        if (!fgets(o, sizeof o, of))
            o[0] = '\0';
        fclose(of);
    }
    CHECK(!strcmp(o, "none 1\n"), "what was played goes to the web: %s", o);
    g_starts = g_nt = 0;
    m.n[SH_SOUND_CHG]++, m.n[SH_SOUND_SAVE]++; /* one click: tune + fan + save */
    m.t = (long long)time(NULL);
    put(&m);
    run(1500, 0);
    CHECK(g_nt == 2 && g_tones[0] == 2000 && g_tones[1] == 3000,
            "a save with changes in one click: only the save, once (%d tones)", g_nt);
    g_starts = g_nt = 0;
    m.n[SH_SOUND_REJ]++, m.n[SH_SOUND_CHG]++;
    m.t = (long long)time(NULL);
    put(&m);
    run(1500, 0);
    CHECK(g_nt == 2 && g_tones[1] == 2000 && g_tones[0] == 3000,
            "refused in the burst: the refusal wins");
    g_starts = g_nt        = 0;
    m.cfg.ev[SH_SOUND_CHG] = m.cfg.ev[SH_SOUND_SAVE] = m.cfg.ev[SH_SOUND_REJ] = 0;
    m.n[SH_SOUND_CHG]++, m.n[SH_SOUND_REJ]++;
    m.t = (long long)time(NULL);
    put(&m);
    run(1500, 0);
    CHECK(g_starts == 0, "chg off: changes are silent");
    m.cfg.ev[SH_SOUND_CHG] = m.cfg.ev[SH_SOUND_SAVE] = m.cfg.ev[SH_SOUND_REJ] = 1;
    m.quiet                                                                   = 1;
    m.n[SH_SOUND_CHG]++;
    m.t = (long long)time(NULL);
    put(&m);
    run(1500, 0);
    CHECK(g_starts == 0, "quiet hours: a change is silent too (ticho je ticho)");
    m.test++, m.test_kind = SH_SOUND_SAVE;
    m.t = (long long)time(NULL);
    put(&m);
    run(1500, 0);
    CHECK(g_starts == 2, "test-save in the quiet hours: plays (%d)", g_starts);

    printf("== 0.8.22 krok 106: try a pitch\n");
    CHECK(sh_sound_hz_arg("hz-4000") == 4000 && sh_sound_hz_arg("hz-2000") == 2000 &&
                    sh_sound_hz_arg("hz-9000") == 9000,
            "hz-4000, the limits 2000 and 9000");
    CHECK(sh_sound_hz_arg("hz-1999") < 0 && sh_sound_hz_arg("hz-9001") < 0 &&
                    sh_sound_hz_arg("hz-") < 0 && sh_sound_hz_arg("hz-4k") < 0 &&
                    sh_sound_hz_arg("test-warn") < 0 && sh_sound_hz_arg(NULL) < 0,
            "out of range or junk: refused");
    m.quiet    = 1; /* also in the quiet hours, also in the beep mode */
    m.cfg.bell = 1;
    m.t        = (long long)time(NULL);
    put(&m);
    run(1000, 0);
    g_starts = g_nt = g_on_ms = 0;
    m.test++, m.test_kind = SH_SOUND_TEST_HZ, m.test_hz = 4000;
    m.t = (long long)time(NULL);
    put(&m);
    run(1500, 0);
    CHECK(g_starts == 1 && g_nt == 1 && g_tones[0] == 4000 && g_on_ms >= 400 && g_on_ms <= 420 &&
                    !g_on,
            "hz-4000: one tone of 400 ms at 4000 Hz (%d, %d ms)", g_starts, g_on_ms);
    g_starts = g_nt = 0;
    m.test++, m.test_hz = 8000;
    m.t = (long long)time(NULL);
    put(&m);
    run(1500, 0);
    CHECK(g_nt == 1 && g_tones[0] == 8000, "hz-8000 (the Nano's beep) too");
    unlink(SH_SOUND_OUT_FILE);
    unlink(SH_SOUND_FILE);
    printf("test_sh_sound: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
