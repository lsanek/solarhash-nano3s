// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the status light in core_miner (0.8.14,
 * ADR-0047). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Každé 2 s vyhodnotí výstrahy jako kokpit, pozná trefený blok a zapíše stav pro mm_miner;
 *     příkaz sh-light (čtení, potvrzení, zapnout / vypnout stavové světlo).
 */
#include "api_plugin_cmds.h"
#include "core_internal.h"
#include "miner_ipc.h"
#include "sh_diary.h"
#include "sh_light.h"
#include "sh_signal.h"
#include "sh_sound.h"
#include "sh_quiet.h"
#include "sh_tune.h"

#include "osif.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

#ifndef SH_LIGHT_WIRELESS
#define SH_LIGHT_WIRELESS "/proc/net/wireless"
#endif

static pthread_mutex_t g_ll = PTHREAD_MUTEX_INITIALIZER; /* guards everything below */
static sh_light_keys   g_w, g_c, g_aw, g_ac;             /* lit now, acknowledged */
static sh_light_cfg    g_cfg;                            /* krok 75: on, dark hours, exceptions */
static int             g_cfg_read;                       /* g_cfg loaded from SH_LIGHT_CFG_FILE */
static int             g_dark;                           /* in the dark hours at the last look */
static int             g_state;
static double          g_best = -1;
extern uint32_t        g_block_hits __attribute__((weak)); /* core_miner, 0.9.0 */
static uint64_t        g_block_until;
static int             g_search, g_standby, g_pover; /* of the last look */
/* 0.8.18 krok 91 (ADR-0049): the sounds – settings, events counted for mm_miner */
static sh_sound_cfg g_scfg;
static int          g_scfg_read, g_looked;
static unsigned     g_sn[SH_SOUND_KINDS], g_stest;
static int          g_stest_kind = -1, g_stest_hz;

__attribute__((weak)) unsigned sh_light_sleep(unsigned ms)
{
    return (unsigned)usleep(ms * 1000u);
}

static void read_text(const char *path, char *buf, size_t cap)
{
    buf[0]  = '\0';
    FILE *f = fopen(path, "re");
    if (!f)
        return;
    size_t n = fread(buf, 1, cap - 1, f);
    buf[n]   = '\0';
    fclose(f);
}

static void scfg_load(void) /* g_ll held */
{
    char t[96];
    read_text(SH_SOUND_CFG_FILE, t, sizeof t);
    sh_sound_cfg_parse(t[0] ? t : NULL, &g_scfg); /* no file or junk = all sounds on */
    g_scfg_read = 1;
}

/* keys lit now that were not lit at the last look and did not sound in the last
 * SH_SOUND_AGAIN_MS (a chip at 2.5 % flickering in and out beeps once, not every 4 s) */
#define SH_SOUND_AGAIN_MS 600000
static struct {
    char     k[SH_LIGHT_KEY_CAP];
    uint64_t at;
} g_heard[SH_LIGHT_KEYS];
static unsigned fresh(const sh_light_keys *now, const sh_light_keys *before, uint64_t now_ms)
{
    unsigned n = 0;
    for (int i = 0; i < now->n; i++) {
        int seen = 0, slot = 0;
        for (int j = 0; j < before->n && !seen; j++)
            seen = !strcmp(now->k[i], before->k[j]);
        for (int j = 0; j < SH_LIGHT_KEYS && !seen; j++) {
            if (!strcmp(g_heard[j].k, now->k[i]) && now_ms - g_heard[j].at < SH_SOUND_AGAIN_MS)
                seen = 1;
            if (g_heard[j].at < g_heard[slot].at)
                slot = j;
        }
        if (!seen) { /* sounds now: remembered in the oldest place */
            snprintf(g_heard[slot].k, sizeof g_heard[slot].k, "%s", now->k[i]);
            g_heard[slot].at = now_ms ? now_ms : 1;
            n++;
        }
    }
    return n;
}

static void cfg_load(void) /* g_ll held */
{
    char t[96];
    read_text(SH_LIGHT_CFG_FILE, t, sizeof t);
    sh_light_cfg_parse(t[0] ? t : NULL, &g_cfg); /* no file or junk = defaults: on, no dark hours */
    g_cfg_read = 1;
}

/* minute of the day by the Nano's clock and time zone, -1 while the clock is not set */
static int local_minute(void)
{
    tzset(); /* mm_miner may have changed /etc/localtime (settz) since we started */
    time_t    now = time(NULL);
    struct tm tm;
    if (now == (time_t)-1 || !localtime_r(&now, &tm) || tm.tm_year + 1900 < 2024)
        return -1;
    return tm.tm_hour * 60 + tm.tm_min;
}

static int write_atomic(const char *path, const char *text)
{
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f  = fopen(tmp, "we");
    int   ok = f && fputs(text, f) >= 0;
    if (f && fflush(f) == 0 && path[0] == '/' && strncmp(path, "/tmp/", 5))
        (void)fsync(fileno(f)); /* the flash: on disk before the rename */
    if (f && fclose(f) != 0)
        ok = 0;
    return ok && rename(tmp, path) == 0 ? 0 : -1;
}

/* ADR-0045 countdown that mm_miner writes, as sh_power reads it */
static int pover_now(void)
{
    char t[32];
    read_text(SH_POVER_FILE, t, sizeof t);
    long long d = 0;
    if (sscanf(t, "%lld", &d) != 1)
        return 0;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return sh_pover_left(d, (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000) > 0;
}

static void facts(const mc_api_stats *s, sh_light_in *in)
{
    char t[1024];
    memset(in, 0, sizeof *in);
    in->now = (long long)time(NULL);
    read_text(SH_POVER_LAST_FILE, t, sizeof t);
    int w = 0;
    if (sscanf(t, "%lld %d", &in->plast_t, &w) != 2 || w <= 0)
        in->plast_t = 0;
    in->guard_low = -1;
    read_text(SH_TUNE_GUARD_FILE, t, sizeof t);
    long long wait = 0;
    if (t[0] && sh_tune_guard_parse(t, &in->guard_low, &wait, &in->guard_st) == 0)
        in->guard_wait = wait > in->now;
    else
        in->guard_low = -1;
    in->chips = s->telem.chip_n[0] > SH_LIGHT_CHIPS ? SH_LIGHT_CHIPS : s->telem.chip_n[0];
    for (int i = 0; i < in->chips; i++) {
        in->temp[i] = s->telem.chip_pvt_t[0][i];
        in->pass[i] = s->telem.chip_pass[0][i];
        in->fail[i] = s->telem.chip_fail[0][i];
        in->mw[i]   = s->telem.chip_mw[0][i];
    }
    in->softoff     = s->telem.softoff_rsn;
    in->softoff_api = MC_SOFTOFF_API;
    sh_chip_core_state(t, sizeof t);
    in->chip_state = strstr(t, "gave-up") ? 2 : strstr(t, "restart") ? 1 : 0;
    in->pool_ok    = -1;
    for (int i = 0; i < s->npools && i < 8; i++) {
        if (in->pool_ok < 0)
            in->pool_ok = 0;
        if (s->pool[i].stratum_active && s->pool[i].status && !strcmp(s->pool[i].status, "Alive"))
            in->pool_ok = 1;
    }
    if (in->softoff)
        in->pool_ok = -1; /* no mining, no pool */
    sh_net_link l;
    read_text(SH_LIGHT_WIRELESS, t, sizeof t);
    in->wifi_q = sh_net_parse_wireless(t, "wlan0", &l) == 0 ? l.qual : -1;
}

/* the message for mm_miner (g_ll held) */
static int sound_line_locked(long long now, char *sl, size_t cap)
{
    sh_sound_msg sm;
    memset(&sm, 0, sizeof sm);
    sm.cfg       = g_scfg;
    sm.quiet     = g_dark; /* Libor 19. 12.: the same hours as the light, no exception */
    sm.test      = g_stest;
    sm.test_kind = g_stest_kind;
    sm.test_hz   = g_stest_hz;
    sm.t         = now;
    memcpy(sm.n, g_sn, sizeof sm.n);
    return sh_sound_msg_line(&sm, sl, cap);
}

/* krok 100: tell mm_miner now, not at the next look in up to 2 s (a tick right after a click) */
static void sound_now(void)
{
    char sl[200];
    pthread_mutex_lock(&g_ll);
    if (!g_scfg_read)
        scfg_load();
    int ok = sound_line_locked((long long)time(NULL), sl, sizeof sl);
    pthread_mutex_unlock(&g_ll);
    if (ok == 0 && write_atomic(SH_SOUND_FILE, sl) != 0)
        osif_log(OSIF_LOG_DBG, "SolarHash sound: %s not written", SH_SOUND_FILE);
}

/* 0.8.20 krok 100 (Libor 19. 12. 18:22 "chci zvuky na každou změnu, ať to slyším, když něco
 * dělám"): the result of every ascset a user sent (Canaan's mc_api_setter.c calls it) – any
 * command, ours and Canaan's (mode, light, pools); a read is silent */
void sh_app_result(const char *subcmd, int result) __attribute__((weak)); /* sh_app.c */

/* krok 211: the diary; not linked in the tests of the light */
#pragma weak sh_diary_look
#pragma weak sh_diary_set
#pragma weak sh_signal_look

void sh_api_set_done(const char *subcmd, const char *args, int reads, int result)
{
    if (!reads && sh_app_result)
        sh_app_result(subcmd, result); /* ADR-0076: wrong passwords on 4028 */
    if (reads || result == MC_SET_INFO || !subcmd)
        return; /* a read: nothing */
    if (!strcmp(subcmd, "sh-sound") && args &&
            (!strncmp(args, "test-", 5) || !strncmp(args, "hz-", 3)))
        return; /* ZKUSIT plays its own sound */
    if (!args || !*args)
        return; /* no arguments: a read too (or internal, e.g. reboot_web) – never a tick in a poll */
    if (sh_diary_set)
        sh_diary_set(subcmd, args, result == MC_SET_OK);
    int k = result != MC_SET_OK    ? SH_SOUND_REJ
            : strstr(args, "save") ? SH_SOUND_SAVE
                                   : SH_SOUND_CHG;
    pthread_mutex_lock(&g_ll);
    g_sn[k]++;
    pthread_mutex_unlock(&g_ll);
    sound_now();
}

static void diary(const mc_api_stats *s, const sh_light_in *in, const sh_light_keys *w,
        const sh_light_keys *c, int light, int search, uint64_t now_ms)
{
    struct sh_diary_look l = { .in = in, .warn = w, .caut = c, .light = light, .search = search };
    l.standby              = in->softoff == MC_SOFTOFF_API;
    l.block                = now_ms < g_block_until;
    l.ths_x100             = (int)(s->telem.ghs_spd_chip / 10.0);
    l.tboard               = s->telem.board_temp;
    l.fan                  = s->telem.fan_pct;
    l.mode                 = s->workmode;
    l.boot_reason          = s->bootby_reason;
    l.boot_sub             = s->bootby_sub;
    l.version              = s->version;
    l.ready                = s->telem.valid;
    l.pool                 = -1;
    for (int i = 0; i < s->npools && i < 8 && l.pool < 0; i++)
        if (s->pool[i].stratum_active && s->pool[i].status && !strcmp(s->pool[i].status, "Alive")) {
            l.pool     = i;
            l.pool_url = s->pool[i].url;
        }
    sh_diary_look(&l, now_ms);
    if (sh_signal_look)
        sh_signal_look(&l, now_ms);
}

void sh_light_core_tick(uint64_t now_ms)
{
    static mc_api_stats s; /* one light thread */
    sh_light_in         in;
    sh_light_keys       w, c;
    char                line[64];

    api_snapshot(&s, NULL);
    facts(&s, &in);
    int search = sh_auto_core_busy(), pover = pover_now();
    in.tuning = search == 2;
    for (int i = 0; i < g_c.n; i++) /* only this thread writes g_c */
        if (!strncmp(g_c.k[i], "err", 3))
            in.err_was |= 1u << ((unsigned)(atoi(g_c.k[i] + 3) - 1) & 31u);
    sh_light_eval(&in, &w, &c);
    int minute = local_minute();
    pthread_mutex_lock(&g_ll);
    if (!g_cfg_read)
        cfg_load();
    g_dark = g_cfg.sch && sh_light_in_window(g_cfg.from, g_cfg.to, minute);
    if (!g_scfg_read)
        scfg_load();
    if (g_looked) { /* krok 91: what appeared since the last look (none at the first one) */
        g_sn[SH_SOUND_WARN] += fresh(&w, &g_w, now_ms);
        g_sn[SH_SOUND_CAUT] += fresh(&c, &g_c, now_ms);
    }
    g_looked = 1;
    /* 0.9.0 (ADR-0068): with more pools a share is measured by the chain of its own pool, so
     * core_miner counts the hits; the best share against one difficulty only without that */
    static uint32_t hits;
    uint32_t        hn  = &g_block_hits ? g_block_hits : 0;
    int             hit = hn != hits;
    hits                = hn;
    if (&g_block_hits ? hit : sh_light_block(s.best_share, s.net_difficulty, &g_best)) {
        g_sn[SH_SOUND_BLK]++;
        g_block_until = now_ms + SH_LIGHT_BLOCK_MS;
        osif_log(OSIF_LOG_OP, "SolarHash: BLOCK! share %.0f >= network difficulty %.0f",
                s.best_share, s.net_difficulty);
    }
    g_w       = w;
    g_c       = c;
    g_search  = search;
    g_standby = in.softoff == MC_SOFTOFF_API;
    g_pover   = pover;
    g_state   = sh_light_pick(now_ms < g_block_until, pover, sh_light_lit(&w, &g_aw),
              sh_light_lit(&c, &g_ac), search, g_standby);
    int  st = g_state, on = g_cfg.on, dark = g_dark, exc = g_cfg.exc;
    char sl[200];
    int  ok = sound_line_locked(in.now, sl, sizeof sl);
    pthread_mutex_unlock(&g_ll);
    if (ok == 0 && write_atomic(SH_SOUND_FILE, sl) != 0)
        osif_log(OSIF_LOG_DBG, "SolarHash sound: %s not written", SH_SOUND_FILE);
    if (sh_light_line(st, on, dark, exc, in.now, line, sizeof line) == 0 &&
            write_atomic(SH_LIGHT_FILE, line) != 0)
        osif_log(OSIF_LOG_DBG, "SolarHash light: %s not written", SH_LIGHT_FILE);
    if (sh_diary_look)
        diary(&s, &in, &w, &c, st, search, now_ms);
}

static void *run(void *arg)
{
    (void)arg;
    for (;;) {
        sh_light_core_tick(osif_now_ms());
        sh_light_sleep(SH_LIGHT_PERIOD_MS);
    }
    return NULL;
}

void sh_light_core_start(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, run, NULL) != 0) {
        osif_log(OSIF_LOG_ERR, "SolarHash light: not started");
        return;
    }
    pthread_detach(t);
}

/* back to a fresh start (host tests) */
void sh_light_core_reset(void)
{
    pthread_mutex_lock(&g_ll);
    memset(&g_w, 0, sizeof g_w);
    memset(&g_c, 0, sizeof g_c);
    memset(&g_aw, 0, sizeof g_aw);
    memset(&g_ac, 0, sizeof g_ac);
    g_cfg_read    = 0;
    g_dark        = 0;
    g_state       = 0;
    g_best        = -1;
    g_block_until = 0;
    g_search = g_standby = g_pover = 0;
    g_scfg_read = g_looked = 0;
    memset(g_heard, 0, sizeof g_heard);
    memset(g_sn, 0, sizeof g_sn);
    g_stest      = 0;
    g_stest_kind = -1;
    g_stest_hz   = 0;
    pthread_mutex_unlock(&g_ll);
}

int sh_light_reads(const char *args)
{
    return sh_light_args(args, NULL, NULL) == SH_LIGHT_OP_READ;
}

mc_set_result sh_light_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    int f = 0, t = 0, a = sh_light_args(args, &f, &t);
    if (a < 0) {
        snprintf(msg, msgcap,
                "sh-light: use ack-w, ack-c, on, off, sched-HHMM-HHMM, sched-off, exc-on, exc-off "
                "(none = read)");
        return MC_SET_ERR_ARG;
    }
    pthread_mutex_lock(&g_ll);
    if (!g_cfg_read)
        cfg_load();
    if (a >= SH_LIGHT_OP_ON) { /* a setting: on the flash first, then in force */
        sh_light_cfg nc = g_cfg;
        char         line[96];
        if (a == SH_LIGHT_OP_ON || a == SH_LIGHT_OP_OFF)
            nc.on = a == SH_LIGHT_OP_ON;
        if (a == SH_LIGHT_OP_SCHED)
            nc.sch = 1, nc.from = f, nc.to = t;
        if (a == SH_LIGHT_OP_SCHED_OFF)
            nc.sch = 0;
        if (a == SH_LIGHT_OP_EXC_ON || a == SH_LIGHT_OP_EXC_OFF)
            nc.exc = a == SH_LIGHT_OP_EXC_ON;
        if (sh_light_cfg_line(&nc, line, sizeof line) != 0 ||
                write_atomic(SH_LIGHT_CFG_FILE, line) != 0) {
            pthread_mutex_unlock(&g_ll);
            snprintf(msg, msgcap, "sh-light: %s not written", SH_LIGHT_CFG_FILE);
            return MC_SET_ERR_HW;
        }
        g_cfg = nc;
        if (a == SH_LIGHT_OP_SCHED || a == SH_LIGHT_OP_SCHED_OFF)
            g_dark = g_cfg.sch && sh_light_in_window(g_cfg.from, g_cfg.to, local_minute());
        osif_log(OSIF_LOG_OP, "SolarHash light: %.*s", (int)strcspn(line, "\n"), line);
    }
    if (a == SH_LIGHT_OP_ACK_W)
        g_aw = g_w;
    if (a == SH_LIGHT_OP_ACK_C)
        g_ac = g_c;
    if (a == SH_LIGHT_OP_ACK_W || a == SH_LIGHT_OP_ACK_C) /* dark at once, not in 2 s */
        g_state = sh_light_pick(osif_now_ms() < g_block_until, g_pover, sh_light_lit(&g_w, &g_aw),
                sh_light_lit(&g_c, &g_ac), g_search, g_standby);
    sh_light_describe(&g_cfg, g_dark, g_state, &g_w, &g_c, msg, msgcap);
    pthread_mutex_unlock(&g_ll);
    if (a == SH_LIGHT_OP_READ) {
        sh_read_quiet(); /* a read, not an operator event */
        return MC_SET_INFO;
    }
    return MC_SET_OK;
}

/* 0.8.18 krok 91 (ADR-0049): sh-sound – read, on / off all or each, a test */
int sh_sound_reads(const char *args)
{
    return !args || !*args;
}

mc_set_result sh_sound_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    pthread_mutex_lock(&g_ll);
    if (!g_scfg_read)
        scfg_load();
    sh_sound_cfg nc = g_scfg;
    int          tk = -1, hz = sh_sound_hz_arg(args), a = SH_SOUND_OP_TEST;
    if (hz > 0)
        tk = SH_SOUND_TEST_HZ; /* krok 106: a pitch to try */
    else
        a = sh_sound_args(args, &nc, &tk);
    if (a < 0) {
        pthread_mutex_unlock(&g_ll);
        snprintf(msg, msgcap,
                "sh-sound: use on, off, tone, bell, <blk|warn|pov|caut|chg>-<on|off>, "
                "test-<blk|warn|pov|caut|chg|save|rej>, hz-<2000..9000> (none = read)");
        return MC_SET_ERR_ARG;
    }
    if (a == SH_SOUND_OP_SET) { /* on the flash first, then in force */
        char line[96];
        if (sh_sound_cfg_line(&nc, line, sizeof line) != 0 ||
                write_atomic(SH_SOUND_CFG_FILE, line) != 0) {
            pthread_mutex_unlock(&g_ll);
            snprintf(msg, msgcap, "sh-sound: %s not written", SH_SOUND_CFG_FILE);
            return MC_SET_ERR_HW;
        }
        g_scfg = nc;
        osif_log(OSIF_LOG_OP, "SolarHash sound: %s", line);
    }
    if (a == SH_SOUND_OP_TEST) {
        g_stest++;
        g_stest_kind = tk;
        g_stest_hz   = hz > 0 ? hz : 0;
        if (hz > 0)
            osif_log(OSIF_LOG_OP, "SolarHash sound: test %d Hz", hz);
        else
            osif_log(OSIF_LOG_OP, "SolarHash sound: test %s", sh_sound_kind_name(tk));
    }
    sh_sound_describe(&g_scfg, msg, msgcap);
    pthread_mutex_unlock(&g_ll);
    if (a != SH_SOUND_OP_READ)
        sound_now(); /* krok 100: a test or a switch reaches mm_miner at once */
    /* krok 100: what mm_miner really played: OUT[tone 12], OUT[bell 3], OUT[none 0] */
    char o[48];
    read_text(SH_SOUND_OUT_FILE, o, sizeof o);
    char     via[8] = "none";
    unsigned np     = 0;
    if (sscanf(o, "%7s %u", via, &np) < 1 || (strcmp(via, "tone") && strcmp(via, "bell")))
        snprintf(via, sizeof via, "none");
    size_t ml = strlen(msg);
    if (ml < msgcap)
        snprintf(msg + ml, msgcap - ml, " OUT[%s %u]", via, np);
    if (a == SH_SOUND_OP_READ) {
        sh_read_quiet();
        return MC_SET_INFO;
    }
    return MC_SET_OK;
}
