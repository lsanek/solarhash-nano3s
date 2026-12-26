/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – hashrate history by the hour and the pool's
 * own statistics (0.8.7, ADR-0035). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Historie výkonu po hodinách (48 h), denní součty energie a startů (62 dní, 0.8.12) a
 *     statistiky z webu poolu – čistá logika: hodiny, dny, soubory JSON, adresa ckpool, HTTP.
 *
 * core_miner (sh_stat_core.c) takes a sample every minute: hashrate, input power, hottest chip.
 * Samples go into hours of the local clock; 48 hours are kept (today and yesterday).
 * 0.8.12 (Libor 17. 12., statistics for the day, week and month): the energy and the starts of
 * core_miner also go into days of the local clock; 62 days are kept (this and last month).
 *   SH_STAT_HIST_FILE   (tmpfs) the hours, rewritten every minute, the page reads it
 *   SH_STAT_HIST_STORE  (flash) the same, written once an hour and loaded at start
 *   SH_STAT_POOL_FILE   (tmpfs) the pool's statistics: for a ckpool pool the Nano reads
 *                       http://eusolo.ckpool.org/users/<address> every 5 min (the page cannot
 *                       read it, no CORS). 0.8.10: since 12. 12. 2026 ckpool answers that with
 *                       301 to https://frsolo.ckpool.org/...; the Nano follows a redirect to
 *                       https on a ckpool.org host only, over TLS checked against the roots
 *                       built into the firmware (sh_tls.h; the image has no CA certificates)
 */
#ifndef SH_STAT_H
#define SH_STAT_H

#include <stddef.h>
#include <stdint.h>

#define SH_STAT_HOURS      48    /* hours kept */
#define SH_STAT_DAYS       62    /* 0.8.12: days kept (energy, starts) */
#define SH_STAT_PERIOD_S   60    /* a sample every minute */
#define SH_STAT_DT_MAX_S   120   /* a longer gap counts as this long (no energy out of nothing) */
#define SH_STAT_POOL_S     300   /* the pool's statistics every 5 min */
#define SH_STAT_BODY_MAX   16384 /* largest answer of the pool's web taken, bytes */
#define SH_STAT_JSON_CAP   12288 /* the hours and the days as JSON */
#define SH_STAT_STATS_HOST "eusolo.ckpool.org"

#ifndef SH_STAT_HIST_FILE
#define SH_STAT_HIST_FILE "/tmp/sh_hist.json"
#endif
#ifndef SH_STAT_HIST_STORE
#define SH_STAT_HIST_STORE "/data/userconfig/sh_hist.json"
#endif
#ifndef SH_STAT_POOL_FILE
#define SH_STAT_POOL_FILE "/tmp/sh_pool.json"
#endif

typedef struct sh_stat_hour {
    int64_t t;    /* start of the hour, unix s (local clock) */
    int     n;    /* samples */
    double  ghs;  /* sum of the hashrate samples, GH/s */
    double  w;    /* sum of the power samples, W */
    double  wh;   /* energy, Wh */
    int     tmax; /* hottest chip of the hour, degC */
    int     sec;  /* 0.8.8: seconds the samples cover */
    double  da;   /* 0.8.8: difficulty the pool accepted from this Nano in the hour */
} sh_stat_hour;

/* 0.8.12: one local day */
typedef struct sh_stat_day {
    int64_t t;      /* start of the day, unix s (local midnight) */
    double  wh;     /* energy, Wh */
    int     starts; /* starts of core_miner (a restart of the Nano or of the mining) */
} sh_stat_day;

typedef struct sh_stat_hist {
    int          count; /* hours in h[], oldest first */
    sh_stat_hour h[SH_STAT_HOURS];
    int          dcount; /* 0.8.12: days in d[], oldest first */
    sh_stat_day  d[SH_STAT_DAYS];
} sh_stat_hist;

/* one sample into the hour that starts at hour_t; dt_s since the last sample (capped);
 * hours older than SH_STAT_HOURS before hour_t are dropped; a clock that went back is ignored;
 * 0.8.12: returns the energy the sample added, Wh (0 when nothing was taken) */
double sh_stat_add(sh_stat_hist *h, int64_t hour_t, int dt_s, double ghs, double w, int tmax);
/* 0.8.12: energy (Wh) and starts into the day that starts at day_t; days older than
 * SH_STAT_DAYS before day_t are dropped; a clock that went back is ignored */
void sh_stat_day_add(sh_stat_hist *h, int64_t day_t, double wh, int starts);
/* 0.8.8: difficulty accepted by the pool since the last sample, into the current hour */
void sh_stat_add_da(sh_stat_hist *h, double da);
/* the pool's view of an hour, GH/s = accepted difficulty x 2^32 / seconds; 0 = none */
double sh_stat_pool_ghs(const sh_stat_hour *x);
/* {"v":1,"now":<unix>,"step":60,"h":[[t,n,GH/s avg,W avg x10,Wh x10,tmax,s,pool GH/s],...]
 *  [,"d":[[day t,Wh x10,starts],...]]}\n; 0 ok (0.8.7 wrote the first 6 numbers of an hour only;
 *  0.8.12 adds "d" when there are days – a file without it is read as no days) */
int sh_stat_json(const sh_stat_hist *h, int64_t now, char *buf, size_t cap);
/* the inverse of sh_stat_json for the stored copy; 0 ok, -1 garbage (nothing taken) */
int sh_stat_parse(const char *text, sh_stat_hist *h);

/* the pool: stats are known for ckpool only. url "stratum+tcp://stratum.ckpool.org:3333",
 * user "<address>.<worker>" -> path "/users/<address>"; 0 ok, -1 not ckpool or no address */
int sh_stat_ckpool_path(const char *url, const char *user, char *path, size_t cap);
/* raw HTTP/1.0 answer -> its JSON body (pointer into resp, length); 0 ok,
 * -1 no answer, -2 not 200 (*code set), -3 the body is not one JSON object */
int sh_stat_http_body(const char *resp, size_t len, const char **body, size_t *blen, int *code);
/* 0.8.10: a 301/302/307/308 answer whose Location is https://<host><path> with host
 * "ckpool.org" or "*.ckpool.org" (lower case letters, digits, '-', '.') and a path of URL-safe
 * characters -> host and path; 0 ok, -1 anything else (no redirect, other host, plain http) */
int sh_stat_redirect(const char *resp, size_t len, char *host, size_t hcap, char *path,
        size_t pcap);
/* 0.8.10: host is ckpool.org or a name under it; 1 yes */
int sh_stat_ckpool_host(const char *host);
/* 0.8.8: the pool user of this Nano "<address>.<worker>" for the page to find its own row in
 * ckpool's worker[] (letters, digits, . _ - only, at most 95); 0 ok, -1 refused */
int sh_stat_worker(const char *user, char *out, size_t cap);
/* the file for the page:
 * {"v":1,"host":"..","user":"..","worker":"..","at":<last success>,"try":<last try>,"err":"..",
 *  "data":{..}|null}; 0 ok, -1 too small */
int sh_stat_pool_json(const char *host, const char *user, const char *worker, int64_t at,
        int64_t try_t, const char *err, const char *data, size_t dlen, char *buf, size_t cap);

#endif /* SH_STAT_H */
