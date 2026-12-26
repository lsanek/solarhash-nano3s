// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the status light, pure logic (0.8.14,
 * ADR-0047). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Světlo podle stavu – výstrahy jako kokpit, pořadí stavů, blok, efekty LED a příkaz sh-light.
 */
#include "sh_light.h"

#include <stdio.h>
#include <string.h>

static void key_add(sh_light_keys *k, const char *fmt, long long v)
{
    if (!k || k->n >= SH_LIGHT_KEYS)
        return;
    snprintf(k->k[k->n], SH_LIGHT_KEY_CAP, fmt, v);
    k->n++;
}

void sh_light_eval(const sh_light_in *in, sh_light_keys *warn, sh_light_keys *caut)
{
    if (warn)
        warn->n = 0;
    if (caut)
        caut->n = 0;
    if (!in)
        return;
    int chips = in->chips < 0 ? 0 : in->chips > SH_LIGHT_CHIPS ? SH_LIGHT_CHIPS : in->chips;
    /* VÝSTRAHA, in the order of the cockpit (C.alerts) */
    if (in->plast_t >= 1767225600LL && in->now - in->plast_t >= -300 &&
            in->now - in->plast_t < SH_LIGHT_PLAST_S)
        key_add(warn, "plast%lld", in->plast_t);
    int guard = in->guard_low >= 0;
    if (guard && in->guard_st == 1 /* SH_TUNE_GST_STOP */)
        key_add(warn, "fuse-stop", 0);
    else if (guard && in->guard_st == 0 && in->guard_wait)
        key_add(warn, "fuse-wait", 0);
    int hot = 0, working = 0;
    for (int i = 0; i < chips; i++) {
        if (in->temp[i] > hot)
            hot = in->temp[i];
        if (in->mw[i] > 0 || in->pass[i] > 0)
            working++;
    }
    if (hot >= SH_LIGHT_HOT_C)
        key_add(warn, "hot", 0);
    if (in->softoff && in->softoff != in->softoff_api)
        key_add(warn, "stopped", 0);
    if (chips && working < SH_LIGHT_CHIPS && !in->softoff)
        key_add(warn, "chips", 0);
    if (in->chip_state == 2)
        key_add(warn, "gave", 0);
    /* POZOR */
    if (guard && in->guard_st == 0 && !in->guard_wait && in->guard_low > SH_LIGHT_LOW_MHZ)
        key_add(caut, "low", 0);
    for (int i = 0; i < chips && !in->tuning; i++) {
        uint64_t all = (uint64_t)in->pass[i] + in->fail[i];
        unsigned lim = (in->err_was >> i) & 1u ? SH_LIGHT_ERR_OFF : SH_LIGHT_ERR_X100;
        if (all && (uint64_t)in->fail[i] * 10000u > (uint64_t)lim * all)
            key_add(caut, "err%lld", i + 1);
    }
    if (in->chip_state == 1)
        key_add(caut, "restart", 0);
    if (in->pool_ok == 0)
        key_add(caut, "pool", 0);
    if (in->wifi_q >= 0 && in->wifi_q < SH_LIGHT_WIFI_Q)
        key_add(caut, "wifi", 0);
}

int sh_light_lit(const sh_light_keys *now, const sh_light_keys *acked)
{
    if (!now)
        return 0;
    for (int i = 0; i < now->n; i++) {
        int seen = 0;
        for (int j = 0; acked && j < acked->n && !seen; j++)
            seen = !strcmp(now->k[i], acked->k[j]);
        if (!seen)
            return 1;
    }
    return 0;
}

int sh_light_pick(int block, int pover, int warn_lit, int caut_lit, int search, int standby)
{
    return block          ? SH_LIGHT_BLOCK
            : pover       ? SH_LIGHT_POVER
            : warn_lit    ? SH_LIGHT_WARN
            : caut_lit    ? SH_LIGHT_CAUT
            : search == 2 ? SH_LIGHT_TUNE
            : search      ? SH_LIGHT_SEARCH
            : standby     ? SH_LIGHT_STANDBY
                          : SH_LIGHT_NONE;
}

int sh_light_block(double best, double net_diff, double *last)
{
    if (!last)
        return 0;
    int hit = *last >= 0 && best > *last && net_diff > 0 && net_diff < 1e19 && best >= net_diff;
    *last   = best;
    return hit;
}

void sh_light_cfg_default(sh_light_cfg *c)
{
    if (!c)
        return;
    c->on   = 1;
    c->sch  = 0;
    c->from = 22 * 60;
    c->to   = 7 * 60;
    c->exc  = 0;
}

int sh_light_cfg_parse(const char *text, sh_light_cfg *c)
{
    sh_light_cfg d;
    sh_light_cfg_default(&d);
    if (c)
        *c = d;
    if (!text || !c)
        return -1;
    if ((text[0] == '0' || text[0] == '1') && (text[1] == '\0' || text[1] == '\n')) {
        c->on = text[0] == '1'; /* written before krok 75 */
        return 0;
    }
    if (sscanf(text, "on=%d sch=%d from=%d to=%d exc=%d", &d.on, &d.sch, &d.from, &d.to, &d.exc) !=
                    5 ||
            ((d.on | d.sch | d.exc) & ~1) || d.from < 0 || d.from > 1439 || d.to < 0 || d.to > 1439)
        return -1;
    *c = d;
    return 0;
}

int sh_light_cfg_line(const sh_light_cfg *c, char *buf, size_t cap)
{
    if (!c || !buf || !cap)
        return -1;
    int n = snprintf(buf, cap, "on=%d sch=%d from=%d to=%d exc=%d\n", c->on ? 1 : 0, c->sch ? 1 : 0,
            c->from, c->to, c->exc ? 1 : 0);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

int sh_light_in_window(int from, int to, int minute)
{
    if (minute < 0 || minute > 1439 || from == to)
        return 0;
    if (from < to)
        return minute >= from && minute < to;
    return minute >= from || minute < to;
}

int sh_light_line(int state, int on, int dark, int exc, long long now, char *buf, size_t cap)
{
    if (!buf || !cap || state < 0 || state >= SH_LIGHT_STATES)
        return -1;
    int n = snprintf(buf, cap, "state=%d on=%d t=%lld dark=%d exc=%d\n", state, on ? 1 : 0, now,
            dark ? 1 : 0, exc ? 1 : 0);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

int sh_light_parse(const char *line, int *state, int *on, int *dark, int *exc, long long *t)
{
    int       s, o, d, e;
    long long tt;
    if (!line || sscanf(line, "state=%d on=%d t=%lld dark=%d exc=%d", &s, &o, &tt, &d, &e) != 5 ||
            s < 0 || s >= SH_LIGHT_STATES || ((o | d | e) & ~1))
        return -1;
    if (state)
        *state = s;
    if (on)
        *on = o;
    if (dark)
        *dark = d;
    if (exc)
        *exc = e;
    if (t)
        *t = tt;
    return 0;
}

static uint32_t scale(uint32_t rgb, unsigned pct)
{
    uint32_t r = (rgb >> 16 & 0xFFu) * pct / 100u, g = (rgb >> 8 & 0xFFu) * pct / 100u,
             b = (rgb & 0xFFu) * pct / 100u;
    return r << 16 | g << 8 | b;
}

/* triangle 5..100 % over period ms */
static unsigned breath(uint64_t ms, unsigned period)
{
    unsigned p = (unsigned)(ms % period), half = period / 2;
    unsigned up = p < half ? p : period - p;
    return 5u + 95u * up / half;
}

int sh_light_frame_of(int state, uint64_t ms, uint32_t *frame, int n)
{
    uint32_t c;
    switch (state) {
    case SH_LIGHT_BLOCK:
        c = ms % 160u < 40u ? SH_LIGHT_RGB_WHITE : 0u; /* strobe: 40 ms flash, 6 a second */
        break;
    case SH_LIGHT_POVER:
        c = ms % 500u < 250u ? SH_LIGHT_RGB_RED : 0u; /* 2 a second */
        break;
    case SH_LIGHT_WARN:
        c = SH_LIGHT_RGB_RED;
        break;
    case SH_LIGHT_CAUT:
        c = SH_LIGHT_RGB_AMBER;
        break;
    case SH_LIGHT_SEARCH:
        c = scale(SH_LIGHT_RGB_YELLOW, breath(ms, 2000u));
        break;
    case SH_LIGHT_TUNE:
        c = scale(SH_LIGHT_RGB_VIOLET, breath(ms, 3000u));
        break;
    case SH_LIGHT_STANDBY:
        c = scale(SH_LIGHT_RGB_BLUE, breath(ms, 4000u));
        break;
    default:
        return 0;
    }
    for (int i = 0; frame && i < n; i++)
        frame[i] = c;
    return 1;
}

int sh_light_ota_frame(int percent, uint64_t ms, uint32_t *frame, int n)
{
    if (percent < 0 || percent > 100 || !frame || n <= 0)
        return 0;
    /* 0.8.17 krok 87 (Libor 19. 12. 15:47: "blikají zprava doleva, polovina svítí neustále a
     * polovina bliká"): the last LED is the left one on the Nano, so the band goes from the last
     * pixel to the first; no dim "done" part any more (it stood still beside the band), only the
     * band, one LED a SH_LIGHT_OTA_STEP_MS */
    int head =
            (int)(ms / SH_LIGHT_OTA_STEP_MS % (uint64_t)(n + 2)) - 1; /* 3 wide, enters, leaves */
    for (int i = 0; i < n; i++) {
        int      pos = n - 1 - i; /* from the left */
        uint32_t c   = pos >= head - 1 && pos <= head + 1 ? SH_LIGHT_RGB_YELLOW : 0u;
        frame[i]     = percent >= 100 ? SH_LIGHT_RGB_YELLOW : c;
    }
    return 1;
}

int sh_light_draw(int state, int on, int dark, int exc, int pover, uint64_t ms, uint32_t *frame,
        int n)
{
    int st = on ? state : SH_LIGHT_NONE;
    if (on && pover && st < SH_LIGHT_POVER)
        st = SH_LIGHT_POVER; /* mm counts the 155 W down itself: at once, not in 2 s */
    if (dark && !(exc && st >= SH_LIGHT_POVER)) {
        for (int i = 0; frame && i < n; i++)
            frame[i] = 0; /* the dark hours: nothing lights, the user's colour neither */
        return 1;
    }
    return sh_light_frame_of(st, ms, frame, n);
}

static int hhmm(const char *p, int *m)
{
    for (int i = 0; i < 4; i++)
        if (p[i] < '0' || p[i] > '9')
            return -1;
    int h = (p[0] - '0') * 10 + p[1] - '0', mi = (p[2] - '0') * 10 + p[3] - '0';
    if (h > 23 || mi > 59)
        return -1;
    *m = h * 60 + mi;
    return 0;
}

int sh_light_args(const char *args, int *from, int *to)
{
    int f, t;
    if (!args || !*args)
        return SH_LIGHT_OP_READ;
    if (!strncmp(args, "sched-", 6) && strlen(args) == 15 && args[10] == '-' &&
            hhmm(args + 6, &f) == 0 && hhmm(args + 11, &t) == 0 && f != t) {
        if (from)
            *from = f;
        if (to)
            *to = t;
        return SH_LIGHT_OP_SCHED;
    }
    if (!strcmp(args, "sched-off"))
        return SH_LIGHT_OP_SCHED_OFF;
    if (!strcmp(args, "exc-on"))
        return SH_LIGHT_OP_EXC_ON;
    if (!strcmp(args, "exc-off"))
        return SH_LIGHT_OP_EXC_OFF;
    if (!strcmp(args, "ack-w"))
        return SH_LIGHT_OP_ACK_W;
    if (!strcmp(args, "ack-c"))
        return SH_LIGHT_OP_ACK_C;
    if (!strcmp(args, "on"))
        return SH_LIGHT_OP_ON;
    if (!strcmp(args, "off"))
        return SH_LIGHT_OP_OFF;
    return -1;
}

const char *sh_light_name(int state)
{
    static const char *const n[SH_LIGHT_STATES] = { "none", "standby", "search", "tune", "caut",
        "warn", "pover", "block" };
    return state >= 0 && state < SH_LIGHT_STATES ? n[state] : "?";
}

/* " W[a,b]" with as many keys as fit in room, "+" when some were left out */
static void keys_part(const char *tag, const sh_light_keys *k, char *out, size_t room)
{
    out[0] = '\0';
    if (room < 6)
        return;
    size_t m = (size_t)snprintf(out, room, " %s[", tag);
    for (int i = 0; k && i < k->n; i++) {
        size_t need = strlen(k->k[i]) + (i ? 1 : 0);
        if (m + need + 2 > room) { /* "+]" must fit */
            snprintf(out + m, room - m, "+");
            m++;
            break;
        }
        m += (size_t)snprintf(out + m, room - m, "%s%s", i ? "," : "", k->k[i]);
    }
    snprintf(out + m, room - m, "]");
}

int sh_light_describe(const sh_light_cfg *cf, int dark, int state, const sh_light_keys *warn,
        const sh_light_keys *caut, char *buf, size_t cap)
{
    char w[64], c[64], sch[32];
    if (!buf || cap < 48 || !cf)
        return -1;
    if (cf->sch)
        snprintf(sch, sizeof sch, "%02d%02d-%02d%02d%s%s", cf->from / 60 % 24, cf->from % 60,
                cf->to / 60 % 24, cf->to % 60, cf->exc ? " exc" : "", dark ? " dark" : "");
    else
        snprintf(sch, sizeof sch, "off%s", cf->exc ? " exc" : "");
    int n = snprintf(buf, cap, "LIGHT[%s] SCH[%s] STATE[%s]", cf->on ? "on" : "off", sch,
            sh_light_name(state));
    if (n < 0 || (size_t)n >= cap)
        return -1;
    size_t left = cap - (size_t)n - 1, half = left / 2;
    keys_part("W", warn, w, half < sizeof w ? half : sizeof w);
    keys_part("C", caut, c, left - strlen(w) < sizeof c ? left - strlen(w) : sizeof c);
    strncat(buf, w, cap - strlen(buf) - 1);
    strncat(buf, c, cap - strlen(buf) - 1);
    return 0;
}
