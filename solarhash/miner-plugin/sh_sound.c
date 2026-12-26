// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – sounds, pure logic (0.8.18, krok 91).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Zvuky – nastavení, zpráva core → mm, rytmy pípání a příkaz sh-sound (bez hardwaru).
 */
#include "sh_sound.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const k_kind[SH_SOUND_KINDS] = { "blk", "warn", "pov", "caut", "chg", "save",
    "rej" };

/* segments of a tone sweeping from f0 to f1 Hz over ms (f0 = 0: silent); a kind ends with ms 0.
 * 0.8.19 krok 94 (Libor 19. 12. 17:16, after the sci-fi and the chime samples: "hrozné" – the piezo
 * buzzer cannot sound nice): only VÝSTRAHA and the 155 W countdown, one short low quiet tick;
 * a block and POZOR stay silent */
typedef struct {
    uint16_t f0, f1, ms;
} seg;
/* 0.8.20 krok 100 (Libor 19. 12. 18:32 "dobře použij je", samples B1–B5): about 1000 Hz – the
 * 700 Hz 40 ms tick of krok 94 the piezo hardly played (ZKUSIT "nefunguje") */
/* 0.8.23 krok 108 (Libor 19. 12. 21:01, after trying 2–8 kHz on his Nano: "2khz", "3khz"):
 * the two pitches the piezo plays and he likes – 2 kHz low, 3 kHz high */
#define F SH_SOUND_HZ
#define H SH_SOUND_HZ_HI
static const seg k_none[] = { { 0, 0, 0 } };
static const seg k_warn[] = { { H, H, 700 }, { 0, 0, 0 } }; /* krok 104: really long */
static const seg k_pov[]  = { { F, F, 50 }, { 0, 0, SH_SOUND_POV_PERIOD_MS - 50 }, { 0, 0, 0 } };
static const seg k_chg[]  = { { F, F, 50 }, { 0, 0, 0 } };
static const seg k_save[] = { { F, F, 45 }, { 0, 0, 70 }, { H, H, 45 }, { 0, 0, 0 } }; /* up */
/* krok 104 (Libor 19. 12. 19:33 "ať je fakt poznat, že je dlouhé"): short, then 400 ms; down */
static const seg k_rej[] = { { H, H, 45 }, { 0, 0, 100 }, { F, F, 400 }, { 0, 0, 0 } };
#undef H
#undef F

static const seg *segs(int kind)
{
    switch (kind) {
    case SH_SOUND_WARN:
        return k_warn;
    case SH_SOUND_POV:
        return k_pov;
    case SH_SOUND_CHG:
        return k_chg;
    case SH_SOUND_SAVE:
        return k_save;
    case SH_SOUND_REJ:
        return k_rej;
    default:
        break;
    }
    return kind >= 0 && kind < SH_SOUND_KINDS ? k_none : NULL; /* a block, POZOR: silent */
}

int sh_sound_tone(int kind, uint64_t ms)
{
    const seg *p = segs(kind);
    if (!p)
        return -1;
    uint64_t t = 0;
    for (int i = 0; p[i].ms; i++) {
        if (ms < t + p[i].ms) {
            if (!p[i].f0)
                return 0;
            uint64_t d = ms - t;
            return (int)((int64_t)p[i].f0 + ((int64_t)p[i].f1 - p[i].f0) * (int64_t)d / p[i].ms);
        }
        t += p[i].ms;
    }
    return -1;
}

const char *sh_sound_kind_name(int kind)
{
    return kind >= 0 && kind < SH_SOUND_KINDS ? k_kind[kind] : "?";
}

void sh_sound_cfg_default(sh_sound_cfg *c)
{
    if (!c)
        return;
    c->on = 1;
    for (int i = 0; i < SH_SOUND_KINDS; i++)
        c->ev[i] = 1;
    c->bell = 0; /* krok 108: the tones 2 / 3 kHz (krok 104 had Canaan's beep: ~1 kHz was silent) */
}

int sh_sound_kind_on(const sh_sound_cfg *c, int kind)
{
    if (!c || kind < 0 || kind >= SH_SOUND_KINDS)
        return 0;
    return c->ev[kind < SH_SOUND_CFG_KINDS ? kind : SH_SOUND_CHG] != 0;
}

int sh_sound_cfg_line(const sh_sound_cfg *c, char *buf, size_t cap)
{
    if (!c || !buf || !cap)
        return -1;
    int n = snprintf(buf, cap, "on=%d blk=%d warn=%d pov=%d caut=%d chg=%d beep=%d", c->on ? 1 : 0,
            c->ev[0] ? 1 : 0, c->ev[1] ? 1 : 0, c->ev[2] ? 1 : 0, c->ev[3] ? 1 : 0,
            c->ev[SH_SOUND_CHG] ? 1 : 0, c->bell ? 1 : 0);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

int sh_sound_cfg_parse(const char *text, sh_sound_cfg *c)
{
    sh_sound_cfg d;
    sh_sound_cfg_default(&d);
    if (!c)
        return -1;
    *c = d;
    if (!text)
        return -1;
    int on, b, w, p, k, g = 1, bp = 0;
    /* krok 100: chg is new – a file of 0.8.18/0.8.19 has only the first five. krok 108: "beep=1"
     * only when chosen; "bell=" (0.8.20) and "tone=" (0.8.21/22) are dropped – everyone gets the
     * 2 / 3 kHz tones Libor picked */
    int n = sscanf(text, "on=%d blk=%d warn=%d pov=%d caut=%d chg=%d beep=%d", &on, &b, &w, &p, &k,
            &g, &bp);
    if (n == 6)
        bp = 0;
    if (n != 5 && n != 6 && n != 7)
        return -1;
    c->on               = on != 0;
    c->ev[0]            = b != 0;
    c->ev[1]            = w != 0;
    c->ev[2]            = p != 0;
    c->ev[3]            = k != 0;
    c->ev[SH_SOUND_CHG] = c->ev[SH_SOUND_SAVE] = c->ev[SH_SOUND_REJ] = g != 0;
    c->bell                                                          = bp != 0;
    return 0;
}

int sh_sound_msg_line(const sh_sound_msg *m, char *buf, size_t cap)
{
    char cfg[64];
    if (!m || !buf || !cap || sh_sound_cfg_line(&m->cfg, cfg, sizeof cfg) != 0)
        return -1;
    int n = snprintf(buf, cap, "%s quiet=%d n=%u,%u,%u,%u,%u,%u,%u test=%u,%d,%d t=%lld\n", cfg,
            m->quiet ? 1 : 0, m->n[0], m->n[1], m->n[2], m->n[3], m->n[4], m->n[5], m->n[6],
            m->test, m->test_kind, m->test_hz, m->t);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

int sh_sound_msg_parse(const char *line, sh_sound_msg *m)
{
    if (!line || !m)
        return -1;
    memset(m, 0, sizeof *m);
    int on, b, w, p, k, g, tn, q;
    if (sscanf(line,
                "on=%d blk=%d warn=%d pov=%d caut=%d chg=%d beep=%d quiet=%d "
                "n=%u,%u,%u,%u,%u,%u,%u test=%u,%d,%d t=%lld",
                &on, &b, &w, &p, &k, &g, &tn, &q, &m->n[0], &m->n[1], &m->n[2], &m->n[3], &m->n[4],
                &m->n[5], &m->n[6], &m->test, &m->test_kind, &m->test_hz, &m->t) != 19)
        return -1;
    m->cfg.on               = on != 0;
    m->cfg.ev[0]            = b != 0;
    m->cfg.ev[1]            = w != 0;
    m->cfg.ev[2]            = p != 0;
    m->cfg.ev[3]            = k != 0;
    m->cfg.ev[SH_SOUND_CHG] = m->cfg.ev[SH_SOUND_SAVE] = m->cfg.ev[SH_SOUND_REJ] = g != 0;
    m->cfg.bell                                                                  = tn != 0;
    m->quiet                                                                     = q != 0;
    return 0;
}

int sh_sound_level(int kind, uint64_t ms)
{
    int f = sh_sound_tone(kind, ms);
    return f < 0 ? -1 : f > 0; /* a buzzer without SND_TONE: the same rhythm, on / off */
}

static int kind_of(const char *s, size_t n)
{
    for (int i = 0; i < SH_SOUND_KINDS; i++)
        if (strlen(k_kind[i]) == n && !strncmp(s, k_kind[i], n))
            return i;
    return -1;
}

int sh_sound_hz_arg(const char *args)
{
    if (!args || strncmp(args, "hz-", 3))
        return -1;
    char *end = NULL;
    long  hz  = strtol(args + 3, &end, 10);
    if (end == args + 3 || *end || hz < SH_SOUND_HZ_MIN || hz > SH_SOUND_HZ_MAX)
        return -1;
    return (int)hz;
}

int sh_sound_args(const char *args, sh_sound_cfg *c, int *test_kind)
{
    if (!args || !*args)
        return SH_SOUND_OP_READ;
    if (!c)
        return -1;
    if (!strcmp(args, "on") || !strcmp(args, "off")) {
        c->on = args[1] == 'n';
        return SH_SOUND_OP_SET;
    }
    if (!strcmp(args, "bell") || !strcmp(args, "tone")) { /* krok 100: how the buzzer plays */
        c->bell = args[0] == 'b';
        return SH_SOUND_OP_SET;
    }
    if (!strncmp(args, "test-", 5)) {
        int k = kind_of(args + 5, strlen(args + 5));
        if (k < 0)
            return -1;
        if (test_kind)
            *test_kind = k;
        return SH_SOUND_OP_TEST;
    }
    const char *d = strchr(args, '-');
    if (!d)
        return -1;
    int k = kind_of(args, (size_t)(d - args));
    if (k < 0 || k >= SH_SOUND_CFG_KINDS || (strcmp(d + 1, "on") && strcmp(d + 1, "off")))
        return -1;
    c->ev[k] = d[2] == 'n';
    if (k == SH_SOUND_CHG) /* one switch for a change, a save and a refusal */
        c->ev[SH_SOUND_SAVE] = c->ev[SH_SOUND_REJ] = c->ev[k];
    return SH_SOUND_OP_SET;
}

int sh_sound_describe(const sh_sound_cfg *c, char *buf, size_t cap)
{
    if (!c || !buf || !cap)
        return -1;
    size_t n = (size_t)snprintf(buf, cap, "SOUND[%s", c->on ? "on" : "off");
    for (int i = 0; i < SH_SOUND_CFG_KINDS && n < cap; i++)
        if (c->ev[i])
            n += (size_t)snprintf(buf + n, cap - n, " %s", k_kind[i]);
    if (n < cap)
        n += (size_t)snprintf(buf + n, cap - n, "] BUZ[%s]", c->bell ? "bell" : "tone");
    return n < cap ? 0 : -1;
}
