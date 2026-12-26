// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – watchdog of the hash chips, pure logic
 * (0.7.2, ADR-0018, rule in sh_chip.h). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Logika hlídače čipů: kdy je čip mrtvý nebo jich chybí a kdy restartovat těžbu.
 */
#include "sh_chip.h"

#include <stdio.h>
#include <string.h>

static void window(sh_chip_st *st, int chips, const uint64_t *mw)
{
    st->n = chips;
    for (int i = 0; i < chips; i++)
        st->base[i] = mw[i];
}

static int act(sh_chip_st *st, uint64_t now_ms)
{
    if (st->gave_up || now_ms < st->next_ms)
        return SH_CHIP_NONE;
    if (st->restarts >= SH_CHIP_TRIES) {
        st->gave_up = 1;
        return SH_CHIP_GIVE_UP;
    }
    st->restarts++;
    st->next_ms     = now_ms + SH_CHIP_GAP_MS;
    st->n           = 0;
    st->short_since = 0;
    return SH_CHIP_RESTART;
}

int sh_chip_step(sh_chip_st *st, uint64_t now_ms, int in_work, int chips, const uint64_t *mw)
{
    uint64_t gain[SH_CHIP_MAX], sorted[SH_CHIP_MAX];

    if (!st)
        return SH_CHIP_NONE;
    if (!in_work || !mw || chips <= 0) {
        st->n           = 0; /* not mining: nothing judged, the window starts again */
        st->short_since = 0;
        return SH_CHIP_NONE;
    }
    if (chips > SH_CHIP_MAX)
        chips = SH_CHIP_MAX;
    if (chips < SH_CHIP_MAX) {
        if (!st->short_since)
            st->short_since = now_ms ? now_ms : 1;
        if (now_ms - st->short_since >= SH_CHIP_SHORT_MS) {
            st->bad_chip = 0;
            return act(st, now_ms);
        }
    } else {
        st->short_since = 0;
    }
    /* a new window: first look, other chip count, counters restarted (asic_miner restart) */
    int reset = st->n != chips;
    for (int i = 0; !reset && i < chips; i++)
        reset = mw[i] < st->base[i];
    if (reset) {
        window(st, chips, mw);
        return SH_CHIP_NONE;
    }
    for (int i = 0; i < chips; i++)
        gain[i] = sorted[i] = mw[i] - st->base[i];
    for (int i = 1; i < chips; i++) /* insertion sort, 12 at most */
        for (int j = i; j > 0 && sorted[j - 1] > sorted[j]; j--) {
            uint64_t x    = sorted[j];
            sorted[j]     = sorted[j - 1];
            sorted[j - 1] = x;
        }
    if (sorted[chips / 2] < SH_CHIP_GAIN_MIN)
        return SH_CHIP_NONE; /* the window is not full yet */
    int dead = 0;
    for (int i = 0; i < chips && !dead; i++)
        if (!gain[i])
            dead = i + 1;
    if (dead) {
        st->bad_chip = dead;
        return act(st, now_ms);
    }
    window(st, chips, mw);
    if (chips == SH_CHIP_MAX && (st->restarts || st->gave_up)) {
        st->restarts = 0;
        st->gave_up  = 0;
        st->bad_chip = 0;
        return SH_CHIP_BACK;
    }
    return SH_CHIP_NONE;
}

int sh_chip_describe(const sh_chip_st *st, char *buf, size_t cap)
{
    int r;
    if (!st || !buf || !cap)
        return -1;
    if (st->gave_up)
        r = snprintf(buf, cap, " CHIPS[gave-up chip %d]", st->bad_chip);
    else if (st->restarts)
        r = snprintf(buf, cap, " CHIPS[restart %d chip %d]", st->restarts, st->bad_chip);
    else
        r = snprintf(buf, cap, " CHIPS[ok]");
    return r < 0 || (size_t)r >= cap ? -1 : 0;
}

int sh_chip_log_facts(const char *log, char *out, size_t cap)
{
    if (!out || !cap)
        return -1;
    out[0] = '\0';
    if (!log)
        return 0;
    /* from the last enumeration on: what happened to this set-up of the chips */
    const char *p = log, *e = NULL;
    while ((p = strstr(p, "enumerate -> ")) != NULL)
        e = p++;
    int         n = -1, tries = 0;
    const char *from = log;
    if (e) {
        sscanf(e, "enumerate -> %d chip(s) (try %d)", &n, &tries);
        from = e;
    }
    unsigned crc[SH_CHIP_MAX] = { 0 };
    int      ri               = 0;
    for (p = from; (p = strstr(p, "CRC m:")) != NULL; p++) {
        int      m, a;
        unsigned fsm = 0, di = 0, chk = 0;
        if (sscanf(p, "CRC m:%d a:%d fsm_to:%u di_to:%u check_fail:%u", &m, &a, &fsm, &di, &chk) >=
                        2 &&
                a >= 0 && a < SH_CHIP_MAX)
            crc[a] += fsm + di + chk ? fsm + di + chk : 1;
    }
    for (p = from; (p = strstr(p, "ri error m:")) != NULL; p++) {
        int m, a;
        if (sscanf(p, "ri error m:%d a:%d", &m, &a) == 2 && a >= 0 && a < SH_CHIP_MAX)
            ri = a + 1; /* the last one */
    }
    int worst = -1;
    for (int i = 0; i < SH_CHIP_MAX; i++)
        if (crc[i] && (worst < 0 || crc[i] > crc[worst]))
            worst = i;
    size_t k = 0;
    if (n >= 0)
        k += (size_t)snprintf(out + k, cap - k, tries ? " | enum %d try %d" : " | enum %d", n,
                tries);
    if (worst >= 0 && k < cap)
        k += (size_t)snprintf(out + k, cap - k, " | crc c%dx%u", worst + 1, crc[worst]);
    if (ri && k < cap)
        k += (size_t)snprintf(out + k, cap - k, " | ri c%d", ri);
    return k < cap ? 0 : -1;
}
