// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the black box, pure logic (0.8.16, krok 84).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Černá skříňka – kruh vzorků, CSV a souhrn pro čtení (bez souborů a hardwaru).
 */
#include "sh_bbox.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *const k_state[] = { "fac", "prof", "ramp", "framp", "man" };

const char *sh_bbox_state_name(int state)
{
    return state >= 0 && state <= SH_BBOX_MANUAL ? k_state[state] : "?";
}

void sh_bbox_push(sh_bbox *b, const sh_bbox_rec *r)
{
    if (!b || !r)
        return;
    b->r[b->head] = *r;
    b->head       = (b->head + 1) % SH_BBOX_N;
    if (b->n < SH_BBOX_N)
        b->n++;
}

int sh_bbox_hot(const sh_bbox_rec *r)
{
    return r &&
            (r->w >= SH_BBOX_HOT_W || (r->vin_mv > 0 && r->vin_mv < SH_BBOX_HOT_VIN) ||
                    r->tmax >= SH_BBOX_HOT_T);
}

int sh_bbox_line(const sh_bbox_rec *r, char *buf, size_t cap)
{
    if (!r || !buf || !cap)
        return -1;
    int n = snprintf(buf, cap, "%lld;%d;%d;%d;%d;%d;%d;%d;%s", r->t, r->w, r->vin_mv, r->iin_ma,
            r->rail_mv, r->pll, r->tmax, r->fan, sh_bbox_state_name(r->state));
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

int sh_bbox_parse_line(const char *line, sh_bbox_rec *r)
{
    char st[8];
    if (!line || !r)
        return -1;
    memset(r, 0, sizeof *r);
    if (sscanf(line, "%lld;%d;%d;%d;%d;%d;%d;%d;%7[a-z?]", &r->t, &r->w, &r->vin_mv, &r->iin_ma,
                &r->rail_mv, &r->pll, &r->tmax, &r->fan, st) != 9)
        return -1;
    r->state = -1;
    for (int i = 0; i <= SH_BBOX_MANUAL; i++)
        if (!strcmp(st, k_state[i]))
            r->state = i;
    return r->state >= 0 && r->t > 0 ? 0 : -1;
}

int sh_bbox_csv(const sh_bbox *b, char *buf, size_t cap)
{
    if (!b || !buf || !cap)
        return -1;
    size_t n     = (size_t)snprintf(buf, cap, "%s\n", SH_BBOX_HEAD);
    int    first = (b->head - b->n + SH_BBOX_N) % SH_BBOX_N;
    for (int i = 0; i < b->n; i++) {
        if (n >= cap)
            return -1;
        if (sh_bbox_line(&b->r[(first + i) % SH_BBOX_N], buf + n, cap - n) != 0)
            return -1;
        n += strlen(buf + n);
        if (n + 1 >= cap)
            return -1;
        buf[n++] = '\n';
        buf[n]   = '\0';
    }
    return 0;
}

int sh_bbox_summary(const char *csv, sh_bbox_sum *s)
{
    if (!csv || !s)
        return -1;
    memset(s, 0, sizeof *s);
    const char *p = csv;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t      l = e ? (size_t)(e - p) : strlen(p);
        char        line[96];
        sh_bbox_rec r;
        if (l < sizeof line) {
            memcpy(line, p, l);
            line[l] = '\0';
            if (sh_bbox_parse_line(line, &r) == 0) {
                if (!s->n || r.w > s->maxw)
                    s->maxw = r.w;
                if (r.vin_mv > 0 && (!s->minv || r.vin_mv < s->minv))
                    s->minv = r.vin_mv;
                s->last = r;
                s->n++;
            }
        }
        if (!e)
            break;
        p = e + 1;
    }
    return s->n ? 0 : -1;
}

int sh_bbox_describe(const sh_bbox_rec *now, const sh_bbox_sum *prev, char *buf, size_t cap)
{
    if (!buf || !cap)
        return -1;
    size_t n;
    if (now)
        n = (size_t)snprintf(buf, cap, "NOW[%d %d %s]", now->pll, now->rail_mv,
                sh_bbox_state_name(now->state));
    else
        n = (size_t)snprintf(buf, cap, "NOW[-]");
    if (n >= cap)
        return -1;
    if (!prev || !prev->n) {
        n += (size_t)snprintf(buf + n, cap - n, " PREV[-]");
        return n < cap ? 0 : -1;
    }
    time_t    t = (time_t)prev->last.t;
    struct tm tm;
    char      hm[16] = "?";
    if (localtime_r(&t, &tm))
        strftime(hm, sizeof hm, "%H:%M:%S", &tm);
    n += (size_t)snprintf(buf + n, cap - n,
            " PREV[%s %ds max %dW min %d.%02dV end %dW %dmV %dMHz %dC %s]", hm, prev->n, prev->maxw,
            prev->minv / 1000, prev->minv % 1000 / 10, prev->last.w, prev->last.rail_mv,
            prev->last.pll, prev->last.tmax, sh_bbox_state_name(prev->last.state));
    return n < cap ? 0 : -1;
}
