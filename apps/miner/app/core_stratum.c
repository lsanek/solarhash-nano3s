// SPDX-License-Identifier: MIT
/*
 * Copyright (c) 2026, Canaan Creative Co., Ltd.
 *
 * For the licensing terms, see the LICENSE file (MIT License).
 *
 * NO WARRANTY. The Software is provided "AS IS", without warranty of any kind, express or
 * implied, including but not limited to the warranties of merchantability, fitness for a
 * particular purpose and non-infringement. In no event shall the authors or copyright
 * holders be liable for any claim, damages or other liability arising from, out of or in
 * connection with the Software or the use or other dealings in the Software.
 */

#include "core_internal.h"
#include "fault_report.h"
#include "work.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SHA256_BLOCK_BYTES 64
#define NONCE2_SIZE_MIN    3   /* minimum extranonce2 size, bytes */
#define POOL_TRACE_MAX     512 /* longest pool line traced in full, bytes */

typedef struct {
    mc_pipeline *pipe;
    const char  *user;
    uint64_t     start_ms; /* connect time, ms */
    int          got_job;  /* a job of the session reached the ASICs */
    /* SolarHash (ADR-0068): a session of the split beside the main one */
    int  worker; /* 1 it is, then: */
    int  pool;
    int  pending_clean;
    char prevhash[sizeof((job_tmpl *)0)->prevhash];
    char diff[32];
} core_session_ctx;

static uint32_t g_version_mask;   /* of the main session */
static uint32_t g_ping_win[3];    /* last three submit round trips, ms */
static int      g_netfail_index;  /* current pair index into g_netfail_time */
static char     g_diff[32] = "1"; /* pool difficulty, text */
static int      g_pending_clean;  /* a clean_jobs notify is pending */
static char     g_sess_prevhash[sizeof((job_tmpl *)0)->prevhash]; /* session's last prevhash, hex */
static _Atomic uint64_t g_job_at_ms;                              /* last job arrival time, ms */
_Thread_local int       g_trace_quiet; /* pool_trace() ignores this thread's lines */

/* ---- SolarHash (ADR-0068): the work split among pools ----
 * The main session stays as Canaan wrote it, with its failover. Every other pool with a percent has
 * a session of its own thread. A job of a pool that is not on the chips just now waits in g_sp and
 * core_split_tick() puts the pools on the chips in turn, every time as a new template (its own
 * sequence number and extranonce2 range, so no work is done twice). */
_Thread_local int      g_trace_pool = -1;
struct core_split_pool g_sp[POOL_VALID_NUM];
int                    g_split_live;
uint32_t               g_block_hits;
static int             g_split_cur = -1;           /* whose job the chips have */
static _Atomic int     g_main_idx  = -1;           /* the pool of the main session */
static _Atomic int     g_sp_state[POOL_VALID_NUM]; /* core_split_state() */
static _Atomic int     g_sp_busy[POOL_VALID_NUM];  /* its thread connects or is connected */
#define SPLIT_N2_WIDE   (1u << 16)                 /* extranonce2 values of one slice */
#define SPLIT_N2_NARROW (1u << 12)                 /* the same with 3 bytes of it */
#define SPLIT_ASIC_DIFF 128.0                      /* never easier than this for all */
#define SPLIT_RETRY_MIN 5000u                      /* wait before a new session, ms */
#define SPLIT_RETRY_MAX 60000u
#define SPLIT_TAKE_MAX  15000 /* the main session waits for the pool's own thread, ms */

static int core_pool_active(void)
{
    pthread_mutex_lock(&g_pools_lock);
    int pa = g_pool_active;
    pthread_mutex_unlock(&g_pools_lock);
    return pa;
}

static void diff_suffix(double v, char *out, size_t cap)
{
    static const char *sfx[] = { "", "K", "M", "G", "T", "P", "E" }; /* SI suffixes */
    uint64_t           val   = v > 0 ? (uint64_t)(v + 0.5) : 0;
    int                i     = 0;
    double             d     = (double)val;
    while (d >= 1000.0 && i < 6) {
        d /= 1000.0;
        i++;
    }
    if (i == 0)
        snprintf(out, cap, "%u", (unsigned)d);
    else
        snprintf(out, cap, "%.3g%s", d, sfx[i]);
}

void pool_trace(int tx, const char *line)
{
    if (g_trace_quiet)
        return;
    size_t n = strlen(line);
    if (tx && strstr(line, "\"method\":\"mining.authorize\""))
        osif_log(OSIF_LOG_DBG, "pool >> mining.authorize");
    else if (n <= POOL_TRACE_MAX)
        osif_log(OSIF_LOG_DBG, "pool %s %s", tx ? ">>" : "<<", line);
    else
        osif_log(OSIF_LOG_DBG, "pool %s %.*s...(%zu bytes)", tx ? ">>" : "<<", POOL_TRACE_MAX, line,
                n);

    int pj = g_trace_pool >= 0 ? g_trace_pool : core_pool_active();
    if (pj >= 0 && pj < POOL_VALID_NUM) {
        pthread_mutex_lock(&g_stats_lock);
        if (tx) {
            g_pool_st[pj].txcnt++;
            g_pool_st[pj].txbytes += (uint32_t)n + 1;
        } else {
            g_pool_st[pj].rxcnt++;
            g_pool_st[pj].rxbytes += (uint32_t)n;
        }
        pthread_mutex_unlock(&g_stats_lock);
    }

    if (!tx)
        return;
    const char *m = strstr(line, "\"method\":\"");
    if (!m)
        return;
    m += 10;
    const char *e = strchr(m, '"');
    if (!e || e - m > 40 || !strncmp(m, "mining.submit", 13))
        return;
    osif_log(OSIF_LOG_DBG, "Send %.*s for stratum pool %d", (int)(e - m), m, pj);
}

/* the weights now; 1 when two or more pools have a percent */
static int split_weights(int *w)
{
    int on = 0;
    pthread_mutex_lock(&g_pools_lock);
    for (int i = 0; i < POOL_VALID_NUM; i++) {
        w[i] = sh_split_pct && i < g_pool_pub_n && g_pool_enabled[i] ?
                sh_split_pct(g_pool_pub[i].url, g_pool_pub[i].user) :
                0;
        on += w[i] > 0;
    }
    pthread_mutex_unlock(&g_pools_lock);
    return on > 1;
}

stratum_transport *core_pool_transport(int pool)
{
    if (!g_split_live || pool < 0 || pool >= POOL_VALID_NUM)
        return g_stratum.t;
    return g_sp[pool].t ? g_sp[pool].t : pool == core_pool_active() ? g_stratum.t : NULL;
}

const char *core_pool_user(int pool)
{
    return pool >= 0 && pool < POOL_VALID_NUM && g_sp[pool].t ? g_sp[pool].user : g_user;
}

int core_job_dead(const job_tmpl *t)
{
    return t->seq <= g_dead_seq ||
            (t->pool >= 0 && t->pool < POOL_VALID_NUM && t->seq <= g_sp[t->pool].dead_seq);
}

/* the target the chips get while more pools share them: the easiest one of them for all, so that a
 * nonce found for the pool before is not lost when the pools change */
static void split_asic_diff(job_tmpl *t)
{
    double own = atof(t->diff), low = own;
    for (int i = 0; i < POOL_VALID_NUM; i++) {
        double d = g_sp[i].have_job ? atof(g_sp[i].job.diff) : own;
        if (d > 0 && d < low)
            low = d;
    }
    if (low < SPLIT_ASIC_DIFF)
        low = own < SPLIT_ASIC_DIFF ? own : SPLIT_ASIC_DIFF;
    snprintf(t->asic_diff, sizeof t->asic_diff, "%.8g", low);
}

/* the newest job of the pool goes to the chips as a new template (g_stratum.lock held) */
static void split_issue(int pool)
{
    struct core_split_pool *p = &g_sp[pool];
    uint32_t seq = g_job_seq + 1, step = p->job.xnonce2_size <= 3 ? SPLIT_N2_NARROW : SPLIT_N2_WIDE;
    if (seq == 0)
        seq++;
    g_job_seq      = seq;
    p->job.seq     = seq;
    p->job.n2_base = p->slice++ * step;
    if (p->job.xnonce2_size <= 3)
        p->job.n2_base &= 0xffffffu;
    p->issued = 1;
    split_asic_diff(&p->job);
    g_ring[seq % JOB_RING] = p->job;
    g_stratum.have_job     = 1;
    g_split_cur            = pool;
    send_asic_template(&p->job);
}

/* every second and when a job comes or a session ends: whose turn it is (g_stratum.lock held) */
void core_split_tick(void)
{
    int w[POOL_VALID_NUM], any = 0, on = split_weights(w), main_idx = core_pool_active();
    if (!on && !g_split_live)
        return;
    if (on)
        g_split_live = 1;
    for (int i = 0; i < POOL_VALID_NUM; i++) {
        if (g_sp[i].t && (!on || !w[i])) /* no percent any more: its thread ends the session */
            stratum_tcp_shutdown(g_sp[i].t);
        if (!g_sp[i].have_job || !on || !core_pool_transport(i))
            w[i] = 0;
        any += w[i] > 0;
    }
    /* none of them can: the main session's pool alone (a backup, or the split was switched off) */
    if (!any && main_idx >= 0 && main_idx < POOL_VALID_NUM && g_sp[main_idx].have_job)
        w[main_idx] = 100;
    int next = sh_split_step ? sh_split_step(w, POOL_VALID_NUM, g_split_cur, now_ms()) : main_idx;
    if (next < 0 || next >= POOL_VALID_NUM || !w[next]) {
        if (g_split_cur >= 0 && !g_sp[g_split_cur].have_job)
            g_stratum.have_job = 0;
        return;
    }
    if (next != g_split_cur || !g_sp[next].issued)
        split_issue(next);
    if (!on) { /* off again: from the next job on everything as Canaan does it */
        int left = 0;
        for (int i = 0; i < POOL_VALID_NUM; i++)
            left += g_sp[i].t != NULL;
        g_split_live = left > 0;
    }
}

int core_split_mining(int pool)
{
    return pool >= 0 && pool < POOL_VALID_NUM && atomic_load(&g_sp_state[pool]) == 1;
}

int core_split_state(int pool, uint32_t *ping_ms)
{
    if (pool < 0 || pool >= POOL_VALID_NUM)
        return 0;
    int main_one = pool == core_pool_active();
    pthread_mutex_lock(&g_stats_lock);
    if (ping_ms)
        *ping_ms = main_one ? g_ping.ms : g_sp[pool].ping.ms;
    pthread_mutex_unlock(&g_stats_lock);
    return main_one ? 1 : atomic_load(&g_sp_state[pool]);
}

/* the end of a session: its jobs are void, the others go on */
static void split_drop(int pool)
{
    if (pool < 0 || pool >= POOL_VALID_NUM)
        return;
    g_sp[pool].have_job = 0;
    if (g_split_live) {
        g_sp[pool].dead_seq = g_job_seq;
        core_split_tick();
    }
}

static void session_drop(void)
{
    int idx = core_pool_active();
    pthread_mutex_lock(&g_stratum.lock);
    g_stratum.t = NULL;
    snprintf(g_diff, sizeof g_diff, "1");
    if (!g_split_live) {
        g_stratum.have_job = 0;
        g_dead_seq         = g_job_seq;
    }
    split_drop(idx);
    pthread_mutex_unlock(&g_stratum.lock);
    g_pending_clean    = 0;
    g_sess_prevhash[0] = '\0';
    pthread_mutex_lock(&g_stratum.send);
    pthread_mutex_unlock(&g_stratum.send);
    pthread_mutex_lock(&g_stats_lock);
    g_ping.inflight = 0;
    pthread_mutex_unlock(&g_stats_lock);
}

uint32_t job_gap_s(void)
{
    uint64_t at = atomic_load(&g_job_at_ms);

    return at ? (uint32_t)((now_ms() - at) / 1000u) : 0u;
}

static int job_fits(const sv1_client *c, int pa)
{
    const char *cb1     = c->job.coinb1 ? c->job.coinb1 : "";
    const char *cb2     = c->job.coinb2 ? c->job.coinb2 : "";
    size_t      n2off   = (strlen(cb1) + strlen(c->xnonce1)) / 2;
    size_t      cb_len  = n2off + (size_t)c->xnonce2_size + strlen(cb2) / 2;
    size_t      cb_tail = cb_len - (n2off - n2off % SHA256_BLOCK_BYTES) + SHA256_BLOCK_BYTES;
    size_t      mk_len  = 0;

    for (size_t i = 0; i < c->job.n_merkle; i++)
        mk_len += (i ? 1 : 0) + strlen(c->job.merkle[i]);
    if (cb_tail > MC_COINBASE_MAX) {
        osif_log(OSIF_LOG_ERR,
                "Pool %d job %s not sent to the ASICs: "
                "coinbase tail %zu bytes (max %d)",
                pa, c->job.job_id, cb_tail, MC_COINBASE_MAX);
        return 0;
    }
    if (strlen(cb1) >= MC_COINB_HEX_LEN) {
        osif_log(OSIF_LOG_ERR,
                "Pool %d job %s not sent to the ASICs: "
                "coinb1 %zu hex chars (max %d)",
                pa, c->job.job_id, strlen(cb1), MC_COINB_HEX_LEN - 1);
        return 0;
    }
    if (c->job.n_merkle > MC_MERKLES_MAX || mk_len >= MC_MERKLE_HEX_LEN) {
        osif_log(OSIF_LOG_ERR,
                "Pool %d job %s not sent to the ASICs: "
                "%zu merkle branches (max %d), merkle list %zu chars (max %d)",
                pa, c->job.job_id, c->job.n_merkle, MC_MERKLES_MAX, mk_len, MC_MERKLE_HEX_LEN - 1);
        return 0;
    }
    if (c->xnonce2_size < NONCE2_SIZE_MIN) {
        osif_log(OSIF_LOG_ERR,
                "Pool %d job %s not sent to the ASICs: "
                "nonce2 size %d (min %d)",
                pa, c->job.job_id, c->xnonce2_size, NONCE2_SIZE_MIN);
        return 0;
    }
    return 1;
}

static void on_authorized(int pa)
{
    osif_log(OSIF_LOG_INFO, "logged in to pool %d, mining", pa);
}

static void session_got_job(core_session_ctx *ctx, int pa)
{
    if (ctx->got_job)
        return;
    ctx->got_job = 1;
    int was_dead = 0;
    pthread_mutex_lock(&g_stats_lock);
    if (pa >= 0 && pa < POOL_VALID_NUM) {
        was_dead           = g_pool_st[pa].dead;
        g_pool_st[pa].dead = 0;
    }
    pthread_mutex_unlock(&g_stats_lock);
    if (ctx->worker) {
        atomic_store(&g_sp_state[pa], 1);
        if (was_dead) /* the main session may choose it again */
            pool_revive(pa);
    }
}

static uint32_t ping_sample(struct core_ping *g, uint32_t *win)
{
    uint64_t rtt = now_ms() - g->sent_ms;
    uint32_t sum = 0;
    int      cnt = 0;

    win[2] = win[1];
    win[1] = win[0];
    win[0] = rtt > 60000 ? 0 : (uint32_t)rtt;
    for (int i = 0; i < 3; i++) {
        if (win[i] == 0)
            break;
        sum += win[i];
        cnt++;
    }
    if (cnt)
        g->ms = sum / (uint32_t)cnt;
    g->inflight = 0;
    return (uint32_t)(rtt / 1000u);
}

static void log_rejected(const sv1_event *ev, const submit_rec *sh, int found, const char *c_h32,
        const char *dd, const char *live_diff, int pa, const mc_tally *tally)
{
    char sub_at[24] = "?", in_flight[24] = "?";
    char c_job[16] = "?", c_age[16] = "?", c_n2[16] = "?";
    char c_nonce[16] = "?", c_roll[8] = "?";

    if (found >= 0) {
        snprintf(sub_at, sizeof sub_at, "%llu.%03llu", (unsigned long long)(sh->at_ms / 1000u),
                (unsigned long long)(sh->at_ms % 1000u));
        snprintf(in_flight, sizeof in_flight, "%llu", (unsigned long long)(now_ms() - sh->at_ms));
        snprintf(c_job, sizeof c_job, "%u", sh->seq);
        snprintf(c_age, sizeof c_age, "%u", sh->age);
        snprintf(c_n2, sizeof c_n2, "%u", sh->n2);
        snprintf(c_nonce, sizeof c_nonce, "%08x", sh->nonce);
        snprintf(c_roll, sizeof c_roll, "%u", sh->roll);
    }
    osif_log(OSIF_LOG_WARN,
            "Rejected %s Diff %s/%s ASC 0 pool %d (%s), "
            "%u accepted / %u rejected so far; code=%d id=%d job=%s "
            "age=%s sub=%s dt=%s n2=%s nonce=%s roll=%s jobdiff=%s%s",
            c_h32, dd, live_diff, pa, ev->err_msg[0] ? ev->err_msg : "no reason given",
            tally->accepted, tally->rejected, ev->err_code, ev->submit_id, c_job, c_age, sub_at,
            in_flight, c_n2, c_nonce, c_roll, found >= 0 ? sh->jdiff : "?",
            ev->submit_lost ? " untracked" : "");
}

static void on_submit_result(core_session_ctx *ctx, const sv1_event *ev, int pa)
{
    pthread_mutex_lock(&g_stratum.lock);
    mc_pipeline_on_result(ctx->pipe, ev->submit_accepted);
    mc_tally tally = ctx->pipe->tally;
    pthread_mutex_unlock(&g_stratum.lock);

    time_t     now   = time(NULL);
    int        found = -1;
    submit_rec sh    = { 0 };
    char       live_diff[32];
    snprintf(live_diff, sizeof live_diff, "%s", ctx->worker ? ctx->diff : g_diff);
    pthread_mutex_lock(&g_stats_lock);
    if (ev->submit_id) {
        for (int i = 0; i < SUBMIT_LOG; i++) {
            if (g_sub[i].id == ev->submit_id) {
                found = i;
                sh    = g_sub[i];
                break;
            }
        }
    }
    double d = atof(found >= 0 ? sh.jdiff : live_diff);
    if (d <= 0)
        d = 1;
    if (pa >= 0 && pa < POOL_VALID_NUM) {
        if (ev->submit_accepted) {
            g_pool_st[pa].acc++;
            g_pool_st[pa].dacc += d;
            g_pool_st[pa].lsdiff = d;
            g_pool_st[pa].ltime  = (uint32_t)now;
        } else {
            g_pool_st[pa].rej++;
            g_pool_st[pa].drej += d;
        }
    }
    uint32_t          lag = 0;
    struct core_ping *pg  = ctx->worker ? &g_sp[ctx->pool].ping : &g_ping;
    if (pg->inflight && pg->sent_ms)
        lag = ping_sample(pg, ctx->worker ? g_sp[ctx->pool].ping_win : g_ping_win);
    if (ev->submit_accepted)
        g_diff_acc += d;
    else
        g_diff_rej += d;
    pthread_mutex_unlock(&g_stats_lock);

    if (lag > 0)
        osif_log(OSIF_LOG_INFO, "pool %d took %u s to answer a share", pa, lag);

    char c_h32[16] = "?", dd[16] = "?";
    if (found >= 0) {
        snprintf(c_h32, sizeof c_h32, "%08x", sh.h32);
        diff_suffix(sh.sdiff, dd, sizeof dd);
    }

    if (!ev->submit_accepted)
        log_rejected(ev, &sh, found, c_h32, dd, live_diff, pa, &tally);
    else
        osif_log(OSIF_LOG_DBG,
                "Accepted %s Diff %s/%s ASC 0 pool %d%s, "
                "%u accepted / %u rejected so far",
                c_h32, dd, live_diff, pa, ev->submit_lost ? " untracked stratum share" : "",
                tally.accepted, tally.rejected);
}

static void merkle_join(const sv1_client *c, char *merkle, size_t cap)
{
    size_t m = 0;

    merkle[0] = '\0';
    for (size_t i = 0; i < c->job.n_merkle; i++) {
        int w = snprintf(merkle + m, cap - m, "%s%s", i ? "," : "", c->job.merkle[i]);
        if (w < 0 || (size_t)w >= cap - m)
            break;
        m += (size_t)w;
    }
}

/* chain: also the block of the network; the split takes it from its main pool only */
static int notify_stats(const sv1_client *c, const job_tmpl *snap, int pa, uint32_t height,
        int chain)
{
    uint32_t bver = (uint32_t)strtoul(c->job.version, NULL, 16);
    char     bhash[65];
    mc_block_hash_hex(snap->prevhash, bhash);
    double ndiff = mc_net_diff_from_nbits(snap->nbits);

    pthread_mutex_lock(&g_stats_lock);
    int new_block = chain && strcmp(g_block.hash, bhash) != 0;
    if (new_block) {
        snprintf(g_block.hash, sizeof g_block.hash, "%s", bhash);
        g_block.time = now_mono_s();
        g_block.net_blocks++;
    }
    if (chain)
        g_block.net_diff = ndiff;
    if (pa >= 0 && pa < POOL_VALID_NUM) {
        g_pool_st[pa].getworks++;
        g_pool_st[pa].bver   = bver;
        g_pool_st[pa].height = height;
        if (c->job.n_merkle < 2)
            g_pool_st[pa].bad++;
        if (c->difficulty > 0)
            g_pool_st[pa].wdiff = c->difficulty;
    }
    pthread_mutex_unlock(&g_stats_lock);
    return new_block;
}

static void on_notify(core_session_ctx *ctx, const sv1_client *c, int pa)
{
    int   *pending = ctx->worker ? &ctx->pending_clean : &g_pending_clean;
    char  *sess_ph = ctx->worker ? ctx->prevhash : g_sess_prevhash;
    char  *diff    = ctx->worker ? ctx->diff : g_diff;
    size_t phcap = sizeof g_sess_prevhash, dcap = sizeof g_diff;
    if (!job_fits(c, pa)) {
        if (c->job.clean_jobs)
            *pending = 1;
        return;
    }
    const char *ph    = c->job.prevhash ? c->job.prevhash : "";
    int         clean = c->job.clean_jobs || *pending || strcmp(ph, sess_ph) != 0;

    char merkle[MC_MERKLE_HEX_LEN];
    merkle_join(c, merkle, sizeof merkle);

    job_tmpl snap;
    pthread_mutex_lock(&g_stratum.lock);
    uint32_t seq = g_job_seq + 1;
    if (seq == 0)
        seq++;
    snprintf(snap.version, sizeof snap.version, "%s", c->job.version);
    snprintf(snap.prevhash, sizeof snap.prevhash, "%s", ph);
    snprintf(snap.nbits, sizeof snap.nbits, "%s", c->job.nbits);
    snprintf(snap.ntime, sizeof snap.ntime, "%s", c->job.ntime);
    mc_job hj = {
        .version = snap.version, .prevhash = snap.prevhash, .ntime = snap.ntime, .nbits = snap.nbits
    };
    snap.hdr_ok = mc_header_tmpl(&hj, snap.hdr) == 0;
    if (!snap.hdr_ok) {
        pthread_mutex_unlock(&g_stratum.lock);
        osif_log(OSIF_LOG_ERR,
                "job %s unverifiable (header would not "
                "build) — its nonces cannot be checked",
                c->job.job_id);
        if (clean)
            *pending = 1;
        return;
    }
    uint32_t mask  = c->version_rolling ? c->version_mask : 0;
    int      split = g_split_live && pa >= 0 && pa < POOL_VALID_NUM;
    if (!ctx->worker) {
        g_version_mask = mask;
        snprintf(g_user, sizeof g_user, "%s", ctx->user ? ctx->user : "");
    }
    if (!split) {
        g_job_seq = seq;
        if (clean)
            g_dead_seq = seq - 1;
    }
    if (c->difficulty > 0)
        snprintf(diff, dcap, "%.8g", c->difficulty);
    snap.n2_base      = 0;
    snap.asic_diff[0] = '\0';
    snap.seq          = seq;
    snap.pool         = pa;
    snap.xnonce2_size = c->xnonce2_size;
    snprintf(snap.xnonce1, sizeof snap.xnonce1, "%s", c->xnonce1);
    snprintf(snap.job_id, sizeof snap.job_id, "%s", c->job.job_id);
    snprintf(snap.diff, sizeof snap.diff, "%s", diff);
    snprintf(snap.mask, sizeof snap.mask, "%08x", mask);
    snprintf(snap.coinb1, sizeof snap.coinb1, "%s", c->job.coinb1 ? c->job.coinb1 : "");
    snprintf(snap.coinb2, sizeof snap.coinb2, "%s", c->job.coinb2 ? c->job.coinb2 : "");
    snprintf(snap.merkle, sizeof snap.merkle, "%s", merkle);
    if (pa >= 0 && pa < POOL_VALID_NUM) { /* SolarHash: the newest job of every pool */
        struct core_split_pool *sp = &g_sp[pa];
        sp->job                    = snap;
        sp->have_job               = 1;
        sp->issued                 = !split;
        sp->slice                  = !split;
        if (split && clean)
            sp->dead_seq = g_job_seq;
    }
    if (split) {
        if (g_split_cur == pa)
            split_issue(pa);
        else
            core_split_tick();
        seq = g_job_seq;
    } else {
        g_ring[seq % JOB_RING] = snap;
        g_stratum.have_job     = 1;
        g_split_cur            = pa;
        send_asic_template(&snap);
    }
    pthread_mutex_unlock(&g_stratum.lock);
    *pending = 0;
    snprintf(sess_ph, phcap, "%s", ph);
    atomic_store(&g_job_at_ms, now_ms());
    session_got_job(ctx, pa);

    osif_log(OSIF_LOG_DBG,
            "Pool %d notify job %s seq=%u diff %s "
            "prevhash %.16s ntime %s nbits %s merkles %u clean=%d",
            pa, snap.job_id, seq, diff, snap.prevhash, snap.ntime, snap.nbits,
            (unsigned)c->job.n_merkle, clean);

    uint32_t height = mc_coinbase_height(c->job.coinb1);
    if (height)
        height--;
    if (clean) {
        pthread_mutex_lock(&g_stats_lock);
        g_local_work++;
        pthread_mutex_unlock(&g_stats_lock);
    }
    if (notify_stats(c, &snap, pa, height, !ctx->worker))
        osif_log(OSIF_LOG_INFO, "pool %d: new block, height %u", pa, height);
}

static void on_submit_untracked(const sv1_client *c, const sv1_event *ev)
{
    static fault_report_t untracked_fault; /* untracked stratum result report state */

    uint32_t bucket = c->untracked ? 32u - (uint32_t)__builtin_clz(c->untracked) : 0u;

    if (fault_report_step(&untracked_fault, bucket) != FAULT_REPORT_NONE)
        osif_log(OSIF_LOG_DBG,
                "untracked stratum result id=%d (not a share; "
                "%u untracked, %u stale, %u submits in flight)",
                ev->submit_id, c->untracked, sv1_stale_shares(), sv1_inflight_count());
}

/* the pool gets a session of its own */
static int split_wants(int pool)
{
    int w[POOL_VALID_NUM];
    return split_weights(w) && w[pool] > 0 && atomic_load(&g_main_idx) >= 0 &&
            atomic_load(&g_main_idx) != pool;
}

static int on_sv1_event(void *ctx_, sv1_client *c, const sv1_event *ev)
{
    core_session_ctx *ctx = ctx_;
    int               pa  = ctx->worker ? ctx->pool : core_pool_active();
    if (!ctx->worker)
        atomic_store(&g_main_beat_ms, now_ms());
    switch (ev->type) {
    case SV1_EV_CONFIGURED:
        osif_log(OSIF_LOG_INFO, "pool %d version-rolling %s (mask %08x)", pa,
                c->version_rolling ? "granted" : "NOT granted, mining continues without it",
                c->version_rolling ? c->version_mask : 0u);
        break;
    case SV1_EV_SUBSCRIBED:
        osif_log(OSIF_LOG_DBG,
                "Pool %d subscribed with extranonce1 "
                "%s extran2size %d",
                pa, c->xnonce1, c->xnonce2_size);
        break;
    case SV1_EV_AUTHORIZED:
        on_authorized(pa);
        break;
    case SV1_EV_PING:
        osif_log(OSIF_LOG_DBG, "Pool %d ping", pa);
        break;
    case SV1_EV_GET_VERSION:
        osif_log(OSIF_LOG_DBG, "Pool %d asked our version", pa);
        break;
    case SV1_EV_SET_VERSION_MASK:
        osif_log(OSIF_LOG_INFO,
                "pool %d changed the version-rolling mask to %08x "
                "(rolling %s)",
                pa, c->version_mask, c->version_rolling ? "on" : "off");
        break;
    case SV1_EV_SHOW_MESSAGE:
        osif_log(OSIF_LOG_INFO, "message from pool %d: %s", pa, ev->err_msg);
        break;
    case SV1_EV_RECONNECT:
        osif_log(OSIF_LOG_WARN,
                "pool %d asked us to reconnect elsewhere; "
                "ignored, staying on the configured pool",
                pa);
        break;
    case SV1_EV_ERROR:
        osif_log(OSIF_LOG_WARN,
                "pool %d sent a message that could not be "
                "understood; ignored (state %d)",
                pa, c->state);
        break;
    case SV1_EV_SET_DIFFICULTY:
        osif_log(OSIF_LOG_DBG,
                "pool %d difficulty changed to %.8g "
                "from the next job (now %s)",
                pa, c->diff_after > 0 ? c->diff_after : c->next_diff,
                ctx->worker ? ctx->diff : g_diff);
        break;
    case SV1_EV_SET_EXTRANONCE:
        osif_log(OSIF_LOG_DBG,
                "Pool %d confirmed "
                "mining.extranonce.subscribe with extranonce1 %s extran2size %d",
                pa, c->xnonce1, c->xnonce2_size);
        break;
    case SV1_EV_SUBMIT_RESULT:
        on_submit_result(ctx, ev, pa);
        break;
    case SV1_EV_NOTIFY:
        on_notify(ctx, c, pa);
        break;
    case SV1_EV_SUBMIT_UNTRACKED:
        on_submit_untracked(c, ev);
        break;
    default:
        break;
    }
    if (ctx->worker && !split_wants(ctx->pool))
        return 1; /* the main session takes this pool, or it has no percent any more */
    if (!ctx->got_job && c->state >= SV1_AUTHORIZED &&
            now_ms() - ctx->start_ms >= STRATUM_RECV_TIMEOUT_S * 1000u) {
        osif_log(OSIF_LOG_WARN,
                "pool %d sent no usable job in %d s; "
                "trying the next pool",
                pa, STRATUM_RECV_TIMEOUT_S);
        return 1;
    }
    return 0;
}

static void pool_note_session_end(pool_set *ps, int idx, int established, int user_drop)
{
    if (user_drop)
        return;
    if (!established)
        pool_mark_dead(ps, idx);
    pthread_mutex_lock(&g_stats_lock);
    if (idx < POOL_VALID_NUM) {
        if (!established)
            g_pool_st[idx].dead = 1;
        else
            g_pool_st[idx].getfail++;
    }
    pthread_mutex_unlock(&g_stats_lock);
}

static int pool_pick(pool_set *ps, const int *prio)
{
    int best = -1;
    for (int i = 0; i < ps->count; i++)
        if (ps->pools[i].enabled && ps->pools[i].alive && (best < 0 || prio[i] < prio[best]))
            best = i;
    ps->active = best;
    return best;
}

/* the main session goes to this pool: its own thread lets it go first */
static void split_take(int idx)
{
    int shut = 0;
    atomic_store(&g_main_idx, idx); /* first this, then g_sp_busy: split_once() the other way */
    if (idx >= POOL_VALID_NUM)
        return;
    for (int i = 0; i < SPLIT_TAKE_MAX / 100 && atomic_load(&g_sp_busy[idx]); i++) {
        pthread_mutex_lock(&g_stratum.lock);
        if (g_sp[idx].t && !shut) {
            stratum_tcp_shutdown(g_sp[idx].t);
            shut = 1;
        }
        pthread_mutex_unlock(&g_stratum.lock);
        atomic_store(&g_main_beat_ms, now_ms());
        osif_sleep_ms(100);
    }
}

/* one session of a pool of the split; 1 it delivered a job */
static int split_session(int pool)
{
    static const char *const why[] = { "connect", "name resolution", "connect timed out" };
    struct core_pool_pub     pub;
    char                     host[POOL_URL_MAX];
    int                      port = 0;

    pthread_mutex_lock(&g_pools_lock);
    pub = g_pool_pub[pool];
    pthread_mutex_unlock(&g_pools_lock);
    char *h     = strchr(pub.url, '#');
    int   xnsub = h && !strcmp(h, "#xnsub");
    if (h)
        *h = '\0';
    int v2 = core_pool_v2_open(pub.url, pub.user, host, sizeof host, &port);
    if (v2 < 0 || (!v2 && stratum_parse_url(pub.url, host, sizeof host, &port) != 0))
        return 0; /* V2 said why; for an invalid URL the main session says so */
    stratum_transport t;
    int               rc = stratum_tcp_connect(&t, host, port);
    if (rc != STRATUM_CONNECT_OK) {
        core_pool_v2_close(v2);
        osif_log(OSIF_LOG_WARN, "split: pool %d (%s:%d) does not answer: %s", pool, host, port,
                why[rc == STRATUM_CONNECT_RESOLVE             ? 1 :
                                rc == STRATUM_CONNECT_TIMEOUT ? 2 :
                                                                0]);
        return 0;
    }
    sv1_client sv1;
    sv1_init(&sv1);
    sv1.extranonce_subscribe = xnsub;
    core_session_ctx ctx     = {
            .pipe = g_stratum.pipe, .user = pub.user, .start_ms = now_ms(), .worker = 1, .pool = pool
    };
    snprintf(ctx.diff, sizeof ctx.diff, "1");
    pthread_mutex_lock(&g_stratum.lock);
    int go = split_wants(pool);
    if (go) {
        g_split_live = 1;
        snprintf(g_sp[pool].user, sizeof g_sp[pool].user, "%s", pub.user);
        g_sp[pool].t = &t;
    }
    pthread_mutex_unlock(&g_stratum.lock);
    if (!go) {
        sv1_free(&sv1);
        stratum_tcp_close(&t);
        core_pool_v2_close(v2);
        return 0;
    }
    osif_log(OSIF_LOG_INFO, "split: connected to pool %d (%s:%d)", pool, host, port);
    g_trace_pool = pool;
    int end      = stratum_run(&sv1, &t, pub.user, pub.pass, POOL_USER_AGENT, on_sv1_event, &ctx);
    g_trace_pool = -1;
    atomic_store(&g_sp_state[pool], 2);

    double dstale = 0;
    pthread_mutex_lock(&g_stratum.lock);
    g_sp[pool].t = NULL;
    split_drop(pool);
    uint32_t cleared = sv1_clear_inflight_pool(&g_stratum.pipe->sv1, &dstale, pool);
    pthread_mutex_unlock(&g_stratum.lock);
    pthread_mutex_lock(&g_stratum.send); /* a submit under way ends first */
    pthread_mutex_unlock(&g_stratum.send);
    pthread_mutex_lock(&g_stats_lock);
    g_sp[pool].ping.inflight = 0;
    g_pool_st[pool].stale += cleared;
    g_pool_st[pool].dstale += dstale;
    pthread_mutex_unlock(&g_stats_lock);
    sv1_free(&sv1);
    stratum_tcp_close(&t);
    core_pool_v2_close(v2);
    osif_log(OSIF_LOG_WARN, "split: the session with pool %d ended: %s", pool,
            stratum_end_str(end));
    return ctx.got_job;
}

/* the probe of a pool that died (pool_probe_tick); 0: its own thread has it or will */
int core_pool_claim(int pool)
{
    int none = 0;
    return !split_wants(pool) && atomic_compare_exchange_strong(&g_sp_busy[pool], &none, 1);
}

void core_pool_release(int pool)
{
    atomic_store(&g_sp_busy[pool], 0);
}

/* g_sp_busy from before the connect until after the close: never two connections to a pool */
static int split_once(int pool)
{
    for (int none = 0; !atomic_compare_exchange_strong(&g_sp_busy[pool], &none, 1); none = 0)
        osif_sleep_ms(100); /* a probe under way ends first */
    int got = split_wants(pool) ? split_session(pool) : 0;
    core_pool_release(pool);
    return got;
}

static void *split_thread(void *arg)
{
    int      pool = (int)(intptr_t)arg;
    uint32_t wait = SPLIT_RETRY_MIN;
    for (;;) {
        if (!split_wants(pool)) {
            /* the split is off: the main session goes back to its first pool, if this was it */
            if (atomic_exchange(&g_sp_state[pool], 0))
                pool_kick_if_outranked();
            wait = SPLIT_RETRY_MIN;
            osif_sleep_ms(500);
            continue;
        }
        atomic_store(&g_sp_state[pool], 2);
        int got = split_once(pool);
        if (!split_wants(pool))
            continue;
        pthread_mutex_lock(&g_stats_lock);
        if (got)
            g_pool_st[pool].getfail++;
        else
            g_pool_st[pool].dead = 1;
        pthread_mutex_unlock(&g_stats_lock);
        wait = got ? SPLIT_RETRY_MIN : wait * 2 > SPLIT_RETRY_MAX ? SPLIT_RETRY_MAX : wait * 2;
        for (uint32_t w = 0; w < wait && split_wants(pool); w += 500)
            osif_sleep_ms(500);
    }
    return NULL;
}

void core_split_start(void)
{
    if (!sh_split_pct || !sh_split_step)
        return;
    for (int i = 0; i < POOL_VALID_NUM; i++) {
        pthread_t th;
        if (pthread_create(&th, NULL, split_thread, (void *)(intptr_t)i) == 0)
            pthread_detach(th);
        else
            osif_log(OSIF_LOG_ERR, "split: no thread for pool %d", i);
    }
}

void pool_session_once(pool_set *ps, mc_pipeline *pipe)
{
    atomic_store(&g_main_beat_ms, now_ms());
    int prio[POOL_VALID_NUM];
    sync_pool_policy(ps, prio);

    int idx = pool_pick(ps, prio);
    if (idx < 0) {
        for (int i = 0; i < ps->count; i++)
            pool_mark_alive(ps, i);
        osif_sleep_ms((uint32_t)pool_backoff_next(ps));
        return;
    }
    const pool_t *p = &ps->pools[idx];
    split_take(idx);

    char purl[POOL_URL_MAX];
    snprintf(purl, sizeof purl, "%s", p->url);
    int   xnsub = 0;
    char *h     = strchr(purl, '#');
    if (h) {
        xnsub = !strcmp(h, "#xnsub");
        *h    = '\0';
    }

    char host[POOL_URL_MAX];
    int  port = 0;
    int  v2   = core_pool_v2_open(p->url, p->user, host, sizeof host, &port);
    if (v2 < 0) {
        osif_log(OSIF_LOG_WARN, "cannot use pool %d (Stratum V2); retrying", idx);
        pool_note_session_end(ps, idx, 0, 0);
        return;
    }
    if (!v2 && stratum_parse_url(purl, host, sizeof host, &port) != 0) {
        osif_log(OSIF_LOG_ERR, "pool %d has an invalid URL (%s); skipping it", idx, p->url);
        pool_note_session_end(ps, idx, 0, 0);
        return;
    }

    stratum_transport t;
    int               rc = stratum_tcp_connect(&t, host, port);
    if (rc != STRATUM_CONNECT_OK) {
        /* clang-format off */
        const char *why = rc == STRATUM_CONNECT_RESOLVE ? "name resolution" :
                rc == STRATUM_CONNECT_TIMEOUT ? "connect timed out" :
                strerror(errno);
        /* clang-format on */
        osif_log(OSIF_LOG_WARN, "cannot connect to pool %d (%s:%d): %s; retrying", idx, host, port,
                why);
        core_pool_v2_close(v2);
        pool_note_session_end(ps, idx, 0, 0);
        return;
    }
    osif_log(OSIF_LOG_INFO, "connected to pool %d (%s:%d)", idx, host, port);
    publish_active_pool(idx);

    pthread_mutex_lock(&g_stats_lock);
    if (g_netfail_time[g_netfail_index] != 0) {
        g_netfail_time[g_netfail_index + 1] = (uint32_t)time(NULL);
        g_netfail_index                     = (g_netfail_index + 2) % 8;
    }
    pthread_mutex_unlock(&g_stats_lock);

    pthread_mutex_lock(&g_stratum.lock);
    g_stratum.t         = &t;
    g_stratum.have_job  = 0;
    g_stratum.user_drop = 0;
    pthread_mutex_unlock(&g_stratum.lock);

    int outranked = pool_outranked(idx);

    sv1_client sv1;
    sv1_init(&sv1);
    sv1.extranonce_subscribe = xnsub;
    core_session_ctx ctx     = { .pipe = pipe, .user = p->user, .start_ms = now_ms() };
    int              end     = STRATUM_END_STOPPED;
    if (!outranked) {
        end = stratum_run(&sv1, &t, p->user, p->pass, POOL_USER_AGENT, on_sv1_event, &ctx);
    } else {
        pthread_mutex_lock(&g_stratum.lock);
        g_stratum.user_drop = 1;
        pthread_mutex_unlock(&g_stratum.lock);
    }
    int established = stratum_session_established(&sv1) && ctx.got_job;
    if (established)
        pool_backoff_reset(ps);
    session_drop();
    double dstale = 0;
    pthread_mutex_lock(&g_stratum.lock);
    int      user_drop = g_stratum.user_drop;
    uint32_t cleared   = g_split_live ? sv1_clear_inflight_pool(&pipe->sv1, &dstale, idx) :
                                        sv1_clear_inflight(&pipe->sv1, &dstale);
    uint32_t stale     = pipe->sv1.stale;
    pthread_mutex_unlock(&g_stratum.lock);
    if (cleared) {
        pthread_mutex_lock(&g_stats_lock);
        if (idx < POOL_VALID_NUM) {
            g_pool_st[idx].stale += cleared;
            g_pool_st[idx].dstale += dstale;
        }
        pthread_mutex_unlock(&g_stats_lock);
        osif_log(OSIF_LOG_WARN,
                "Lost %u shares due to stratum "
                "disconnect on pool %d (stale total %u)",
                cleared, idx, stale);
    }
    sv1_free(&sv1);

    stratum_tcp_close(&t);
    core_pool_v2_close(v2);
    publish_active_pool(-1);

    pthread_mutex_lock(&g_stats_lock);
    g_netfail_time[g_netfail_index]     = (uint32_t)time(NULL);
    g_netfail_time[g_netfail_index + 1] = 0;
    g_pool_failcnt++;
    pthread_mutex_unlock(&g_stats_lock);

    osif_log(OSIF_LOG_WARN,
            "Stratum connection to pool %d "
            "interrupted: %s — reconnecting",
            idx, stratum_end_str(end));
    pool_note_session_end(ps, idx, established, user_drop);
    if (!user_drop)
        osif_sleep_ms((uint32_t)pool_backoff_next(ps));
}
