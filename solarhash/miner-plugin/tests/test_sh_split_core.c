// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – test of the split among pools with the real
 * core_miner (ADR-0068). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Celá cesta: tři pooly na tomto počítači, skutečná spojení z core_miner a napodobené čipy.
 *     Hlídá, že každý pool dostane jen svoje výsledky, nic dvakrát, a že výpadek převezme ostatní.
 *
 * With "v2" two of the pools are Stratum V2 (ADR-0072), fake_sh_sv2.c stands beside as sh-sv2.
 * The clock runs SCALE times faster. The chips are asic_miner's work loop: a new template starts at
 * its n2_base, and now and then a nonce comes a lap late under the note of the newer work.
 */
#define main core_miner_main
#include "core_miner_main.c"
#include "core_stats.c"
#include "core_nonce.c"
#include "core_stratum.c"
#include "core_pool_cmds.c"
#undef main

#include "api_plugin_cmds.h"
#include "sh_split.h"

#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <stdarg.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define SCALE 20
#define CHIPS 12
#define SEEN  200000

static int g_fail;
static int g_fail_share; /* of g_fail: only a share in percent, measured on the real clock */
#define SHARE(c, ...) \
    do { \
        int before_ = g_fail; \
        CHECK(c, __VA_ARGS__); \
        g_fail_share += g_fail - before_; \
    } while (0)
#define CHECK(c, ...) \
    do { \
        int ok_ = (c); \
        g_fail += !ok_; \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        printf(__VA_ARGS__); \
        printf("\n"); \
        fflush(stdout); \
    } while (0)

/* ---- the clock, the channel, the hash ---- */
int __real_clock_gettime(clockid_t id, struct timespec *ts);
int __wrap_clock_gettime(clockid_t id, struct timespec *ts)
{
    int rc = __real_clock_gettime(id, ts);
    if (rc == 0 && id == CLOCK_MONOTONIC) {
        unsigned long long ns = (unsigned long long)ts->tv_sec * 1000000000ull;
        ns                    = (ns + (unsigned long long)ts->tv_nsec) * SCALE;
        ts->tv_sec            = (time_t)(ns / 1000000000ull);
        ts->tv_nsec           = (long)(ns % 1000000000ull);
    }
    return rc;
}
static void nap(double sim_s)
{
    double real = sim_s / SCALE;
    usleep((useconds_t)(real * 1e6));
}
void __wrap_osif_sleep_ms(uint32_t ms)
{
    nap(ms / 1000.0);
}
void __wrap_osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    static int show = -1;
    if (show < 0)
        show = getenv("SPLIT_LOG") != NULL;
    if (!show || lvl == OSIF_LOG_DBG)
        return;
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}
/* one header in 64 is good for about 20000, the others for nothing */
void __wrap_mc_header_hash(const uint8_t hdr[80], uint8_t h_be[32])
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < 80; i++)
        h = (h ^ hdr[i]) * 16777619u;
    int good = (h >> 8) % 64 == 0;
    memset(h_be, good ? 0 : 0xff, 32);
    if (good)
        h_be[5] = 3;
}

static pthread_mutex_t g_al = PTHREAD_MUTEX_INITIALIZER;
static mc_asic_job     g_aj; /* the newest template asic_miner has */
static uint32_t        g_aj_n;
osif_status_t __wrap_osif_ipc_init(osif_ipc_t **h, osif_ipc_recv_cb cb, const char *path, int srv)
{
    (void)cb;
    (void)path;
    (void)srv;
    *h = NULL;
    return OSIF_OK;
}
osif_status_t __wrap_osif_ipc_send(osif_ipc_t *h, uint32_t type, const void *data, int len)
{
    (void)h;
    if (type == MSG_ASIC_JOB && len == (int)sizeof g_aj) {
        pthread_mutex_lock(&g_al);
        memcpy(&g_aj, data, sizeof g_aj);
        g_aj_n++;
        pthread_mutex_unlock(&g_al);
    }
    return OSIF_OK;
}

/* ---- the chips ---- */
static _Atomic int g_stop;
static uint32_t    g_late; /* nonces given a lap late */

static int find_nonce(const mc_asic_job *j, uint32_t n2, uint32_t *nonce)
{
    char    xn2[132];
    uint8_t tmpl[80], root[32], hdr[80], h[32];
    mc_xnonce2_hex((uint64_t)n2, j->xnonce2_size, xn2, sizeof xn2);
    mc_job cj  = { 0 };
    cj.version = j->version, cj.prevhash = j->prevhash, cj.coinb1 = j->coinb1;
    cj.coinb2 = j->coinb2, cj.merkle = j->merkle, cj.nbits = j->nbits, cj.ntime = j->ntime;
    cj.xnonce1 = j->xnonce1, cj.xnonce2 = xn2, cj.mask = j->mask;
    if (mc_header_tmpl(&cj, tmpl) != 0 || mc_merkle_root(&cj, root) != 0)
        return -1;
    uint32_t base = (uint32_t)strtoul(j->ntime, NULL, 16);
    uint32_t m    = (uint32_t)strtoul(j->mask, NULL, 16);
    uint32_t n    = (uint32_t)rand();
    for (int k = 0; k < 2000; k++, n++) {
        mc_header_apply(hdr, tmpl, root, base, n, 0, m);
        mc_header_hash(hdr, h);
        if (!h[0]) {
            *nonce = n;
            return 0;
        }
    }
    return -1;
}

static void *chips(void *arg)
{
    static mc_asic_job cur, prev;
    uint32_t           n2 = 0, last_n2 = 0, seen = 0;
    (void)arg;
    while (!g_stop) {
        nap(0.032);
        pthread_mutex_lock(&g_al);
        if (g_aj_n != seen) {
            seen = g_aj_n;
            if (g_aj.seq != cur.seq) {
                prev    = cur;
                last_n2 = n2 - 1;
                n2      = g_aj.n2_base;
            }
            cur = g_aj;
        }
        pthread_mutex_unlock(&g_al);
        if (!cur.seq)
            continue;
        uint32_t my = n2++, nonce, late = rand() % 10 < 3;
        if (rand() % 4)
            continue;
        const mc_asic_job *of  = &cur;
        uint32_t           on2 = my, rel = my - cur.n2_base;
        if (late) { /* found in the work the chip had a lap ago */
            on2 = my - CHIPS;
            if (rel < CHIPS) {
                of  = &prev;
                on2 = last_n2 + 1u + rel - CHIPS;
                if (!prev.seq || on2 - prev.n2_base > 1000000u)
                    continue;
            }
        }
        if (find_nonce(of, on2, &nonce) != 0)
            continue;
        g_late += late;
        avalon_nonce_out no;
        memset(&no, 0, sizeof no);
        no.valid           = 1;
        no.job_id          = cur.seq;
        no.nonce2          = my;
        no.last_job_nonce2 = last_n2;
        no.nonce           = __builtin_bswap32(nonce);
        nonce_cb(MSG_ASIC_NONCE, &no, sizeof no);
    }
    return NULL;
}

/* ---- the pools ---- */
typedef struct {
    char            name;
    int             n2size, clean_every;
    const char     *diff;
    int             port, fd, conns, conns_max;
    int             open[16]; /* sockets of the connections, 0 none */
    _Atomic int     up;
    pthread_mutex_t lock;
    uint32_t        job, first_ok; /* number of the newest job, of the oldest still good */
    uint32_t        ok, stale, wrong, dup, sessions;
    double          clean_at;
} pool_srv;
static pool_srv g_srv[3] = {
    { .name = 'A', .n2size = 8, .diff = "10000", .clean_every = 4 },
    { .name = 'B', .n2size = 3, .diff = "512", .clean_every = 3 },
    { .name = 'C', .n2size = 4, .diff = "3000", .clean_every = 5 },
};
static uint64_t        g_seen[SEEN];
static uint32_t        g_seen_n;
static pthread_mutex_t g_seen_lock = PTHREAD_MUTEX_INITIALIZER;

static int seen_before(const char *s)
{
    uint64_t h = 14695981039346656037ull;
    int      hit;
    for (; *s; s++)
        h = (h ^ (unsigned char)*s) * 1099511628211ull;
    pthread_mutex_lock(&g_seen_lock);
    uint32_t i = 0;
    while (i < g_seen_n && g_seen[i] != h)
        i++;
    hit = i < g_seen_n;
    if (!hit && g_seen_n < SEEN)
        g_seen[g_seen_n++] = h;
    pthread_mutex_unlock(&g_seen_lock);
    return hit;
}

static void say(int fd, const char *fmt, ...)
{
    char    b[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b - 1, fmt, ap);
    va_end(ap);
    b[n++] = '\n';
    if (send(fd, b, (size_t)n, MSG_NOSIGNAL) < 0)
        return;
}

static void notify(pool_srv *p, int fd, int clean)
{
    pthread_mutex_lock(&p->lock);
    uint32_t j = ++p->job;
    if (clean) {
        p->first_ok = j;
        p->clean_at = now_mono_s();
    }
    uint32_t block = p->first_ok;
    pthread_mutex_unlock(&p->lock);
    say(fd,
            "{\"id\":null,\"method\":\"mining.notify\",\"params\":[\"%c%u\",\"%056x%08x\","
            "\"0100000001%02x\",\"ffffffff%02x\",[\"%064x\",\"%064x\"],\"20000000\",\"17034219\","
            "\"%08x\",%s]}",
            p->name, j, p->name, block, p->name, p->name, j, j + 1, 0x676a0000u + j,
            clean ? "true" : "false");
}

static void submit(pool_srv *p, int fd, const char *line)
{
    const char *par      = strstr(line, "\"params\":[\"");
    int         id       = atoi(strstr(line, "\"id\":") + 5);
    char        user[64] = "", job[64] = "", want[8];
    if (par)
        sscanf(par + 11, "%63[^\"]\",\"%63[^\"]", user, job);
    snprintf(want, sizeof want, "w%c", p->name);
    uint32_t n     = (uint32_t)atoi(job + 1);
    int      wrong = strcmp(user, want) || job[0] != p->name, dup = seen_before(par ? par : "");
    pthread_mutex_lock(&p->lock);
    int stale = !wrong && n < p->first_ok && now_mono_s() - p->clean_at > 2.0;
    p->wrong += wrong;
    p->dup += dup;
    p->stale += stale;
    p->ok += !wrong && !dup && !stale;
    pthread_mutex_unlock(&p->lock);
    if (wrong || dup || stale)
        say(fd, "{\"id\":%d,\"result\":null,\"error\":[21,\"%s\",null]}", id,
                wrong         ? "Job not found"
                        : dup ? "Duplicate share"
                              : "Stale");
    else
        say(fd, "{\"id\":%d,\"result\":true,\"error\":null}", id);
}

typedef struct {
    pool_srv *p;
    int       fd;
} conn;

/* one line of the client; 1 it logged in */
static int pool_line(const conn *c, const char *l, uint32_t xn1)
{
    const char *q  = strstr(l, "\"id\":");
    int         id = q ? atoi(q + 5) : 0;
    if (strstr(l, "mining.configure"))
        say(c->fd,
                "{\"id\":%d,\"result\":{\"version-rolling\":true,\"version-rolling.mask\":"
                "\"1fffe000\"},\"error\":null}",
                id);
    else if (strstr(l, "mining.subscribe"))
        say(c->fd,
                "{\"id\":%d,\"result\":[[[\"mining.notify\",\"1\"]],\"%08x\",%d],\"error\":null}",
                id, xn1, c->p->n2size);
    else if (strstr(l, "mining.submit"))
        submit(c->p, c->fd, l);
    else if (strstr(l, "mining.authorize")) {
        say(c->fd, "{\"id\":%d,\"result\":true,\"error\":null}", id);
        say(c->fd, "{\"id\":null,\"method\":\"mining.set_difficulty\",\"params\":[%s]}",
                c->p->diff);
        return 1;
    }
    return 0;
}

/* connections the miner holds: one it has closed does not count, even if not noticed here yet */
static int pool_open(const pool_srv *p)
{
    int n = 0;
    for (int i = 0; i < 16; i++) {
        struct tcp_info ti;
        socklen_t       l = sizeof ti;
        if (p->open[i] && !getsockopt(p->open[i], IPPROTO_TCP, TCP_INFO, &ti, &l))
            n += ti.tcpi_state == TCP_ESTABLISHED;
    }
    return n;
}

static void *pool_conn(void *arg)
{
    conn      c = *(conn *)arg;
    pool_srv *p = c.p;
    free(arg);
    char   buf[8192];
    size_t n    = 0;
    int    live = 0, k = 0;
    double next = 0;
    pthread_mutex_lock(&p->lock);
    p->sessions++;
    p->conns++;
    int slot = 0;
    while (slot < 15 && p->open[slot])
        slot++;
    p->open[slot] = c.fd;
    int now       = pool_open(p);
    if (now > p->conns_max)
        p->conns_max = now;
    uint32_t xn1 = 0xabcd0000u + p->sessions;
    pthread_mutex_unlock(&p->lock);
    struct timeval tv = { 0, 20000 };
    setsockopt(c.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    while (!g_stop && p->up) {
        ssize_t r = recv(c.fd, buf + n, sizeof buf - 1 - n, 0);
        if (r == 0)
            break;
        if (r > 0)
            n += (size_t)r;
        buf[n] = '\0';
        for (char *e; (e = strchr(buf, '\n')) != NULL;) {
            *e = '\0';
            live |= pool_line(&c, buf, xn1);
            n -= (size_t)(e + 1 - buf);
            memmove(buf, e + 1, n + 1);
        }
        if (live && now_mono_s() >= next) {
            notify(p, c.fd, k++ % p->clean_every == 0);
            next = now_mono_s() + 25 + 5 * (p->name - 'A');
        }
    }
    pthread_mutex_lock(&p->lock);
    p->open[slot] = 0;
    p->conns--;
    close(c.fd);
    pthread_mutex_unlock(&p->lock);
    return NULL;
}

static void *pool_listen(void *arg)
{
    pool_srv *p = arg;
    for (int fd; (fd = accept(p->fd, NULL, NULL)) >= 0;) {
        if (!p->up) {
            close(fd);
            continue;
        }
        conn     *c = malloc(sizeof *c);
        pthread_t th;
        c->p  = p;
        c->fd = fd;
        pthread_create(&th, NULL, pool_conn, c);
        pthread_detach(th);
    }
    return NULL;
}

static void pool_start(pool_srv *p)
{
    struct sockaddr_in a;
    socklen_t          l = sizeof a;
    pthread_t          th;
    memset(&a, 0, sizeof a);
    a.sin_family      = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    pthread_mutex_init(&p->lock, NULL);
    p->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (bind(p->fd, (struct sockaddr *)&a, sizeof a) || listen(p->fd, 8) ||
            getsockname(p->fd, (struct sockaddr *)&a, &l))
        exit(2);
    p->port = ntohs(a.sin_port);
    p->up   = 1;
    pthread_create(&th, NULL, pool_listen, p);
}

/* ---- the scenes ---- */
static pool_set    g_ps;
static mc_pipeline g_pl;
static void       *main_loop(void *arg)
{
    (void)arg;
    while (!g_stop)
        pool_session_once(&g_ps, &g_pl);
    return NULL;
}

/* the percents of the accepted shares of a scene; every share is worth the same here */
static void scene(double secs, double *pct)
{
    uint32_t was[3], sum = 0;
    for (int i = 0; i < 3; i++)
        was[i] = g_srv[i].ok;
    nap(secs);
    for (int i = 0; i < 3; i++)
        sum += g_srv[i].ok - was[i];
    for (int i = 0; i < 3; i++)
        pct[i] = sum ? 100.0 * (g_srv[i].ok - was[i]) / sum : 0;
}

static void split(int pa, int pb, int pc)
{
    char   t[64] = "off", msg[128];
    size_t n     = 0;
    int    p[3]  = { pa, pb, pc };
    for (int i = 0; i < 3; i++)
        if (p[i])
            n += (size_t)snprintf(t + n, sizeof t - n, "%s%d-%08x", n ? "-" : "", p[i],
                    sh_split_id(g_pool_pub[i].url, g_pool_pub[i].user));
    CHECK(sh_split_setter(0, t, NULL, msg, sizeof msg, NULL) == MC_SET_OK, "set %d / %d / %d: %s",
            pa, pb, pc, msg);
}

static int clean(void)
{
    int bad = 0;
    for (int i = 0; i < 3; i++) {
        const pool_srv *p = &g_srv[i];
        printf("     %c: %u accepted, %u stale, %u of another pool, %u twice, %u sessions, "
               "at most %d at once\n",
                p->name, p->ok, p->stale, p->wrong, p->dup, p->sessions, p->conns_max);
        bad += p->wrong || p->dup || p->stale > 2 || p->conns_max > 1;
    }
    printf("     %u nonces, %u hardware errors, %u retired, %u a lap late\n", g_nst.rx,
            g_nst.hw_errors, g_nst.retired, g_late);
    return !bad;
}

int main(int argc, char **argv)
{
    int       v2 = argc > 1 && !strcmp(argv[1], "v2");
    double    p[3];
    pthread_t th;
    /* the answer time of a pool is one more short connection to it: not what is counted here
       (test_sh_sv2_core has it) */
    extern unsigned sh_sv2_ping_every;
    sh_sv2_ping_every = 0;
    unlink(SH_SPLIT_FILE);
    signal(SIGPIPE, SIG_IGN);
    srand(7);
    stratum_set_trace(pool_trace);
    pool_init(&g_ps, POOL_BACKOFF_BASE_MS, POOL_BACKOFF_MAX_MS);
    for (int i = 0; i < 3; i++) {
        pool_t *q = &g_ps.pools[i];
        pool_start(&g_srv[i]);
        /* "v2": the first two through fake_sh_sv2.c, everything else must be the same */
        if (v2 && i < 2)
            snprintf(q->url, sizeof q->url,
                    "stratum2+tcp://127.0.0.1:%d/"
                    "9anrRNhBh7869XtNnFcCuGBRZP51E635qGbu457J5kHdszhfRc3",
                    g_srv[i].port);
        else
            snprintf(q->url, sizeof q->url, "stratum+tcp://127.0.0.1:%d", g_srv[i].port);
        snprintf(q->user, sizeof q->user, "w%c", g_srv[i].name);
        snprintf(q->pass, sizeof q->pass, "x");
        q->enabled = q->alive = 1;
        q->slot               = i + 1;
    }
    g_ps.count = 3;
    publish_pools(&g_ps);
    mc_pipeline_init(&g_pl);
    g_stratum.pipe = &g_pl;
    g_start        = now_s();
    pthread_create(&th, NULL, pump_thread, NULL);
    pthread_create(&th, NULL, chips, NULL);
    core_split_start();
    pthread_create(&th, NULL, pool_probe_thread, NULL);
    pthread_create(&th, NULL, main_loop, NULL);

    nap(10);
    scene(60, p);
    CHECK(p[0] == 100 && !g_split_live && !g_srv[1].sessions && !g_srv[2].sessions,
            "no split: everything to the main pool, nobody else is called (%.0f %%)", p[0]);

    split(70, 30, 0);
    nap(20);
    scene(220, p);
    SHARE(p[0] > 62 && p[0] < 78 && p[1] > 22 && p[1] < 38 && !g_srv[2].sessions,
            "70 / 30: %.1f / %.1f %%, the third one is not called", p[0], p[1]);
    CHECK(clean(), "every pool got only its own work, nothing twice, one connection each");
    CHECK(g_nst.hw_errors <= g_nst.rx / 200, "no hardware errors by the changes: %u of %u",
            g_nst.hw_errors, g_nst.rx);
    CHECK(core_split_mining(1) && !core_split_mining(2), "the page knows it");

    g_srv[1].up = 0;
    nap(15);
    scene(60, p);
    CHECK(p[0] == 100, "the second pool fails: the main one has all (%.0f %%)", p[0]);
    g_srv[1].up = 1;
    nap(80);
    scene(160, p);
    SHARE(p[0] > 61 && p[0] < 79, "it is back: %.1f / %.1f %%", p[0], p[1]);

    g_srv[0].up = 0;
    nap(40);
    scene(60, p);
    CHECK(p[1] == 100, "the main pool fails: the second one has all (%.0f %%)", p[1]);
    g_srv[0].up = 1;
    nap(260);
    scene(160, p);
    SHARE(p[0] > 61 && p[0] < 79, "it is back: %.1f / %.1f %%", p[0], p[1]);
    CHECK(clean(), "still only its own work, nothing twice, one connection each");

    split(34, 33, 33);
    nap(30);
    scene(220, p);
    SHARE(p[0] > 25 && p[0] < 43 && p[1] > 24 && p[1] < 42 && p[2] > 24 && p[2] < 42,
            "34 / 33 / 33: %.1f / %.1f / %.1f %%", p[0], p[1], p[2]);

    split(0, 0, 0);
    nap(40);
    scene(60, p);
    CHECK(p[0] == 100 && !g_split_live && !g_srv[1].conns && !g_srv[2].conns,
            "off: only the main pool, the other connections are closed (%.0f %%)", p[0]);
    for (int k = 0; k < 40; k++) { /* on and off again and again, and a pool that comes and goes */
        char msg[128];
        char t[64];
        snprintf(t, sizeof t, "60-%08x-40-%08x",
                sh_split_id(g_pool_pub[k % 2].url, g_pool_pub[k % 2].user),
                sh_split_id(g_pool_pub[2].url, g_pool_pub[2].user));
        sh_split_setter(0, k % 3 ? t : "off", NULL, msg, sizeof msg, NULL);
        g_srv[k % 3].up = k % 4 != 1;
        nap(rand() % 12);
    }
    for (int i = 0; i < 3; i++)
        g_srv[i].up = 1;
    split(50, 50, 0);
    nap(300);
    scene(160, p);
    SHARE(p[0] > 41 && p[0] < 59 && p[1] > 41 && p[1] < 59,
            "after 40 quick changes: %.1f / %.1f %%", p[0], p[1]);
    CHECK(clean() && g_nst.hw_errors <= g_nst.rx / 200, "clean to the end");
    g_stop = 1;
    unlink(SH_SPLIT_FILE);
    printf("test_sh_split_core%s: %d FAIL\n", v2 ? " (Stratum V2)" : "", g_fail);
    fflush(stdout);
    _exit(!g_fail ? 0 : g_fail == g_fail_share ? 2 : 1);
}
