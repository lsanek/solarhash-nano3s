// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – Boost autotest in core_miner
 * (0.7.0, ADR-0015; 0.7.1, ADR-0016). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Hledání Boostu a „Použít“ v core_miner: vlákno, příkazy autotest-start/new/stop, use-…,
 *     stav pro web (odpočet, krok, okno), uložený stav hledání pro pokračování (0.7.8).
 *
 * Runs in core_miner because only core has the per-chip PASS/FAIL counters (estats). It
 * drives the Nano with the same sh-tune / sh-fan ops a script would send
 * (core_ascset_forward), so every safety of mm_miner stays in charge. The sequence itself
 * is sh_auto_run.c; here are its I/O, the thread and the three commands:
 *   sh-tune autotest-start          search the Boost (~5.5 h, 0.7.7), results in SH_AUTO_FILE;
 *                                   0.7.8: a kept search (SH_AUTO_STATE_FILE: restart, stop,
 *                                   night mode) is taken up where it was
 *   sh-tune autotest-new            0.7.8: a new search (a lowered power limit is kept)
 *   sh-tune autotest-stop           stop at once, factory behaviour back
 *   sh-tune chiptune-start          ADR-0051: tune what runs chip by chip (sh_ct_run.c, ADR-0053),
 *                                   goes on after a restart; stopped by autotest-stop
 *   sh-tune use-<MHz>-<mV>[-<fan>]  rail there in 26 mV steps 10 s apart, save as the Boost
 *                                   profile, store the fan target of work mode 2, boost on
 */
#include "api_plugin_cmds.h"
#include "core_ascset_internal.h"
#include "core_internal.h"
#include "sh_auto_run.h"
#include "sh_ct.h"
#include "sh_lic.h"

#include "ini.h"
#include "mc_paths.h"
#include "osif.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

#ifndef SH_AUTO_SYSTEMCFG
#define SH_AUTO_SYSTEMCFG MC_SYSTEMCFG_DEFAULT
#endif

enum { JOB_IDLE = 0, JOB_TEST, JOB_USE, JOB_CHIP };

static pthread_mutex_t g_al = PTHREAD_MUTEX_INITIALIZER; /* guards everything below */
static int             g_job;                            /* JOB_* running */
static int             g_stop;                           /* the running job shall end */
static int             g_use_mhz, g_use_mv, g_use_fan;
static int             g_new;      /* 0.7.8: autotest-new – a kept search is not taken up */
static sh_auto_live    g_live;     /* 0.7.2: what the running job does now */
static int             g_last_job; /* JOB_* that ended last, JOB_IDLE none */
static int             g_last_why; /* SH_WHY_* of it */

__attribute__((weak)) unsigned sh_auto_sleep(unsigned s)
{
    return sleep(s);
}

/* ---- I/O of sh_auto_run.c --------------------------------------------------- */
static int io_send(uint16_t op, const char *args)
{
    char msg[128];
    if (core_ascset_forward(op, args, msg, sizeof msg, "SolarHash autotest") != MC_SET_OK) {
        osif_log(OSIF_LOG_WARN, "SolarHash autotest: %s refused (%s)", args, msg);
        return -1;
    }
    return 0;
}

static int io_tune(void *ctx, const char *args)
{
    (void)ctx;
    return io_send(CTRL_OP_SH_TUNE, args);
}

static int io_fan(void *ctx, const char *args)
{
    (void)ctx;
    return io_send(CTRL_OP_SH_FAN, args);
}

static void io_sample(void *ctx, sh_auto_now *n)
{
    static mc_api_stats s; /* one job thread at a time */

    (void)ctx;
    api_snapshot(&s, NULL);
    memset(n, 0, sizeof *n);
    n->mode    = s.workmode;
    n->in_work = s.telem.in_work;
    n->pin_mw  = s.telem.pin_mw;
    n->vin_mv  = s.telem.ps[2]; /* 0.7.8: PS[2] = input mV (INA226), as sh-power VIN */
    n->tmax    = s.telem.temp_max;
    n->rail_mv = s.telem.ps[5];
    n->ghs     = s.telem.ghs_spd_chip;
    n->chips   = s.telem.chip_n[0] > 12 ? 12 : s.telem.chip_n[0];
    for (int i = 0; i < n->chips; i++) {
        n->pass[i] = s.telem.chip_pass[0][i];
        n->fail[i] = s.telem.chip_fail[0][i];
    }
    /* 0.7.6 (ADR-0023): the verified nonces and the real frequency (as estats "Freq") */
    n->diff1 = s.diff1;
    n->ms    = osif_now_ms();
    int all  = 0;
    for (int b = 0; b < s.telem.board_n && b < HBOARD_COUNT; b++)
        all += s.telem.chip_n[b];
    n->fr_mhz = s.telem.ghs_mm > 0.0 && all > 0
            ? (int)(s.telem.ghs_mm * 1000.0 / ((double)all * ASIC_CORES_PER_CHIP * 8.0) + 0.5)
            : 0;
    /* 0.7.6: per chip of board 0 (the Nano has one) */
    n->c_ok = n->chips > 0;
    for (int i = 0; i < n->chips; i++) {
        long cores = 0, mhz = 0;
        for (int l = 0; l < ASIC_PLL_POINTS; l++) {
            cores += s.telem.chip_pllcnt[0][i][l];
            mhz += (long)s.telem.chip_pllcnt[0][i][l] * s.telem.chip_cf[0][i][l];
        }
        n->mw[i] = s.telem.chip_mw[0][i];
        n->ct[i] = s.telem.chip_pvt_t[0][i];
        n->cv[i] = s.telem.chip_pvt_v[0][i];
        n->cf[i] = cores ? (int)((mhz + cores / 2) / cores) : 0;
    }
}

static int io_stamp(void *ctx, sh_tune_stamp *st)
{
    char line[160];

    (void)ctx;
    FILE *f = fopen(SH_TUNE_STAMP_FILE, "re");
    if (!f)
        return -1;
    int ok = fgets(line, sizeof line, f) != NULL;
    fclose(f);
    return ok ? sh_tune_stamp_parse(line, st) : -1;
}

static int io_profile(void *ctx, sh_tune_profile *p)
{
    (void)ctx;
    ini_t *ini = ini_load(SH_AUTO_SYSTEMCFG);
    if (!ini)
        return -1;
    int r = sh_tune_profile_parse(ini_get(ini, "solarhash", SH_TUNE_KEY_PROFILE), p);
    ini_free(ini);
    return r;
}

static int io_stop(void *ctx)
{
    (void)ctx;
    pthread_mutex_lock(&g_al);
    int stop = g_stop;
    pthread_mutex_unlock(&g_al);
    return stop;
}

/* ADR-0084: what the owner set on the Zdroj page, paid mode with a confirmed supply only */
static int io_w_max(void *ctx)
{
    char  line[24] = "";
    int   w        = SH_TUNE_LIMIT_MIN;
    FILE *f        = sh_lic_unlocked() ? fopen(SH_TUNE_SUPPLY_FILE, "re") : NULL;
    (void)ctx;
    if (f) {
        if (fgets(line, sizeof line, f))
            sh_tune_supply_line(line, &w);
        fclose(f);
    }
    return w * 10;
}

/* ADR-0100: has the owner confirmed a supply stronger than the original one */
static int io_strong(void *ctx)
{
    char  line[24] = "";
    int   strong   = 0;
    FILE *f        = fopen(SH_TUNE_SUPPLY_FILE, "re");
    (void)ctx;
    if (f) {
        if (fgets(line, sizeof line, f))
            strong = sh_tune_supply_line(line, NULL);
        fclose(f);
    }
    return strong;
}

static void io_sleep1(void *ctx)
{
    (void)ctx;
    sh_auto_sleep(1);
}

static void io_live(void *ctx, const sh_auto_live *l)
{
    (void)ctx;
    pthread_mutex_lock(&g_al);
    g_live = *l;
    pthread_mutex_unlock(&g_al);
}

/* 0.7.8 (ADR-0025): the whole search, so a restart, a stop or the night mode does not throw it
 * away; written before every step ("run": ended 0 – found like that after a restart, the step
 * was cut), at the end with ended 1; a finished search (or one that cannot go on) is removed */
static void state_save(const sh_auto *a, const char *state)
{
    char              tmp[sizeof SH_AUTO_STATE_FILE + 4];
    sh_auto_state_hdr h;

    if (a->done) {
        unlink(SH_AUTO_STATE_FILE);
        return;
    }
    sh_auto_state_hdr_fill(&h, strcmp(state, "run") != 0);
    snprintf(tmp, sizeof tmp, "%s.tmp", SH_AUTO_STATE_FILE);
    FILE *f  = fopen(tmp, "we");
    int   ok = f && fwrite(&h, sizeof h, 1, f) == 1 && fwrite(a, sizeof *a, 1, f) == 1 &&
            fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(tmp, SH_AUTO_STATE_FILE) != 0) {
        unlink(tmp);
        osif_log(OSIF_LOG_WARN, "SolarHash autotest: %s not written", SH_AUTO_STATE_FILE);
    }
}

/* 0 a kept search of this firmware in *a, *ended as written */
static int state_load(sh_auto *a, int *ended)
{
    sh_auto_state_hdr h;
    FILE             *f = fopen(SH_AUTO_STATE_FILE, "re");
    if (!f)
        return -1;
    int ok = fread(&h, sizeof h, 1, f) == 1 && sh_auto_state_hdr_ok(&h) &&
            fread(a, sizeof *a, 1, f) == 1;
    fclose(f);
    if (!ok) {
        osif_log(OSIF_LOG_OP, "SolarHash autotest: kept search of another version – a new one");
        return -1;
    }
    *ended = h.ended;
    return 0;
}

static void io_save(void *ctx, const sh_auto *a, const char *state, int eta_s)
{
    static char buf[65536]; /* 0.7.6: per chip numbers in every point */
    char        tmp[sizeof SH_AUTO_FILE + 4], when[24] = "";
    time_t      now = time(NULL);
    struct tm   tm;

    (void)ctx;
    if (localtime_r(&now, &tm) && tm.tm_year + 1900 >= 2024)
        strftime(when, sizeof when, "%d.%m. %H:%M", &tm);
    if (sh_auto_json(a, state, when, eta_s, buf, sizeof buf) != 0)
        return;
    snprintf(tmp, sizeof tmp, "%s.tmp", SH_AUTO_FILE);
    FILE *f  = fopen(tmp, "we");
    int   ok = f && fputs(buf, f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(tmp, SH_AUTO_FILE) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash autotest: %s not written", SH_AUTO_FILE);
    state_save(a, state);
}

static void io_log(void *ctx, int warn, const char *text)
{
    (void)ctx;
    osif_log(warn ? OSIF_LOG_WARN : OSIF_LOG_OP, "%s", text);
}

static const sh_auto_io g_io = {
    .tune    = io_tune,
    .fan     = io_fan,
    .sample  = io_sample,
    .stamp   = io_stamp,
    .profile = io_profile,
    .stop    = io_stop,
    .w_max   = io_w_max,
    .strong  = io_strong,
    .sleep1  = io_sleep1,
    .live    = io_live,
    .save    = io_save,
    .log     = io_log,
};

/* ---- the job thread --------------------------------------------------------- */
static void *job_thread(void *arg)
{
    static sh_auto a; /* one job thread at a time */

    (void)arg;
    pthread_mutex_lock(&g_al);
    int job = g_job, mhz = g_use_mhz, mv = g_use_mv, fan = g_use_fan, fresh = g_new;
    pthread_mutex_unlock(&g_al);
    int why;
    if (job == JOB_CHIP) {
        sh_ct_run(&g_io, !fresh, mhz); /* ADR-0051 */
        why = 0;
    } else if (job == JOB_TEST) {
        /* 0.7.8: a kept search goes on; a new one keeps a power limit lowered by the adapter */
        int how = SH_RUN_NEW, ended = 1;
        memset(&a, 0, sizeof a);
        int kept = state_load(&a, &ended) == 0;
        /* ADR-0084: another limit since then – its points are not comparable, a new search */
        if (kept && !fresh && !sh_auto_cap_lowered(&a) && a.cap_x10 != sh_auto_w_max(&g_io)) {
            osif_log(OSIF_LOG_OP, "SolarHash autotest: the limit is %d W now, a new search",
                    sh_auto_w_max(&g_io) / 10);
            fresh = 1;
        }
        if (kept)
            how = !fresh && sh_auto_resume(&a, !ended) == 0 ? SH_RUN_RESUME : SH_RUN_NEW_CAP;
        if (!ended && how == SH_RUN_RESUME)
            osif_log(OSIF_LOG_OP,
                    "SolarHash autotest: the last search was cut (restart or power) "
                    "at %d MHz / %d mV, foreseen %d.%d W",
                    a.mhz, a.mv, sh_auto_est_x10(&a) / 10, sh_auto_est_x10(&a) % 10);
        why = sh_auto_run_test(&g_io, &a, how);
    } else {
        why = sh_auto_run_use(&g_io, mhz, mv, fan);
    }
    pthread_mutex_lock(&g_al);
    g_last_job = job == JOB_CHIP ? JOB_IDLE : job; /* its end is in SH_CT_FILE */
    g_last_why = why;
    g_job      = JOB_IDLE;
    pthread_mutex_unlock(&g_al);
    return NULL;
}

static int spawn(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, job_thread, NULL) != 0) {
        pthread_mutex_lock(&g_al);
        g_job = JOB_IDLE;
        pthread_mutex_unlock(&g_al);
        return -1;
    }
    pthread_detach(t);
    return 0;
}

/* ADR-0051: a chip tuning cut by a restart or a power cut goes on (it waits for the mining) */
void sh_ct_core_start(void)
{
    if (!sh_ct_pending() || !sh_lic_unlocked()) /* 0.8.33: a paid job waits for the paid mode */
        return;
    pthread_mutex_lock(&g_al);
    int idle = g_job == JOB_IDLE;
    if (idle) {
        g_job  = JOB_CHIP;
        g_stop = 0;
        g_new  = 0;
    }
    pthread_mutex_unlock(&g_al);
    if (idle)
        spawn();
}

static mc_set_result start_job(int job, int fresh, int mhz, int mv, int fan, const mc_api_stats *s,
        char *msg, size_t cap)
{
    /* ADR-0053: chip tuning goes on whatever runs, in any mode */
    if (!s || (job != JOB_CHIP && s->workmode != 2) || !s->telem.in_work) {
        snprintf(msg, cap,
                job == JOB_CHIP ? "sh-tune: only while mining"
                                : "sh-tune: only while mining in High (work mode 2)");
        return MC_SET_ERR_ARG;
    }
    pthread_mutex_lock(&g_al);
    if (g_job != JOB_IDLE) {
        pthread_mutex_unlock(&g_al);
        snprintf(msg, cap, "sh-tune: autotest or Boost change already running");
        return MC_SET_ERR_ARG;
    }
    g_job     = job;
    g_stop    = 0;
    g_use_mhz = mhz;
    g_use_mv  = mv;
    g_use_fan = fan;
    g_new     = fresh;
    memset(&g_live, 0, sizeof g_live);
    g_live.job   = job == JOB_TEST ? 1 : 2;
    g_live.kind  = job == JOB_TEST ? SH_STEP_FILL : -1;
    g_live.eta_s = job == JOB_TEST ? 7200 : 0;
    g_last_job   = JOB_IDLE;
    pthread_mutex_unlock(&g_al);
    if (spawn() != 0) {
        snprintf(msg, cap, "sh-tune: cannot start");
        return MC_SET_ERR_HW;
    }
    if (job == JOB_CHIP)
        snprintf(msg, cap, "chip tuning started");
    else if (job == JOB_TEST)
        snprintf(msg, cap, "autotest started");
    else
        snprintf(msg, cap, "Boost %d MHz / %d mV / fan %d: applying", mhz, mv, fan);
    return MC_SET_OK;
}

/* 0.8.11: delete a setting from the results (pt-drop-..); not while a job runs and not while
 * a search can still go on (it would write its points back) */
static mc_set_result drop_point(const sh_tune_req *r, char *msg, size_t cap)
{
    static char buf[65536];
    char        tmp[sizeof SH_AUTO_FILE + 4];
    pthread_mutex_lock(&g_al);
    int busy = g_job != JOB_IDLE;
    pthread_mutex_unlock(&g_al);
    if (busy || access(SH_AUTO_STATE_FILE, F_OK) == 0) {
        snprintf(msg, cap, "sh-tune: the search is %s – finish or start it from scratch first",
                busy ? "running" : "not finished");
        return MC_SET_ERR_ARG;
    }
    FILE  *f = fopen(SH_AUTO_FILE, "re");
    size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
    if (f)
        fclose(f);
    buf[n]  = '\0';
    int got = n && n < sizeof buf - 1 ? sh_auto_json_drop(buf, r->a, r->b, r->c) : -1;
    if (got < 0) {
        snprintf(msg, cap, "sh-tune: no Boost results to delete from");
        return MC_SET_ERR_ARG;
    }
    if (got == 0) {
        snprintf(msg, cap, "sh-tune: %d MHz / %d mV / fan %d is not in the results", r->a, r->b,
                r->c);
        return MC_SET_ERR_ARG;
    }
    snprintf(tmp, sizeof tmp, "%s.tmp", SH_AUTO_FILE);
    f      = fopen(tmp, "we");
    int ok = f && fputs(buf, f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(tmp, SH_AUTO_FILE) != 0) {
        unlink(tmp);
        snprintf(msg, cap, "sh-tune: the results could not be written");
        return MC_SET_ERR_HW;
    }
    osif_log(OSIF_LOG_OP,
            "SolarHash autotest: %d MHz / %d mV / fan %d deleted from the results (%d)", r->a, r->b,
            r->c, got);
    snprintf(msg, cap, "sh-tune: %d MHz / %d mV / fan %d deleted (%d)", r->a, r->b, r->c, got);
    return MC_SET_OK;
}

mc_set_result sh_auto_core(const sh_tune_req *r, const mc_api_stats *s, char *msg, size_t cap)
{
    if (r->kind == SH_TUNE_PT_DROP)
        return drop_point(r, msg, cap);
    if (r->kind == SH_TUNE_AUTO_START || r->kind == SH_TUNE_AUTO_NEW)
        return start_job(JOB_TEST, r->kind == SH_TUNE_AUTO_NEW, 0, 0, 0, s, msg, cap);
    if (r->kind == SH_TUNE_CHIP_START) /* ADR-0053: with no profile the job makes one itself */
        return start_job(JOB_CHIP, 1, r->a, 0, 0, s, msg, cap); /* r->a: ADR-0062 */
    if (r->kind == SH_TUNE_USE)
        return start_job(JOB_USE, 0, r->a, r->b, r->c, s, msg, cap);
    pthread_mutex_lock(&g_al);
    int running = g_job != JOB_IDLE;
    if (running)
        g_stop = 1;
    pthread_mutex_unlock(&g_al);
    snprintf(msg, cap, running ? "autotest stopping" : "no autotest running");
    return MC_SET_OK;
}

/* 0.8.32 (ADR-0054): is this point in the results of the Boost search? */
int sh_auto_core_has_point(int mhz, int mv, int fan)
{
    static char buf[65536]; /* the API thread only */
    FILE       *f = fopen(SH_AUTO_FILE, "re");
    size_t      n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
    if (f)
        fclose(f);
    buf[n] = '\0';
    return n && n < sizeof buf - 1 && sh_auto_json_drop(buf, mhz, mv, fan) > 0;
}

/* 0.7.1: a manual sh-tune write while a job runs. "off", "boost-on" and "boost-off" are the
 * user taking over: the job ends and the command goes on to mm_miner. Other settings would
 * silently falsify the measurement: refused. */
mc_set_result sh_auto_core_manual(const sh_tune_req *r, char *msg, size_t cap)
{
    mc_set_result res = MC_SET_OK;

    pthread_mutex_lock(&g_al);
    if (g_job != JOB_IDLE) {
        if (r->kind == SH_TUNE_OFF || r->kind == SH_TUNE_BOOST_ON || r->kind == SH_TUNE_BOOST_OFF) {
            g_stop = 1;
        } else if (r->kind != SH_TUNE_PING) {
            snprintf(msg, cap,
                    g_job == JOB_CHIP
                            ? "sh-tune: chip tuning running – stop it first (autotest-stop)"
                            : "sh-tune: Boost test running – stop it first (autotest-stop)");
            res = MC_SET_ERR_ARG;
        }
    }
    pthread_mutex_unlock(&g_al);
    return res;
}

int sh_auto_core_busy(void)
{
    pthread_mutex_lock(&g_al);
    int busy = g_job == JOB_IDLE ? 0 : g_job == JOB_CHIP ? 2 : 1;
    pthread_mutex_unlock(&g_al);
    return busy;
}

/* for the sh-tune read:
 *   " AUTO[run <steps>] ETA[<s>] PH[fill|measure|final] AT[<MHz> <mV> <fan>]
 *     STEP[<next mV> <s>] WIN[<s>]"   test running (0.7.2; 0.8.5 without RAIL)
 *   " AUTO[use] PH[cool|ramp|warm|check] ETA[<s>] AT[..] STEP[..] WIN[..] [TRY[<MHz>]]"
 *                                        0.7.10: Použít, its phase and time left; TRY when
 *                                        a lower frequency than the point is tried
 *   " AUTO[idle]"
 *   " LAST[test|use:<why>]"              how the last job ended (test "ok" = Boost found,
 *                                        "none" = finished without one)
 * STEP is the countdown to the next 26 mV rail step ("0 0" none waiting), WIN the seconds left
 * in the window of the step (settling included). */
void sh_auto_core_state(char *buf, size_t cap)
{
    pthread_mutex_lock(&g_al);
    int          job = g_job, last = g_last_job, why = g_last_why;
    sh_auto_live l = g_live;
    pthread_mutex_unlock(&g_al);
    if (job == JOB_CHIP)
        snprintf(buf, cap, " AUTO[chip]"); /* the rest is in SH_CT_FILE */
    else if (job == JOB_TEST)
        /* 0.8.5: no RAIL either (the page reads the rail in estats PS[5]) */
        snprintf(buf, cap, " AUTO[run %d] ETA[%d] PH[%s] AT[%d %d %d] STEP[%d %d] WIN[%d]", l.tried,
                l.eta_s, sh_auto_kind_text(l.kind), l.mhz, l.mv, l.fan, l.step_to, l.step_s,
                l.win_s);
    else if (job == JOB_USE) {
        /* 0.7.10 (ADR-0027): phase and time left for the page; no RAIL (the 127 B of the reply) */
        int n = snprintf(buf, cap, " AUTO[use] PH[%s] ETA[%d] AT[%d %d %d] STEP[%d %d] WIN[%d]",
                sh_auto_use_ph_text(l.ph), l.eta_s, l.mhz, l.mv, l.fan, l.step_to, l.step_s,
                l.win_s);
        if (l.try_mhz && n > 0 && (size_t)n < cap)
            snprintf(buf + n, cap - (size_t)n, " TRY[%d]", l.try_mhz);
    } else if (last != JOB_IDLE)
        snprintf(buf, cap, " AUTO[idle] LAST[%s:%s]", last == JOB_TEST ? "test" : "use",
                sh_auto_why_code(why));
    else
        snprintf(buf, cap, " AUTO[idle]");
}
