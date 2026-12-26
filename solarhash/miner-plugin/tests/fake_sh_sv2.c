// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – a stand-in for sh-sv2 in the tests
 * (ADR-0072). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Náhrada programu sh-sv2 pro testy: hlásí totéž co on a spojení jen přeposílá poolu V1.
 *
 * It reads the same settings and writes the lines of the real one (v0.9.2, seen against ckpool).
 * What it plays is in the worker: "refused.", "badkey.", "clock." (a bad key twice, then fine),
 * "hang.", "silent.", "crash.", "deaf." (does not end when asked), anything else works.
 */
#include <arpa/inet.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#define SAY(...) (printf("2026-12-24T10:43:36.161490Z  " __VA_ARGS__), printf("\n"), fflush(stdout))

static char g_conf[4096];

static const char *val(const char *key, char *out, size_t cap)
{
    const char *p = strstr(g_conf, key);
    size_t      n = 0;
    p             = p ? strchr(p, '=') : NULL;
    for (p = p ? p + 1 : ""; *p == ' ' || *p == '"'; p++)
        ;
    while (*p && *p != '"' && *p != '\n' && n + 1 < cap)
        out[n++] = *p++;
    out[n] = '\0';
    return out;
}

static int dial(const char *host, int port)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    int                s = socket(AF_INET, SOCK_STREAM, 0);
    inet_pton(AF_INET, host, &a.sin_addr);
    if (connect(s, (struct sockaddr *)&a, sizeof a) == 0)
        return s;
    close(s);
    return -1;
}

static int failed(const char *kind)
{
    SAY("WARN translator_sv2::translator_runtime: Attempt 1/3 failed for pool:1: TproxyError { "
        "kind: %s, action: Fallback }",
            kind);
    pause();
    return 1;
}

/* text from one side to the other; 0 it closed */
static int pass(int from, int to, int up)
{
    char    b[8192];
    ssize_t n = recv(from, b, sizeof b, 0);
    if (n <= 0)
        return 0;
    for (ssize_t at = 0; at < n;) {
        ssize_t k = send(to, b + at, (size_t)(n - at), MSG_NOSIGNAL);
        if (k <= 0)
            return 0;
        at += k;
    }
    if (up && memmem(b, (size_t)n, "mining.submit", 13))
        SAY("INFO translator_sv2::sv2::channel_manager: SubmitSharesExtended: valid share, "
            "forwarding it to upstream | channel_id: 2, sequence_number: 1");
    if (!up && memmem(b, (size_t)n, "mining.notify", 13))
        SAY("INFO translator_sv2::sv2::channel_manager::mining_message_handler: Received: "
            "NewExtendedMiningJob(channel_id: 2, job_id: 1)");
    else if (!up)
        SAY("INFO translator_sv2::sv2::channel_manager::mining_message_handler: Received: "
            "SubmitSharesSuccess(channel_id=2, last_sequence_number=1, "
            "new_submits_accepted_count=1, new_shares_sum=1)");
    return 1;
}

int main(int argc, char **argv)
{
    char  user[200], host[200], num[32];
    FILE *f = argc == 3 && !strcmp(argv[1], "-c") ? fopen(argv[2], "r") : NULL;
    if (!f)
        return 3;
    g_conf[fread(g_conf, 1, sizeof g_conf - 1, f)] = '\0';
    fclose(f);
    val("user_identity", user, sizeof user);
    char *up = strstr(g_conf, "[[upstreams]]");
    if (!up || !*user)
        return 3;
    if (!strncmp(user, "crash.", 6))
        abort();
    if (!strncmp(user, "deaf.", 5))
        signal(SIGTERM, SIG_IGN);
    if (!strncmp(user, "env.", 4)) { /* what it was started with */
        char p[64], b[32] = "";
        int  fds = 0;
        for (int i = 3; i < 256; i++) {
            snprintf(p, sizeof p, "/proc/self/fd/%d", i);
            fds += access(p, F_OK) == 0;
        }
        FILE *o = fopen("/proc/self/oom_score_adj", "r");
        if (o && !fgets(b, sizeof b, o))
            b[0] = '\0';
        if (o)
            fclose(o);
        b[strcspn(b, "\n")] = '\0';
        struct rlimit lim   = { 1, 1 };
        getrlimit(RLIMIT_CORE, &lim);
        SAY("WARN Received: OpenMiningChannelError(request_id: 1, error_code: "
            "fd%d-oom%s-core%d-%s)",
                fds, b, (int)lim.rlim_cur, getenv("RUST_LOG") ? getenv("RUST_LOG") : "none");
        pause();
    }
    if (!strncmp(user, "badkey.", 7))
        return failed("NetworkHelpersError(CodecError(NoiseSv2Error(InvalidCertificate(x))))");
    if (!strncmp(user, "clock.", 6)) {
        char c[260];
        snprintf(c, sizeof c, "%s.runs", argv[0]);
        FILE *r = fopen(c, "a+");
        if (!r)
            return 3;
        fputc('x', r);
        long n = ftell(r);
        fclose(r);
        if (n < 3)
            return failed("NetworkHelpersError(CodecError(NoiseSv2Error(InvalidCertificate(x))))");
    }
    if (!strncmp(user, "hang.", 5))
        pause();
    val("downstream_port", num, sizeof num);
    int lport = atoi(num);
    memmove(g_conf, up, strlen(up) + 1);
    val("address", host, sizeof host);
    val("port ", num, sizeof num);
    int pool = dial(host, atoi(num));
    if (pool < 0)
        return failed("Io(Os { code: 111, kind: ConnectionRefused })");
    SAY("INFO Received: SetupConnectionSuccess(used_version: 2, flags: 0x00000000)");
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)lport) };
    a.sin_addr.s_addr    = htonl(INADDR_LOOPBACK);
    int l = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 4))
        return 4;
    SAY("INFO translator_sv2::sv1::sv1_server: Translator Proxy: listening on 127.0.0.1:%d", lport);
    if (!strncmp(user, "silent.", 7)) {
        SAY("INFO channel_manager: SubmitSharesExtended: valid share, forwarding it to upstream");
        pause();
    }
    int c = accept(l, NULL, NULL);
    if (!strncmp(user, "refused.", 8)) {
        SAY("WARN mining_message_handler: Received: OpenMiningChannelError(request_id: 1, "
            "error_code: invalid-username)");
        return 1;
    }
    struct pollfd p[3] = { { c, POLLIN, 0 }, { pool, POLLIN, 0 }, { l, POLLIN, 0 } };
    while (poll(p, 3, -1) > 0) {
        if (p[2].revents)
            close(accept(l, NULL, NULL)); /* the miner has one session at a time */
        if (p[0].revents && p[0].fd >= 0 && !pass(c, pool, 1)) {
            close(c);
            p[0].fd = -1; /* the real one goes on without it */
        }
        if (p[1].revents && !pass(pool, c, 0)) {
            SAY("ERROR translator_sv2::io_task: Reader error error=SocketClosed");
            return 1;
        }
    }
    return 1;
}
