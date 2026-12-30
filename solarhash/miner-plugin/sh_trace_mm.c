// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – detailed trace writer in mm_miner (ADR-0057).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Vlákno podrobného záznamu: čte vstupní měřič po 100 ms (jen čtení), každou vteřinu zapíše
 *     řádek a zprávy jádra na flash; po neplánovaném restartu záznam uchová.
 *
 * Only reads the input meter (INA226); it changes nothing on the board.
 */
#include "sh_trace.h"

#include "boardconf.h"
#include "i2c_dev.h"
#include "mm_telem.h"
#include "osif.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

#define INA_ADDR  0x40 /* input meter, as hal/platform/linux/psu_dcdc_pd.c */
#define INA_BUSV  0x02 /* 1.25 mV per bit */
#define INA_CUR   0x04 /* 0.3662 mA per bit (ADR-0073) */
#define TEXT_CAP  (64 * 1024)
#define BOOT_WEB  0x02u /* MC_BOOTBY_WEB, _API, _UPGRADE: restarts somebody asked for */
#define BOOT_API  0x03u
#define BOOT_UPGR 0x0Du
#define PATH_CAP  160

static int          g_fd = -1, g_kmsg = -1, g_lines, g_started;
static sh_trace_acc g_acc;
static uint64_t     g_line_ms;
/* 0.8.44 (Libor 23. 12. 12:57: the flash must not wear out): lines waiting for the flash */
static char     g_buf[16 * 1024];
static size_t   g_len;
static uint64_t g_flush_ms;
static int      g_thin;

static void path_of(char *p, const char *name)
{
    snprintf(p, PATH_CAP, "%s/%s", SH_TRACE_DIR, name);
}

/* appends the whole file to text, returns the new length */
static size_t slurp(const char *name, char *text, size_t len, size_t cap)
{
    char p[PATH_CAP];
    path_of(p, name);
    FILE *f = fopen(p, "re");
    if (f) {
        len += fread(text + len, 1, cap - 1 - len, f);
        fclose(f);
    }
    text[len] = '\0';
    return len;
}

static void flush_lines(uint64_t now_ms)
{
    if (g_fd >= 0 && g_len) {
        if (write(g_fd, g_buf, g_len) < 0)
            g_lines = SH_TRACE_ROTATE; /* try a fresh file at the next line */
        (void)fdatasync(g_fd);
    }
    g_len      = 0;
    g_flush_ms = now_ms;
}

static void put(const char *line)
{
    size_t l = strlen(line);
    if (g_len + l > sizeof g_buf)
        return;
    memcpy(g_buf + g_len, line, l);
    g_len += l;
    g_lines++;
}

/* 1.0.3 (Libor 27. 12.: "neukazuje datum a čas"): a run that ended before the clock was set has no
 * time of its own. The Nano keeps no clock without power, so what can be said is when it came up
 * again: added to the record of this start once the clock is set */
#define SEEN_CLOCK_OK 1750000000LL
static char g_seen[PATH_CAP]; /* the record written at this start, "" = done */

static void seen(uint64_t now_ms)
{
    long long t = (long long)time(NULL);
    if (!g_seen[0] || t <= SEEN_CLOCK_OK)
        return;
    FILE *f = fopen(g_seen, "ae");
    if (f) {
        fprintf(f, "B;%lld\n", t - (long long)(now_ms / 1000));
        fclose(f);
    }
    g_seen[0] = '\0';
}

/* no crash for SH_TRACE_THIN_S, neither in the records nor since this start */
static int thin(long long t, uint64_t now_ms)
{
    long long id = 0;
    if (sh_trace_list(SH_TRACE_DIR, &id, 1) < 1)
        return now_ms / 1000 >= (uint64_t)SH_TRACE_THIN_S;
    return t - id >= SH_TRACE_THIN_S;
}

static void archive(unsigned reason, unsigned sub)
{
    char *text = malloc(TEXT_CAP);
    if (!text)
        return;
    size_t len = slurp(SH_TRACE_OLD, text, 0, TEXT_CAP);
    slurp(SH_TRACE_CUR, text, len, TEXT_CAP);
    const char *tail = sh_trace_tail(text, SH_TRACE_TAIL);
    long long   last = 0, ids[SH_TRACE_KEEP + 1];
    for (const char *p = tail; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : p) {
        long long t = strtoll(p, NULL, 10); /* 0 on a kernel line */
        if (t > last)
            last = t;
    }
    if (last > 0) {
        int n = sh_trace_list(SH_TRACE_DIR, ids, SH_TRACE_KEEP + 1);
        if (n && last <= ids[0]) /* a clock not set yet: still the newest */
            last = ids[0] + 1;
        char p[PATH_CAP];
        snprintf(p, sizeof p, "%s/" SH_TRACE_CRASH "%lld.csv", SH_TRACE_DIR, last);
        FILE *f = fopen(p, "we");
        if (f) {
            fprintf(f, "BOOT;0x%02X;0x%08X\n%s\n", reason, sub, SH_TRACE_HEAD);
            for (const char *p2 = tail; *p2;) { /* without the head line of the second file */
                const char *e = strchr(p2, '\n');
                size_t      l = e ? (size_t)(e - p2) + 1 : strlen(p2);
                if (*p2 != 't')
                    (void)fwrite(p2, 1, l, f);
                p2 += l;
            }
            fflush(f);
            (void)fsync(fileno(f));
            fclose(f);
            memcpy(g_seen, p, sizeof g_seen);
        } else {
            osif_log(OSIF_LOG_WARN, "SolarHash trace: %s not written", p);
        }
        n = sh_trace_list(SH_TRACE_DIR, ids, SH_TRACE_KEEP + 1);
        if (n > SH_TRACE_KEEP) {
            snprintf(p, sizeof p, "%s/" SH_TRACE_CRASH "%lld.csv", SH_TRACE_DIR, ids[n - 1]);
            (void)unlink(p);
        }
    }
    free(text);
}

static void open_cur(void)
{
    char p[PATH_CAP];
    path_of(p, SH_TRACE_CUR);
    g_fd    = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);
    g_lines = 0;
    if (g_fd < 0)
        osif_log(OSIF_LOG_WARN, "SolarHash trace: %s not opened", p);
    else if (write(g_fd, SH_TRACE_HEAD "\n", sizeof SH_TRACE_HEAD) < 0)
        g_lines = SH_TRACE_ROTATE; /* try a fresh file at the next line */
}

void sh_trace_begin(unsigned boot_reason, unsigned boot_sub)
{
    char cur[PATH_CAP], old[PATH_CAP];
    path_of(cur, SH_TRACE_CUR);
    path_of(old, SH_TRACE_OLD);
    g_seen[0] = '\0';
    if (boot_reason != BOOT_WEB && boot_reason != BOOT_API && boot_reason != BOOT_UPGR)
        archive(boot_reason, boot_sub);
    (void)unlink(old);
    if (g_fd >= 0)
        close(g_fd);
    open_cur();
    if (g_kmsg >= 0)
        close(g_kmsg);
    g_kmsg = open(SH_TRACE_KMSG, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (g_kmsg >= 0)
        (void)lseek(g_kmsg, 0, SEEK_END);
    memset(&g_acc, 0, sizeof g_acc);
    g_line_ms = 0;
    g_len     = 0;
    g_thin    = 0; /* every start is watched closely */
}

static void sample(void)
{
    uint8_t v[2], c[2];
    if (i2c_read(I2C_PD, INA_ADDR, INA_BUSV, v, 2) != 0 ||
            i2c_read(I2C_PD, INA_ADDR, INA_CUR, c, 2) != 0)
        return;
    int bus = (v[0] << 8) | v[1], cur = (c[0] << 8) | c[1];
    sh_trace_add(&g_acc, bus * 5 / 4, (cur & 0x8000) ? 0 : (int)(cur * 0.3662 + 0.5));
}

static long first_number(const char *path, const char *key, double scale)
{
    char  line[96];
    long  v = -1;
    FILE *f = fopen(path, "re");
    if (!f)
        return -1;
    while (fgets(line, sizeof line, f))
        if (!key || !strncmp(line, key, strlen(key))) {
            v = (long)(strtod(line + (key ? strlen(key) : 0), NULL) * scale);
            break;
        }
    fclose(f);
    return v;
}

static void fill(sh_trace_rec *r, uint64_t now_ms)
{
    char       line[96] = "";
    mm_telem_t t;
    memset(r, 0, sizeof *r);
    r->t    = (long long)time(NULL);
    r->up   = (long)(now_ms / 1000);
    r->a    = g_acc;
    r->age  = -1;
    FILE *f = fopen(SH_BBOX_NOW, "re");
    if (f) {
        if (fgets(line, sizeof line, f) && sh_bbox_parse_line(line, &r->tick) == 0)
            r->age = (long)(r->t - r->tick.t);
        fclose(f);
    }
    mm_telem_get(&t);
    if (!r->tick.pll) /* no fixed base (factory, a profile with freq 0): what the chips run at */
        r->tick.pll = mm_telem_real_freq(&t);
    r->ghs       = (int)t.ghs_spd;
    r->mem_kb    = first_number("/proc/meminfo", "MemAvailable:", 1.0);
    r->load_x100 = (int)first_number("/proc/loadavg", NULL, 100.0);
}

/* appends the new kernel messages; returns 1 when something was written */
static int kernel_lines(long long t)
{
    char raw[512], out[128];
    int  wrote = 0;
    for (int i = 0; g_kmsg >= 0 && i < 64 && wrote < SH_TRACE_KMSG_LINES; i++) {
        ssize_t n = read(g_kmsg, raw, sizeof raw - 1); /* one record a read */
        if (n <= 0)
            break;
        raw[n] = '\0';
        if (sh_trace_kmsg(raw, t, out, sizeof out)) {
            put(out);
            wrote++;
        }
    }
    return wrote > 0;
}

void sh_trace_step(uint64_t now_ms)
{
    sh_trace_rec r;
    char         line[SH_TRACE_LINE_CAP];
    sample();
    seen(now_ms);
    if (g_line_ms && now_ms - g_line_ms < SH_TRACE_LINE_MS)
        return;
    g_line_ms = now_ms;
    if (g_fd < 0 || g_lines >= SH_TRACE_ROTATE) {
        char cur[PATH_CAP], old[PATH_CAP];
        path_of(cur, SH_TRACE_CUR);
        path_of(old, SH_TRACE_OLD);
        if (g_fd >= 0) {
            flush_lines(now_ms);
            close(g_fd);
            (void)rename(cur, old);
        }
        open_cur();
        g_thin = thin((long long)time(NULL), now_ms); /* asked every 5 min */
        if (g_fd < 0)
            return;
    }
    fill(&r, now_ms);
    memset(&g_acc, 0, sizeof g_acc);
    if (sh_trace_line(&r, line, sizeof line) == 0)
        put(line);
    int msg = kernel_lines(r.t); /* a kernel warning may be the last thing: at once */
    if (!g_thin || msg || now_ms - g_flush_ms >= SH_TRACE_THIN_MS ||
            g_len > sizeof g_buf - 5 * SH_TRACE_LINE_CAP)
        flush_lines(now_ms);
}

static void *writer(void *arg)
{
    (void)arg;
    for (;;) {
        sh_trace_step(osif_now_ms());
        usleep(SH_TRACE_SAMPLE_MS * 1000);
    }
    return NULL;
}

void sh_trace_tick(unsigned boot_reason, unsigned boot_sub)
{
    pthread_t th;
    if (g_started)
        return;
    g_started = 1;
    sh_trace_begin(boot_reason, boot_sub);
    if (SH_TRACE_THREAD && pthread_create(&th, NULL, writer, NULL) == 0)
        (void)pthread_detach(th);
    else if (SH_TRACE_THREAD)
        osif_log(OSIF_LOG_WARN, "SolarHash trace: writer not started");
}
