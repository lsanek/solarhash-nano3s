// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Učení čipů – tabulka bodů, okno měření a textový soubor (bez hardwaru, viz sh_learn.h).
 */
#include "sh_learn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int sh_learn_add(sh_learn *l, int chip, int mv, int mhz, double err, int temp)
{
    double e = err * 100000.0;
    if (chip < 0 || chip >= SH_LEARN_CHIPS || mv <= 0 || mhz <= 0 || !(e >= 0) || e > 60000)
        return 0;
    for (int i = 0; i < l->n; i++) {
        sh_learn_pt *p = &l->p[i];
        if (p->chip != chip || p->mhz != mhz || abs(p->mv - mv) > SH_LEARN_MV_NEAR)
            continue;
        int n = p->n < SH_LEARN_N_MAX ? p->n + 1 : SH_LEARN_N_MAX;
        p->err += (float)((e - p->err) / n);
        p->temp = (uint8_t)temp;
        p->n    = (uint16_t)n;
        return 0;
    }
    int k = l->n;
    if (k >= SH_LEARN_MAX) {
        k = 0;
        for (int i = 1; i < SH_LEARN_MAX; i++)
            if (l->p[i].n < l->p[k].n)
                k = i;
        memmove(&l->p[k], &l->p[k + 1], (size_t)(SH_LEARN_MAX - 1 - k) * sizeof l->p[0]);
        k = SH_LEARN_MAX - 1;
    } else
        l->n++;
    sh_learn_pt *p = &l->p[k];
    p->chip        = (uint8_t)chip;
    p->mv          = (int16_t)mv;
    p->mhz         = (int16_t)mhz;
    p->temp        = (uint8_t)temp;
    p->n           = 1;
    p->err         = (float)e;
    return 1;
}

static void sums_clear(sh_learn_win *w)
{
    w->n = 0;
    memset(w->pass, 0, sizeof w->pass);
    memset(w->fail, 0, sizeof w->fail);
    memset(w->temp, 0, sizeof w->temp);
}

/* the readings so far into the points */
static int sample_add(sh_learn *l, sh_learn_win *w)
{
    int fresh = 0;
    for (int i = 0; i < SH_LEARN_CHIPS; i++) {
        double all = w->pass[i] + w->fail[i];
        if (all > 0)
            fresh |= sh_learn_add(l, i, w->mv, w->mhz[i], w->fail[i] / all,
                    (int)(w->temp[i] / w->n + 0.5));
    }
    sums_clear(w);
    return fresh;
}

int sh_learn_feed(sh_learn *l, sh_learn_win *w, const sh_learn_now *now)
{
    if (!now->ok) {
        memset(w, 0, sizeof *w);
        return -1;
    }
    if (abs(now->mv - w->mv) > SH_LEARN_MV_NEAR || memcmp(now->mhz, w->mhz, sizeof w->mhz)) {
        /* the chip tuning changes a chip every 6 min; when the telemetry shows a change late, the
         * sample is short – half of it is enough */
        int r = w->n >= SH_LEARN_SAMPLE_S / SH_LEARN_POLL_S / 2 ? sample_add(l, w) : -1;
        memset(w, 0, sizeof *w);
        w->mv = now->mv;
        memcpy(w->mhz, now->mhz, sizeof w->mhz);
        return r;
    }
    w->still_s += SH_LEARN_POLL_S;
    if (w->still_s < SH_LEARN_SETTLE_S)
        return -1;
    for (int i = 0; i < SH_LEARN_CHIPS; i++) {
        w->pass[i] += now->pass[i];
        w->fail[i] += now->fail[i];
        w->temp[i] += now->temp[i];
    }
    /* one reading short: a window of the chip tuning ends with its 12th */
    if (++w->n < SH_LEARN_SAMPLE_S / SH_LEARN_POLL_S - 1)
        return -1;
    return sample_add(l, w);
}

int sh_learn_format(const sh_learn *l, const sh_learn_now *now, char *buf, size_t cap)
{
    size_t n = 0;
    int    k = snprintf(buf, cap, "{\"v\":1,\"mv\":%d,\"mhz\":[", now->ok ? now->mv : 0);
    for (int i = 0; i < SH_LEARN_CHIPS; i++) {
        if (k < 0 || n + (size_t)k >= cap)
            return -1;
        n += (size_t)k;
        k = snprintf(buf + n, cap - n, "%s%d", i ? "," : "", now->ok ? now->mhz[i] : 0);
    }
    if (k < 0 || n + (size_t)k >= cap)
        return -1;
    n += (size_t)k;
    k = snprintf(buf + n, cap - n, "],\"pts\":[");
    for (int i = 0; i < l->n; i++) {
        const sh_learn_pt *p = &l->p[i];
        if (k < 0 || n + (size_t)k >= cap)
            return -1;
        n += (size_t)k;
        k = snprintf(buf + n, cap - n, "%s[%d,%d,%d,%d,%d,%d]", i ? "," : "", p->mv, p->chip + 1,
                p->mhz, (int)(p->err + 0.5f), p->n, p->temp);
    }
    if (k < 0 || n + (size_t)k + 4 >= cap)
        return -1;
    n += (size_t)k;
    strcpy(buf + n, "]}\n");
    return 0;
}

int sh_learn_parse(sh_learn *l, const char *text)
{
    const char *s = text ? strstr(text, "\"pts\":[") : NULL;
    memset(l, 0, sizeof *l);
    if (!s || strncmp(text, "{\"v\":1,", 7) != 0)
        return -1;
    s += 7;
    while (l->n < SH_LEARN_MAX) {
        int mv, c, f, e, n, t, used = 0;
        if (sscanf(s, " [%d,%d,%d,%d,%d,%d]%n", &mv, &c, &f, &e, &n, &t, &used) != 6 || !used)
            break;
        s += used;
        if (*s == ',')
            s++;
        if (mv <= 0 || mv > 6000 || c < 1 || c > SH_LEARN_CHIPS || f <= 0 || f > 2000 || e < 0 ||
                e > 60000 || n < 1 || n > SH_LEARN_N_MAX || t < 0 || t > 200)
            continue;
        sh_learn_pt *p = &l->p[l->n++];
        p->mv          = (int16_t)mv;
        p->chip        = (uint8_t)(c - 1);
        p->mhz         = (int16_t)f;
        p->err         = (float)e;
        p->n           = (uint16_t)n;
        p->temp        = (uint8_t)t;
    }
    return 0;
}

int sh_learn_journal(sh_learn *l, const char *line, int mv, const int base[SH_LEARN_CHIPS])
{
    double      v[SH_LEARN_OLD_COLS];
    int         cols = 1;
    const char *s    = line;
    for (const char *p = line; *p && *p != '\n'; p++)
        cols += *p == ',';
    if (cols != SH_LEARN_OLD_COLS)
        return 0;
    memset(v, 0, sizeof v);
    for (int i = 0; i < SH_LEARN_OLD_COLS - 1; i++) {
        v[i] = strtod(s, NULL); /* the phase (column 2) reads as 0 */
        s    = strchr(s, ',') + 1;
    }
    if (v[3] <= 0) /* a dropped window has no errors */
        return 0;
    for (int i = 4; i < SH_LEARN_OLD_COLS - 1; i++)
        if (!(v[i] > -10000 && v[i] < 10000)) /* a damaged line: MHz, errors, degrees never are */
            return 0;
    for (int i = 0; i < SH_LEARN_CHIPS; i++)
        sh_learn_add(l, i, mv, base[i] + (int)v[4 + i], v[16 + i], (int)v[28 + i]);
    return 1;
}

void sh_learn_slopes(const sh_learn *l, int mv, double slope[SH_LEARN_CHIPS])
{
    for (int c = 0; c < SH_LEARN_CHIPS; c++) {
        double sw = 0, sf = 0, se = 0, a = 0, b = 0;
        int    n = 0, lo = 0, hi = 0;
        slope[c] = 0;
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < l->n; i++) {
                const sh_learn_pt *p = &l->p[i];
                if (p->chip != c || abs(p->mv - mv) > SH_LEARN_MV_NEAR)
                    continue;
                double w = p->n < 20 ? p->n : 20;
                if (!pass) {
                    lo = !n || p->mhz < lo ? p->mhz : lo;
                    hi = !n || p->mhz > hi ? p->mhz : hi;
                    n++;
                    sw += w;
                    sf += w * p->mhz;
                    se += w * (double)p->err;
                } else {
                    a += w * (p->mhz - sf / sw) * ((double)p->err - se / sw);
                    b += w * (p->mhz - sf / sw) * (p->mhz - sf / sw);
                }
            }
            if (n < SH_LEARN_FIT_PTS || hi - lo < SH_LEARN_FIT_MHZ)
                break;
        }
        if (b > 0 && a > 0)
            slope[c] = a / b / 100000.0;
    }
}
