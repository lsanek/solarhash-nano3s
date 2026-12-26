// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – test of the runs of sh-sv2 (ADR-0072) with
 * its stand-in fake_sh_sv2.c. Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test spouštění a hlídání programu sh-sv2: spojení, odmítnutí, špatný klíč, čas po startu,
 *     mlčení poolu, pád programu, úklid procesů a souborů.
 */
#include "api_plugin_cmds.h"
#include "sh_split.h"
#include "sh_sv2.h"

#include "osif.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int g_fail;
#define CHECK(c, ...) \
    do { \
        int ok_ = (c); \
        g_fail += !ok_; \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        printf(__VA_ARGS__); \
        printf("\n"); \
        fflush(stdout); \
    } while (0)

#define KEY "9anrRNhBh7869XtNnFcCuGBRZP51E635qGbu457J5kHdszhfRc3"

static int      g_lsn, g_port;
static uint64_t g_up; /* the clock of the plugin: ms since the power came on */
static char     g_url[200], g_msg[700];

uint64_t osif_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    static uint64_t t0;
    uint64_t        t = (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
    if (!t0)
        t0 = t;
    return t - t0 + g_up;
}

void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    va_list ap;
    (void)lvl;
    if (!getenv("SV2_LOG"))
        return;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

static int dial(int port)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    int                s = socket(AF_INET, SOCK_STREAM, 0);
    struct timeval     t = { 5, 0 };
    a.sin_addr.s_addr    = htonl(INADDR_LOOPBACK);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
    if (connect(s, (struct sockaddr *)&a, sizeof a) == 0)
        return s;
    close(s);
    return -1;
}

static const char *state(void)
{
    sh_sv2_setter(0, "", NULL, g_msg, sizeof g_msg, NULL);
    return g_msg;
}

/* "<state> <why> <ok> <bad> <port> <code>" of the pool of this worker */
static const char *of(const char *user)
{
    static char out[120];
    char        id[16];
    snprintf(id, sizeof id, "%08x ", sh_split_id(g_url, user));
    const char *p = strstr(state(), id);
    snprintf(out, sizeof out, "%s", p ? p + 9 : "none");
    out[strcspn(out, ";]")] = '\0';
    return out;
}

static int children(void)
{
    int            n = 0;
    DIR           *d = opendir("/proc");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char p[300], b[300] = "";
        int  ppid = 0;
        snprintf(p, sizeof p, "/proc/%s/stat", e->d_name);
        FILE *f = atoi(e->d_name) ? fopen(p, "r") : NULL;
        if (!f)
            continue;
        if (fgets(b, sizeof b, f) && strrchr(b, ')'))
            sscanf(strrchr(b, ')') + 1, " %*c %d", &ppid);
        fclose(f);
        n += ppid == getpid();
    }
    closedir(d);
    return n;
}

/* until it is so, at most 5 s */
#define SOON(c) \
    ({ \
        int i_ = 0; \
        while (!(c) && i_++ < 100) \
            usleep(50000); \
        (c); \
    })

static int go(const char *user, int *port)
{
    char host[64] = "x";
    *port         = 7;
    int h         = sh_sv2_open(g_url, user, host, sizeof host, port);
    if (h > 0 && strcmp(host, "127.0.0.1"))
        return -9;
    return h;
}

static int fds(void)
{
    int n = 0;
    for (int i = 0; i < 256; i++)
        n += fcntl(i, F_GETFD) >= 0;
    return n;
}

static void *opener(void *arg)
{
    int port;
    *(int *)arg = go("two.w", &port);
    pause();
    return NULL;
}

int main(void)
{
    struct sockaddr_in a = { .sin_family = AF_INET };
    socklen_t          l = sizeof a;
    char               b[300], runs[300];
    int                port, h, c, p, fd0;
    signal(SIGPIPE, SIG_IGN);
    snprintf(runs, sizeof runs, "%s.runs", SH_SV2_BIN);
    unlink(runs);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    g_lsn             = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (bind(g_lsn, (struct sockaddr *)&a, sizeof a) || listen(g_lsn, 8) ||
            getsockname(g_lsn, (struct sockaddr *)&a, &l))
        return 2;
    g_port = ntohs(a.sin_port);
    snprintf(g_url, sizeof g_url, "stratum2+tcp://127.0.0.1:%d/" KEY, g_port);
    fd0 = fds();

    CHECK(!strcmp(state(), "SV2[]"), "nothing yet: %s", g_msg);
    port = 7;
    CHECK(sh_sv2_open("stratum+tcp://127.0.0.1:1", "w", b, sizeof b, &port) == 0 && port == 7 &&
                    !strcmp(state(), "SV2[]"),
            "a V1 pool is left alone");
    CHECK(sh_sv2_open("stratum2+tcp://127.0.0.1:1", "w", b, sizeof b, &port) == -1 && port == 7 &&
                    strstr(state(), " 0 2 0 0 0 - 0]"),
            "no key in the address: %s", g_msg);

    h = go("one.w", &port);
    c = h > 0 ? dial(port) : -1;
    p = accept(g_lsn, NULL, NULL);
    CHECK(h > 0 && port >= SH_SV2_LPORT && port < SH_SV2_LPORT + SH_SV2_SLOTS && c >= 0 && p >= 0,
            "it runs, port %d", port);
    CHECK(send(c, "mining.submit\n", 14, 0) == 14 && recv(p, b, sizeof b, 0) == 14 &&
                    send(p, "yes\n", 4, 0) == 4 && recv(c, b, sizeof b, 0) == 4 &&
                    SOON(!strncmp(of("one.w"), "2 0 1 0 ", 8)),
            "there and back, the pool accepted one: %s", of("one.w"));
    snprintf(b, sizeof b, "%s/sh_sv2_%d.toml", SH_SV2_DIR, port - SH_SV2_LPORT);
    struct stat st;
    CHECK(stat(b, &st) == 0 && (st.st_mode & 0777) == 0600, "the settings are only for root");
    sh_sv2_close(h);
    CHECK(children() == 0 && access(b, F_OK) != 0 && !strncmp(of("one.w"), "0 0 1 0 ", 8),
            "closed: no process, no file, no reason: %s", of("one.w"));
    close(c);
    close(p);

    h = go("one.w", &port);
    c = dial(port);
    p = accept(g_lsn, NULL, NULL);
    close(p);
    CHECK(h > 0 && recv(c, b, sizeof b, 0) == 0 && SOON(!strncmp(of("one.w"), "0 8 1 0 ", 8)),
            "the pool hangs up: our side sees it at once, why 8: %s", of("one.w"));
    sh_sv2_close(h);
    close(c);

    /* 0.10.5: two at once (the main session takes a pool whose own thread is just connecting) */
    int port2 = 0, h2;
    h         = go("two.w", &port);
    h2        = go("two.w", &port2);
    CHECK(h > 0 && h2 > 0 && port != port2 && !strncmp(of("two.w"), "2 0 ", 4), "two at once: %s",
            of("two.w"));
    CHECK(strchr(state(), ';') && !strpbrk(state(), ",\"\\|"),
            "nothing the API changes to \"?\": %s", state());
    sh_sv2_close(h2);
    snprintf(b, sizeof b, " %d ", port);
    CHECK(!strncmp(of("two.w"), "2 0 ", 4) && strstr(of("two.w"), b),
            "the newer one ended, the older one goes on: %s", of("two.w"));
    sh_sv2_close(h);
    CHECK(!strncmp(of("two.w"), "0 0 ", 4), "both ended: %s", of("two.w"));

    h = go("refused.w", &port);
    c = dial(port);
    p = accept(g_lsn, NULL, NULL);
    CHECK(h > 0 && recv(c, b, sizeof b, 0) == 0, "the pool refuses the worker");
    sh_sv2_close(h);
    CHECK(SOON(strstr(of("refused.w"), "0 7 0 0 ")) && strstr(of("refused.w"), "invalid-username"),
            "with its own words: %s", of("refused.w"));
    close(c);
    close(p);

    g_up = SH_SV2_BOOT_MS + 1000;
    CHECK(go("badkey.w", &port) == -1 && port == 7 && !strncmp(of("badkey.w"), "0 6 ", 4),
            "another key: %s", of("badkey.w"));
    unlink(runs);
    CHECK(go("clock.w", &port) == -1, "long after the start a wrong key is not tried again");
    g_up = 0;
    unlink(runs);
    h = go("clock.w", &port);
    CHECK(h > 0 && !strncmp(of("clock.w"), "2 ", 2), "right after it: until the clock is set");
    p = accept(g_lsn, NULL, NULL);
    sh_sv2_close(h);
    close(p);
    CHECK(go("hang.w", &port) == -1 && !strncmp(of("hang.w"), "0 4 ", 4), "no answer in time: %s",
            of("hang.w"));
    CHECK(go("crash.w", &port) == -1 && !strncmp(of("crash.w"), "0 1 ", 4),
            "the program falls down: %s", of("crash.w"));
    CHECK(SOON(children() == 0), "nobody is left");

    h = go("silent.w", &port);
    c = dial(port);
    CHECK(h > 0 && recv(c, b, sizeof b, 0) <= 0 && SOON(!strncmp(of("silent.w"), "0 9 ", 4)),
            "a share without an answer: the connection is ended here: %s", of("silent.w"));
    sh_sv2_close(h);
    close(c);
    close(accept(g_lsn, NULL, NULL));

    h          = go("deaf.w", &port);
    p          = accept(g_lsn, NULL, NULL);
    uint64_t t = osif_now_ms();
    sh_sv2_close(h);
    t = osif_now_ms() - t;
    CHECK(h > 0 && t >= SH_SV2_KILL_MS && t < SH_SV2_KILL_MS + 1500 && children() == 0,
            "one that does not want to end is killed after %d ms", (int)t);
    close(p);

    CHECK(go("env.w", &port) == -1 && strstr(of("env.w"), "fd0-oom600-core0-info"),
            "no files of the miner, first to go without memory, no memory dump: %s", of("env.w"));
    CHECK(sh_sv2_setter(0, "x", NULL, g_msg, sizeof g_msg, NULL) == MC_SET_ERR_ARG &&
                    !sh_sv2_reads("x") && sh_sv2_reads("") && sh_sv2_reads(NULL),
            "the command only reads");
    CHECK(SOON(children() == 0 && fds() == fd0), "all files closed: %d of %d", fds(), fd0);

    /* 1.0.2: the answer time of the pool */
    CHECK(sh_sv2_tcp_ms("127.0.0.1", g_port) >= 1, "an open port has an answer time");
    close(accept(g_lsn, NULL, NULL));
    CHECK(sh_sv2_tcp_ms("127.0.0.1", 1) == 0 && sh_sv2_tcp_ms("no.such.pool.invalid", 3336) == 0,
            "a closed port and an unknown name have none");
    CHECK(SOON(fds() == fd0), "the measurements leave nothing open");
    h = go("ping.w", &port);
    CHECK(h > 0 && strstr(of("ping.w"), " - 0"), "not measured: 0: %s", of("ping.w"));
    sh_sv2_ping_every = 60000;
    int m             = accept(g_lsn, NULL, NULL); /* the measurement, the miner is not there yet */
    CHECK(m >= 0 && SOON(!strstr(of("ping.w"), " - 0")), "measured while it runs: %s", of("ping.w"));
    close(m);
    sh_sv2_ping_every = 0;
    sh_sv2_close(h);
    CHECK(strstr(of("ping.w"), " - 0") != NULL, "a pool that is off shows no old time: %s", of("ping.w"));

    /* the miner dies: its sh-sv2 too */
    int pp[2];
    if (pipe(pp))
        return 2;
    pid_t kid = fork();
    if (!kid) {
        static int hh = 0;
        pthread_t  t;
        pthread_create(&t, NULL, opener, &hh);
        SOON(hh != 0);
        if (write(pp[1], &hh, sizeof hh) < 0)
            _exit(1);
        kill(getpid(), SIGKILL);
    }
    waitpid(kid, NULL, 0);
    CHECK(read(pp[0], &h, sizeof h) == sizeof h && h > 0 &&
                    SOON(dial(SH_SV2_LPORT + h - 1) < 0 && errno == ECONNREFUSED),
            "core_miner killed: the program goes with it");
    unlink(runs);
    printf("test_sh_sv2_core: %d FAIL\n", g_fail);
    return g_fail != 0;
}
