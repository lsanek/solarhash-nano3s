// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – Boost autotest, pure logic
 * (0.7.0 ADR-0015, 0.7.2 ADR-0017, 0.7.3 ADR-0019: the search in sh_auto.h).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Logika hledání Boostu: dorovnání každého napětí frekvencí těsně pod strop (148 W) a pod
 *     hranici chyb, co zkusit dál (napětí, ventilátor), finále tří nejlepších a vítěz,
 *     pokračování po restartu. Bez hardwaru, testuje se na PC.
 */
#include "sh_auto.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const int g_fans[SH_AUTO_FAN_N] = SH_AUTO_FANS;

/* ---- texts and the voltage grid ------------------------------------------------ */

int sh_auto_grid_up(int mv)
{
    int d = mv - SH_AUTO_VOLT_REF;
    int k = d >= 0 ? (d + SH_AUTO_VOLT_STEP - 1) / SH_AUTO_VOLT_STEP : -(-d / SH_AUTO_VOLT_STEP);
    return SH_AUTO_VOLT_REF + k * SH_AUTO_VOLT_STEP;
}

const char *sh_auto_verdict_text(int v)
{
    static const char *const t[] = { "kept", "errors", "hot", "power", "reverted", "nodata",
        "lost" };
    return v >= 0 && v <= SH_AUTO_LOST ? t[v] : "?";
}

const char *sh_auto_kind_text(int k)
{
    static const char *const t[] = { "fill", "measure", "final", "down" };
    return k >= 0 && k <= SH_STEP_DOWN ? t[k] : "?";
}

const char *sh_auto_why_code(int why)
{
    static const char *const t[] = { "ok", "user", "mode", "mining", "power", "hot", "reset",
        "rail", "data", "refused", "limit", "save", "none" };
    return why >= 0 && why <= SH_WHY_NONE ? t[why] : "?";
}

/* ---- verdict of a window and the ranking ------------------------------------------ */

static int errors_bad(const sh_auto_meas *m)
{
    if (m->err_x100 > SH_AUTO_ERR_MAX_X100)
        return 1;
    for (int i = 0; i < SH_AUTO_IGNORE; i++)
        if (m->ign_chip[i] && m->ign_x100[i] > SH_AUTO_ERR_IGN_X100)
            return 1;
    return 0;
}

static int verdict(const sh_auto *a, const sh_auto_meas *m)
{
    /* 0.7.1: a window without a power reading is not "0 W" */
    if (!m || m->samples < 3 || m->ghs <= 0 || m->w_x10 <= 0)
        return SH_AUTO_NODATA;
    if (m->rail_mv && (m->rail_mv > a->mv + 40 || m->rail_mv < a->mv - 40))
        return SH_AUTO_REVERTED;
    /* 0.7.6: the 100 degC fan target holds the chips at 100, so it has its own limits */
    int hot = a->fan >= SH_AUTO_FAN_HOT;
    if (m->tavg > (hot ? SH_AUTO_TAVG_MAX_HOT : SH_AUTO_TAVG_MAX) ||
            m->tmax > (hot ? SH_AUTO_TPEAK_MAX_HOT : SH_AUTO_TPEAK_MAX))
        return SH_AUTO_HOT;
    /* 0.7.8 (ADR-0025): a fill window is judged by the errors too – 5. 12. the fill went on to
     * 520 MHz with 54 % errors and measured it for 5 min */
    if (errors_bad(m))
        return SH_AUTO_ERRORS;
    /* 0.7.7 (ADR-0024): the chips lose hashes GHSspd does not see (4. 12.: 466 MHz base, verified
     * 87 % of it); 75 %: a sound point is not thrown out by chance (~150 nonces, +-8 %) */
    if (a->kind != SH_STEP_FILL && m->nonce && m->eff_ghs > 0 &&
            (long)m->ghs * 100 < (long)m->eff_ghs * SH_AUTO_LOST_PCT)
        return SH_AUTO_LOST;
    if (m->w_x10 > a->cap_x10)
        return SH_AUTO_POWER;
    return SH_AUTO_KEPT;
}

int sh_auto_gross(const sh_auto_meas *m)
{
    if (!m || m->samples < SH_AUTO_GROSS_MIN)
        return 0;
    if (m->err_x100 >= SH_AUTO_GROSS_X100)
        return 1;
    for (int i = 0; i < SH_AUTO_IGNORE; i++)
        if (m->ign_chip[i] && m->ign_x100[i] >= SH_AUTO_GROSS_IGN_X100)
            return 1;
    return 0;
}

/* 0.7.8: a measured point that counts (within the limits, also within a lowered power limit) */
static int fits(const sh_auto *a, const sh_auto_point *p)
{
    return p->ok && p->kind == SH_STEP_MEASURE && p->m.w_x10 <= a->cap_x10;
}

/* more useful TH/s; exactly equal: less power (Libor 4. 12.: no band of "equal") */
static int better_meas(const sh_auto_meas *i, const sh_auto_meas *j)
{
    if (i->eff_ghs != j->eff_ghs)
        return i->eff_ghs > j->eff_ghs;
    return i->w_x10 < j->w_x10;
}

int sh_auto_best(const sh_auto *a)
{
    int b = -1;
    for (int i = 0; a && i < a->n; i++) {
        const sh_auto_point *p = &a->pt[i];
        if (fits(a, p) && (b < 0 || better_meas(&p->m, &a->pt[b].m)))
            b = i;
    }
    return b;
}

/* ---- frequency guesses -------------------------------------------------------------- */

static int even_down(int mhz)
{
    return mhz - (mhz % SH_AUTO_FREQ_FINE + SH_AUTO_FREQ_FINE) % SH_AUTO_FREQ_FINE;
}

static int clamp_f(int mhz)
{
    return mhz < SH_AUTO_FREQ_MIN    ? SH_AUTO_FREQ_MIN
            : mhz > SH_AUTO_FREQ_MAX ? SH_AUTO_FREQ_MAX
                                     : mhz;
}

/* 0.7.8: the fill aims and is done this far under the power limit */
static int fill_x10(const sh_auto *a)
{
    return a->cap_x10 - (SH_AUTO_W_MAX_X10 - SH_AUTO_W_FILL_X10);
}

static int near_x10(const sh_auto *a)
{
    return a->cap_x10 - (SH_AUTO_W_MAX_X10 - SH_AUTO_W_NEAR_X10);
}

/* the frequency that takes the fill power at mv, from the last window (f0 at v0 took w0):
 * power ~ f * V^2 */
static int guess_mhz(const sh_auto *a, int mv)
{
    if (a->last_w_x10 <= 0 || a->last_mhz <= 0 || a->mv <= 0 || mv <= 0)
        return SH_AUTO_FREQ_START;
    double k = (double)a->mv / mv;
    return even_down((int)(a->last_mhz * (double)fill_x10(a) / a->last_w_x10 * k * k));
}

int sh_auto_est_x10(const sh_auto *a)
{
    if (!a || a->last_w_x10 <= 0 || a->last_mhz <= 0 || a->mhz <= 0 || a->mv <= 0)
        return 0;
    double k = (double)a->mv / (a->last_mv > 0 ? a->last_mv : a->mv);
    return (int)(a->last_w_x10 * (double)a->mhz / a->last_mhz * k * k + 0.5);
}

/* ---- record ------------------------------------------------------------------------- */

static int record(sh_auto *a, int v, const sh_auto_meas *m)
{
    if (a->n >= SH_AUTO_MAX_POINTS)
        return -1;
    sh_auto_point *p = &a->pt[a->n++];
    memset(p, 0, sizeof *p);
    p->mhz     = a->mhz;
    p->mv      = a->mv;
    p->fan     = a->fan;
    p->kind    = a->kind;
    p->verdict = v;
    p->ok      = v == SH_AUTO_KEPT;
    if (m)
        p->m = *m;
    return a->n - 1;
}

/* ---- the final ------------------------------------------------------------------------ */

static void finish(sh_auto *a)
{
    a->phase = SH_PH_DONE;
    a->done  = 1;
}

/* 0.7.7 (ADR-0024): what a point really gives: its verified TH/s, but not more than GHSspd useful –
 * the chips cannot give more than they hash, so a verified window above it is luck (one 15 min
 * window is +-6 %, ~300 nonces); GHSspd is precise and blind to lost hashes, so it caps only */
static long real_ghs(const sh_auto_meas *m, int n)
{
    long v = m->ghs / (n ? n : 1), e = m->eff_ghs / (n ? n : 1);
    return m->nonce && v < e ? v : e;
}

/* krok 214: no finalist held its 2 x 15 min: the best measured point that did not show errors or heat
 * there is the Boost, at the frequency the final came down to. Použít checks it again and goes
 * lower by itself; hours of a search do not end with nothing */
static void final_none(sh_auto *a)
{
    int b = -1, fb = 0;
    for (int i = 0; i < a->n; i++) {
        const sh_auto_point *p = &a->pt[i];
        int                  f = p->mhz, bad = 0;
        for (int k = 0; k < a->fin_n; k++)
            if (a->fin_i[k] == i) {
                bad = a->fin_bad[k] == 2;
                f   = a->fin_mhz[k];
            }
        if (fits(a, p) && !bad && (b < 0 || better_meas(&p->m, &a->pt[b].m))) {
            b  = i;
            fb = f;
        }
    }
    if (b < 0)
        return;
    a->result  = b;
    a->res     = a->pt[b].m;
    a->res_mhz = fb;
    a->res_n   = 1;
}

/* the finalist that really gives the most wins (real_ghs over its final windows, ~600 nonces);
 * within SH_AUTO_FINAL_TIE_PCT of it: the more GHSspd useful TH/s, then less power */
static void final_done(sh_auto *a)
{
    int  w = -1;
    long v[SH_AUTO_FINALISTS], best_v = 0;
    for (int k = 0; k < a->fin_n; k++) {
        v[k] = -1;
        if (a->fin_bad[k] || a->fin_cnt[k] < SH_AUTO_FINAL_ROUNDS)
            continue;
        v[k]   = real_ghs(&a->fin_sum[k], a->fin_cnt[k]);
        best_v = v[k] > best_v ? v[k] : best_v;
    }
    for (int k = 0; k < a->fin_n; k++) {
        if (v[k] < 0 || v[k] * 100 < best_v * (100 - SH_AUTO_FINAL_TIE_PCT))
            continue;
        sh_auto_meas mk = a->fin_sum[k], mw;
        mk.eff_ghs /= a->fin_cnt[k];
        mk.w_x10 /= a->fin_cnt[k];
        if (w >= 0) {
            mw = a->fin_sum[w];
            mw.eff_ghs /= a->fin_cnt[w];
            mw.w_x10 /= a->fin_cnt[w];
        }
        if (w < 0 || better_meas(&mk, &mw))
            w = k;
    }
    if (w >= 0) {
        sh_auto_meas *r = &a->res;
        int           c = a->fin_cnt[w];
        *r              = a->fin_sum[w];
        r->w_x10 /= c;
        r->ghs /= c;
        r->eff_ghs /= c;
        r->spd_ghs /= c;
        r->fr_mhz /= c;
        for (int i = 0; i < r->chip_n; i++) {
            r->chip_ghs[i] = r->chip_ghs[i] < 0 ? -1 : r->chip_ghs[i] / c;
            r->chip_e[i] /= c;
            r->chip_t[i] /= c;
            r->chip_mv[i] /= c;
            r->chip_fr[i] /= c;
        }
        r->tavg /= c;
        r->err_avg_x100 /= c;
        r->rail_mv /= c;
        a->result  = a->fin_i[w];
        a->res_mhz = a->fin_mhz[w];
        a->res_n   = c;
        /* 0.7.7 (ADR-0024): verified clearly under GHSspd: the chips lose hashes at this
         * frequency (4. 12.: 466 MHz base 87 %); lower at this voltage and fan, 15 min each */
        if (r->nonce && r->eff_ghs > 0 &&
                (long)r->ghs * 100 < (long)r->eff_ghs * SH_AUTO_DOWN_PCT &&
                a->res_mhz - SH_AUTO_DOWN_STEP >= SH_AUTO_FREQ_MIN) {
            const sh_auto_point *p = &a->pt[a->result];
            a->phase               = SH_PH_DOWN;
            a->kind                = SH_STEP_DOWN;
            a->mv                  = p->mv;
            a->fan                 = p->fan;
            a->mhz                 = a->res_mhz - SH_AUTO_DOWN_STEP;
            a->down_n              = 0;
            a->down_half           = 0;
            a->down_v              = (int)real_ghs(r, 1);
            return;
        }
    } else {
        final_none(a);
    }
    finish(a);
}

/* 0.7.7: steps down of the winner while the step still loses hashes (verified under
 * SH_AUTO_DOWN_STOP_PCT of GHSspd useful; a loss can stay over the first step, so a step that gives
 * less does not stop it); a limit or no nonces stops. Of the winner and the steps the one that
 * really gives the most (real_ghs) wins. */
static void after_down(sh_auto *a, int v, const sh_auto_meas *m)
{
    int i = m ? record(a, v, m) : -1;
    a->down_n++;
    int ok = v == SH_AUTO_KEPT && m && m->nonce && i >= 0;
    if (ok && real_ghs(m, 1) > a->down_v) {
        a->res     = *m;
        a->res_mhz = a->mhz;
        a->res_n   = 1;
        a->result  = i;
        a->down_v  = (int)real_ghs(m, 1);
    }
    int sound = ok && (long)m->ghs * 100 >= (long)m->eff_ghs * SH_AUTO_DOWN_STOP_PCT;
    /* 0.7.8: the step before lost hashes, this one does not: the loss starts between them, so
     * once half way back up (16 MHz steps: the best can be up to 14 MHz over this one) */
    if (a->down_half) {
        finish(a);
        return;
    }
    if (sound && SH_AUTO_DOWN_STEP / 2 >= SH_AUTO_FREQ_FINE) {
        a->down_half = 1;
        a->mhz += SH_AUTO_DOWN_STEP / 2 / SH_AUTO_FREQ_FINE * SH_AUTO_FREQ_FINE;
        return;
    }
    if (!ok || sound || a->down_n >= SH_AUTO_DOWN_MAX ||
            a->mhz - SH_AUTO_DOWN_STEP < SH_AUTO_FREQ_MIN) {
        finish(a);
        return;
    }
    a->mhz -= SH_AUTO_DOWN_STEP;
}

/* the next final window: finalists alternately (A B A B), the failed ones left out */
static void final_step(sh_auto *a)
{
    for (; a->fin_step < a->fin_n * SH_AUTO_FINAL_ROUNDS; a->fin_step++) {
        int k = a->fin_step % a->fin_n;
        if (a->fin_bad[k])
            continue;
        const sh_auto_point *p = &a->pt[a->fin_i[k]];
        a->fin_k               = k;
        a->kind                = SH_STEP_FINAL;
        a->fan                 = p->fan;
        a->mv                  = p->mv;
        a->mhz                 = a->fin_mhz[k];
        return;
    }
    final_done(a);
}

static void start_final(sh_auto *a)
{
    a->phase = SH_PH_FINAL;
    a->fin_n = 0;
    while (a->fin_n < SH_AUTO_FINALISTS) {
        int b = -1;
        for (int i = 0; i < a->n; i++) {
            const sh_auto_point *p     = &a->pt[i];
            int                  taken = 0;
            for (int k = 0; k < a->fin_n; k++) {
                const sh_auto_point *q = &a->pt[a->fin_i[k]];
                taken |= a->fin_i[k] == i || (q->fan == p->fan && q->mv == p->mv);
            }
            if (!taken && fits(a, p) && (b < 0 || better_meas(&p->m, &a->pt[b].m)))
                b = i;
        }
        if (b < 0)
            break;
        int k           = a->fin_n++;
        a->fin_i[k]     = b;
        a->fin_mhz[k]   = a->pt[b].mhz;
        a->fin_retry[k] = a->fin_bad[k] = a->fin_cnt[k] = 0;
        memset(&a->fin_sum[k], 0, sizeof a->fin_sum[k]);
    }
    if (!a->fin_n) {
        finish(a);
        return;
    }
    a->fin_step = 0;
    final_step(a);
}

static void final_add(sh_auto_meas *s, const sh_auto_meas *m)
{
    s->samples += m->samples;
    s->w_x10 += m->w_x10;
    s->ghs += m->ghs;
    s->eff_ghs += m->eff_ghs;
    s->spd_ghs += m->spd_ghs;
    s->fr_mhz += m->fr_mhz;
    /* 0.7.6: per chip summed too (the chip count must stay the same) */
    if (s->samples == m->samples)
        s->chip_n = m->chip_n;
    else if (s->chip_n != m->chip_n)
        s->chip_n = 0;
    for (int i = 0; i < s->chip_n; i++) {
        s->chip_ghs[i] =
                s->chip_ghs[i] < 0 || m->chip_ghs[i] < 0 ? -1 : s->chip_ghs[i] + m->chip_ghs[i];
        s->chip_e[i] += m->chip_e[i];
        s->chip_t[i] += m->chip_t[i];
        s->chip_mv[i] += m->chip_mv[i];
        s->chip_fr[i] += m->chip_fr[i];
    }
    s->nonce = (s->samples == m->samples ? 1 : s->nonce) && m->nonce;
    s->tavg += m->tavg;
    s->err_avg_x100 += m->err_avg_x100;
    s->rail_mv += m->rail_mv;
    if (m->tmax > s->tmax)
        s->tmax = m->tmax;
    if (!s->err_chip || m->err_x100 > s->err_x100) {
        s->err_x100 = m->err_x100;
        s->err_chip = m->err_chip;
    }
    for (int i = 0; i < SH_AUTO_IGNORE; i++) {
        s->ign_chip[i] = m->ign_chip[i];
        s->ign_x100[i] = m->ign_x100[i];
    }
}

static void after_final(sh_auto *a, int v, const sh_auto_meas *m)
{
    int k = a->fin_k;
    if (m)
        record(a, v, m);
    if (v == SH_AUTO_KEPT && m) {
        final_add(&a->fin_sum[k], m);
        a->fin_cnt[k]++;
        a->fin_step++;
    } else if (v == SH_AUTO_POWER && a->fin_retry[k] < SH_AUTO_FINAL_RETRY &&
            a->fin_mhz[k] - SH_AUTO_FREQ_FINE >= SH_AUTO_FREQ_MIN) {
        /* the same window again lower (the room got warmer). krok 214: as much as the power asks
         * for and more than once – one step of 2 MHz (0.2-0.8 W) left a search without a Boost */
        int d = SH_AUTO_FREQ_FINE;
        if (m && m->w_x10 > near_x10(a)) /* power ~ f */
            d = even_down((int)((long)a->fin_mhz[k] * (m->w_x10 - near_x10(a)) / m->w_x10) + 1);
        d = d < SH_AUTO_FREQ_FINE        ? SH_AUTO_FREQ_FINE
                : d > SH_AUTO_FINAL_DROP ? SH_AUTO_FINAL_DROP
                                         : d;
        a->fin_retry[k]++;
        a->fin_mhz[k] = clamp_f(a->fin_mhz[k] - d);
    } else {
        a->fin_bad[k] = v == SH_AUTO_POWER ? 1 : 2;
        a->fin_step++;
    }
    final_step(a);
}

/* ---- the search ------------------------------------------------------------------------ */

static void begin_point(sh_auto *a, int mv, int mhz)
{
    a->mv        = mv;
    a->mhz       = clamp_f(even_down(mhz));
    a->kind      = SH_STEP_FILL;
    a->fills     = 0;
    a->retry     = 0;
    a->fill_over = 0;
    a->fill_bad  = 0;
    a->fill_good = 0;
}

/* the next voltage of this fan target; 0 when there is none to try */
static int try_voltage(sh_auto *a, int mv)
{
    if (mv < SH_AUTO_VOLT_FLOOR || mv > SH_AUTO_VOLT_CEIL)
        return 0;
    int f = guess_mhz(a, mv);
    if (f < SH_AUTO_FREQ_MIN) /* so much voltage that the power limit leaves almost no frequency */
        return 0;
    /* 0.7.8: the point before was bound by the errors: the chips do not run much faster one rail
     * step higher (and not faster at all lower), whatever the power would allow */
    if (a->err_mhz) {
        int lim = mv > a->mv ? a->err_mhz + SH_AUTO_ERR_UP_MHZ : a->err_mhz;
        if (f > lim)
            f = lim;
    }
    begin_point(a, mv, f);
    return 1;
}

static void next_fan(sh_auto *a)
{
    do {
        if (++a->fi >= SH_AUTO_FAN_N) {
            start_final(a);
            return;
        }
    } while (a->hot_from && g_fans[a->fi] >= a->hot_from);
    a->fan        = g_fans[a->fi];
    a->dir        = 1;
    a->went_down  = 0;
    a->misses     = 0;
    a->fan_points = 0;
    a->fan_best   = -1;
    a->origin_i   = -1;
    a->err_mhz    = 0;
    int b         = sh_auto_best(a);
    if (b >= 0) { /* from the best voltage so far; its frequency is close (only the fan differs) */
        a->origin_mv = a->pt[b].mv;
        /* a hotter target: the chips take more (~0.6 % per degC, 27./28. 11.), start lower */
        int hotter    = a->fan > a->pt[b].fan ? a->fan - a->pt[b].fan : 0;
        a->origin_mhz = even_down((int)(a->pt[b].mhz * (1.0 - 0.008 * hotter)));
        a->last_mhz   = a->pt[b].mhz;
        a->last_w_x10 = a->pt[b].m.w_x10;
        a->last_mv    = a->pt[b].mv;
    } else { /* nothing within the limits yet: this target from the factory voltage */
        a->origin_mv  = a->start_mv;
        a->origin_mhz = SH_AUTO_FREQ_START;
        a->last_mhz = a->last_w_x10 = 0;
    }
    begin_point(a, a->origin_mv, a->origin_mhz);
}

/* the fan cannot hold this target: it and every hotter one are given up */
static void fan_hot(sh_auto *a)
{
    if (!a->hot_from || a->fan < a->hot_from)
        a->hot_from = a->fan;
    next_fan(a);
}

/* a voltage is done (improved: a new best of this fan target; bad_dir: no use going further
 * this way) */
static void point_done(sh_auto *a, int improved, int bad_dir)
{
    int patience = a->fi == 0 ? SH_AUTO_PATIENCE_FIRST : SH_AUTO_PATIENCE;
    int limit    = a->fi == 0 ? SH_AUTO_POINTS_FIRST : SH_AUTO_POINTS_OTHER;
    if (a->fi == 0 && a->cap_x10 > SH_AUTO_W_MAX_X10) /* the factory rail is further from the end */
        limit += (a->cap_x10 - SH_AUTO_W_MAX_X10 + SH_AUTO_POINT_PER_X10 - 1) /
                SH_AUTO_POINT_PER_X10;

    a->fan_points++;
    /* 0.7.8: bound by the errors: the next voltage starts at most near this frequency */
    a->err_mhz = !a->fill_bad ? 0
            : a->fill_good    ? a->fill_good
                              : even_down(a->fill_bad - SH_AUTO_FILL_MOVE);
    /* without any point within the limits yet (errors on the way up) nothing is missed */
    a->misses = improved || a->fan_best < 0 ? 0 : a->misses + 1;
    if (a->fan_points >= limit) {
        next_fan(a);
        return;
    }
    if (!bad_dir && a->misses < patience && try_voltage(a, a->mv + a->dir * SH_AUTO_VOLT_STEP))
        return;
    /* down from the start voltage, but only when nothing above it was better */
    if (a->dir > 0 && !a->went_down && a->origin_i >= 0 && a->fan_best == a->origin_i) {
        a->dir        = -1;
        a->went_down  = 1;
        a->misses     = 0;
        int keep_mv   = a->mv;
        a->mv         = a->pt[a->origin_i].mv; /* the guess goes from the start point */
        a->last_mhz   = a->pt[a->origin_i].mhz;
        a->last_w_x10 = a->pt[a->origin_i].m.w_x10;
        a->last_mv    = a->pt[a->origin_i].mv;
        a->err_mhz    = a->origin_err;
        if (try_voltage(a, a->origin_mv - SH_AUTO_VOLT_STEP))
            return;
        a->mv = keep_mv;
    }
    next_fan(a);
}

static void measure_now(sh_auto *a)
{
    a->kind = SH_STEP_MEASURE;
}

static void after_fill(sh_auto *a, int v, const sh_auto_meas *m)
{
    int cap = a->cap_x10, near = near_x10(a);
    /* hot because the fill overshot the power: lower first, the target is not lost */
    if (v == SH_AUTO_HOT && m->w_x10 <= cap) {
        fan_hot(a);
        return;
    }
    int w = m->w_x10, f = a->mhz;
    a->fills++;
    a->last_mhz   = f;
    a->last_w_x10 = w;
    a->last_mv    = a->mv;
    if (w > cap && (!a->fill_over || f < a->fill_over))
        a->fill_over = f;
    /* 0.7.8 (ADR-0025): over the error limits the chips are past what this voltage carries: lower,
     * halving towards the highest good frequency; never measured there */
    if (v == SH_AUTO_ERRORS) {
        if (!a->fill_bad || f < a->fill_bad)
            a->fill_bad = f;
        if (a->fill_good &&
                (a->fill_good + SH_AUTO_ERR_GAP >= a->fill_bad || a->fills >= SH_AUTO_FILLS)) {
            a->mhz = a->fill_good;
            measure_now(a);
            return;
        }
        int nf = a->fill_good ? even_down((a->fill_good + a->fill_bad) / 2)
                              : even_down(f - SH_AUTO_FILL_MOVE);
        if (nf < SH_AUTO_FREQ_MIN || a->fills >= SH_AUTO_FILLS) {
            /* errors even this low: the voltage is too low for the chips; lower only worse */
            point_done(a, 0, a->dir < 0);
            return;
        }
        a->mhz = nf;
        return;
    }
    if (w <= cap && f > a->fill_good)
        a->fill_good = f;
    /* 0.7.6: under the band, but a little more is known to go over the limit (power: 2 MHz,
     * 0.7.8 errors: SH_AUTO_ERR_GAP): as close as it gets */
    int boxed = w < near &&
            ((a->fill_over && f + SH_AUTO_FREQ_FINE >= a->fill_over) ||
                    (a->fill_bad && f + SH_AUTO_ERR_GAP >= a->fill_bad));
    if ((w >= near && w <= cap) || boxed || (w < near && f >= SH_AUTO_FREQ_MAX)) {
        measure_now(a);
        return;
    }
    /* first window: power ~ f; then the line through the last two windows of this voltage
     * (the chips get warmer with the power, so the power grows faster than f) */
    double want = fill_x10(a);
    int    nf   = a->fills >= 2 && a->fill_w0 != w && a->fill_f0 != f
                 ? even_down((int)(f + (want - w) * (f - a->fill_f0) / (double)(w - a->fill_w0)))
                 : even_down((int)(f * want / w));
    a->fill_f0  = f;
    a->fill_w0  = w;
    if (nf > f + SH_AUTO_FILL_MOVE)
        nf = f + SH_AUTO_FILL_MOVE;
    if (nf < f - SH_AUTO_FILL_MOVE)
        nf = f - SH_AUTO_FILL_MOVE;
    if (w < near && nf <= f)
        nf = f + SH_AUTO_FREQ_FINE;
    if (w > cap && nf >= f)
        nf = f - SH_AUTO_FREQ_FINE;
    if (a->fill_over && nf >= a->fill_over) /* never back where it was over the limit */
        nf = a->fill_over - SH_AUTO_FREQ_FINE;
    if (a->fill_bad && nf >= a->fill_bad) /* 0.7.8: nor where the errors were over */
        nf = even_down((f + a->fill_bad) / 2);
    if (nf < SH_AUTO_FREQ_MIN) { /* far too much voltage: no use going higher */
        point_done(a, 0, a->dir > 0);
        return;
    }
    nf = clamp_f(nf);
    if (a->fills >= SH_AUTO_FILLS) {
        /* out of fill windows: measure where it is under the limit (0.7.8: where it was seen) */
        if (w > cap)
            a->mhz = a->fill_good ? a->fill_good : nf;
        measure_now(a);
        return;
    }
    a->mhz = nf;
}

static void after_measure(sh_auto *a, int v, const sh_auto_meas *m)
{
    int i = record(a, v, m);
    if (i < 0) {
        start_final(a);
        return;
    }
    a->last_mhz   = a->mhz;
    a->last_w_x10 = m->w_x10;
    a->last_mv    = a->mv;
    if (v == SH_AUTO_HOT) {
        fan_hot(a);
        return;
    }
    if (v == SH_AUTO_POWER && !a->retry) {
        /* the chips warmed up after the fill: once more, lower by what the power says */
        int nf   = even_down((int)(a->mhz * (double)fill_x10(a) / m->w_x10));
        a->retry = 1;
        a->mhz   = clamp_f(nf < a->mhz ? nf : a->mhz - SH_AUTO_FREQ_FINE);
        return;
    }
    if (a->mv == a->origin_mv && a->origin_i < 0) {
        a->origin_i   = i;
        a->origin_err = !a->fill_bad ? 0 : a->fill_good ? a->fill_good : a->mhz;
    }
    int improved = v == SH_AUTO_KEPT && (a->fan_best < 0 || better_meas(m, &a->pt[a->fan_best].m));
    if (improved)
        a->fan_best = i;
    /* the error cliff on the way down: lower only gets worse */
    point_done(a, improved, (v == SH_AUTO_ERRORS || v == SH_AUTO_LOST) && a->dir < 0);
}

static void step_result(sh_auto *a, int v, const sh_auto_meas *m)
{
    a->last_verdict = v;
    a->tried++;
    if (a->done)
        return;
    if (a->phase == SH_PH_DOWN) {
        after_down(a, v, m);
        return;
    }
    if (a->phase == SH_PH_FINAL) {
        if (a->tried >= SH_AUTO_MAX_STEPS + SH_AUTO_FINALISTS * SH_AUTO_FINAL_ROUNDS * 2) {
            final_done(a);
            return;
        }
        after_final(a, v, m);
        return;
    }
    if (a->tried >= SH_AUTO_MAX_STEPS) {
        if (a->kind == SH_STEP_MEASURE && m)
            record(a, v, m);
        start_final(a);
        return;
    }
    if (a->kind == SH_STEP_FILL)
        after_fill(a, v, m);
    else
        after_measure(a, v, m);
}

void sh_auto_start(sh_auto *a, int start_mv)
{
    memset(a, 0, sizeof *a);
    a->result   = -1;
    a->fi       = 0;
    a->fan      = g_fans[0];
    a->dir      = 1;
    a->fan_best = -1;
    a->origin_i = -1;
    a->cap_x10  = SH_AUTO_W_MAX_X10;
    int mv      = sh_auto_grid_up(start_mv);
    if (mv < SH_AUTO_VOLT_FLOOR)
        mv = SH_AUTO_VOLT_FLOOR;
    if (mv > SH_AUTO_VOLT_CEIL)
        mv = SH_AUTO_VOLT_CEIL;
    a->start_mv   = mv;
    a->origin_mv  = mv;
    a->origin_mhz = SH_AUTO_FREQ_START;
    begin_point(a, mv, SH_AUTO_FREQ_START);
}

int sh_auto_result(sh_auto *a, const sh_auto_meas *m)
{
    int v = verdict(a, m);
    if (v == SH_AUTO_REVERTED || v == SH_AUTO_NODATA) {
        a->last_verdict = v;
        a->tried++;
        a->done = 2;
        return v;
    }
    step_result(a, v, m);
    return v;
}

void sh_auto_skip(sh_auto *a, int v)
{
    if (a->done)
        return;
    v               = v == SH_AUTO_HOT ? SH_AUTO_HOT : SH_AUTO_POWER;
    a->last_verdict = v;
    a->tried++;
    if (a->phase == SH_PH_DOWN) { /* a limit foreseen on the way down: the winner stays */
        finish(a);
        return;
    }
    if (a->phase == SH_PH_FINAL) {
        after_final(a, v, NULL);
        return;
    }
    if (a->tried >= SH_AUTO_MAX_STEPS) {
        start_final(a);
        return;
    }
    if (v == SH_AUTO_HOT) {
        fan_hot(a);
        return;
    }
    /* over 149 W foreseen or exceeded on the way: 6 MHz lower, filled again */
    a->fills++;
    int nf = a->mhz - 3 * SH_AUTO_FREQ_FINE;
    if (nf < SH_AUTO_FREQ_MIN || a->fills >= SH_AUTO_FILLS) {
        point_done(a, 0, a->dir > 0 && nf < SH_AUTO_FREQ_MIN);
        return;
    }
    a->mhz  = nf;
    a->kind = SH_STEP_FILL;
}

/* ---- 0.7.8: taking a search up again ---------------------------------------------------------- */

int sh_auto_resume(sh_auto *a, int cut)
{
    if (!a || a->done)
        return -1;
    a->resumed++;
    if (a->cap_x10 > SH_AUTO_W_TOP_X10) /* ADR-0084: the driver holds it under the limit now */
        a->cap_x10 = SH_AUTO_W_TOP_X10;
    int e = sh_auto_est_x10(a);
    if (cut && e > 0 && e >= a->cap_x10 - SH_AUTO_CAP_NEAR_X10) {
        /* 5. 12.: the adapter switched the Nano off at a step foreseen at ~148.6 W */
        int c = e - SH_AUTO_CAP_CUT_X10;
        if (c < SH_AUTO_CAP_MIN_X10)
            c = SH_AUTO_CAP_MIN_X10;
        if (c < a->cap_x10)
            a->cap_x10 = c;
        a->cap_cut_x10 = e;
    }
    if (a->phase == SH_PH_FINAL || a->phase == SH_PH_DOWN) {
        /* the finalists run alternately so the room hits all alike: a cut final starts over */
        a->result = -1;
        a->res_n = a->down_n = a->down_v = a->down_half = 0;
        memset(&a->res, 0, sizeof a->res);
        start_final(a);
        return a->done ? -1 : 0;
    }
    /* the search: the step now once more; over the (lowered) limit it is filled lower */
    if (e > a->cap_x10 && (a->kind == SH_STEP_FILL || a->kind == SH_STEP_MEASURE)) {
        if (!a->fill_over || a->mhz < a->fill_over)
            a->fill_over = a->mhz;
        int nf  = clamp_f(even_down((int)((long)a->mhz * fill_x10(a) / e)));
        a->mhz  = nf < a->mhz ? nf : clamp_f(a->mhz - SH_AUTO_FREQ_FINE);
        a->kind = SH_STEP_FILL;
    }
    return 0;
}

void sh_auto_state_hdr_fill(sh_auto_state_hdr *h, int ended)
{
    memset(h, 0, sizeof *h);
    h->magic = SH_AUTO_STATE_MAGIC;
    h->ver   = SH_AUTO_STATE_VER;
    h->size  = (uint32_t)sizeof(sh_auto);
    h->ended = ended ? 1 : 0;
}

int sh_auto_state_hdr_ok(const sh_auto_state_hdr *h)
{
    return h && h->magic == SH_AUTO_STATE_MAGIC && h->ver == SH_AUTO_STATE_VER &&
            h->size == (uint32_t)sizeof(sh_auto);
}

/* ---- timing ------------------------------------------------------------------------------- */

int sh_auto_settle_s(const sh_auto *a)
{
    if (!a)
        return 0;
    return a->kind == SH_STEP_FILL       ? SH_AUTO_FILL_SETTLE_S
            : a->kind == SH_STEP_MEASURE ? SH_AUTO_SETTLE_S
                                         : SH_AUTO_FINAL_SETTLE_S;
}

int sh_auto_meas_s(const sh_auto *a)
{
    if (!a)
        return 0;
    return a->kind == SH_STEP_FILL       ? SH_AUTO_FILL_S
            : a->kind == SH_STEP_MEASURE ? SH_AUTO_MEASURE_S
            : a->kind == SH_STEP_DOWN    ? SH_AUTO_DOWN_S
                                         : SH_AUTO_FINAL_S;
}

int sh_auto_left_s(const sh_auto *a)
{
    const int point_s =
            2 * (SH_AUTO_FILL_SETTLE_S + SH_AUTO_FILL_S) + SH_AUTO_SETTLE_S + SH_AUTO_MEASURE_S;
    const int final_s = SH_AUTO_FINAL_SETTLE_S + SH_AUTO_FINAL_S;
    if (!a || a->done)
        return 0;
    if (a->phase == SH_PH_DOWN)
        return (a->down_half ? 0 : SH_AUTO_DOWN_MAX - a->down_n) *
                (SH_AUTO_FINAL_SETTLE_S + SH_AUTO_DOWN_S);
    if (a->phase == SH_PH_FINAL)
        return (a->fin_n * SH_AUTO_FINAL_ROUNDS - a->fin_step - 1) * final_s;
    int cur = (a->fi == 0 ? 5 : 3) - a->fan_points - 1;
    if (cur < 0)
        cur = 0;
    int fans = 0;
    for (int i = a->fi + 1; i < SH_AUTO_FAN_N; i++)
        fans += !a->hot_from || g_fans[i] < a->hot_from;
    return cur * point_s + fans * (3 * point_s + SH_AUTO_FAN_SETTLE_S) +
            SH_AUTO_FINALISTS * SH_AUTO_FINAL_ROUNDS * final_s;
}

/* ---- measuring windows ---------------------------------------------------------------------- */

void sh_auto_win_add(sh_auto_win *w, int pin_mw, double ghs, int tmax, int rail_mv, int chips,
        const uint32_t *pass, const uint32_t *fail)
{
    if (!w)
        return;
    w->samples++;
    if (pin_mw > 0) {
        w->w_mw_sum += pin_mw;
        w->w_samples++;
    }
    w->ghs_sum += ghs > 0 ? ghs : 0;
    if (tmax > w->tmax)
        w->tmax = tmax;
    w->t_sum += tmax;
    if (rail_mv > 0) {
        w->rail_sum += rail_mv;
        w->rail_samples++;
    }
    if (chips > 12)
        chips = 12;
    if (chips > w->chips)
        w->chips = chips;
    for (int i = 0; pass && fail && i < chips; i++) {
        w->pass[i] += pass[i];
        w->fail[i] += fail[i];
    }
}

void sh_auto_win_nonce(sh_auto_win *w, double diff1, uint64_t ms, int fr_mhz)
{
    if (!w)
        return;
    if (fr_mhz > 0) {
        w->fr_sum += fr_mhz;
        w->fr_n++;
    }
    if (!(diff1 >= 0) || !ms)
        return;
    if (!w->d1_n) {
        w->d1_first = diff1;
        w->ms_first = ms;
    }
    w->d1_last = diff1;
    w->ms_last = ms;
    w->d1_n++;
}

void sh_auto_win_chips(sh_auto_win *w, int chips, const uint64_t *mw, const int *t, const int *mv,
        const int *fr)
{
    if (!w || chips <= 0)
        return;
    if (chips > 12)
        chips = 12;
    if (w->c_n && chips != w->c_chips) /* a chip went away: per chip numbers of this window void */
        w->c_chips = -1;
    if (w->c_chips < 0)
        return;
    w->c_chips = chips;
    for (int i = 0; i < chips; i++) {
        w->ct_sum[i] += t ? t[i] : 0;
        w->cv_sum[i] += mv ? mv[i] : 0;
        w->cf_sum[i] += fr ? fr[i] : 0;
        if (mw) {
            if (!w->mw_n)
                w->mw_first[i] = mw[i];
            w->mw_last[i] = mw[i];
        }
    }
    w->mw_n += mw ? 1 : 0;
    w->c_n++;
}

void sh_auto_win_meas(const sh_auto_win *w, sh_auto_meas *m)
{
    int  e[12], ign[SH_AUTO_IGNORE];
    long sum = 0;

    memset(m, 0, sizeof *m);
    if (!w || !w->samples)
        return;
    m->samples = w->samples;
    m->w_x10   = w->w_samples ? (int)((w->w_mw_sum / w->w_samples + 50) / 100) : 0;
    m->spd_ghs = (int)(w->ghs_sum / w->samples + 0.5);
    m->ghs     = m->spd_ghs;
    m->fr_mhz  = w->fr_n ? (int)((w->fr_sum + w->fr_n / 2) / w->fr_n) : 0;
    /* 0.7.6 (ADR-0023): the hashes of the nonces the CPU verified over the window */
    double dt = w->ms_last > w->ms_first ? (w->ms_last - w->ms_first) / 1000.0 : 0;
    if (w->d1_n >= 2 && dt >= SH_AUTO_NONCE_MIN_S && w->d1_last > w->d1_first) {
        m->ghs   = (int)((w->d1_last - w->d1_first) * 4294967296.0 / dt / 1e9 + 0.5);
        m->nonce = 1;
    }
    m->tmax    = w->tmax;
    m->tavg    = (int)((w->t_sum + w->samples / 2) / w->samples);
    m->rail_mv = w->rail_samples ? (int)(w->rail_sum / w->rail_samples) : 0;
    for (int i = 0; i < w->chips; i++) {
        uint64_t all = w->pass[i] + w->fail[i];
        e[i]         = all ? (int)((w->fail[i] * 10000u + all / 2) / all) : 0;
        sum += e[i];
    }
    /* the SH_AUTO_IGNORE worst chips (only with more chips than that) */
    for (int k = 0; k < SH_AUTO_IGNORE; k++) {
        ign[k] = -1;
        if (w->chips <= SH_AUTO_IGNORE)
            continue;
        for (int i = 0; i < w->chips; i++) {
            int taken = 0;
            for (int j = 0; j < k; j++)
                taken |= ign[j] == i;
            if (!taken && (ign[k] < 0 || e[i] > e[ign[k]]))
                ign[k] = i;
        }
        m->ign_chip[k] = ign[k] + 1;
        m->ign_x100[k] = e[ign[k]];
    }
    for (int i = 0; i < w->chips; i++) {
        int skip = 0;
        for (int k = 0; k < SH_AUTO_IGNORE; k++)
            skip |= ign[k] == i;
        if (!skip && (!m->err_chip || e[i] > m->err_x100)) {
            m->err_x100 = e[i];
            m->err_chip = i + 1;
        }
    }
    m->err_avg_x100 = w->chips ? (int)(sum / w->chips) : 0;
    /* 0.7.7 (ADR-0024): the search ranks by GHSspd minus the errors – precise (hundreds of
     * thousands of samples); the verified nonces (one per 2^32 * 4096 hashes, ~25 a minute) are
     * too few for a window: they throw out gross losses (SH_AUTO_LOST) and decide the final */
    m->eff_ghs = (int)((long)m->spd_ghs * (10000 - m->err_avg_x100) / 10000);
    /* 0.7.6: per chip; its TH/s = its share of the verified nonces of the window */
    if (w->c_chips > 0 && w->c_n > 0) {
        uint64_t all = 0;
        m->chip_n    = w->c_chips;
        for (int i = 0; i < w->c_chips; i++)
            all += w->mw_n >= 2 && w->mw_last[i] >= w->mw_first[i] ? w->mw_last[i] - w->mw_first[i]
                                                                   : 0;
        for (int i = 0; i < w->c_chips; i++) {
            uint64_t n     = w->mw_n >= 2 && w->mw_last[i] >= w->mw_first[i]
                        ? w->mw_last[i] - w->mw_first[i]
                        : 0;
            m->chip_ghs[i] = m->nonce && all ? (int)((double)m->ghs * n / all + 0.5) : -1;
            m->chip_e[i]   = i < w->chips ? e[i] : 0;
            m->chip_t[i]   = (int)((w->ct_sum[i] + w->c_n / 2) / w->c_n);
            m->chip_mv[i]  = (int)((w->cv_sum[i] + w->c_n / 2) / w->c_n);
            m->chip_fr[i]  = (int)((w->cf_sum[i] + w->c_n / 2) / w->c_n);
        }
    }
}

/* ---- results file -------------------------------------------------------------------------- */

/* appends; -1 when it does not fit */
__attribute__((format(printf, 4, 5))) static int put(char *buf, size_t cap, size_t *o,
        const char *fmt, ...)
{
    va_list ap;
    if (*o >= cap)
        return -1;
    va_start(ap, fmt);
    int r = vsnprintf(buf + *o, cap - *o, fmt, ap);
    va_end(ap);
    if (r < 0 || (size_t)r >= cap - *o)
        return -1;
    *o += (size_t)r;
    return 0;
}

static int put_meas(char *buf, size_t cap, size_t *o, const sh_auto_meas *m)
{
    double ths = m->ghs / 1000.0, w = m->w_x10 / 10.0;
    int    first = 1;

    if (put(buf, cap, o,
                ",\"w\":%.1f,\"ths\":%.3f,\"eths\":%.3f,\"spd\":%.3f,\"nv\":%d,\"fr\":%d,"
                "\"jth\":%.2f,\"t\":%d,\"ta\":%d,\"e\":%.2f,\"ew\":%.2f,\"c\":%d,\"weak\":[",
                w, ths, m->eff_ghs / 1000.0, m->spd_ghs / 1000.0, m->nonce, m->fr_mhz,
                ths > 0 ? w / ths : 0.0, m->tmax, m->tavg, m->err_avg_x100 / 100.0,
                m->err_x100 / 100.0, m->err_chip))
        return -1;
    for (int k = 0; k < SH_AUTO_IGNORE; k++) {
        if (!m->ign_chip[k] || m->ign_x100[k] <= SH_AUTO_WEAK_X100)
            continue;
        if (put(buf, cap, o, "%s{\"c\":%d,\"e\":%.2f}", first ? "" : ",", m->ign_chip[k],
                    m->ign_x100[k] / 100.0))
            return -1;
        first = 0;
    }
    if (put(buf, cap, o, "],\"chips\":["))
        return -1;
    for (int i = 0; i < m->chip_n; i++)
        if (put(buf, cap, o, "%s[%d,%.2f,%d,%d,%d]", i ? "," : "", m->chip_ghs[i],
                    m->chip_e[i] / 100.0, m->chip_t[i], m->chip_mv[i], m->chip_fr[i]))
            return -1;
    return put(buf, cap, o, "]");
}

int sh_auto_json(const sh_auto *a, const char *state, const char *when, int eta_s, char *buf,
        size_t cap)
{
    size_t o = 0;

    if (!a || !buf || cap < 64)
        return -1;
    if (put(buf, cap, &o,
                "{\"v\":4,\"state\":\"%s\",\"why\":\"%s\",\"when\":\"%s\",\"i\":%d,\"eta_s\":%d,"
                "\"ph\":\"%s\",\"now\":{\"f\":%d,\"v\":%d,\"fan\":%d},\"start\":%d,"
                "\"cap\":%.1f,\"cut\":%.1f,\"rs\":%d,\"go\":%d,\"best\":",
                state ? state : "?", sh_auto_why_code(a->why), when ? when : "", a->tried, eta_s,
                a->done ? "-" : sh_auto_kind_text(a->kind), a->mhz, a->mv, a->fan, a->start_mv,
                a->cap_x10 / 10.0, a->cap_cut_x10 / 10.0, a->resumed, !a->done))
        return -1;
    if (a->result >= 0 && a->result < a->n) {
        const sh_auto_point *p = &a->pt[a->result];
        if (put(buf, cap, &o, "{\"f\":%d,\"v\":%d,\"fan\":%d,\"n\":%d", a->res_mhz, p->mv, p->fan,
                    a->res_n ? a->res_n : SH_AUTO_FINAL_ROUNDS) ||
                put_meas(buf, cap, &o, &a->res) || put(buf, cap, &o, "}"))
            return -1;
    } else if (put(buf, cap, &o, "null")) {
        return -1;
    }
    if (put(buf, cap, &o, ",\"points\":["))
        return -1;
    for (int i = 0; i < a->n; i++) {
        const sh_auto_point *p = &a->pt[i];
        if ((i && put(buf, cap, &o, ",")) ||
                put(buf, cap, &o,
                        "{\"f\":%d,\"v\":%d,\"fan\":%d,\"k\":\"%s\",\"ok\":%d,\"why\":\"%s\"",
                        p->mhz, p->mv, p->fan, sh_auto_kind_text(p->kind), p->ok,
                        sh_auto_verdict_text(p->verdict)) ||
                put_meas(buf, cap, &o, &p->m) || put(buf, cap, &o, "}"))
            return -1;
    }
    return put(buf, cap, &o, "]}\n");
}

/* the end of the JSON value (object or array) that starts at p ('{' or '['), past it; NULL when
 * it does not close. Strings are skipped with their escapes. */
static char *json_end(char *p)
{
    int depth = 0, str = 0;
    for (; *p; p++) {
        if (str) {
            if (*p == '\\' && p[1])
                p++;
            else if (*p == '"')
                str = 0;
            continue;
        }
        if (*p == '"')
            str = 1;
        else if (*p == '{' || *p == '[')
            depth++;
        else if ((*p == '}' || *p == ']') && --depth == 0)
            return p + 1;
    }
    return NULL;
}

int sh_auto_json_drop(char *json, int f, int v, int fan)
{
    char key[48];
    int  n = 0;
    if (!json ||
            snprintf(key, sizeof key, "{\"f\":%d,\"v\":%d,\"fan\":%d,", f, v, fan) >=
                    (int)sizeof key)
        return -1;
    size_t kl  = strlen(key);
    char  *pts = strstr(json, ",\"points\":[");
    if (strncmp(json, "{\"v\":", 5) || !pts || !json_end(json) || !json_end(pts + 10))
        return -1;
    /* the best */
    char *b = strstr(json, ",\"best\":{");
    if (b && b < pts && !strncmp(b + 8, key, kl)) {
        char *e = json_end(b + 8);
        if (!e)
            return -1;
        memcpy(b + 8, "null", 4);
        memmove(b + 12, e, strlen(e) + 1);
        n++;
        pts = strstr(json, ",\"points\":[");
    }
    /* the points: whole elements with the comma before (or after, for the first) */
    char *p = pts + 11;
    while (*p == '{') {
        char *e = json_end(p);
        if (!e)
            return -1;
        if (!strncmp(p, key, kl)) {
            if (*e == ',')
                memmove(p, e + 1, strlen(e + 1) + 1); /* not the last: drop it and its comma */
            else if (p[-1] == ',') {
                memmove(p - 1, e, strlen(e) + 1); /* the last: the comma before it goes */
                p--;
            } else
                memmove(p, e, strlen(e) + 1); /* the only one */
            n++;
            continue;
        }
        p = *e == ',' ? e + 1 : e;
    }
    return n;
}
