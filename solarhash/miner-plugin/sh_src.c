// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – test of a supply without USB-C PD.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Stavy zkoušky zdroje (ADR-0056), bez hardwaru – testuje se na počítači.
 */
#include "sh_src.h"

#include <stdio.h>
#include <string.h>

static void out_clear(sh_src_out *o)
{
    memset(o, 0, sizeof *o);
    o->mode = -1;
}

/* what the phase holds, on every tick */
static void out_hold(const sh_src *s, sh_src_out *o)
{
    if (s->phase == SH_SRC_SETTLE || s->phase == SH_SRC_LOAD || s->phase == SH_SRC_HOLD) {
        o->mode   = s->level;
        o->budget = s->level == 2 ? SH_SRC_FULL_BUDGET : SH_SRC_MID_BUDGET;
    }
    if (s->phase == SH_SRC_DONE_MID)
        o->budget = SH_SRC_MID_BUDGET;
    if (s->phase == SH_SRC_DONE_FULL)
        o->budget = SH_SRC_FULL_BUDGET;
    o->hold_rail = s->phase == SH_SRC_LOAD || s->phase == SH_SRC_HOLD;
}

static void enter(sh_src *s, int phase, uint64_t now)
{
    s->phase      = phase;
    s->since      = now;
    s->lost_since = 0;
    s->bad        = 0;
    s->step_at    = now;
    s->hold_sum = s->hold_n = 0;
}

/* a stored pass is used at once, but marked until this boot has mined long enough with it. 0.8.51
 * (Libor 23. 12. 23:37: he switched the Nano off after 6 min and the whole test ran again): one
 * start cut short is somebody at the plug, only two in a row are a supply that gives way */
static void trust(sh_src *s, int phase, int code, int again, uint64_t now, sh_src_out *o)
{
    enter(s, phase, now);
    o->store         = code == 'f' ? (again ? 'G' : 'F') : (again ? 'N' : 'M');
    s->confirm       = code;
    s->confirm_since = now;
}

void sh_src_start(sh_src *s, int idle_mv, const char *rec, uint64_t now, sh_src_out *o)
{
    int  mv      = 0;
    char what[8] = "";

    memset(s, 0, sizeof *s);
    out_clear(o);
    s->idle_mv = idle_mv;
    s->level   = 1;
    if (rec && sscanf(rec, "%d %7s", &mv, what) == 2 && mv - idle_mv <= SH_SRC_NEW_MV &&
            idle_mv - mv <= SH_SRC_NEW_MV) {
        if (!strcmp(what, "full") || !strcmp(what, "fullb")) {
            trust(s, SH_SRC_DONE_FULL, 'f', what[4] == 'b', now, o);
        } else if (!strcmp(what, "mid") || !strcmp(what, "midb") ||
                !strcmp(what, "try2")) { /* off in the High test */
            trust(s, SH_SRC_DONE_MID, 'm', !strcmp(what, "midb"), now, o);
        } else if (!strcmp(what, "low")) {
            enter(s, SH_SRC_DONE_LOW, now);
        } else if (!strcmp(what, "try")) { /* the Nano went off during the test */
            enter(s, SH_SRC_DONE_LOW, now);
            o->store = 'l';
        }
    }
    if (s->phase == SH_SRC_OFF)
        enter(s, idle_mv < SH_SRC_MIN_MV ? SH_SRC_WEAK : SH_SRC_WARM, now);
    out_hold(s, o);
}

/* 1: the supply gives way (three ticks in a row) */
static int gives_way(sh_src *s, const sh_src_in *in)
{
    int bad = 0;
    if (in->vin_mv > 0)
        bad = in->vin_mv < SH_SRC_ABS_MV ||
                (long)in->vin_mv * 100 < (long)s->idle_mv * SH_SRC_SAG_PCT;
    if (in->vin_mv > 0 && in->pin_w > 0 && (long)in->pin_w * 1000000L / in->vin_mv > SH_SRC_MAX_MA)
        bad = 1;
    s->bad = bad ? s->bad + 1 : 0;
    return s->bad >= SH_SRC_BAD_TICKS;
}

static void finish(sh_src *s, int phase, int store, uint64_t now, sh_src_out *o)
{
    enter(s, phase, now);
    o->store = store;
}

/* what the level under test reads now */
static void sample(sh_src *s, const sh_src_in *in)
{
    sh_src_meas *m = &s->m[s->level - 1];
    if (in->vin_mv <= 0)
        return;
    if (!m->vmin_mv || in->vin_mv < m->vmin_mv)
        m->vmin_mv = in->vin_mv;
    if (in->pin_w < 0)
        return;
    int ma = (int)((long)in->pin_w * 1000000L / in->vin_mv);
    if (ma > m->amax_ma)
        m->amax_ma = ma;
    if (s->phase != SH_SRC_HOLD && in->pin_w > m->w)
        m->w = in->pin_w;
}

static void verdict(sh_src *s, int res, sh_src_out *o)
{
    s->m[s->level - 1].res = res;
    o->store_meas          = 1;
}

/* the level did not pass: level 1 leaves Low, level 2 leaves Mid */
static void fail(sh_src *s, uint64_t now, sh_src_out *o)
{
    verdict(s, 2, o);
    if (s->level == 2)
        finish(s, SH_SRC_DONE_MID, 'm', now, o);
    else
        finish(s, SH_SRC_DONE_LOW, 'l', now, o);
}

static void pass(sh_src *s, uint64_t now, sh_src_out *o)
{
    verdict(s, 1, o);
    if (s->level == 2) {
        finish(s, SH_SRC_DONE_FULL, 'f', now, o);
    } else if (s->idle_mv < SH_SRC_FULL_MIN_MV) {
        finish(s, SH_SRC_DONE_MID, 'm', now, o);
    } else {
        finish(s, SH_SRC_SETTLE, 'u', now, o); /* "try2" on the flash before High */
        s->level = 2;
        s->steps = 0;
    }
}

void sh_src_step(sh_src *s, const sh_src_in *in, uint64_t now, sh_src_out *o)
{
    out_clear(o);
    if (s->confirm) {
        if (!in->mining) {
            s->confirm_since = now;
        } else if (now - s->confirm_since >= SH_SRC_CONFIRM_MS) {
            o->store   = s->confirm;
            s->confirm = 0;
        }
    }
    if (s->phase == SH_SRC_WARM) {
        if (!in->mining || in->pin_w < 0 || in->vin_mv <= 0)
            s->since = now;
        else if (now - s->since >= SH_SRC_WARM_MS) {
            enter(s, SH_SRC_SETTLE, now);
            o->store_try  = 1;
            o->store_meas = 1; /* nothing measured yet: old values are gone */
        }
        out_hold(s, o);
        return;
    }
    if (s->phase != SH_SRC_SETTLE && s->phase != SH_SRC_LOAD && s->phase != SH_SRC_HOLD) {
        out_hold(s, o);
        return;
    }
    if (in->pin_w >= 0)
        s->last_w = in->pin_w;
    int full   = s->level == 2;
    int load_w = full ? SH_SRC_FULL_LOAD_W : SH_SRC_LOAD_W;
    int pass_w = full ? SH_SRC_FULL_PASS_W : SH_SRC_PASS_W;
    sample(s, in);
    if (gives_way(s, in)) {
        fail(s, now, o);
        out_hold(s, o);
        return;
    }
    if (!in->mining || in->pin_w < 0) {
        if (!s->lost_since)
            s->lost_since = now;
    } else {
        s->lost_since = 0;
    }
    if (s->lost_since && now - s->lost_since >= SH_SRC_LOST_MS) {
        /* the user's standby or a restart: no verdict, both levels again after the next start */
        memset(&s->m[s->level - 1], 0, sizeof s->m[0]);
        finish(s, full ? SH_SRC_DONE_MID : SH_SRC_ABORTED, 'c', now, o);
        out_hold(s, o);
        return;
    }
    if (s->lost_since) { /* no step and no verdict on a gap */
        s->step_at = now;
        if (s->phase != SH_SRC_LOAD)
            s->since = now;
    } else if (s->phase == SH_SRC_SETTLE) {
        if (now - s->since >= SH_SRC_SETTLE_MS)
            enter(s, SH_SRC_LOAD, now);
    } else if (s->phase == SH_SRC_LOAD) {
        /* passing and this close to the current limit: one more rail step could trip it */
        long ma = in->vin_mv > 0 ? (long)in->pin_w * 1000000L / in->vin_mv : 0;
        if (in->pin_w >= load_w || (in->pin_w >= pass_w && ma >= SH_SRC_NEAR_MA)) {
            enter(s, SH_SRC_HOLD, now);
        } else if (now - s->step_at >= SH_SRC_STEP_MS && in->rail_mv > 0) {
            if (s->steps >= SH_SRC_MAX_STEPS) {
                fail(s, now, o);
            } else {
                s->steps++;
                s->step_at  = now;
                o->set_rail = in->rail_mv + SH_SRC_STEP_MV;
            }
        }
    } else { /* HOLD */
        s->hold_sum += in->pin_w;
        s->hold_n++;
        s->m[s->level - 1].w = (int)((s->hold_sum + s->hold_n / 2) / s->hold_n);
        if (now - s->since >= SH_SRC_HOLD_MS) {
            if (s->hold_sum >= (long)pass_w * s->hold_n)
                pass(s, now, o);
            else
                fail(s, now, o);
        } else if (in->pin_w < pass_w && now - s->step_at >= SH_SRC_STEP_MS && in->rail_mv > 0 &&
                s->steps < SH_SRC_MAX_STEPS) {
            s->steps++;
            s->step_at  = now;
            o->set_rail = in->rail_mv + SH_SRC_STEP_MV;
        }
    }
    out_hold(s, o);
}

void sh_src_rec_soft(char *rec)
{
    char *w = strchr(rec, ' ');
    if (!w)
        return;
    if (!strncmp(w + 1, "try", 3))
        rec[0] = '\0'; /* the test was cut by the restart, not by the supply */
    else if (!strcmp(w + 1, "fullb") || !strcmp(w + 1, "fullc") || !strcmp(w + 1, "midb") ||
            !strcmp(w + 1, "midc"))
        rec[strlen(rec) - 1] = '\0';
}

int sh_src_record(int idle_mv, int what, char *buf, size_t cap)
{
    const char *w = what == 'm' ? "mid"
            : what == 'M'       ? "midb"
            : what == 'f'       ? "full"
            : what == 'F'       ? "fullb"
            : what == 'N'       ? "midc"
            : what == 'G'       ? "fullc"
            : what == 'l'       ? "low"
            : what == 'u'       ? "try2"
                                : "try";
    int         n = snprintf(buf, cap, "%d %s", idle_mv, w);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

int sh_src_json(const sh_src *s, uint64_t now, char *buf, size_t cap)
{
    static const char *const name[] = { "pd", "warm", "settle", "load", "hold", "mid", "low",
        "weak", "aborted", "full" };
    long                     left   = 0;
    if (s->phase == SH_SRC_WARM)
        left = SH_SRC_WARM_MS;
    else if (s->phase == SH_SRC_SETTLE)
        left = SH_SRC_SETTLE_MS;
    else if (s->phase == SH_SRC_HOLD)
        left = SH_SRC_HOLD_MS;
    if (left)
        left = (left - (long)(now - s->since)) / 1000;
    if (left < 0)
        left = 0;
    /* "s" left of the step and "el" spent in it: the page shows the running time (the file is in
     * RAM) */
    long el = s->phase == SH_SRC_WARM || s->phase == SH_SRC_SETTLE || s->phase == SH_SRC_LOAD ||
                    s->phase == SH_SRC_HOLD
            ? (long)(now - s->since) / 1000
            : 0;
    const sh_src_meas *a = &s->m[0], *b = &s->m[1];
    int                n = snprintf(buf, cap,
                           "{\"v\":1,\"state\":\"%s\",\"mv\":%d,\"w\":%d,\"min\":%ld,\"n\":%d,"
                                          "\"m\":[[%d,%d,%d,%d],[%d,%d,%d,%d]],\"s\":%ld,"
                                          "\"el\":%ld}\n",
                           name[s->phase], s->idle_mv / 100 * 100,
            s->phase == SH_SRC_LOAD || s->phase == SH_SRC_HOLD ? s->last_w : 0, (left + 59) / 60,
                           s->level, a->w, a->vmin_mv / 10 * 10, a->amax_ma / 10 * 10, a->res, b->w,
                           b->vmin_mv / 10 * 10, b->amax_ma / 10 * 10, b->res, left, el);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

int sh_src_meas_record(const sh_src *s, char *buf, size_t cap)
{
    const sh_src_meas *a = &s->m[0], *b = &s->m[1];
    int n = snprintf(buf, cap, "%d %d %d %d %d %d %d %d %d", s->idle_mv, a->w, a->vmin_mv,
            a->amax_ma, a->res, b->w, b->vmin_mv, b->amax_ma, b->res);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

void sh_src_meas_load(sh_src *s, const char *rec)
{
    int         idle;
    sh_src_meas a, b;
    if (!rec ||
            sscanf(rec, "%d %d %d %d %d %d %d %d %d", &idle, &a.w, &a.vmin_mv, &a.amax_ma, &a.res,
                    &b.w, &b.vmin_mv, &b.amax_ma, &b.res) != 9 ||
            idle - s->idle_mv > SH_SRC_NEW_MV || s->idle_mv - idle > SH_SRC_NEW_MV)
        return;
    s->m[0] = a;
    s->m[1] = b;
}
