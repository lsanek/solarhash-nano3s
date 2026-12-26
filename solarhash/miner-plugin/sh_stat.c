// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – hashrate history by the hour and the pool's
 * own statistics, pure logic (0.8.7, ADR-0035, sh_stat.h).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Historie po hodinách a statistiky poolu – čistá logika bez sítě a souborů (testovaná).
 */
#include "sh_stat.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

double sh_stat_add(sh_stat_hist *h, int64_t hour_t, int dt_s, double ghs, double w, int tmax)
{
    if (!h || hour_t <= 0)
        return 0;
    if (h->count && hour_t < h->h[h->count - 1].t)
        return 0; /* the clock went back: never rewrite a past hour */
    if (!h->count || h->h[h->count - 1].t != hour_t) {
        /* drop what is older than the kept window, then make room */
        int keep = 0;
        for (int i = 0; i < h->count; i++)
            if (h->h[i].t > hour_t - (int64_t)SH_STAT_HOURS * 3600)
                h->h[keep++] = h->h[i];
        h->count = keep;
        if (h->count == SH_STAT_HOURS) {
            memmove(&h->h[0], &h->h[1], sizeof h->h[0] * (SH_STAT_HOURS - 1));
            h->count--;
        }
        memset(&h->h[h->count], 0, sizeof h->h[0]);
        h->h[h->count++].t = hour_t;
    }
    sh_stat_hour *x = &h->h[h->count - 1];
    if (dt_s < 0)
        dt_s = 0;
    if (dt_s > SH_STAT_DT_MAX_S)
        dt_s = SH_STAT_DT_MAX_S;
    if (ghs < 0)
        ghs = 0;
    if (w < 0)
        w = 0;
    x->n++;
    x->sec += dt_s;
    x->ghs += ghs;
    x->w += w;
    x->wh += w * dt_s / 3600.0;
    if (tmax > x->tmax)
        x->tmax = tmax;
    return w * dt_s / 3600.0;
}

void sh_stat_day_add(sh_stat_hist *h, int64_t day_t, double wh, int starts)
{
    if (!h || day_t <= 0)
        return;
    if (h->dcount && day_t < h->d[h->dcount - 1].t)
        return; /* the clock went back: never rewrite a past day */
    if (!h->dcount || h->d[h->dcount - 1].t != day_t) {
        int keep = 0;
        for (int i = 0; i < h->dcount; i++)
            if (h->d[i].t > day_t - (int64_t)SH_STAT_DAYS * 86400)
                h->d[keep++] = h->d[i];
        h->dcount = keep;
        if (h->dcount == SH_STAT_DAYS) {
            memmove(&h->d[0], &h->d[1], sizeof h->d[0] * (SH_STAT_DAYS - 1));
            h->dcount--;
        }
        memset(&h->d[h->dcount], 0, sizeof h->d[0]);
        h->d[h->dcount++].t = day_t;
    }
    sh_stat_day *x = &h->d[h->dcount - 1];
    if (wh > 0)
        x->wh += wh;
    if (starts > 0)
        x->starts += starts;
}

void sh_stat_add_da(sh_stat_hist *h, double da)
{
    if (h && h->count && da > 0)
        h->h[h->count - 1].da += da;
}

double sh_stat_pool_ghs(const sh_stat_hour *x)
{
    return x && x->sec > 0 ? x->da * 4294967296.0 / x->sec / 1e9 : 0;
}

static int put(char *buf, size_t cap, size_t *o, const char *fmt, ...)
        __attribute__((format(printf, 4, 5)));
static int put(char *buf, size_t cap, size_t *o, const char *fmt, ...)
{
    va_list ap;
    if (*o >= cap)
        return -1;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *o, cap - *o, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - *o)
        return -1;
    *o += (size_t)n;
    return 0;
}

int sh_stat_json(const sh_stat_hist *h, int64_t now, char *buf, size_t cap)
{
    size_t o = 0;
    if (!h || !buf || !cap)
        return -1;
    buf[0] = '\0';
    if (put(buf, cap, &o, "{\"v\":1,\"now\":%lld,\"step\":%d,\"h\":[", (long long)now,
                SH_STAT_PERIOD_S))
        return -1;
    for (int i = 0; i < h->count; i++) {
        const sh_stat_hour *x = &h->h[i];
        long                g = x->n ? (long)(x->ghs / x->n + 0.5) : 0;
        long                w = x->n ? (long)(x->w * 10 / x->n + 0.5) : 0;
        if (put(buf, cap, &o, "%s[%lld,%d,%ld,%ld,%ld,%d,%d,%ld]", i ? "," : "", (long long)x->t,
                    x->n, g, w, (long)(x->wh * 10 + 0.5), x->tmax, x->sec,
                    (long)(sh_stat_pool_ghs(x) + 0.5)))
            return -1;
    }
    if (put(buf, cap, &o, "]"))
        return -1;
    if (h->dcount) { /* 0.8.12 */
        if (put(buf, cap, &o, ",\"d\":["))
            return -1;
        for (int i = 0; i < h->dcount; i++)
            if (put(buf, cap, &o, "%s[%lld,%ld,%d]", i ? "," : "", (long long)h->d[i].t,
                        (long)(h->d[i].wh * 10 + 0.5), h->d[i].starts))
                return -1;
        if (put(buf, cap, &o, "]"))
            return -1;
    }
    return put(buf, cap, &o, "}\n");
}

int sh_stat_parse(const char *text, sh_stat_hist *h)
{
    sh_stat_hist r;
    const char  *p;
    if (!text || !h || strncmp(text, "{\"v\":1,", 7) || !(p = strstr(text, "\"h\":[")))
        return -1;
    memset(&r, 0, sizeof r);
    p += 5;
    while (*p == '[') {
        long long t;
        int       n, tmax, used = 0, sec = 0;
        long      g, w, wh, pg           = 0;
        /* 0.8.8: 8 numbers; a file of 0.8.7 has 6 */
        if (sscanf(p, "[%lld,%d,%ld,%ld,%ld,%d,%d,%ld]%n", &t, &n, &g, &w, &wh, &tmax, &sec, &pg,
                    &used) != 8 ||
                !used) {
            used = 0;
            sec  = 0;
            pg   = 0;
            if (sscanf(p, "[%lld,%d,%ld,%ld,%ld,%d]%n", &t, &n, &g, &w, &wh, &tmax, &used) != 6)
                return -1;
        }
        if (!used || r.count >= SH_STAT_HOURS || t <= 0 || n < 0 || n > 100000 || g < 0 || w < 0 ||
                wh < 0 || sec < 0 || pg < 0 || (r.count && t <= r.h[r.count - 1].t))
            return -1;
        sh_stat_hour *x = &r.h[r.count++];
        x->t            = t;
        x->n            = n;
        x->ghs          = (double)g * n; /* averages back to sums */
        x->w            = (double)w * n / 10.0;
        x->wh           = wh / 10.0;
        x->tmax         = tmax;
        x->sec          = sec;
        x->da           = (double)pg * 1e9 * sec / 4294967296.0; /* GH/s back to difficulty */
        p += used;
        if (*p == ',')
            p++;
    }
    if (*p != ']')
        return -1;
    p++;
    if (!strncmp(p, ",\"d\":[", 6)) { /* 0.8.12: days; a file without them has none */
        p += 6;
        while (*p == '[') {
            long long t;
            long      wh;
            int       st, used = 0;
            if (sscanf(p, "[%lld,%ld,%d]%n", &t, &wh, &st, &used) != 3 || !used || t <= 0 ||
                    wh < 0 || st < 0 || st > 100000 || r.dcount >= SH_STAT_DAYS ||
                    (r.dcount && t <= r.d[r.dcount - 1].t))
                return -1;
            sh_stat_day *x = &r.d[r.dcount++];
            x->t           = t;
            x->wh          = wh / 10.0;
            x->starts      = st;
            p += used;
            if (*p == ',')
                p++;
        }
        if (*p != ']')
            return -1;
        p++;
    }
    if (*p != '}')
        return -1;
    *h = r;
    return 0;
}

static int addr_char(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

int sh_stat_ckpool_path(const char *url, const char *user, char *path, size_t cap)
{
    const char *h, *e;
    size_t      n = 0;
    if (!url || !user || !path || !cap)
        return -1;
    h = strstr(url, "://");
    h = h ? h + 3 : url;
    e = h + strcspn(h, ":/");
    /* the host must end in ckpool.org (stratum.ckpool.org, eusolo.ckpool.org, ...) */
    if (e - h < 10 || strncmp(e - 10, "ckpool.org", 10) || (e - h > 10 && e[-11] != '.'))
        return -1;
    while (addr_char(user[n]))
        n++;
    if (n < 14 || n > 90 || (user[n] && user[n] != '.'))
        return -1;
    if ((size_t)snprintf(path, cap, "/users/%.*s", (int)n, user) >= cap)
        return -1;
    return 0;
}

/* one JSON object: '{' ... '}', braces balanced outside strings, no control characters */
static int json_object(const char *b, size_t n)
{
    int depth = 0, str = 0, esc = 0;
    if (!n || b[0] != '{')
        return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)b[i];
        if (c < 0x20 && c != '\t' && c != '\n' && c != '\r')
            return 0;
        if (str) {
            if (esc)
                esc = 0;
            else if (c == '\\')
                esc = 1;
            else if (c == '"')
                str = 0;
            if (c == '\n' || c == '\r')
                return 0;
            continue;
        }
        if (c == '"')
            str = 1;
        else if (c == '{' || c == '[')
            depth++;
        else if (c == '}' || c == ']') {
            if (--depth < 0)
                return 0;
            if (!depth && i + 1 != n)
                return 0; /* something after the object */
        }
    }
    return depth == 0 && !str;
}

int sh_stat_http_body(const char *resp, size_t len, const char **body, size_t *blen, int *code)
{
    int c = 0;
    if (code)
        *code = 0;
    if (!resp || len < 12 || strncmp(resp, "HTTP/1.", 7) || sscanf(resp + 8, " %d", &c) != 1)
        return -1;
    if (code)
        *code = c;
    if (c != 200)
        return -2;
    const char *b = NULL;
    for (size_t i = 0; i + 3 < len; i++)
        if (!memcmp(resp + i, "\r\n\r\n", 4)) {
            b = resp + i + 4;
            break;
        }
    if (!b)
        return -1;
    size_t n = len - (size_t)(b - resp);
    while (n && (*b == ' ' || *b == '\t' || *b == '\r' || *b == '\n'))
        b++, n--;
    while (n && (b[n - 1] == ' ' || b[n - 1] == '\t' || b[n - 1] == '\r' || b[n - 1] == '\n'))
        n--;
    if (n > SH_STAT_BODY_MAX || !json_object(b, n))
        return -3;
    if (body)
        *body = b;
    if (blen)
        *blen = n;
    return 0;
}

int sh_stat_ckpool_host(const char *host)
{
    static const char dom[] = "ckpool.org";
    size_t            n = host ? strlen(host) : 0, d = sizeof dom - 1;
    if (n < d || n > 63)
        return 0;
    for (size_t i = 0; i < n; i++) {
        char c = host[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.'))
            return 0;
        if (c == '.' && (i == 0 || host[i - 1] == '.'))
            return 0;
    }
    if (strcmp(host + n - d, dom))
        return 0;
    return n == d || host[n - d - 1] == '.';
}

int sh_stat_redirect(const char *resp, size_t len, char *host, size_t hcap, char *path, size_t pcap)
{
    int c = 0;
    if (!resp || !host || !path || !hcap || !pcap)
        return -1;
    host[0] = path[0] = '\0';
    if (len < 12 || strncmp(resp, "HTTP/1.", 7) || sscanf(resp + 8, " %d", &c) != 1 ||
            (c != 301 && c != 302 && c != 307 && c != 308))
        return -1;
    /* the headers only: up to the empty line */
    size_t hend = len;
    for (size_t i = 0; i + 3 < len; i++)
        if (!memcmp(resp + i, "\r\n\r\n", 4)) {
            hend = i;
            break;
        }
    for (size_t i = 0; i < hend; i++) {
        if (resp[i] != '\n' || hend - i < 10 || strncasecmp(resp + i + 1, "Location:", 9))
            continue;
        const char *v = resp + i + 10;
        while (v < resp + hend && (*v == ' ' || *v == '\t'))
            v++;
        const char *e = v;
        while (e < resp + hend && *e != '\r' && *e != '\n')
            e++;
        if (e - v < 9 || strncmp(v, "https://", 8))
            return -1;
        const char *h = v + 8, *s = h;
        while (s < e && *s != '/')
            s++;
        size_t hn = (size_t)(s - h), pn = (size_t)(e - s);
        if (!hn || hn >= hcap || !pn || pn >= pcap)
            return -1;
        memcpy(host, h, hn);
        host[hn] = '\0';
        for (size_t k = 0; k < pn; k++) {
            char ch = s[k];
            if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || strchr("/._-~%", ch))) {
                host[0] = '\0';
                return -1;
            }
        }
        if (!sh_stat_ckpool_host(host)) {
            host[0] = '\0';
            return -1;
        }
        memcpy(path, s, pn);
        path[pn] = '\0';
        return 0;
    }
    return -1;
}

int sh_stat_worker(const char *user, char *out, size_t cap)
{
    size_t n = 0;
    if (!user || !out || !cap)
        return -1;
    out[0] = '\0';
    for (; user[n]; n++)
        if (!addr_char(user[n]) && user[n] != '.' && user[n] != '_' && user[n] != '-')
            return -1;
    if (!n || n > 95 || n >= cap)
        return -1;
    memcpy(out, user, n + 1);
    return 0;
}

int sh_stat_pool_json(const char *host, const char *user, const char *worker, int64_t at,
        int64_t try_t, const char *err, const char *data, size_t dlen, char *buf, size_t cap)
{
    size_t o = 0;
    if (!buf || !cap)
        return -1;
    buf[0] = '\0';
    if (put(buf, cap, &o,
                "{\"v\":1,\"host\":\"%s\",\"user\":\"%s\",\"worker\":\"%s\",\"at\":%lld,"
                "\"try\":%lld,\"err\":\"%s\",\"data\":",
                host ? host : "", user ? user : "", worker ? worker : "", (long long)at,
                (long long)try_t, err ? err : ""))
        return -1;
    if (data && dlen && json_object(data, dlen)) {
        if (o + dlen >= cap)
            return -1;
        memcpy(buf + o, data, dlen);
        o += dlen;
        buf[o] = '\0';
    } else if (put(buf, cap, &o, "null"))
        return -1;
    return put(buf, cap, &o, "}\n");
}
