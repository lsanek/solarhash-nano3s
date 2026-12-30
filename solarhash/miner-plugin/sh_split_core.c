// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – "sh-split" in core_miner (ADR-0068,
 * sh_split.h). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Příkaz sh-split: uloží procenta poolů do Nana, řekne, jak se dělí, a dává je těžbě.
 */
#include "api_plugin_cmds.h"
#include "sh_quiet.h"
#include "sh_split.h"

#include "osif.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

/* core_stratum.c: 0 not used, 1 its jobs are here, 2 connecting (a unit test has its own) */
int core_split_state(int pool, uint32_t *ping_ms) __attribute__((weak));
int sh_split_pct(const char *url, const char *user);
int sh_split_step(const int *w, int n, int cur, uint64_t now_ms);

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static sh_split_cfg    g_cfg;
static int             g_read; /* the file was read */
static sh_split_sched  g_sched;

static void load_locked(void)
{
    char buf[SH_SPLIT_TEXT_CAP] = "";
    if (g_read)
        return;
    g_read  = 1;
    FILE *f = fopen(SH_SPLIT_FILE, "re");
    if (!f)
        return;
    if (!fgets(buf, sizeof buf, f))
        buf[0] = '\0';
    fclose(f);
    buf[strcspn(buf, "\r\n")] = '\0';
    if (sh_split_parse(buf, &g_cfg) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash split: %s unreadable, no split", SH_SPLIT_FILE);
}

static int store(const sh_split_cfg *c)
{
    char buf[SH_SPLIT_TEXT_CAP];
    if (!c->n)
        return unlink(SH_SPLIT_FILE) == 0 || access(SH_SPLIT_FILE, F_OK) != 0 ? 0 : -1;
    if (sh_split_format(c, buf, sizeof buf) != 0)
        return -1;
    FILE *f  = fopen(SH_SPLIT_FILE ".tmp", "we");
    int   ok = f && fprintf(f, "%s\n", buf) > 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (f && fclose(f) != 0)
        ok = 0;
    return ok && rename(SH_SPLIT_FILE ".tmp", SH_SPLIT_FILE) == 0 ? 0 : -1;
}

int sh_split_pct(const char *url, const char *user)
{
    pthread_mutex_lock(&g_lock);
    load_locked();
    int p = g_cfg.n ? sh_split_of(&g_cfg, sh_split_id(url, user)) : 0;
    pthread_mutex_unlock(&g_lock);
    return p;
}

int sh_split_step(const int *w, int n, int cur, uint64_t now_ms)
{
    pthread_mutex_lock(&g_lock);
    int next = sh_split_next(&g_sched, w, n, cur, now_ms);
    pthread_mutex_unlock(&g_lock);
    return next;
}

int sh_split_reads(const char *args)
{
    return !args || !*args;
}

static mc_set_result split_read(const mc_api_stats *s, char *msg, size_t cap)
{
    /* ";": the API writes "?" for a comma in a message (mc_api_msg_safe) */
    char   list[80] = "";
    int    known = 0, n = 0;
    size_t k = 0;
    if (s)
        for (int i = 0; i < s->npools && i < SH_SPLIT_POOLS; i++) {
            uint32_t ping = 0;
            int      pct  = s->pool[i].url ? sh_split_pct(s->pool[i].url, s->pool[i].user) : 0;
            int      st   = core_split_state ? core_split_state(i, &ping) : 0;
            pthread_mutex_lock(&g_lock);
            int real = sh_split_real(&g_sched, i, (uint64_t)osif_now_ms());
            pthread_mutex_unlock(&g_lock);
            known += pct > 0;
            int m = snprintf(list + k, sizeof list - k, "%s%d %d %d %u", i ? ";" : "", pct, real,
                    st, ping > 99999 ? 99999 : ping);
            if (m < 0 || (size_t)m >= sizeof list - k)
                break;
            k += (size_t)m;
        }
    pthread_mutex_lock(&g_lock);
    load_locked();
    n = g_cfg.n;
    pthread_mutex_unlock(&g_lock);
    snprintf(msg, cap, "SPLIT[%s] P[%s]", !n ? "off" : known > 1 ? "on" : "wait", list);
    sh_read_quiet();
    return MC_SET_INFO;
}

mc_set_result sh_split_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    if (sh_split_reads(args))
        return split_read(s, msg, msgcap);
    sh_split_cfg c;
    if (sh_split_parse(args, &c) != 0) {
        snprintf(msg, msgcap, "sh-split: use off or <1..99>-<id>-<1..99>-<id>[-..], the sum 100");
        return MC_SET_ERR_ARG;
    }
    pthread_mutex_lock(&g_lock);
    int rc = store(&c);
    if (rc == 0) {
        g_cfg  = c;
        g_read = 1;
        memset(&g_sched, 0, sizeof g_sched);
    }
    pthread_mutex_unlock(&g_lock);
    if (rc != 0) {
        snprintf(msg, msgcap, "sh-split: the setting cannot be written");
        return MC_SET_ERR_HW;
    }
    osif_log(OSIF_LOG_OP, "SolarHash split: %s", c.n ? args : "off");
    snprintf(msg, msgcap, "sh-split: %s", c.n ? "saved" : "off");
    return MC_SET_OK;
}
