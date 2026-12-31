// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the diary of the Nano: sums, alerts that last
 * and the files (1.0.2, krok 211, ADR-0079). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Deník Nana: součty za minutu, výstrahy, které trvají, a soubory na flash.
 */
#include "sh_diary.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#define CLOCK_SET 1767225600L /* 1. 1. 2026, as SH_HEALTH_CLOCK_OK */

void sh_diary_add(sh_diary_acc *a, const sh_diary_now *n)
{
    if (!a->n++) {
        a->vin_min  = 0;
        a->wifi_min = -1;
    }
    a->ths += n->ths_x100;
    if (n->tmax > a->tmax)
        a->tmax = n->tmax;
    if (n->wifi_q >= 0 && (a->wifi_min < 0 || n->wifi_q < a->wifi_min))
        a->wifi_min = n->wifi_q;
    if (n->w < 0)
        return;
    a->pn++;
    a->w += n->w;
    if (n->w > a->w_max)
        a->w_max = n->w;
    if (n->vin_mv > 0 && (!a->vin_min || n->vin_mv < a->vin_min))
        a->vin_min = n->vin_mv;
    a->rail  = n->rail;
    a->pll   = n->pll;
    a->fan   = n->fan;
    a->state = n->state;
}

int sh_diary_err(const sh_light_in *in)
{
    uint64_t p = 0, f = 0;
    for (int i = 0; i < in->chips && i < SH_LIGHT_CHIPS; i++) {
        p += in->pass[i];
        f += in->fail[i];
    }
    return p + f ? (int)(f * 10000u / (p + f)) : -1;
}

static int has(const sh_light_keys *k, const char *key)
{
    for (int i = 0; k && i < k->n; i++)
        if (!strcmp(k->k[i], key))
            return 1;
    return 0;
}

static void alert_seen(sh_diary_alerts *d, const char *key)
{
    int slot = -1;
    for (size_t i = 0; i < sizeof d->a / sizeof d->a[0]; i++) {
        if (!strcmp(d->a[i].k, key))
            return;
        if (slot < 0 && !d->a[i].k[0])
            slot = (int)i;
    }
    if (slot >= 0) /* not said yet: marked by the leading \001 */
        snprintf(d->a[slot].k, sizeof d->a[slot].k, "\001%s", key);
}

/* krok 232: every alert when it comes and when it goes, at once */
int sh_diary_alert(sh_diary_alerts *d, const sh_light_keys *warn, const sh_light_keys *caut,
        uint64_t now_ms, const char **kind, char *key, size_t cap)
{
    (void)now_ms;
    for (int l = 0; l < 2; l++) {
        const sh_light_keys *s = l ? caut : warn;
        for (int i = 0; i < s->n; i++) {
            int known = 0;
            for (size_t a = 0; a < sizeof d->a / sizeof d->a[0] && !known; a++)
                known = !strcmp(d->a[a].k + (d->a[a].k[0] == '\001'), s->k[i]);
            if (!known)
                alert_seen(d, s->k[i]);
        }
    }
    for (size_t i = 0; i < sizeof d->a / sizeof d->a[0]; i++) {
        if (!d->a[i].k[0])
            continue;
        int         fresh = d->a[i].k[0] == '\001';
        const char *name  = d->a[i].k + fresh;
        int         w = has(warn, name), lit = w || has(caut, name);
        if (fresh) {
            snprintf(key, cap, "%s", name);
            memmove(d->a[i].k, d->a[i].k + 1, strlen(d->a[i].k));
            *kind = w ? "warn" : "caut";
            return 1;
        }
        if (!lit) {
            snprintf(key, cap, "%s", name);
            d->a[i].k[0] = '\0';
            *kind        = "ok";
            return 1;
        }
    }
    return 0;
}

void sh_diary_clean(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    for (; in && *in && n + 1 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        out[n++]        = c < 0x20 || c >= 0x7f || strchr(";,\"\\|", c) ? ' ' : (char)c;
    }
    if (cap)
        out[n] = '\0';
}

static long number(const char *name)
{
    size_t pre = strlen(SH_DIARY_NAME);
    char  *end;
    if (strncmp(name, SH_DIARY_NAME, pre) != 0)
        return -1;
    long n = strtol(name + pre, &end, 10);
    return n > 0 && end != name + pre && !strcmp(end, ".csv") ? n : -1;
}

int sh_diary_range(long *first, long *last)
{
    int  n = 0;
    DIR *d = opendir(SH_DIARY_DIR);
    *first = *last = 0;
    if (!d)
        return 0;
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        long k = number(e->d_name);
        if (k < 0)
            continue;
        if (!n || k < *first)
            *first = k;
        if (!n || k > *last)
            *last = k;
        n++;
    }
    closedir(d);
    return n;
}

static void name_of(char *p, size_t cap, long n)
{
    snprintf(p, cap, "%s/" SH_DIARY_NAME "%ld.csv", SH_DIARY_DIR, n);
}

/* the oldest files away, less of them when the flash is getting full */
static void trim(void)
{
    struct statvfs v;
    long           first, last;
    int            keep = SH_DIARY_KEEP, n = sh_diary_range(&first, &last);
    if (statvfs(SH_DIARY_DIR, &v) == 0 &&
            (long long)v.f_bavail * (long long)v.f_frsize < SH_DIARY_FREE)
        keep = SH_DIARY_LOW;
    while (n > keep) {
        char p[160];
        name_of(p, sizeof p, first);
        if (unlink(p) != 0)
            return;
        n = sh_diary_range(&first, &last);
    }
}

static const char *boot_id(void)
{
    static char id[9];
    if (!id[0]) {
        FILE *f = fopen("/proc/sys/kernel/random/boot_id", "re");
        if (!f || fread(id, 1, 8, f) != 8)
            snprintf(id, sizeof id, "0");
        id[8] = '\0';
        if (f)
            fclose(f);
    }
    return id;
}

static int put_line(char *line, size_t cap, char kind, const char *rest)
{
    struct timespec up = { 0, 0 };
    long long       t  = (long long)time(NULL);
    clock_gettime(CLOCK_BOOTTIME, &up);
    int len = snprintf(line, cap, "%c;%s;%lld;%ld;%s\n", kind, boot_id(), t >= CLOCK_SET ? t : 0,
            (long)up.tv_sec, rest);
    return len < 0 || (size_t)len >= cap ? -1 : len;
}

/* whole lines, at most a few kB: one write, one sync */
static int put_text(const char *text, int len)
{
    char        p[160];
    struct stat st;
    long        first, last;
    if (!sh_diary_range(&first, &last))
        last = 1;
    name_of(p, sizeof p, last);
    int fresh = 0;
    if (stat(p, &st) == 0 && st.st_size + len > SH_DIARY_SEG) {
        name_of(p, sizeof p, last + 1);
        fresh = 1;
    }
    int fd = open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    int ok = write(fd, text, (size_t)len) == len; /* one write: two processes do not mix lines */
    ok     = fdatasync(fd) == 0 && ok;
    ok     = close(fd) == 0 && ok;
    if (fresh)
        trim();
    return ok ? 0 : -1;
}

int sh_diary_put(char kind, const char *rest)
{
    char line[SH_DIARY_LINE];
    int  len = put_line(line, sizeof line, kind, rest);
    return len < 0 ? -1 : put_text(line, len);
}

int sh_diary_event(const char *kind, const char *detail)
{
    char d[128], rest[170];
    sh_diary_clean(detail ? detail : "", d, sizeof d);
    snprintf(rest, sizeof rest, "%s;%s", kind, d);
    return sh_diary_put('E', rest);
}

/* a message stays readable: commas, quotes and dashes as they are, only the field and line marks
 * out; a long run of letters and digits (a wallet address, a key) is not kept */
static void note_clean(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    while (in && *in && n + 4 < cap) {
        size_t k = 0;
        while (isalnum((unsigned char)in[k]))
            k++;
        if (k >= 26) {
            memcpy(out + n, "...", 3);
            n += 3;
            in += k;
            continue;
        }
        if (k) {
            if (n + k + 1 >= cap)
                break;
            memcpy(out + n, in, k);
            n += k;
            in += k;
            continue;
        }
        unsigned char c = (unsigned char)*in++;
        out[n++]        = c < 0x20 || c == ';' || c == 0x7f ? ' ' : (char)c;
    }
    out[n] = '\0';
}

static pthread_mutex_t g_nm   = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_new  = PTHREAD_COND_INITIALIZER;
static pthread_cond_t  g_gone = PTHREAD_COND_INITIALIZER;
static char            g_q[SH_DIARY_NOTES][SH_DIARY_NOTE_CAP];
static unsigned        g_head, g_tail, g_lost;
static int             g_thread, g_writing;

static int detached(void *(*run)(void *))
{
    pthread_t      th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    int ok = pthread_create(&th, &at, run, NULL) == 0;
    pthread_attr_destroy(&at);
    return ok;
}

static void write_note(const char *t)
{
    char rest[SH_DIARY_NOTE_CAP + 8];
    snprintf(rest, sizeof rest, "msg;%s", t);
    (void)sh_diary_put('E', rest);
}

static void *note_thread(void *arg)
{
    char t[SH_DIARY_NOTE_CAP];
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_nm);
        g_writing = 0;
        while (g_head == g_tail) {
            pthread_cond_broadcast(&g_gone);
            pthread_cond_wait(&g_new, &g_nm);
        }
        memcpy(t, g_q[g_tail % SH_DIARY_NOTES], sizeof t);
        g_tail++;
        g_writing     = 1;
        unsigned lost = g_lost;
        g_lost        = 0;
        pthread_mutex_unlock(&g_nm);
        if (lost) {
            char m[64];
            snprintf(m, sizeof m, "SolarHash diary: %u messages came too fast and are lost", lost);
            write_note(m);
        }
        write_note(t);
    }
    return NULL;
}

void sh_diary_note(const char *text)
{
    char t[SH_DIARY_NOTE_CAP];
    if (!text || strncmp(text, "SolarHash", 9) != 0)
        return;
    note_clean(text, t, sizeof t);
    pthread_mutex_lock(&g_nm);
    if (g_head - g_tail >= SH_DIARY_NOTES) {
        g_lost++;
    } else {
        memcpy(g_q[g_head % SH_DIARY_NOTES], t, sizeof t);
        g_head++;
        if (!g_thread)
            g_thread = detached(note_thread);
        pthread_cond_signal(&g_new);
    }
    pthread_mutex_unlock(&g_nm);
}

void sh_diary_flush(void)
{
    pthread_mutex_lock(&g_nm);
    while (g_thread && (g_head != g_tail || g_writing))
        pthread_cond_wait(&g_gone, &g_nm);
    pthread_mutex_unlock(&g_nm);
}

/* krok 241 (Libor 30. 12. 22:00: "tyhle zprávy jsem chtěl odstranit"): an open page of the Nano
 * reads its data, the web server logs every read. What the owner changes is there as kind "set" */
static int page_read(const char *p)
{
    const char *m = strstr(p, "miner_web: ");
    if (!m)
        return 0;
    m += strlen("miner_web: ");
    return (!strncmp(m, "REST sh-", 8) && strstr(m, " requested from /api/")) ||
            (!strncmp(m, "file sh-", 8) && strstr(m, " downloaded from the web page"));
}

/* "[2026-12-29 10:00:00.000] [OP] mm_miner: text" -> "[OP] mm_miner: text"; 0 = not to be kept */
static int log_line(const char *line, char *out, size_t cap)
{
    const char *p = line;
    if (*p == '[' && p[1] >= '0' && p[1] <= '9') {
        const char *e = strchr(p, ']');
        if (e)
            p = e[1] == ' ' ? e + 2 : e + 1;
    }
    const char *m = strstr(p, ": ");
    if (!*p || (m && !strncmp(m + 2, "SolarHash", 9))) /* ours is there already */
        return 0;
    if (page_read(p))
        return 0;
    char        t[SH_DIARY_NOTE_CAP];
    const char *s = strstr(p, "workerpassword is "); /* Canaan's setpool */
    if (s)
        snprintf(t, sizeof t, "%.*s***", (int)(s - p) + 18, p);
    else if (strstr(p, "mining.authorize") && strchr(p, '{')) /* the request has the password */
        return 0;
    else
        snprintf(t, sizeof t, "%.*s", (int)sizeof t - 1, p);
    note_clean(t, out, cap);
    return 1;
}

/* the lines copied in one pass go to the flash together (fewer writes of the NAND) */
typedef struct {
    char text[4096];
    int  len, kept;
} batch;

static void batch_out(batch *b)
{
    if (b->len && put_text(b->text, b->len) != 0)
        b->kept = 0;
    b->len = 0;
}

/* whole lines of a log from *off on; *off moves behind the last of them */
static void copy_from(int fd, off_t size, long *off, batch *b)
{
    static char buf[8192];
    while (*off < size) {
        ssize_t n = pread(fd, buf, sizeof buf - 1, *off);
        if (n <= 0)
            return;
        buf[n]     = '\0';
        char *line = buf, *end;
        while ((end = strchr(line, '\n')) != NULL) {
            char t[SH_DIARY_NOTE_CAP], rest[SH_DIARY_NOTE_CAP + 8], out[SH_DIARY_LINE];
            *end = '\0';
            if (log_line(line, t, sizeof t)) {
                snprintf(rest, sizeof rest, "log;%s", t);
                int len = put_line(out, sizeof out, 'E', rest);
                if (len > 0) {
                    if (b->len + len > (int)sizeof b->text)
                        batch_out(b);
                    memcpy(b->text + b->len, out, (size_t)len);
                    b->len += len;
                    b->kept++;
                }
            }
            line = end + 1;
        }
        if (line == buf) {
            if ((size_t)n < sizeof buf - 1)
                return; /* the line is not finished yet */
            line = buf + n;
        }
        *off += line - buf;
    }
}

int sh_diary_tail(const char *path)
{
    unsigned long ino = 0;
    long          off = 0;
    struct stat   st;
    FILE         *f = fopen(SH_DIARY_TAIL_FILE, "re");
    if (f) {
        if (fscanf(f, "%lu %ld", &ino, &off) != 2)
            ino = 0, off = 0;
        fclose(f);
    }
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    if (fstat(fd, &st) != 0) {
        close(fd);
        return 0;
    }
    static batch b;
    b.len = b.kept = 0;
    if (ino && ((unsigned long)st.st_ino != ino || st.st_size < off)) {
        /* cut by the log rotation (copy to .1, then empty): the rest is in .1 */
        char        old[200];
        struct stat o;
        snprintf(old, sizeof old, "%s.1", path);
        int ofd = open(old, O_RDONLY | O_CLOEXEC);
        if (ofd >= 0) {
            if (fstat(ofd, &o) == 0)
                copy_from(ofd, o.st_size, &off, &b);
            close(ofd);
        }
        off = 0;
    }
    long was = off;
    copy_from(fd, st.st_size, &off, &b);
    batch_out(&b);
    close(fd);
    if (off != was || (unsigned long)st.st_ino != ino) {
        f = fopen(SH_DIARY_TAIL_FILE, "we");
        if (f) {
            fprintf(f, "%lu %ld\n", (unsigned long)st.st_ino, off);
            fclose(f);
        }
    }
    return b.kept;
}

static void *tail_thread(void *arg)
{
    (void)arg;
    for (;;) {
        const char *p = SH_DIARY_MAIN_LOG;
#ifdef SH_DIARY_MAIN_LOG2
        struct stat st;
        if (stat(p, &st) != 0)
            p = SH_DIARY_MAIN_LOG2;
#endif
        (void)sh_diary_tail(p);
        usleep(SH_DIARY_TAIL_MS * 1000);
    }
    return NULL;
}

void sh_diary_tail_start(void)
{
    static int on;
    if (!on)
        on = detached(tail_thread);
}
