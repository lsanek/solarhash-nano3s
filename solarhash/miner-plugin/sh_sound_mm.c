// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – sounds in mm_miner (0.8.18, krok 91).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Zvuky v mm_miner: z vlákna LED (každých 20 ms) přehraje to, o co core_miner požádal,
 *     odpočet 155 W pípá celou dobu; bzučák Canaanu (beep_dev.c), jinak nic.
 */
#include "sh_sound.h"

#include "osif.h"

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

/* Canaan's buzzer (hal/platform/linux/beep_dev.c, mm_miner opens it); weak: core_miner and the
 * host tests link this file without it */
void beep_play(int en) __attribute__((weak));

/* 0.8.19 krok 94: the buzzer's evdev node of our own, for SND_TONE (a pitch); a buzzer that does
 * not take SND_TONE plays the same rhythm through Canaan's beep_play (SND_BELL) */
#define SH_SOUND_BITS(x) ((((x) - 1) / (8 * sizeof(long))) + 1)
static int g_tfd = -2; /* -2 not looked for yet, -1 none */

static int tone_open(void)
{
    char path[300];
    DIR *d = opendir("/dev/input");
    if (!d)
        return -1;
    struct dirent *e;
    int            fd = -1;
    while (fd < 0 && (e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "event", 5))
            continue;
        snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
        int f = open(path, O_RDWR | O_CLOEXEC);
        if (f < 0)
            continue;
        unsigned long snd[SH_SOUND_BITS(SND_CNT)] = { 0 };
        if (ioctl(f, EVIOCGBIT(EV_SND, sizeof snd), snd) >= 0 &&
                (snd[SND_TONE / (8 * sizeof(long))] >> (SND_TONE % (8 * sizeof(long)))) & 1UL)
            fd = f;
        else
            close(f);
    }
    closedir(d);
    osif_log(OSIF_LOG_INFO, "SolarHash sound: %s",
            fd >= 0 ? "the buzzer plays tones (SND_TONE)" : "no SND_TONE, on / off beeps only");
    return fd;
}

/* krok 100: how the last sound went out, for the web ("tone", "bell", "none") */
static const char *g_via = "none";
static int         g_bell;  /* the setting: Canaan's beep only */
static int         g_force; /* krok 106: a pitch test plays a tone also in the beep mode */

/* the buzzer at hz (0 = silent); weak: the host tests listen */
__attribute__((weak)) void sh_sound_out(int hz)
{
    int tone = !g_bell || g_force;
    if (tone && g_tfd == -2)
        g_tfd = tone_open();
    if (tone && g_tfd >= 0) {
        struct input_event ev;
        memset(&ev, 0, sizeof ev);
        ev.type  = EV_SND;
        ev.code  = SND_TONE;
        ev.value = hz;
        if (write(g_tfd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
            g_via = "tone";
            return;
        }
    }
    if (beep_play) {
        beep_play(hz > 0);
        g_via = "bell";
    }
}

#define SH_SOUND_READ_MS        200 /* krok 100: a change sounds at once */
#define SH_SOUND_STALE_S        10
#define SH_SOUND_POV_TEST_BEATS 3

/* the LED thread is the only caller: no lock */
static uint64_t     g_read_at;
static int          g_have; /* a message was read (the first one is the baseline) */
static sh_sound_msg g_m;    /* the last message */
static int          g_pend[SH_SOUND_KINDS];
static int          g_kind = -1; /* playing now */
static uint64_t     g_start;     /* ms the pattern started */
static int          g_pov_test;  /* beats of a pov test left */
static int          g_out = -1;  /* the tone the buzzer was told, Hz */
static unsigned     g_played;    /* krok 100: sounds started, for the web */
static int          g_hz_pend;   /* krok 106: a pitch test asked for, Hz */
static uint64_t     g_hz_until;  /* ... playing until (0 = not playing) */
static uint64_t     g_ack_first; /* krok 100: when the first of a burst of changes came */
static uint64_t     g_ack_hold;  /* ... and until when the next burst waits */

/* krok 100: one click in the web is often several commands (save = tune + fan + name): they are
 * gathered for SH_SOUND_ACK_GATHER_MS and only the strongest plays – refused, saved, changed */
#define SH_SOUND_ACK_GATHER_MS 250
#define SH_SOUND_ACK_HOLD_MS   600
static int is_ack(int k)
{
    return k == SH_SOUND_CHG || k == SH_SOUND_SAVE || k == SH_SOUND_REJ;
}

static void note_played(void) /* SH_SOUND_OUT_FILE: "tone 12" */
{
    g_played++;
    FILE *f = fopen(SH_SOUND_OUT_FILE ".tmp", "we");
    if (!f)
        return;
    fprintf(f, "%s %u\n", g_via, g_played);
    if (fclose(f) == 0)
        rename(SH_SOUND_OUT_FILE ".tmp", SH_SOUND_OUT_FILE);
}

static void out(int hz)
{
    hz = hz > 0 ? (hz + 5) / 10 * 10 : 0; /* 10 Hz steps: fewer writes in a sweep */
    if (hz == g_out)
        return;
    g_out = hz;
    sh_sound_out(hz);
}

static void read_msg(void)
{
    char         line[160] = "";
    sh_sound_msg m;
    FILE        *f = fopen(SH_SOUND_FILE, "re");
    if (f) {
        if (!fgets(line, sizeof line, f))
            line[0] = '\0';
        fclose(f);
    }
    long long now = (long long)time(NULL);
    if (sh_sound_msg_parse(line, &m) != 0 || m.t > now + SH_SOUND_STALE_S ||
            now - m.t > SH_SOUND_STALE_S) {
        g_m.cfg.on = 0; /* core_miner does not write: no sounds from it now */
        return;
    }
    if (g_have) {
        for (int k = 0; k < SH_SOUND_KINDS; k++)
            if (m.n[k] != g_m.n[k] && m.cfg.on && sh_sound_kind_on(&m.cfg, k) && !m.quiet)
                g_pend[k] = 1;
        if (m.test != g_m.test && m.test_kind == SH_SOUND_TEST_HZ && m.test_hz > 0)
            g_hz_pend = m.test_hz; /* krok 106 */
        else if (m.test != g_m.test && m.test_kind >= 0 && m.test_kind < SH_SOUND_KINDS) {
            if (m.test_kind == SH_SOUND_POV)
                g_pov_test = SH_SOUND_POV_TEST_BEATS;
            else
                g_pend[m.test_kind] = 2; /* a test: also in the quiet hours */
        }
    }
    g_m    = m;
    g_have = 1;
    if (m.cfg.bell != g_bell) { /* tones <-> Canaan's beep: silence the old way first */
        out(0);
        g_out  = -1;
        g_bell = m.cfg.bell;
    }
}

void sh_sound_step(uint64_t now_ms, int pover)
{
    if (!g_read_at || now_ms - g_read_at >= SH_SOUND_READ_MS || now_ms < g_read_at) {
        g_read_at = now_ms ? now_ms : 1;
        read_msg();
    }
    if (g_hz_pend) { /* krok 106: a pitch test goes before everything, as a tone */
        out(0);
        g_force    = 1;
        g_out      = -1;
        g_kind     = -1;
        g_hz_until = now_ms + SH_SOUND_TEST_HZ_MS;
        out(g_hz_pend);
        note_played();
        g_hz_pend = 0;
        return;
    }
    if (g_hz_until) {
        if (now_ms < g_hz_until)
            return;
        out(0); /* the tone off the way it went on, then back to the setting */
        g_hz_until = 0;
        g_force    = 0;
        g_out      = -1;
    }
    if (g_kind >= 0) {
        int hz = sh_sound_tone(g_kind, now_ms - g_start);
        if (hz >= 0) {
            out(hz);
            return;
        }
        g_kind = -1;
    }
    int acks = g_pend[SH_SOUND_CHG] || g_pend[SH_SOUND_SAVE] || g_pend[SH_SOUND_REJ];
    if (!acks)
        g_ack_first = 0;
    else if (!g_ack_first)
        g_ack_first = now_ms ? now_ms : 1;
    int ack_ready = acks && now_ms - g_ack_first >= SH_SOUND_ACK_GATHER_MS && now_ms >= g_ack_hold;
    static const int prio[] = { SH_SOUND_BLK, SH_SOUND_WARN, SH_SOUND_CAUT, SH_SOUND_REJ,
        SH_SOUND_SAVE, SH_SOUND_CHG };
    for (size_t i = 0; i < sizeof prio / sizeof prio[0]; i++)
        if (g_pend[prio[i]] && (!is_ack(prio[i]) || ack_ready)) {
            g_pend[prio[i]] = 0;
            if (is_ack(prio[i])) { /* the strongest of the burst: the rest goes */
                g_pend[SH_SOUND_CHG] = g_pend[SH_SOUND_SAVE] = g_pend[SH_SOUND_REJ] = 0;
                g_ack_first                                                         = 0;
                g_ack_hold = now_ms + SH_SOUND_ACK_HOLD_MS;
            }
            g_kind  = prio[i];
            g_start = now_ms;
            int hz  = sh_sound_tone(g_kind, 0);
            out(hz);
            if (hz > 0)
                note_played();
            return;
        }
    int pov = g_pov_test > 0 ||
            (pover && g_m.cfg.on && g_m.cfg.ev[SH_SOUND_POV] && !g_m.quiet && g_have);
    if (pov) { /* one beat after another while the countdown runs */
        if (g_pov_test > 0)
            g_pov_test--;
        g_kind  = SH_SOUND_POV;
        g_start = now_ms;
        out(sh_sound_tone(SH_SOUND_POV, 0));
        note_played();
        return;
    }
    out(0);
}

/* back to a fresh start (host tests) */
void sh_sound_mm_reset(void)
{
    g_read_at = 0;
    g_have    = 0;
    memset(&g_m, 0, sizeof g_m);
    memset(g_pend, 0, sizeof g_pend);
    g_kind      = -1;
    g_start     = 0;
    g_pov_test  = 0;
    g_out       = -1;
    g_played    = 0;
    g_ack_first = g_ack_hold = 0;
    g_hz_pend                = 0;
    g_hz_until               = 0;
    g_force                  = 0;
    g_bell                   = 0;
    g_via                    = "none";
}
