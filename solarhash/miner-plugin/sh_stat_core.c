// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – hashrate history and the pool's statistics
 * in core_miner (0.8.7, ADR-0035, logic in sh_stat.h).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Vlákno v core_miner: každou minutu vzorek výkonu do hodin a energie do dnů (soubor pro
 *     stránku, jednou za hodinu kopie na flash; start se zapíše hned) a každých 5 min statistiky
 *     těžaře z webu ckpool přes Nano.
 *
 * Started with the chip watchdog (API_PLUGIN_CORE_START). Reads only what core_miner already
 * has (api_snapshot) and one plain HTTP GET to SH_STAT_STATS_HOST; never changes the mining.
 * 0.8.10 (ADR-0037): a redirect to https on a ckpool.org host is followed over TLS (sh_tls.c);
 * the https host is remembered, so later reads go there straight.
 */
#include "api_plugin_cmds.h"
#include "core_internal.h"
#include "sh_stat.h"
#include "sh_tls.h"

#include "osif.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

static sh_stat_hist g_hist; /* only the thread touches it */

__attribute__((weak)) unsigned sh_stat_sleep(unsigned s)
{
    return sleep(s);
}

/* atomic: the web may read the file at any moment */
static int write_file(const char *path, const char *text)
{
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f  = fopen(tmp, "we");
    int   ok = f && fputs(text, f) >= 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

static int64_t day_start(time_t now);

static void load_store(void)
{
    char  buf[SH_STAT_JSON_CAP];
    FILE *f = fopen(SH_STAT_HIST_STORE, "re");
    if (!f)
        return;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    if (sh_stat_parse(buf, &g_hist) != 0) {
        memset(&g_hist, 0, sizeof g_hist);
        osif_log(OSIF_LOG_WARN, "SolarHash history: %s unreadable, starting empty",
                SH_STAT_HIST_STORE);
    } else
        osif_log(OSIF_LOG_INFO, "SolarHash history: %d hours, %d days loaded", g_hist.count,
                g_hist.dcount);
    /* 0.8.12: a store of 0.8.11 has no days: the energy of its hours seeds them */
    if (!g_hist.dcount)
        for (int i = 0; i < g_hist.count; i++)
            sh_stat_day_add(&g_hist, day_start((time_t)g_hist.h[i].t), g_hist.h[i].wh, 0);
}

/* start of the local hour of now, 0 = the clock is not set yet */
static int64_t hour_start(time_t now)
{
    struct tm tm;
    if (now == (time_t)-1 || !localtime_r(&now, &tm) || tm.tm_year + 1900 < 2024)
        return 0;
    tm.tm_min   = 0;
    tm.tm_sec   = 0;
    tm.tm_isdst = -1;
    time_t h    = mktime(&tm);
    return h == (time_t)-1 ? 0 : (int64_t)h;
}

/* 0.8.12: start of the local day of now, 0 = the clock is not set yet */
static int64_t day_start(time_t now)
{
    struct tm tm;
    if (now == (time_t)-1 || !localtime_r(&now, &tm) || tm.tm_year + 1900 < 2024)
        return 0;
    tm.tm_hour  = 0;
    tm.tm_min   = 0;
    tm.tm_sec   = 0;
    tm.tm_isdst = -1;
    time_t d    = mktime(&tm);
    return d == (time_t)-1 ? 0 : (int64_t)d;
}

/* one plain HTTP/1.0 GET, at most SH_STAT_BODY_MAX + headers; 0 ok (resp filled) */
static int http_get(const char *host, const char *path, char *resp, size_t cap, size_t *len,
        const char **err)
{
    struct addrinfo hints, *ai = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "80", &hints, &ai) != 0 || !ai) {
        *err = "dns";
        return -1;
    }
    int fd = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        freeaddrinfo(ai);
        *err = "socket";
        return -1;
    }
    struct timeval tv = { 10, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    int c = connect(fd, ai->ai_addr, ai->ai_addrlen);
    freeaddrinfo(ai);
    if (c != 0) {
        close(fd);
        *err = "connect";
        return -1;
    }
    char req[256];
    int  rn = snprintf(req, sizeof req,
             "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: SolarHash-Nano3S\r\n"
              "Accept: application/json\r\nConnection: close\r\n\r\n",
             path, host);
    if (rn <= 0 || (size_t)rn >= sizeof req || send(fd, req, (size_t)rn, MSG_NOSIGNAL) != rn) {
        close(fd);
        *err = "send";
        return -1;
    }
    size_t n = 0;
    for (;;) {
        ssize_t r = recv(fd, resp + n, cap - 1 - n, 0);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        n += (size_t)r;
        if (n >= cap - 1)
            break; /* too long: the body check refuses it */
    }
    close(fd);
    resp[n] = '\0';
    *len    = n;
    if (!n) {
        *err = "no answer";
        return -1;
    }
    return 0;
}

static char    g_pool_data[SH_STAT_BODY_MAX + 1]; /* last good body */
static size_t  g_pool_len;
static int64_t g_pool_at;
static char    g_pool_user[96];

/* 0.8.10: the https host ckpool sent us to last time ("" = start with plain http) */
static char g_https_host[64];
static char g_host_shown[64];

/* the pool's answer for path: plain http to SH_STAT_STATS_HOST, then up to 2 redirects to https
 * on a ckpool.org host; a remembered https host first. *host = where the answer came from */
static int fetch(const char *path, char *resp, size_t cap, size_t *len, const char **host,
        const char **err)
{
    char rhost[64], rpath[160];
    int  r;
    if (g_https_host[0]) {
        r = sh_tls_get(g_https_host, 443, path, NULL, resp, cap, len, err);
        if (r == 0 && sh_stat_redirect(resp, *len, rhost, sizeof rhost, rpath, sizeof rpath) != 0) {
            snprintf(g_host_shown, sizeof g_host_shown, "%s", g_https_host);
            *host = g_host_shown;
            return 0;
        }
        g_https_host[0] = '\0'; /* moved again or failed: from the start */
    }
    r = http_get(SH_STAT_STATS_HOST, path, resp, cap, len, err);
    for (int hop = 0; r == 0 && hop < 2; hop++) {
        if (sh_stat_redirect(resp, *len, rhost, sizeof rhost, rpath, sizeof rpath) != 0)
            break;
        r = sh_tls_get(rhost, 443, rpath, NULL, resp, cap, len, err);
        if (r == 0) {
            snprintf(g_host_shown, sizeof g_host_shown, "%s", rhost);
            *host = g_host_shown;
            if (!strcmp(rpath, path)) /* same path on the new host: go there straight */
                snprintf(g_https_host, sizeof g_https_host, "%s", rhost);
        }
    }
    return r;
}

static void pool_tick(const mc_api_stats *s)
{
    static char resp[SH_STAT_BODY_MAX + 4096];
    static char out[SH_STAT_BODY_MAX + 512];
    char        path[128] = "", user[96] = "", worker[96] = "", e[24] = "";
    const char *err = "", *body;
    size_t      len = 0, blen = 0;
    int         code = 0;
    for (int i = 0; i < s->npools && i < 8; i++) {
        const mc_api_pool *p = &s->pool[i];
        if (!p->stratum_active || !p->url || !p->user)
            continue;
        if (sh_stat_ckpool_path(p->url, p->user, path, sizeof path) == 0) {
            snprintf(user, sizeof user, "%s", path + 7);    /* after "/users/" */
            sh_stat_worker(p->user, worker, sizeof worker); /* 0.8.8: this Nano's row */
        }
        break;
    }
    const char *host = SH_STAT_STATS_HOST;
    if (!user[0]) {
        err = "not ckpool";
    } else if (fetch(path, resp, sizeof resp, &len, &host, &err) == 0) {
        int r = sh_stat_http_body(resp, len, &body, &blen, &code);
        if (r == 0) {
            if (strcmp(user, g_pool_user))
                g_pool_at = 0;
            memcpy(g_pool_data, body, blen);
            g_pool_data[blen] = '\0';
            g_pool_len        = blen;
            g_pool_at         = (int64_t)time(NULL);
            snprintf(g_pool_user, sizeof g_pool_user, "%s", user);
        } else {
            snprintf(e, sizeof e, r == -2 ? "http %d" : r == -3 ? "not json" : "bad answer", code);
            err = e;
        }
    }
    if (user[0] && strcmp(user, g_pool_user)) { /* another address: the old data is not his */
        g_pool_len = 0;
        g_pool_at  = 0;
    }
    if (err[0])
        osif_log(OSIF_LOG_DBG, "SolarHash pool stats: %s", err);
    if (sh_stat_pool_json(host, user, worker, g_pool_at, (int64_t)time(NULL), err,
                g_pool_len ? g_pool_data : NULL, g_pool_len, out, sizeof out) == 0)
        write_file(SH_STAT_POOL_FILE, out);
}

static void *run(void *arg)
{
    static mc_api_stats s;
    static char         js[SH_STAT_JSON_CAP];
    int64_t             last_store_h = 0;
    uint64_t            last_ms = 0, pool_ms = 0;
    double              last_da = -1; /* 0.8.8: accepted difficulty at the last sample */
    int                 started = 0;  /* 0.8.12: this start counted in its day */
    (void)arg;
    load_store();
    for (;;) {
        sh_stat_sleep(SH_STAT_PERIOD_S);
        uint64_t now_ms = osif_now_ms();
        time_t   now    = time(NULL);
        int64_t  hs     = hour_start(now);
        api_snapshot(&s, NULL);
        if (hs) {
            int     dt = last_ms ? (int)((now_ms - last_ms) / 1000) : SH_STAT_PERIOD_S;
            int64_t ds = day_start(now);
            double  e  = sh_stat_add(&g_hist, hs, dt, s.telem.ghs_spd_chip, s.telem.pin_mw / 1000.0,
                     s.telem.temp_max);
            /* 0.8.12: the energy into the day; the start once, when the clock is known */
            sh_stat_day_add(&g_hist, ds, e, started ? 0 : 1);
            /* 0.8.8: what the pool accepted since the last sample (a restart of the count:
             * from 0); the first sample only takes the count */
            if (last_da >= 0)
                sh_stat_add_da(&g_hist,
                        s.diff_accepted >= last_da ? s.diff_accepted - last_da : s.diff_accepted);
            last_da = s.diff_accepted;
            if (sh_stat_json(&g_hist, (int64_t)now, js, sizeof js) == 0) {
                write_file(SH_STAT_HIST_FILE, js);
                /* the flash copy once an hour: at most 24 writes a day; 0.8.12: and at once
                 * after a start, so a restart within the hour is not lost */
                if (hs != last_store_h || !started) {
                    if ((last_store_h || !started) && write_file(SH_STAT_HIST_STORE, js) != 0)
                        osif_log(OSIF_LOG_WARN, "SolarHash history: %s not written",
                                SH_STAT_HIST_STORE);
                    last_store_h = hs;
                }
            }
            started = 1;
        }
        last_ms = now_ms;
        if (!pool_ms || now_ms - pool_ms >= SH_STAT_POOL_S * 1000ULL) {
            pool_ms = now_ms;
            pool_tick(&s);
        }
    }
    return NULL;
}

void sh_stat_core_start(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, run, NULL) != 0) {
        osif_log(OSIF_LOG_ERR, "SolarHash history: not started");
        return;
    }
    pthread_detach(t);
}
