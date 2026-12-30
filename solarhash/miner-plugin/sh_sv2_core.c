// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – runs sh-sv2 for the sessions with Stratum V2
 * pools, in core_miner (ADR-0072, sh_sv2.h). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Spouští program sh-sv2 pro spojení s poolem Stratum V2, hlídá ho podle toho, co hlásí,
 *     a ukončí ho i tehdy, když pool přestane odpovídat. Jednou za minutu změří síťovou odezvu
 *     poolu (čas otevření spojení). Příkaz sh-sv2 řekne stav.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* pipe2 */
#endif
#include "api_plugin_cmds.h"
#include "sh_quiet.h"
#include "sh_split.h"
#include "sh_sv2.h"

#include "osif.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

#ifndef SH_SV2_DIAL_MS
#define SH_SV2_DIAL_MS  20000  /* one start of the program until the pool is connected */
#define SH_SV2_CLOCK_MS 45000  /* all starts of one open while the clock may still be wrong */
#define SH_SV2_BOOT_MS  180000 /* that long after the power came on */
#define SH_SV2_AGAIN_MS 3000   /* between them */
#define SH_SV2_SHARE_MS 180000 /* a share without an answer and nothing else heard */
#define SH_SV2_QUIET_MS 600000 /* nothing heard at all */
#define SH_SV2_KILL_MS  3000   /* asked to end, then killed */
#endif
#ifndef SH_SV2_PING_MS
#define SH_SV2_PING_MS 60000 /* between two measurements of a pool; 0 = none */
#endif
#define SH_SV2_PING_WAIT_MS 5000 /* a pool that does not answer by then has no answer time */
#ifndef SH_SV2_DIR
#define SH_SV2_DIR "/tmp"
#endif

#define LOG_REFUSED 20 /* refused shares written to the log */

typedef struct sv2_run sv2_run;
typedef struct sv2_pool { /* what the page is told; kept between the sessions */
    uint32_t id;
    int      st, why, port;
    unsigned ok, bad;
    char     code[SH_SV2_CODE_CAP];
    uint64_t at; /* last used, ms */
    unsigned ms;      /* the last answer time, 0 = not known */
    int      probing; /* a measurement runs */
    sv2_run *by; /* its run; one that ends late does not change the state */
} sv2_pool;

struct sv2_run {
    int       owned; /* the session has it */
    int       read;  /* its thread runs; the place is free when both ended */
    pid_t     pid;   /* 0 ended */
    int       fd, ready, why;
    uint64_t  heard, sent, closing; /* ms; sent and closing 0 = no */
    sv2_pool *pool;
    uint64_t  ping_at; /* the next measurement, ms */
    int       port;
    char      conf[256], name[SH_SV2_HOST_MAX + 8], host[SH_SV2_HOST_MAX + 1];
    char      last[200]; /* its last error that is none of those known */
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER; /* guards both */
static sv2_run         g_run[SH_SV2_SLOTS];
static sv2_pool        g_pool[SH_SV2_SLOTS];
unsigned               sh_sv2_ping_every = SH_SV2_PING_MS; /* the test sets it */

static const char *const k_why[] = { "ended", "sh-sv2 does not start",
    "the address or the key is not valid", "name resolution", "no answer", "not Stratum V2",
    "the key does not fit (or the clock is wrong)", "the pool refused the worker",
    "the connection ended", "the pool stopped answering" };

static uint64_t now(void)
{
    return (uint64_t)osif_now_ms();
}

/* its place, or the one not used for the longest time */
static sv2_pool *pool_locked(uint32_t id)
{
    sv2_pool *p = NULL;
    for (int i = 0; i < SH_SV2_SLOTS && !p; i++)
        if (g_pool[i].at && g_pool[i].id == id)
            p = &g_pool[i];
    if (!p) {
        for (int i = 0; i < SH_SV2_SLOTS; i++)
            if (!g_pool[i].by && (!p || g_pool[i].at < p->at))
                p = &g_pool[i];
        if (!p)
            return NULL;
        memset(p, 0, sizeof *p);
        p->id = id;
    }
    p->at = now() + 1;
    return p;
}

/* the run r is over: another one of the same pool that goes on is told about now, else it is off.
 * Two overlap when the main session takes a pool whose own thread is just connecting */
static void leave_locked(sv2_pool *p, sv2_run *r, int why)
{
    if (p->by != r)
        return;
    p->by  = NULL;
    p->st  = SH_SV2_OFF;
    p->why = why;
    for (int i = 0; i < SH_SV2_SLOTS; i++) {
        sv2_run *o = &g_run[i];
        if (o == r || o->pool != p || !o->read || o->pid <= 0 || o->closing || o->why)
            continue;
        p->by   = o;
        p->st   = o->ready ? SH_SV2_RUNS : SH_SV2_CONNECTING;
        p->why  = SH_SV2_OK;
        p->port = SH_SV2_LPORT + i;
        return;
    }
}

static void program(char *out, size_t cap)
{
#ifdef SH_SV2_BIN
    snprintf(out, cap, "%s", SH_SV2_BIN);
#else
    ssize_t n = readlink("/proc/self/exe", out, cap - 8);
    char   *s = n > 0 ? (out[n] = '\0', strrchr(out, '/')) : NULL;
    snprintf(s ? s + 1 : out, 8, "sh-sv2");
#endif
}

static int put_conf(const char *path, const char *text)
{
    unlink(path);
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    size_t n  = strlen(text);
    int    ok = write(fd, text, n) == (ssize_t)n;
    return close(fd) == 0 && ok ? 0 : -1;
}

/* only async-signal-safe calls between fork and exec: core_miner has many threads */
static pid_t start(const char *bin, const char *conf, int *out)
{
    static char *const env[] = { "RUST_LOG=info", "NO_COLOR=1", "TOKIO_WORKER_THREADS=1",
        "MALLOC_ARENA_MAX=1", NULL };
    char *const        arg[] = { (char *)bin, "-c", (char *)conf, NULL };
    int                p[2];
    pid_t              me = getpid();
    if (pipe2(p, O_CLOEXEC) != 0)
        return -1;
    pid_t pid = fork();
    if (pid == 0) {
        sigset_t      none;
        int           w = fcntl(p[1], F_DUPFD, 3), nul = open("/dev/null", O_RDONLY);
        struct rlimit no = { 0, 0 };
        prctl(PR_SET_PDEATHSIG, SIGKILL); /* never outlives core_miner */
        setrlimit(RLIMIT_CORE, &no);      /* a fall leaves no memory dump behind */
        if (getppid() != me || w < 0)
            _exit(126);
        dup2(nul, 0);
        dup2(w, 1);
        dup2(w, 2);
        /* 600: when memory runs out, this goes before core_miner */
        int o = open("/proc/self/oom_score_adj", O_WRONLY);
        if (o >= 0 && write(o, "600", 3) != 3)
            close(o);
        if (syscall(SYS_close_range, 3, ~0u, 0) != 0)
            for (int i = 3; i < 1024; i++)
                close(i);
        signal(SIGPIPE, SIG_DFL);
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        execve(bin, arg, env);
        _exit(127);
    }
    close(p[1]);
    if (pid < 0) {
        close(p[0]);
        return -1;
    }
    *out = p[0];
    return pid;
}

static void line(sv2_run *r, const char *text)
{
    sh_sv2_line l;
    int         what = sh_sv2_read(text, &l);
    if (what == SH_SV2_L_NONE) {
        if (strstr(text, "ERROR") || strstr(text, "rror:"))
            snprintf(r->last, sizeof r->last, "%.199s", text); /* only this thread uses it */
        return;
    }
    /* a pool that fails is tried every half a minute: the same reason is written once */
    pthread_mutex_lock(&g_lock);
    int tell = what == SH_SV2_L_FAIL ? r->pool->why != l.why && !r->why
                                     : what == SH_SV2_L_REFUSE && r->pool->bad < LOG_REFUSED;
    if (what != SH_SV2_L_SENT)
        r->heard = now();
    switch (what) {
    case SH_SV2_L_READY:
        r->ready = 1;
        if (r->pool->by == r)
            r->pool->st = SH_SV2_RUNS;
        break;
    case SH_SV2_L_SENT:
        if (!r->sent)
            r->sent = now();
        break;
    case SH_SV2_L_ACCEPT:
        r->sent = 0;
        r->pool->ok += l.n;
        break;
    case SH_SV2_L_REFUSE:
        r->sent = 0;
        r->pool->bad++;
        snprintf(r->pool->code, sizeof r->pool->code, "%s", l.code);
        break;
    case SH_SV2_L_FAIL:
        if (!r->why)
            r->why = l.why;
        if (l.code[0])
            snprintf(r->pool->code, sizeof r->pool->code, "%s", l.code);
        break;
    default:
        if (r->ready && r->pool->by == r) /* a job: it really mines there */
            r->pool->why = SH_SV2_OK;
        break;
    }
    pthread_mutex_unlock(&g_lock);
    if (tell)
        osif_log(OSIF_LOG_WARN, "SolarHash sv2: %s: %.240s", r->name, text);
}

static void watch(sv2_run *r)
{
    pthread_mutex_lock(&g_lock);
    uint64_t t = now();
    if (r->closing) {
        if (t - r->closing > SH_SV2_KILL_MS)
            kill(r->pid, SIGKILL);
    } else if (r->ready) {
        uint64_t from = r->sent > r->heard ? r->sent : r->heard;
        if (r->sent ? t - from > SH_SV2_SHARE_MS : t - r->heard > SH_SV2_QUIET_MS) {
            if (!r->why)
                r->why = SH_SV2_SILENT;
            r->closing = t;
            kill(r->pid, SIGTERM);
        }
    }
    pthread_mutex_unlock(&g_lock);
}

/* The answer time of a pool: how long it takes to open a connection to it (the name is looked up
 * before, that does not count). core_miner itself talks to sh-sv2 at 127.0.0.1 only, so its own
 * ping says nothing about the pool. Nothing is sent, the connection is closed at once. */
unsigned sh_sv2_tcp_ms(const char *host, int port)
{
    struct addrinfo hint = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM }, *list = NULL;
    char            service[12];
    unsigned        ms = 0;
    snprintf(service, sizeof service, "%d", port);
    if (getaddrinfo(host, service, &hint, &list) != 0)
        return 0;
    for (const struct addrinfo *a = list; a && !ms; a = a->ai_next) {
        int s = socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC | SOCK_NONBLOCK, a->ai_protocol);
        if (s < 0)
            continue;
        uint64_t t0 = now();
        int      r  = connect(s, a->ai_addr, a->ai_addrlen);
        if (r != 0 && errno == EINPROGRESS) {
            struct pollfd p   = { .fd = s, .events = POLLOUT };
            int           err = 0;
            socklen_t     len = sizeof err;
            r = poll(&p, 1, SH_SV2_PING_WAIT_MS) == 1 &&
                            getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && !err
                    ? 0
                    : -1;
        }
        if (r == 0) {
            uint64_t d = now() - t0;
            ms         = d ? (unsigned)d : 1;
        }
        close(s);
    }
    freeaddrinfo(list);
    return ms;
}

typedef struct sv2_probe {
    uint32_t id;
    int      port;
    char     host[SH_SV2_HOST_MAX + 1];
} sv2_probe;

/* its own thread: a slow pool must not hold up the messages of sh-sv2 */
static void *probe_thread(void *arg)
{
    sv2_probe *q  = arg;
    unsigned   ms = sh_sv2_tcp_ms(q->host, q->port);
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < SH_SV2_SLOTS; i++)
        if (g_pool[i].at && g_pool[i].id == q->id) {
            g_pool[i].ms      = ms;
            g_pool[i].probing = 0;
        }
    pthread_mutex_unlock(&g_lock);
    free(q);
    return NULL;
}

static void ping(sv2_run *r)
{
    pthread_t  th;
    sv2_probe *q = NULL;
    pthread_mutex_lock(&g_lock);
    uint64_t t = now();
    if (sh_sv2_ping_every && r->ready && !r->closing && r->pool->by == r && !r->pool->probing &&
            t >= r->ping_at && (q = malloc(sizeof *q))) {
        r->ping_at = t + sh_sv2_ping_every;
        q->id      = r->pool->id;
        q->port    = r->port;
        snprintf(q->host, sizeof q->host, "%s", r->host);
        r->pool->probing = 1;
        if (pthread_create(&th, NULL, probe_thread, q) != 0) {
            r->pool->probing = 0;
            free(q);
        } else {
            pthread_detach(th);
        }
    }
    pthread_mutex_unlock(&g_lock);
}

/* one for each run: its messages, its watch, its end */
static void *run_thread(void *arg)
{
    sv2_run *r = arg;
    char     buf[1024];
    size_t   n    = 0;
    int      skip = 0;
    for (;;) {
        struct pollfd p = { .fd = r->fd, .events = POLLIN };
        int           k = poll(&p, 1, 1000);
        if (k > 0) {
            ssize_t got = read(r->fd, buf + n, sizeof buf - 1 - n);
            if (got < 0 && errno == EINTR)
                continue;
            if (got <= 0)
                break;
            n += (size_t)got;
            buf[n]   = '\0';
            char *at = buf, *nl;
            while ((nl = strchr(at, '\n'))) {
                *nl = '\0';
                if (!skip)
                    line(r, at);
                skip = 0;
                at   = nl + 1;
            }
            n -= (size_t)(at - buf);
            memmove(buf, at, n + 1);
            if (n == sizeof buf - 1) { /* what matters stands at the beginning of a long line */
                if (!skip)
                    line(r, buf);
                skip = 1;
                n    = 0;
            }
        }
        watch(r);
        ping(r);
    }
    int st = 0;
    for (int i = 0;; i++) { /* it closed its output: it ended or ends now */
        pthread_mutex_lock(&g_lock);
        pid_t e = waitpid(r->pid, &st, WNOHANG);
        if (e == 0 && i == 60)
            kill(r->pid, SIGKILL);
        if (e != 0)
            break; /* with the lock */
        pthread_mutex_unlock(&g_lock);
        usleep(50000);
    }
    if (!r->why && !r->closing)
        r->why = !r->ready ? SH_SV2_NO_PROGRAM : SH_SV2_ENDED;
    r->pid   = 0;
    int why  = r->why;
    int news = !why || r->pool->why != why;
    if (news && why == SH_SV2_NO_PROGRAM)
        osif_log(OSIF_LOG_WARN, "SolarHash sv2: exit %d: %s",
                WIFEXITED(st) ? WEXITSTATUS(st) : -WTERMSIG(st),
                r->last[0] ? r->last : "no message");
    leave_locked(r->pool, r, why);
    close(r->fd);
    unlink(r->conf);
    char name[sizeof r->name];
    snprintf(name, sizeof name, "%s", r->name);
    r->read = 0;
    pthread_mutex_unlock(&g_lock);
    if (news)
        osif_log(why ? OSIF_LOG_WARN : OSIF_LOG_INFO, "SolarHash sv2: %s: %s", name, k_why[why]);
    return NULL;
}

/* waits for the end: the next session must not meet this one at the pool */
void sh_sv2_close(int h)
{
    if (h < 1 || h > SH_SV2_SLOTS)
        return;
    sv2_run *r = &g_run[h - 1];
    for (uint64_t t0 = now();; usleep(20000)) {
        pthread_mutex_lock(&g_lock);
        if (r->pid > 0 && !r->closing) {
            r->closing = now();
            kill(r->pid, SIGTERM);
        }
        int over = !r->read || now() - t0 > 2 * SH_SV2_KILL_MS + 1000;
        if (over)
            r->owned = 0;
        pthread_mutex_unlock(&g_lock);
        if (over)
            return;
    }
}

/* one start; 0 and *h, or why not */
static int once(const sh_sv2_addr *a, const char *user, uint32_t id, int *h)
{
    char      text[SH_SV2_CONF_CAP], bin[256];
    pthread_t th;
    sv2_run  *r = NULL;
    int       k, fd = -1;
    program(bin, sizeof bin);
    pthread_mutex_lock(&g_lock);
    for (k = 0; k < SH_SV2_SLOTS; k++)
        if (!g_run[k].owned && !g_run[k].read) {
            r = &g_run[k];
            break;
        }
    sv2_pool *p = r ? pool_locked(id) : NULL;
    if (!p) { /* more sessions than there can be */
        pthread_mutex_unlock(&g_lock);
        return SH_SV2_NO_PROGRAM;
    }
    memset(r, 0, sizeof *r);
    r->pool = p;
    p->by   = r;
    p->st   = SH_SV2_CONNECTING;
    p->port = SH_SV2_LPORT + k;
    snprintf(r->name, sizeof r->name, "%s:%d", a->host, a->port);
    snprintf(r->conf, sizeof r->conf, "%s/sh_sv2_%d.toml", SH_SV2_DIR, k);
    snprintf(r->host, sizeof r->host, "%s", a->host);
    r->port = a->port;
    int why = SH_SV2_BAD_ADDR;
    if (sh_sv2_conf(a, user, SH_SV2_LPORT + k, text, sizeof text) != 0)
        goto no;
    why = SH_SV2_NO_PROGRAM;
    if (put_conf(r->conf, text) != 0 || (r->pid = start(bin, r->conf, &fd)) <= 0)
        goto no;
    r->fd    = fd;
    r->owned = r->read = 1;
    if (pthread_create(&th, NULL, run_thread, r) != 0) {
        kill(r->pid, SIGKILL);
        waitpid(r->pid, NULL, 0);
        close(fd);
        r->pid   = 0;
        r->owned = r->read = 0;
        goto no;
    }
    pthread_detach(th);
    pthread_mutex_unlock(&g_lock);
    uint64_t t0 = now();
    for (;;) {
        pthread_mutex_lock(&g_lock);
        int ready = r->ready && !r->why, gone = !r->read;
        if (!ready && !r->why && now() - t0 > SH_SV2_DIAL_MS)
            r->why = SH_SV2_NO_CONN;
        why = r->why;
        pthread_mutex_unlock(&g_lock);
        *h = k + 1;
        if (ready && !gone)
            return 0;
        if (why || gone) {
            sh_sv2_close(*h);
            return why ? why : SH_SV2_ENDED;
        }
        usleep(50000);
    }
no:
    unlink(r->conf);
    leave_locked(p, r, why);
    pthread_mutex_unlock(&g_lock);
    return why;
}

int sh_sv2_open(const char *url, const char *user, char *host, size_t cap, int *port)
{
    sh_sv2_addr a;
    int         v = sh_sv2_url(url, &a), h = 0;
    if (!v)
        return 0;
    uint32_t id = sh_split_id(url, user);
    if (v < 0) {
        pthread_mutex_lock(&g_lock);
        sv2_pool *p = pool_locked(id);
        if (p)
            p->why = SH_SV2_BAD_ADDR;
        pthread_mutex_unlock(&g_lock);
        osif_log(OSIF_LOG_WARN, "SolarHash sv2: %s", k_why[SH_SV2_BAD_ADDR]);
        return -1;
    }
    uint64_t t0 = now();
    for (;;) {
        int why = once(&a, user, id, &h);
        if (!why)
            break;
        if (why != SH_SV2_BAD_KEY || t0 > SH_SV2_BOOT_MS || now() - t0 > SH_SV2_CLOCK_MS)
            return -1;
        usleep(SH_SV2_AGAIN_MS * 1000); /* the time from the internet may not be there yet */
    }
    snprintf(host, cap, "127.0.0.1");
    *port = SH_SV2_LPORT + h - 1;
    osif_log(OSIF_LOG_INFO, "SolarHash sv2: %s:%d connected, encrypted, for core_miner at port %d",
            a.host, a.port, *port);
    return h;
}

int sh_sv2_reads(const char *args)
{
    return !args || !*args;
}

mc_set_result sh_sv2_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    if (!sh_sv2_reads(args)) {
        snprintf(msg, msgcap, "sh-sv2: only reads");
        return MC_SET_ERR_ARG;
    }
    char   list[SH_SV2_SLOTS * 100] = "";
    size_t n                        = 0;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < SH_SV2_SLOTS; i++) {
        const sv2_pool *p = &g_pool[i];
        if (!p->at)
            continue;
        int k = snprintf(list + n, sizeof list - n, "%s%08x %d %d %u %u %d %s %u",
                n ? ";" : "", p->id, p->st, p->why, p->ok, p->bad, p->port,
                p->code[0] ? p->code : "-", p->st == SH_SV2_RUNS ? p->ms : 0);
        if (k < 0 || (size_t)k >= sizeof list - n)
            break;
        n += (size_t)k;
    }
    pthread_mutex_unlock(&g_lock);
    snprintf(msg, msgcap, "SV2[%s]", list);
    sh_read_quiet();
    return MC_SET_INFO;
}
