// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – driver of the Boost autotest
 * (0.7.1 ADR-0016, 0.7.2 ADR-0017, 0.7.3 ADR-0019; rules in sh_auto_run.h).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Řadič hledání: nastavuje Nano po krocích 26 mV / 10 s, hlídá pojistky (154 W hned,
 *     strop + 1 W 5 s, pokles VIN, 103 °C), hrubé chyby ukončí okno hned, přerušení (režim,
 *     restart, Pohotovost) a pokračování uloženého hledání.
 */
#include "sh_auto_run.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* PLL base assumed before the job set one: below the factory High base (396-402 MHz), so a
 * first change of the frequency is foreseen with more power, never less */
#define FACTORY_MHZ_LOW 390

static int g_last_mark; /* last mark sent; one job at a time */

typedef struct run {
    const sh_auto_io *io;
    sh_auto_now       now;
    char              id[32];   /* stamp of mm_miner at the start of the job */
    int               why;      /* SH_WHY_*, set when the job has to end */
    int               limit;    /* SH_AUTO_POWER / SH_AUTO_HOT: which limit */
    int               exceeded; /* the limit was really exceeded (not only foreseen): back off */
    int               guarded;  /* limits watched */
    int               set_mv;   /* last rail set by this job, 0 none yet */
    int               set_mhz;  /* last PLL base set by this job, 0 none yet */
    int               rail_t;   /* t of the last rail change, -100 none */
    int               fan_now;  /* temporary fan target set by this job, 0 none */
    int               t;        /* seconds ticked */
    int               win_end;  /* t at which the window of the step ends, 0 none */
    int               step_to, step_at; /* next rail step and its t, 0 none */
    int               idle_s, over_hard, over_t;
    int               cap_x10;     /* 0.7.8: power limit of the job, 0.1 W */
    int               max_x10;     /* ADR-0084: what the owner allows, 0.1 W (138 W) */
    int               vin0, vin_n; /* 0.7.8: input voltage at the start, seconds sagged */
    int               gross;       /* 0.7.8: the last window ended early on gross errors */
    int               w_sum_on;    /* "use": add up the power of the hold */
    int               fix_on;      /* 0.7.10 "use": temporary fixed fan duty set */
    int               ph, ph_t;    /* 0.7.10 "use": phase and its start */
    int               warm_from;   /* 0.7.10 "use": fan target the warming starts at */
    int               rail0;       /* 0.7.10 "use": the factory rail at the start */
    long              w_sum;
    int               w_n;
    sh_auto_live      live;
    const sh_auto    *a; /* test, NULL for "use" */
} run;

static void say(const run *r, int warn, const char *fmt, ...)
{
    char    text[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    r->io->log(r->io->ctx, warn, text);
}

/* the job has to end: returns -1 */
static int end_why(run *r, int why)
{
    if (!r->why)
        r->why = why;
    return -1;
}

/* mm_miner's reason of a change of its stamp (sh_tune_safety and sh_tune_mm.c) */
static int why_of_mm(const char *why)
{
    if (strstr(why, "refused"))
        return SH_WHY_REFUSED;
    if (strstr(why, "work mode"))
        return SH_WHY_MODE;
    if (strstr(why, "power"))
        return SH_WHY_POWER;
    if (strstr(why, "hottest"))
        return SH_WHY_HOT;
    return SH_WHY_RESET;
}

const char *sh_auto_use_ph_text(int ph)
{
    static const char *t[] = { "-", "cool", "ramp", "warm", "check" };
    return ph >= 0 && ph <= SH_USE_CHECK ? t[ph] : "-";
}

/* 0.7.10: rough seconds until "use" is done (this try), for the page */
static int use_left_s(const run *r)
{
    int el = r->t - r->ph_t, left = 0;
    int cur  = r->set_mv ? r->set_mv : r->now.rail_mv;
    int fan  = r->live.fan;
    int warm = fan > r->warm_from ? (fan - r->warm_from + SH_AUTO_USE_WARM_STEP - 1) /
                    SH_AUTO_USE_WARM_STEP * SH_AUTO_USE_WARM_S
                                  : 0;
    if (r->ph <= SH_USE_COOL)
        left += r->ph == SH_USE_COOL ? SH_AUTO_USE_COOL_S - el : SH_AUTO_USE_COOL_S;
    if (r->ph <= SH_USE_RAMP) {
        int d     = r->live.mv - cur;
        int steps = ((d < 0 ? -d : d) + SH_AUTO_VOLT_STEP - 1) / SH_AUTO_VOLT_STEP;
        left += (steps + 1) * SH_AUTO_RAMP_STEP_S;
    }
    if (r->ph <= SH_USE_WARM) /* the warming and ~a minute until it holds */
        left += r->ph == SH_USE_WARM ? (warm + 60 - el > 30 ? warm + 60 - el : 30) : warm + 60;
    left += r->ph == SH_USE_CHECK ? SH_AUTO_USE_HOLD_S - el : SH_AUTO_USE_HOLD_S;
    return left > 0 ? left : 1;
}

static void set_ph(run *r, int ph)
{
    r->ph   = ph;
    r->ph_t = r->t;
}

static void show(run *r)
{
    sh_auto_live *l = &r->live;
    if (r->a) {
        l->kind  = r->a->kind;
        l->mhz   = r->a->mhz;
        l->mv    = r->a->mv;
        l->fan   = r->a->fan;
        l->tried = r->a->tried;
    }
    l->rail_mv = r->set_mv;
    l->step_to = r->step_at > r->t ? r->step_to : 0;
    l->step_s  = r->step_at > r->t ? r->step_at - r->t : 0;
    l->win_s   = r->win_end > r->t ? r->win_end - r->t : 0;
    if (r->a) {
        int step = r->win_end > r->t ? r->win_end - r->t
                                     : sh_auto_settle_s(r->a) + sh_auto_meas_s(r->a) + 30;
        l->eta_s = step + sh_auto_left_s(r->a);
    } else if (r->ph) {
        l->ph    = r->ph;
        l->eta_s = use_left_s(r);
    }
    r->io->live(r->io->ctx, l);
}

/* is everything still as this job left it? 0 yes, -1 end */
static int guard(run *r)
{
    sh_tune_stamp st;
    if (r->io->stop(r->io->ctx))
        return end_why(r, SH_WHY_USER);
    if (r->io->stamp(r->io->ctx, &st) != 0)
        return end_why(r, SH_WHY_RESET);
    if (strcmp(st.id, r->id)) {
        say(r, 1, "SolarHash autotest: mm_miner went back to factory (%s)", st.why);
        return end_why(r, why_of_mm(st.why));
    }
    r->io->sample(r->io->ctx, &r->now);
    if (r->now.mode != 2)
        return end_why(r, SH_WHY_MODE);
    return 0;
}

/* one second: 0 fine, -1 end (r->why), 1 over a limit (r->limit) */
static int tick(run *r)
{
    r->io->sleep1(r->io->ctx);
    r->t++;
    if (guard(r))
        return -1;
    if (r->now.in_work)
        r->idle_s = 0;
    else if (++r->idle_s >= SH_AUTO_IDLE_S)
        return end_why(r, SH_WHY_MINING);
    if (r->t % SH_AUTO_PING_S == 0)
        r->io->tune(r->io->ctx, "ping");
    if (r->fan_now && r->t % SH_AUTO_FAN_REFRESH_S == 0) {
        char arg[16];
        snprintf(arg, sizeof arg, "test-%d", r->fan_now);
        r->io->fan(r->io->ctx, arg);
    }
    if (r->w_sum_on && r->now.in_work && r->now.pin_mw > 0) {
        r->w_sum += r->now.pin_mw;
        r->w_n++;
    }
    show(r);
    int peak     = r->now.pin_mw > (r->max_x10 + SH_AUTO_W_PEAK_OVER) * 100;
    r->over_hard = r->now.pin_mw > (r->cap_x10 + SH_AUTO_W_HARD_OVER) * 100 ? r->over_hard + 1 : 0;
    int early    = r->fan_now >= SH_AUTO_FAN_HOT ? SH_AUTO_TMAX_EARLY_HOT : SH_AUTO_TMAX_EARLY;
    r->over_t    = r->now.tmax >= early ? r->over_t + 1 : 0;
    /* 0.7.8: the PD adapter at its end lets the input sag before it gives up */
    r->vin_n = r->vin0 > 0 && r->now.vin_mv > 0 && r->now.vin_mv < r->vin0 - SH_AUTO_VIN_SAG_MV
            ? r->vin_n + 1
            : 0;
    int sag  = r->vin_n >= SH_AUTO_VIN_HOLD_S;
    if (r->guarded &&
            (peak || sag || r->over_hard >= SH_AUTO_HARD_HOLD_S ||
                    r->over_t >= SH_AUTO_LIMIT_HOLD_S)) {
        r->limit = r->over_t >= SH_AUTO_LIMIT_HOLD_S && !peak && !sag &&
                        r->over_hard < SH_AUTO_HARD_HOLD_S
                ? SH_AUTO_HOT
                : SH_AUTO_POWER;
        /* 0.7.9: what it was – 8. 12. "power or input over the limit" said too little */
        if (sag)
            say(r, 1,
                    "SolarHash autotest: input %d mV, %d mV at the start – the adapter is at its "
                    "end",
                    r->now.vin_mv, r->vin0);
        else
            say(r, 1,
                    "SolarHash autotest: %s – %d.%d W (limit %d.%d W), input %d mV, hottest %d "
                    "degC",
                    peak                                          ? "a reading 4 W over the limit"
                            : r->over_hard >= SH_AUTO_HARD_HOLD_S ? "5 s over the limit + 1 W"
                                                                  : "hottest chip too hot for 5 s",
                    r->now.pin_mw / 1000, r->now.pin_mw / 100 % 10, r->cap_x10 / 10,
                    r->cap_x10 % 10, r->now.vin_mv, r->now.tmax);
        r->exceeded = 1;
        return 1;
    }
    return 0;
}

static int wait_s(run *r, int s)
{
    for (int i = 0; i < s; i++) {
        int x = tick(r);
        if (x)
            return x;
    }
    return 0;
}

/* one setting: only while mining and only if nothing has changed under our hands */
static int cmd(run *r, const char *args)
{
    if (guard(r))
        return -1;
    while (!r->now.in_work) {
        if (tick(r) < 0) /* a limit is seen again by the next wait */
            return -1;
    }
    if (r->io->tune(r->io->ctx, args) != 0) {
        say(r, 1, "SolarHash autotest: sh-tune %s refused", args);
        return end_why(r, SH_WHY_REFUSED);
    }
    return 0;
}

static int set_volt(run *r, int mv)
{
    char arg[24];
    snprintf(arg, sizeof arg, "volt-%d", mv);
    int x = cmd(r, arg);
    if (!x) {
        r->set_mv = mv;
        r->rail_t = r->t;
    }
    return x;
}

/* a rail step that is not for safety: SH_AUTO_RAMP_STEP_S after the last one, the countdown
 * on the page meanwhile */
static int paced_volt(run *r, int mv)
{
    if (r->t - r->rail_t < SH_AUTO_RAMP_STEP_S) {
        r->step_to = mv;
        r->step_at = r->rail_t + SH_AUTO_RAMP_STEP_S;
        int x      = wait_s(r, r->step_at - r->t);
        r->step_at = 0;
        if (x)
            return x;
    }
    return set_volt(r, mv);
}

/* power in 0.1 W after the rail goes from_mv -> mv and the PLL base from_mhz -> mhz:
 * P ~ f * V^2 from the power now; -1 when the power is not read (never step up blind) */
static int foresee_x10(const run *r, int from_mv, int mv, int from_mhz, int mhz)
{
    if (r->now.pin_mw <= 0 || from_mv <= 0 || from_mhz <= 0)
        return -1;
    double k = (double)mv / from_mv;
    return (int)(r->now.pin_mw / 100.0 * k * k * mhz / from_mhz + 0.5);
}

/* the limit is foreseen: the step is given up */
static int foreseen(run *r)
{
    r->limit    = SH_AUTO_POWER;
    r->exceeded = 0;
    return 1;
}

/* rail to mv in 26 mV steps from where it is; never up into more than the limit (0.7.8) */
static int ramp(run *r, int mv)
{
    int cur = r->set_mv ? r->set_mv : r->now.rail_mv;
    if (cur <= 3000) {
        say(r, 1, "SolarHash autotest: rail voltage not readable (%d mV)", cur);
        return end_why(r, SH_WHY_DATA);
    }
    /* 0.7.3: the search starts at the factory rail itself; the rail is taken over from the
     * power regulation of Canaan by setting it, even where it already is */
    if (!r->set_mv && cur == mv)
        return set_volt(r, mv);
    while (cur != mv) {
        int next = cur < mv - SH_AUTO_VOLT_STEP ? cur + SH_AUTO_VOLT_STEP
                : cur > mv + SH_AUTO_VOLT_STEP  ? cur - SH_AUTO_VOLT_STEP
                                                : mv;
        if (next > cur) {
            int f = r->set_mhz ? r->set_mhz : FACTORY_MHZ_LOW;
            int w = foresee_x10(r, cur, next, f, f);
            if (w < 0) {
                say(r, 1, "SolarHash autotest: power not read – not stepping up");
                return end_why(r, SH_WHY_DATA);
            }
            if (w > r->cap_x10)
                return foreseen(r);
        }
        int x = paced_volt(r, next);
        if (x)
            return x;
        cur = next;
    }
    return 0;
}

/* a new PLL base; a higher one first lowers the rail (paced) as far as needed to stay under
 * the limit (0.7.8). Then SH_AUTO_RAMP_STEP_S, so the power read next is that of the new base. */
static int set_freq(run *r, int mhz)
{
    char arg[24];
    int  mv   = r->set_mv ? r->set_mv : r->now.rail_mv;
    int  from = r->set_mhz ? r->set_mhz : FACTORY_MHZ_LOW;

    if (mhz == r->set_mhz)
        return 0;
    while (mhz > from) {
        int w = foresee_x10(r, mv, mv, from, mhz);
        if (w < 0) {
            say(r, 1, "SolarHash autotest: power not read – frequency not raised");
            return end_why(r, SH_WHY_DATA);
        }
        if (w <= r->cap_x10 || mv - SH_AUTO_VOLT_STEP < SH_TUNE_VOLT_MIN)
            break;
        mv -= SH_AUTO_VOLT_STEP;
        int x = paced_volt(r, mv);
        if (x)
            return x;
    }
    if (mhz > from && foresee_x10(r, mv, mv, from, mhz) > r->cap_x10) {
        say(r, 1, "SolarHash autotest: %d MHz over %d.%d W even at %d mV", mhz, r->cap_x10 / 10,
                r->cap_x10 % 10, mv);
        return foreseen(r);
    }
    snprintf(arg, sizeof arg, "freq-%d", mhz);
    int x = cmd(r, arg);
    if (!x) {
        r->set_mhz = mhz;
        x          = wait_s(r, SH_AUTO_RAMP_STEP_S);
    }
    return x;
}

static int send_fan(run *r, int fan);

/* over a limit: rail down at once, then step by step 3 s apart until below it again; too hot:
 * the coolest fan target at once as well. 0 done, -1 end. mm_miner's own safety stays the
 * backstop. */
static int back_off(run *r)
{
    int mv = r->set_mv ? r->set_mv : r->now.rail_mv;
    if (r->limit == SH_AUTO_HOT && r->fan_now > SH_AUTO_FAN_COOL && send_fan(r, SH_AUTO_FAN_COOL))
        return -1;
    for (int i = 0; i < SH_AUTO_BACKOFF_MAX; i++) {
        mv -= SH_AUTO_VOLT_STEP;
        /* 0.7.3: the points sit just under the limit; the first step goes as far down as the power
         * now says (P ~ V^2), so mm_miner's 10 s over 150 W are never near */
        while (i == 0 && r->now.pin_mw > 0 && mv - SH_AUTO_VOLT_STEP >= SH_TUNE_VOLT_MIN &&
                foresee_x10(r, r->set_mv ? r->set_mv : r->now.rail_mv, mv, 1, 1) > r->cap_x10)
            mv -= SH_AUTO_VOLT_STEP;
        if (mv < SH_TUNE_VOLT_MIN)
            break;
        int x = set_volt(r, mv);
        if (!x) {
            r->guarded = 0;
            x          = wait_s(r, SH_AUTO_BACKOFF_STEP_S);
            r->guarded = 1;
        }
        if (x < 0)
            return -1;
        if (r->now.pin_mw <= r->cap_x10 * 100 && r->now.tmax < SH_AUTO_TMAX_EARLY &&
                (!r->vin0 || !r->now.vin_mv || r->now.vin_mv >= r->vin0 - SH_AUTO_VIN_SAG_MV))
            break;
    }
    r->over_hard = r->over_t = r->vin_n = 0;
    return 0;
}

static const char *limit_text(const run *r)
{
    static char t[48];
    if (r->exceeded)
        return r->limit == SH_AUTO_HOT ? "hottest chip at 103 degC"
                                       : "power or input over the limit";
    snprintf(t, sizeof t, "over %d.%d W foreseen", r->cap_x10 / 10, r->cap_x10 % 10);
    return t;
}

/* returns when mm_miner has processed everything sent so far. first: take its stamp as the
 * baseline of the job, else check that the baseline still holds. 0 ok, -1 end */
static int sync_mm(run *r, int first)
{
    sh_tune_stamp st;
    char          arg[16];
    int           mark = 1;

    if (r->io->stamp(r->io->ctx, &st) == 0)
        mark = st.mark;
    if (g_last_mark > mark)
        mark = g_last_mark; /* a mark of an earlier job may still be on its way */
    mark        = mark % SH_TUNE_MARK_MAX + 1;
    g_last_mark = mark;
    snprintf(arg, sizeof arg, "mark-%d", mark);
    if (r->io->tune(r->io->ctx, arg) != 0)
        return end_why(r, SH_WHY_REFUSED);
    for (int i = 0; i < SH_AUTO_SYNC_S; i++) {
        r->io->sleep1(r->io->ctx);
        r->t++;
        if (r->io->stop(r->io->ctx))
            return end_why(r, SH_WHY_USER);
        if (r->io->stamp(r->io->ctx, &st) != 0 || st.mark != mark)
            continue;
        if (first)
            snprintf(r->id, sizeof r->id, "%s", st.id);
        else if (strcmp(st.id, r->id))
            return end_why(r, why_of_mm(st.why));
        return 0;
    }
    say(r, 1, "SolarHash autotest: no answer from mm_miner");
    return end_why(r, SH_WHY_RESET);
}

/* mining in High, factory behaviour, baseline stamp; 0 or SH_WHY_* */
static int begin(run *r)
{
    r->rail_t = -100;
    if (r->io->stop(r->io->ctx))
        return SH_WHY_USER;
    r->io->sample(r->io->ctx, &r->now);
    if (r->now.mode != 2)
        return SH_WHY_MODE;
    if (!r->now.in_work)
        return SH_WHY_MINING;
    if (r->io->tune(r->io->ctx, "off") != 0)
        return SH_WHY_REFUSED;
    if (sync_mm(r, 1) || guard(r))
        return r->why;
    return SH_WHY_OK;
}

static int send_fan(run *r, int fan)
{
    char arg[16];
    snprintf(arg, sizeof arg, "test-%d", fan);
    if (r->io->fan(r->io->ctx, arg) != 0)
        return end_why(r, SH_WHY_REFUSED);
    r->fan_now = fan;
    return 0;
}

/* the temporary fan target of a step; after a change the chips settle to it before anything
 * else is set, so the power the next steps are foreseen from is that of the new target */
static int set_fan(run *r, int fan)
{
    if (!fan || fan == r->fan_now)
        return 0;
    /* the last point may sit right under the limit at the old target: two rail steps of margin
     * while the chips move to the new one (the next steps go up again, foreseen and paced) */
    int x = 0;
    for (int i = 0; i < 2 && !x && r->set_mv && r->set_mv - SH_AUTO_VOLT_STEP >= SH_AUTO_VOLT_FLOOR;
            i++)
        x = paced_volt(r, r->set_mv - SH_AUTO_VOLT_STEP);
    if (!x)
        x = send_fan(r, fan);
    if (!x) {
        r->win_end = r->t + SH_AUTO_FAN_SETTLE_S;
        x          = wait_s(r, SH_AUTO_FAN_SETTLE_S);
        r->win_end = 0;
    }
    return x;
}

/* settle, then sample every SH_AUTO_SAMPLE_S for meas_s */
static int window(run *r, sh_auto_win *w, int settle_s, int meas_s)
{
    memset(w, 0, sizeof *w);
    r->gross   = 0;
    r->win_end = r->t + settle_s + meas_s;
    int x      = wait_s(r, settle_s);
    for (int t = 0; !x && t < meas_s; t += SH_AUTO_SAMPLE_S) {
        x                    = wait_s(r, SH_AUTO_SAMPLE_S);
        const sh_auto_now *n = &r->now;
        if (!x && n->in_work) {
            sh_auto_win_add(w, n->pin_mw, n->ghs, n->tmax, n->rail_mv, n->chips, n->pass, n->fail);
            sh_auto_win_nonce(w, n->diff1, n->ms, n->fr_mhz);
            if (n->c_ok)
                sh_auto_win_chips(w, n->chips, n->mw, n->ct, n->cv, n->cf);
            /* 0.7.8 (Libor 5. 12.: "když vidí velké chyby, má přeskočit"): no use waiting */
            sh_auto_meas m;
            sh_auto_win_meas(w, &m);
            if (sh_auto_gross(&m)) {
                r->gross = 1;
                break;
            }
        }
    }
    r->win_end = 0;
    return x;
}

/* ADR-0084 */
int sh_auto_w_max(const sh_auto_io *io)
{
    int w = io->w_max ? io->w_max(io->ctx) : SH_AUTO_W_MAX_X10;
    return w < SH_AUTO_W_MAX_X10    ? SH_AUTO_W_MAX_X10
            : w > SH_AUTO_W_TOP_X10 ? SH_AUTO_W_TOP_X10
                                    : w;
}

/* the owner's limit is never under 138 W: less was the adapter (sh_auto_resume) */
int sh_auto_cap_lowered(const sh_auto *a)
{
    return a->cap_cut_x10 > 0 || a->cap_x10 < SH_AUTO_W_MAX_X10;
}

int sh_auto_run_test(const sh_auto_io *io, sh_auto *a, int how)
{
    run r     = { .io = io, .guarded = 1, .a = NULL, .live = { .job = 1 } };
    r.max_x10 = sh_auto_w_max(io);
    /* only a limit the adapter lowered (not an older limit of the owner) */
    int keep_cap = how == SH_RUN_NEW_CAP && sh_auto_cap_lowered(a) && a->cap_x10 >= SH_AUTO_CAP_MIN_X10 &&
                    a->cap_x10 < r.max_x10
            ? a->cap_x10
            : 0;

    r.cap_x10 = how == SH_RUN_RESUME ? a->cap_x10 : keep_cap ? keep_cap : r.max_x10;
    if (r.cap_x10 > r.max_x10) /* ADR-0052: kept by an older version; ADR-0084: lowered since */
        r.cap_x10 = r.max_x10;
    /* 0.7.3 (ADR-0019): the search starts at the rail the factory High runs on this Nano */
    int why = begin(&r);
    if (how == SH_RUN_RESUME && why) {
        say(&r, 1, "SolarHash autotest: not taken up (%s)", sh_auto_why_code(why));
        return why; /* the kept search stays as it is */
    }
    if (how != SH_RUN_RESUME) {
        sh_auto_start(a, r.now.rail_mv);
    }
    if (how != SH_RUN_RESUME || a->cap_x10 > r.cap_x10) {
        a->cap_x10 = r.cap_x10;
    }
    r.vin0 = r.now.vin_mv;
    a->why = why;
    if (!a->why && r.now.rail_mv <= 3000) {
        say(&r, 1, "SolarHash autotest: rail voltage not readable (%d mV)", r.now.rail_mv);
        a->why = SH_WHY_DATA;
    }
    if (a->why) {
        say(&r, 1, "SolarHash autotest: not started (%s)", sh_auto_why_code(a->why));
        if (a->why == SH_WHY_DATA)
            io->tune(io->ctx, "off");
        return a->why;
    }
    r.a = a;
    if (how == SH_RUN_RESUME)
        say(&r, 0,
                "SolarHash autotest: taken up again (%d. time) at %s %d MHz / %d mV / fan %d, %d "
                "windows and %d points kept, limit %d.%d W",
                a->resumed, sh_auto_kind_text(a->kind), a->mhz, a->mv, a->fan, a->tried, a->n,
                a->cap_x10 / 10, a->cap_x10 % 10);
    else
        say(&r, 0,
                "SolarHash autotest: start at the factory rail %d mV (fan targets 90/85/95/100 "
                "degC, temporary), limit %d.%d W",
                a->start_mv, a->cap_x10 / 10, a->cap_x10 % 10);
    while (!a->done && !r.why) {
        sh_auto_win w;
        int         kind = a->kind, mhz = a->mhz, mv = a->mv, fan = a->fan;
        int         settle = sh_auto_settle_s(a);
        int         meas   = sh_auto_meas_s(a);
        show(&r);
        io->save(io->ctx, a, "run", r.live.eta_s);
        int x = set_fan(&r, fan);
        if (!x)
            x = set_freq(&r, mhz);
        if (!x)
            x = ramp(&r, mv);
        if (!x)
            x = window(&r, &w, settle, meas);
        if (x < 0)
            break;
        if (x > 0) {
            say(&r, 0, "SolarHash autotest: %s %d MHz / %d mV / fan %d: %s (%d.%d W, %d degC)",
                    sh_auto_kind_text(kind), mhz, mv, fan, limit_text(&r), r.now.pin_mw / 1000,
                    r.now.pin_mw % 1000 / 100, r.now.tmax);
            if (r.exceeded && back_off(&r) < 0)
                break;
            sh_auto_skip(a, r.limit);
            continue;
        }
        sh_auto_meas m;
        sh_auto_win_meas(&w, &m);
        if (r.gross)
            say(&r, 0,
                    "SolarHash autotest: %s %d MHz / %d mV: gross chip errors – window ended "
                    "after %d s",
                    sh_auto_kind_text(kind), mhz, mv, m.samples * SH_AUTO_SAMPLE_S);
        /* 0.7.6: no verified nonces in a window that is judged (pool away, no jobs): GHSspd
         * would rank it, and GHSspd is what misled 0.7.3; the window once more, then end */
        if (!m.nonce && kind != SH_STEP_FILL && !r.gross && r.now.diff1 >= 0) {
            say(&r, 1,
                    "SolarHash autotest: %s %d MHz / %d mV: no verified nonces in the window "
                    "(pool?) – once more",
                    sh_auto_kind_text(kind), mhz, mv);
            x = window(&r, &w, SH_AUTO_SETTLE_S, meas);
            if (x < 0)
                break;
            if (x > 0) {
                if (r.exceeded && back_off(&r) < 0)
                    break;
                sh_auto_skip(a, r.limit);
                continue;
            }
            sh_auto_win_meas(&w, &m);
            if (!m.nonce) {
                end_why(&r, SH_WHY_MINING);
                break;
            }
        }
        int v = sh_auto_result(a, &m);
        say(&r, 0,
                "SolarHash autotest: %s %d MHz / %d mV / fan %d: %d.%d W, %d GH/s %s (useful %d, "
                "GHSspd %d, real %d MHz), hottest %d/%d degC, errors %d.%02d %% (chip %d %d.%02d "
                "%%, "
                "ignored %d %d.%02d %% %d %d.%02d %%) – %s",
                sh_auto_kind_text(kind), mhz, mv, fan, m.w_x10 / 10, m.w_x10 % 10, m.ghs,
                m.nonce ? "verified" : "GHSspd", m.eff_ghs, m.spd_ghs, m.fr_mhz, m.tavg, m.tmax,
                m.err_avg_x100 / 100, m.err_avg_x100 % 100, m.err_chip, m.err_x100 / 100,
                m.err_x100 % 100, m.ign_chip[0], m.ign_x100[0] / 100, m.ign_x100[0] % 100,
                m.ign_chip[1], m.ign_x100[1] / 100, m.ign_x100[1] % 100, sh_auto_verdict_text(v));
        if (a->done == 2)
            end_why(&r, v == SH_AUTO_REVERTED ? SH_WHY_RAIL : SH_WHY_DATA);
    }
    io->tune(io->ctx, "off"); /* factory behaviour; a stored Boost comes back after 2 min */
    io->fan(io->ctx, "test-off");
    a->why = r.why ? r.why : a->result < 0 ? SH_WHY_NONE : SH_WHY_OK;
    io->save(io->ctx, a, !r.why ? "done" : r.why == SH_WHY_USER ? "stopped" : "aborted", 0);
    if (a->result >= 0) {
        const sh_auto_point *p = &a->pt[a->result];
        say(&r, 0,
                "SolarHash autotest: end – Boost %d MHz / %d mV, fan %d degC: %d.%d W, %d GH/s "
                "(useful %d)",
                a->res_mhz, p->mv, p->fan, a->res.w_x10 / 10, a->res.w_x10 % 10, a->res.ghs,
                a->res.eff_ghs);
    } else {
        say(&r, r.why && r.why != SH_WHY_USER,
                "SolarHash autotest: end (%s) – no Boost point, %d steps", sh_auto_why_code(a->why),
                a->tried);
    }
    return a->why;
}

/* the stored profile is exactly the point */
static int saved_is(run *r, int mhz, int mv)
{
    sh_tune_profile p;
    return r->io->profile(r->io->ctx, &p) == 0 && p.valid && p.mode == 2 && p.base_mhz == mhz &&
            p.volt_mv == mv;
}

/* 0.7.10 (ADR-0027): cool the chips with a fixed duty before the power goes up */
static int use_cool(run *r)
{
    char arg[24];
    set_ph(r, SH_USE_COOL);
    snprintf(arg, sizeof arg, "testfix-%d", SH_AUTO_USE_COOL_PCT);
    if (r->io->fan(r->io->ctx, arg) != 0)
        return end_why(r, SH_WHY_REFUSED);
    r->fix_on = 1;
    if (r->fan_now != SH_AUTO_USE_COOL_T && send_fan(r, SH_AUTO_USE_COOL_T))
        return -1;
    r->win_end = r->t + SH_AUTO_USE_COOL_S;
    int x      = wait_s(r, SH_AUTO_USE_COOL_S);
    r->win_end = 0;
    return x;
}

/* 0.7.10: the fixed duty off, the fan target up step by step to the one of the point, then wait
 * until the temperature holds (near the target, or flat for a cool point) */
static int use_warm(run *r, int fan)
{
    static int hist[SH_AUTO_USE_FLAT_S + 1];
    set_ph(r, SH_USE_WARM);
    if (r->io->fan(r->io->ctx, "testfix-off") != 0)
        return end_why(r, SH_WHY_REFUSED);
    r->fix_on = 0;
    if (fan) {
        int t        = r->now.tmax + SH_AUTO_USE_WARM_STEP;
        t            = t < SH_AUTO_FAN_COOL ? SH_AUTO_FAN_COOL : t > fan ? fan : t;
        r->warm_from = t;
        for (;;) {
            if (send_fan(r, t))
                return -1;
            if (t >= fan)
                break;
            int x = wait_s(r, SH_AUTO_USE_WARM_S);
            if (x)
                return x;
            t = t + SH_AUTO_USE_WARM_STEP > fan ? fan : t + SH_AUTO_USE_WARM_STEP;
        }
    } else if (r->fan_now) { /* no target of its own: the stored one of High */
        if (r->io->fan(r->io->ctx, "test-off") != 0)
            return end_why(r, SH_WHY_REFUSED);
        r->fan_now = 0;
    }
    int near = 0;
    for (int s = 0; s < SH_AUTO_USE_SETTLE_MAX; s++) {
        int x = tick(r);
        if (x)
            return x;
        int tm = r->now.tmax;
        near   = fan && tm >= fan - SH_AUTO_USE_NEAR_C ? near + 1 : 0;
        if (near >= SH_AUTO_USE_NEAR_S)
            break;
        hist[s % (SH_AUTO_USE_FLAT_S + 1)] = tm;
        if (s >= SH_AUTO_USE_FLAT_S) {
            int d = tm - hist[(s - SH_AUTO_USE_FLAT_S) % (SH_AUTO_USE_FLAT_S + 1)];
            if (d >= -1 && d <= 1)
                break;
        }
    }
    return 0;
}

/* 0.7.10: after a limit the next try starts where the first did – down to the factory rail in
 * steps 3 s apart (downwards, so not paced), else the cooling fan alone (+2 W) is over again */
static int rail_back(run *r)
{
    int mv = r->set_mv ? r->set_mv : r->now.rail_mv;
    while (r->rail0 > 3000 && mv - SH_AUTO_VOLT_STEP >= r->rail0) {
        mv -= SH_AUTO_VOLT_STEP;
        int x = set_volt(r, mv);
        if (!x)
            x = wait_s(r, SH_AUTO_BACKOFF_STEP_S);
        if (x)
            return x;
    }
    return 0;
}

/* 0.7.10: one try of "use" at f: cool, frequency and rail, warm, check. 0 held (*avg mW),
 * 1 over a limit (r->ph says where), -1 end */
static int use_try(run *r, int f, int mv, int fan, long *avg)
{
    *avg  = 0;
    int x = use_cool(r);
    if (!x) {
        set_ph(r, SH_USE_RAMP);
        x = set_freq(r, f);
    }
    if (!x)
        x = ramp(r, mv);
    if (!x)
        x = use_warm(r, fan);
    if (x)
        return x;
    set_ph(r, SH_USE_CHECK);
    say(r, 0,
            "SolarHash autotest: check of %d MHz / %d mV: hottest %d degC (fan target %d), %d.%d W",
            f, mv, r->now.tmax, fan, r->now.pin_mw / 1000, r->now.pin_mw / 100 % 10);
    r->w_sum = r->w_n = 0;
    r->w_sum_on       = 1;
    r->win_end        = r->t + SH_AUTO_USE_HOLD_S;
    x                 = wait_s(r, SH_AUTO_USE_HOLD_S);
    r->win_end        = 0;
    r->w_sum_on       = 0;
    *avg              = r->w_n ? r->w_sum / r->w_n : 0;
    /* ADR-0100: the 0.8 W are for the original supply only */
    int tol = r->io->strong && r->io->strong(r->io->ctx) ? SH_AUTO_USE_OVER_STRONG_X10
                                                         : SH_AUTO_USE_OVER_X10;
    if (!x && *avg > (r->cap_x10 + tol) * 100L) {
        say(r, 1, "SolarHash autotest: Boost %d MHz / %d mV: %ld mW on average", f, mv, *avg);
        x = 1;
    }
    return x;
}

int sh_auto_run_use(const sh_auto_io *io, int mhz, int mv, int fan)
{
    run r   = { .io = io,
          .guarded  = 1,
          .cap_x10  = sh_auto_w_max(io),
          .max_x10  = sh_auto_w_max(io),
          .live     = { .job = 2, .kind = -1, .mhz = mhz, .mv = mv, .fan = fan } };
    int why = begin(&r);
    int f   = mhz; /* 0.7.9: what is tried now, SH_AUTO_USE_STEP lower after a limit */
    r.vin0  = r.now.vin_mv;
    r.rail0 = r.now.rail_mv;

    if (!why) {
        int x = 0;
        for (int k = 0; !x; k++) {
            long avg       = 0;
            r.live.try_mhz = f < mhz ? f : 0;
            x              = use_try(&r, f, mv, fan, &avg);
            if (x <= 0) {
                if (!x)
                    say(&r, 0, "SolarHash autotest: %d MHz / %d mV held %d s: %ld mW on average", f,
                            mv, SH_AUTO_USE_HOLD_S, avg);
                break;
            }
            if (avg <= 0)
                say(&r, 1, "SolarHash autotest: Boost %d MHz / %d mV: %s (%s)", f, mv,
                        limit_text(&r), sh_auto_use_ph_text(r.ph));
            /* over a limit while cooling before the first try (a stored Boost running hot):
             * nothing of the point was set – refused as before */
            if ((k == 0 && r.ph == SH_USE_COOL) || k + 1 >= SH_AUTO_USE_TRIES ||
                    f - SH_AUTO_USE_STEP < SH_TUNE_FREQ_MIN) {
                end_why(&r, SH_WHY_LIMIT);
                break;
            }
            /* over a limit: down first (rail), then again from cooling with a lower frequency */
            if (r.exceeded && back_off(&r) < 0)
                break;
            r.exceeded = 0;
            if (rail_back(&r) < 0)
                break;
            f -= SH_AUTO_USE_STEP;
            say(&r, 0, "SolarHash autotest: Boost %d MHz / %d mV tried again %d MHz lower", f, mv,
                    mhz - f);
            x = 0;
        }
        set_ph(&r, SH_USE_NONE);
        int saved = 0; /* "save" handed to mm_miner: the stored profile may be the point now */
        if (!r.why && !cmd(&r, "save")) {
            saved = 1;
            if (!sync_mm(&r, 0) && !saved_is(&r, f, mv))
                end_why(&r, SH_WHY_SAVE);
        }
        if (!r.why && fan) {
            char arg[24];
            snprintf(arg, sizeof arg, "target-2-%d", fan);
            if (io->fan(io->ctx, arg) != 0)
                end_why(&r, SH_WHY_REFUSED);
        }
        if (!r.why && !cmd(&r, "boost-on"))
            sync_mm(&r, 0);
        why = r.why;
        if (why && saved) {
            /* the store may hold an unchecked profile (save forces boost on): never let it run */
            io->tune(io->ctx, "boost-off");
            why = SH_WHY_SAVE;
        }
        if (why)
            io->tune(io->ctx, "off");
        if (r.fix_on)
            io->fan(io->ctx, "testfix-off");
        if (r.fan_now)
            io->fan(io->ctx, "test-off");
    }
    if (!why && f < mhz)
        say(&r, 0,
                "SolarHash autotest: Boost = %d MHz / %d mV, fan %d degC (saved, %d MHz under the "
                "search: more power today)",
                f, mv, fan, mhz - f);
    else if (!why)
        say(&r, 0, "SolarHash autotest: Boost = %d MHz / %d mV, fan %d degC (saved)", mhz, mv, fan);
    else
        say(&r, 1, "SolarHash autotest: Boost %d MHz / %d mV not applied (%s)", mhz, mv,
                sh_auto_why_code(why));
    return why;
}
