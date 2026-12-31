// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – messages to Signal in core_miner (krok 242,
 * ADR-0103). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Z pohledu stavového světla (každé 2 s) pozná, co se stalo, a vybrané zprávy pošle vlastním
 *     vláknem. Bez spojení počkají v RAM nejdéle 12 hodin. Těžba na nic z toho nečeká.
 */
#include "api_plugin_cmds.h"
#include "sh_diary.h"
#include "sh_quiet.h"
#include "sh_signal.h"
#include "sh_tls.h"

#include "mc_api_qrlogin.h"
#include "osif.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

#define CLOCK_SET 1750000000LL
#define GAP_MS    20000u  /* between two messages */
#define RETRY_MS  30000u  /* after a failure, then twice as long .. */
#define RETRY_MAX 600000u /* .. at most */
#define TEXT_CAP  640     /* one message; more lines go in the next one */
#define PLAST_S   900     /* a restart over the power limit just now */

static pthread_mutex_t g_sm   = PTHREAD_MUTEX_INITIALIZER; /* guards everything below */
static pthread_cond_t  g_wake = PTHREAD_COND_INITIALIZER;
static sh_signal_cfg   g_cfg;
static int             g_read, g_thread;
static struct {
    char     line[SH_SIG_LINE];
    uint64_t at;
    unsigned no;
} g_q[SH_SIG_QUEUE];
static unsigned      g_no;  /* number of the newest message */
static unsigned      g_set; /* how many times the number, the key or all was changed */
static int           g_nq, g_fails;
static uint64_t      g_next_ms;
static const char   *g_last = "-"; /* "-", "wait", "ok", or why not */
static long long     g_last_t;
static sh_signal_one g_one[SH_SIG_KINDS]; /* the light thread only */
static int           g_started, g_block;

__attribute__((weak)) int sh_signal_tls_get(const char *host, const char *path, char *resp,
        size_t cap, size_t *len, const char **err)
{
    sh_tls_wait_s = 30; /* it answers after the message went to Signal */
    return sh_tls_get(host, 443, path, NULL, resp, cap, len, err);
}

static void load(void) /* g_sm held */
{
    char line[200] = "";
    if (g_read)
        return;
    g_read  = 1;
    FILE *f = fopen(SH_SIGNAL_FILE, "re");
    if (f) {
        if (!fgets(line, sizeof line, f))
            line[0] = '\0';
        fclose(f);
    }
    (void)sh_signal_parse(line, &g_cfg); /* none or junk: off, nothing set */
}

static int save(const sh_signal_cfg *c) /* the key is in it: only root reads it */
{
    char line[200], tmp[] = SH_SIGNAL_FILE ".tmp";
    if (sh_signal_line(c, line, sizeof line) != 0)
        return -1;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    int ok = write(fd, line, strlen(line)) == (ssize_t)strlen(line) && fsync(fd) == 0;
    ok     = close(fd) == 0 && ok;
    if (ok && rename(tmp, SH_SIGNAL_FILE) == 0)
        return 0;
    (void)unlink(tmp);
    return -1;
}

static void *run(void *arg)
{
    (void)arg;
    for (;;) {
        struct timespec t;
        (void)sh_signal_pump(osif_now_ms());
        clock_gettime(CLOCK_REALTIME, &t);
        t.tv_sec += 5;
        pthread_mutex_lock(&g_sm);
        if (g_nq)
            (void)pthread_cond_timedwait(&g_wake, &g_sm, &t);
        while (!g_nq) /* nothing to send: sleeps for good */
            (void)pthread_cond_wait(&g_wake, &g_sm);
        pthread_mutex_unlock(&g_sm);
    }
    return NULL;
}

static void queue(const char *text, uint64_t now_ms) /* g_sm held */
{
    char      hm[8] = "";
    time_t    now   = time(NULL);
    struct tm tm;
    if (g_nq == SH_SIG_QUEUE) { /* the oldest goes */
        memmove(&g_q[0], &g_q[1], sizeof g_q[0] * (SH_SIG_QUEUE - 1));
        g_nq--;
    }
    if (now >= CLOCK_SET && localtime_r(&now, &tm))
        strftime(hm, sizeof hm, "%H:%M ", &tm);
    snprintf(g_q[g_nq].line, sizeof g_q[0].line, "%s%s", hm, text);
    g_q[g_nq].no   = ++g_no;
    g_q[g_nq++].at = now_ms;
    if (!strcmp(g_last, "-") || !strcmp(g_last, "ok"))
        g_last = "wait";
    if (SH_SIGNAL_THREAD && !g_thread) {
        pthread_t th;
        g_thread = pthread_create(&th, NULL, run, NULL) == 0;
        if (g_thread)
            (void)pthread_detach(th);
        else
            osif_log(OSIF_LOG_WARN, "SolarHash signal: not started");
    }
    (void)pthread_cond_signal(&g_wake);
}

static void drop(unsigned no) /* g_sm held: up to this number */
{
    int left = 0;
    for (int i = 0; i < g_nq; i++)
        if (g_q[i].no > no)
            g_q[left++] = g_q[i];
    g_nq = left;
}

/* krok 248: strcasestr is a GNU extension the build (glibc 2.35) does not declare */
static int says(const char *b, const char *word)
{
    size_t n = strlen(word);
    for (; *b; b++)
        if (!strncasecmp(b, word, n))
            return 1;
    return 0;
}

/* NULL sent, else why not */
static const char *answer(const char *resp)
{
    int code = 0;
    if (sscanf(resp, "HTTP/%*d.%*d %d", &code) != 1)
        return "no answer";
    const char *b = strstr(resp, "\r\n\r\n");
    b             = b ? b + 4 : "";
    if (code == 429 || code >= 500)
        return "busy";
    /* the service says a wrong key in words */
    if (code < 200 || code >= 300 || says(b, "error") || says(b, "invalid") || says(b, "missing"))
        return "refused";
    return NULL;
}

int sh_signal_pump(uint64_t now_ms)
{
    static char   resp[4096]; /* one sending thread */
    char          text[TEXT_CAP], path[TEXT_CAP * 3 + 160];
    sh_signal_cfg c;
    size_t        len = 0;
    unsigned      no  = 0, set;
    int           n   = 0, used;
    pthread_mutex_lock(&g_sm);
    load();
    while (g_nq && now_ms - g_q[0].at > SH_SIG_OLD_MS)
        drop(g_q[0].no);
    if (!g_nq || now_ms < g_next_ms || !g_cfg.to[0]) {
        pthread_mutex_unlock(&g_sm);
        return 0;
    }
    c    = g_cfg;
    set  = g_set;
    used = snprintf(text, sizeof text, "SolarHash%s%s", c.name[0] ? " – " : "", c.name);
    while (n < g_nq && (size_t)used + 1 + strlen(g_q[n].line) < sizeof text)
        used += snprintf(text + used, sizeof text - (size_t)used, "\n%s", g_q[n++].line);
    no = g_q[n - 1].no;
    pthread_mutex_unlock(&g_sm);

    const char *err = "send";
    if (sh_signal_url(&c, text, path, sizeof path) == 0 &&
            sh_signal_tls_get(SH_SIGNAL_HOST, path, resp, sizeof resp, &len, &err) == 0)
        err = answer(resp);
    explicit_bzero(path, sizeof path); /* the key */

    now_ms = osif_now_ms(); /* it could take half a minute */
    pthread_mutex_lock(&g_sm);
    if (set != g_set) { /* changed or deleted meanwhile: this says nothing about the new key */
        if (!err)
            drop(no);
        pthread_mutex_unlock(&g_sm);
        return 0;
    }
    g_last_t = (long long)time(NULL);
    if (!err) {
        drop(no);
        g_last    = "ok";
        g_fails   = 0;
        g_next_ms = now_ms + GAP_MS;
        osif_log(OSIF_LOG_OP, "SolarHash signal: message sent");
    } else {
        if (!g_fails || strcmp(g_last, err))
            osif_log(OSIF_LOG_WARN, "SolarHash signal: message not sent (%s)", err);
        g_last       = err;
        uint32_t was = RETRY_MS << (g_fails > 5 ? 5 : g_fails);
        g_next_ms    = now_ms + (was > RETRY_MAX ? RETRY_MAX : was);
        /* a wrong number or key does not get better; "no answer" may have been sent after all and
         * must not come again and again: three tries, then these are given up */
        if (++g_fails >= 3 && (!strcmp(err, "refused") || !strcmp(err, "no answer"))) {
            drop(no);
            g_fails = 0;
        }
    }
    pthread_mutex_unlock(&g_sm);
    return err ? -1 : 1;
}

/* ---- what happened ---------------------------------------------------------- */

static int has(const sh_light_keys *k, const char *what)
{
    size_t n = strlen(what);
    for (int i = 0; i < k->n; i++)
        if (!strncmp(k->k[i], what, n))
            return i + 1;
    return 0;
}

static void say(int kind, int over, int v, uint64_t now_ms)
{
    char t[SH_SIG_LINE - 8];
    pthread_mutex_lock(&g_sm);
    if (g_cfg.on && (g_cfg.ev >> kind & 1u) && (!over || g_cfg.end) &&
            sh_signal_text(kind, over, v, g_cfg.en, t, sizeof t) == 0)
        queue(t, now_ms);
    pthread_mutex_unlock(&g_sm);
}

/* once in a run of the Nano, when the reason and the clock are known */
static void start(const struct sh_diary_look *l, uint64_t now_ms)
{
    if (g_started || !l->ready || l->in->now < CLOCK_SET)
        return;
    g_started = 1;
    if (access(SH_SIGNAL_BOOT_FILE, F_OK) == 0)
        return; /* only core_miner is new */
    FILE *f = fopen(SH_SIGNAL_BOOT_FILE, "we");
    if (f)
        fclose(f);
    if (l->in->plast_t && l->in->now - l->in->plast_t < PLAST_S)
        say(SH_SIG_GUARD, 0, 3, now_ms);
    else if (l->boot_reason != 0x02u && l->boot_reason != 0x03u && l->boot_reason != 0x0Du)
        say(SH_SIG_BOOT, 0, 0, now_ms); /* not the page, a command or an update */
}

void sh_signal_look(const struct sh_diary_look *l, uint64_t now_ms)
{
    /* a short outage or a start of the chips is no message */
    static const uint32_t delay[SH_SIG_KINDS] = { [SH_SIG_STOP] = 120000,
        [SH_SIG_CHIPS]                                          = 600000,
        [SH_SIG_POOL]                                           = 180000,
        [SH_SIG_ERR]                                            = 600000 };
    const sh_light_in    *in                  = l->in;
    int                   lit[SH_SIG_KINDS] = { 0 }, v[SH_SIG_KINDS] = { 0 }, e;

    pthread_mutex_lock(&g_sm);
    load();
    unsigned want = g_cfg.on ? g_cfg.ev : 0;
    pthread_mutex_unlock(&g_sm);
    start(l, now_ms);
    if (l->block && !g_block)
        say(SH_SIG_BLOCK, 0, 0, now_ms);
    g_block = l->block;
    if (l->standby) { /* the user stopped it: nothing is wrong and nothing got better */
        memset(g_one, 0, sizeof g_one);
        return;
    }
    for (int i = 0; i < in->chips && i < SH_LIGHT_CHIPS; i++) {
        if (in->temp[i] > v[SH_SIG_HEAT])
            v[SH_SIG_HEAT] = in->temp[i];
        v[SH_SIG_CHIPS] += in->mw[i] > 0 || in->pass[i] > 0;
    }
    lit[SH_SIG_HEAT]  = has(l->warn, "hot");
    lit[SH_SIG_STOP]  = has(l->warn, "stopped");
    lit[SH_SIG_CHIPS] = has(l->warn, "chips");
    lit[SH_SIG_POOL]  = has(l->caut, "pool");
    lit[SH_SIG_GUARD] = has(l->warn, "fuse");
    v[SH_SIG_GUARD]   = has(l->warn, "fuse-stop") ? 2 : 1;
    if ((e = has(l->caut, "err")) != 0)
        v[SH_SIG_ERR] = atoi(l->caut->k[e - 1] + 3);
    lit[SH_SIG_ERR] = e;
    for (int i = 0; i < SH_SIG_KINDS; i++) {
        if (i == SH_SIG_BOOT || i == SH_SIG_BLOCK)
            continue;
        if (!(want >> i & 1u)) { /* not chosen: switched on later, it looks again */
            memset(&g_one[i], 0, sizeof g_one[i]);
            continue;
        }
        int w = sh_signal_step(&g_one[i], lit[i], delay[i], now_ms);
        if (w)
            say(i, w == 2, v[i], now_ms);
    }
}

/* ---- the command ------------------------------------------------------------ */

int sh_signal_reads(const char *args)
{
    return !args || !*args;
}

mc_set_result sh_signal_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    sh_signal_cfg n, c;
    int           ev = 0, a = sh_signal_args(args, &n, &ev);
    if (a < 0) {
        snprintf(msg, msgcap, "sh-signal: bad command, number or key");
        return MC_SET_ERR_ARG;
    }
    pthread_mutex_lock(&g_sm);
    load();
    c = g_cfg;
    if (a == SH_SIG_OP_READ && !mc_api_peer_trusted()) { /* krok 243: port 4028, no login there */
        pthread_mutex_unlock(&g_sm);
        snprintf(msg, msgcap, "sh-signal: only on the page after the login");
        sh_read_quiet();
        return MC_SET_ERR_ARG;
    }
    if (a == SH_SIG_OP_READ) {
        size_t l = strlen(c.to);
        snprintf(msg, msgcap, "SIGNAL[%s] TO[%s] EV[%x] END[%d] LAST[%s %lld] NAME[%s]",
                c.on ? "on" : "off", l > 3 ? c.to + l - 3 : "", c.ev, c.end, g_last, g_last_t,
                c.name);
        pthread_mutex_unlock(&g_sm);
        sh_read_quiet(); /* a read, not an operator event */
        return MC_SET_INFO;
    }
    if (a == SH_SIG_OP_DEL) {
        int gone = unlink(SH_SIGNAL_FILE) == 0 || access(SH_SIGNAL_FILE, F_OK) != 0;
        if (gone) {
            g_set++;
            sh_signal_default(&g_cfg);
            g_nq = g_fails = 0;
            g_last         = "-";
            g_last_t       = 0;
        }
        pthread_mutex_unlock(&g_sm);
        snprintf(msg, msgcap, gone ? "sh-signal: deleted" : "sh-signal: not deleted");
        return gone ? MC_SET_OK : MC_SET_ERR_HW;
    }
    if (a == SH_SIG_OP_SET) {
        if (n.to[0])
            memcpy(c.to, n.to, sizeof c.to);
        if (n.key[0])
            memcpy(c.key, n.key, sizeof c.key);
        memcpy(c.name, n.name, sizeof c.name);
        c.en = n.en;
        c.on = 1;
    }
    if (!c.to[0] || !c.key[0]) {
        pthread_mutex_unlock(&g_sm);
        snprintf(msg, msgcap, "sh-signal: no number or key yet");
        return MC_SET_ERR_ARG;
    }
    if (a == SH_SIG_OP_ON || a == SH_SIG_OP_OFF)
        c.on = a == SH_SIG_OP_ON;
    if (a == SH_SIG_OP_END_ON || a == SH_SIG_OP_END_OFF)
        c.end = a == SH_SIG_OP_END_ON;
    if (a == SH_SIG_OP_EV_ON)
        c.ev |= 1u << ev;
    if (a == SH_SIG_OP_EV_OFF)
        c.ev &= ~(1u << ev);
    if (a != SH_SIG_OP_TEST && save(&c) != 0) {
        pthread_mutex_unlock(&g_sm);
        snprintf(msg, msgcap, "sh-signal: %s not written", SH_SIGNAL_FILE);
        return MC_SET_ERR_HW;
    }
    g_cfg = c;
    if (!c.on)
        g_nq = 0;
    if (a == SH_SIG_OP_SET)
        g_set++;
    if (a == SH_SIG_OP_SET || a == SH_SIG_OP_TEST) {
        g_last    = "wait";
        g_fails   = 0;
        g_next_ms = 0; /* he waits for it */
        queue(c.en ? "✅ Test: messages from the Nano work." : "✅ Zkouška: zprávy z Nana fungují.",
                osif_now_ms());
    }
    pthread_mutex_unlock(&g_sm);
    snprintf(msg, msgcap, "sh-signal: saved");
    return MC_SET_OK;
}

void sh_signal_reset(void)
{
    pthread_mutex_lock(&g_sm);
    g_read = g_nq = g_fails = g_started = g_block = 0;
    g_no                                          = 0;
    g_next_ms                                     = 0;
    g_last                                        = "-";
    g_last_t                                      = 0;
    memset(g_one, 0, sizeof g_one);
    pthread_mutex_unlock(&g_sm);
}
