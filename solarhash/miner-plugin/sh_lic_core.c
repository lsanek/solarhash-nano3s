// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the paid mode in core_miner (0.8.32,
 * ADR-0054). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Zaplacení přes Lightning: Nano si vyžádá fakturu ze solarhash.cz, ukáže ji stránce a samo
 *     na coinos.io ověří, že je zaplacená. Server pak podepíše licenci k číslu čipu; ta odemkne
 *     natrvalo. Když server neodpovídá, odemkne zaplacená faktura na 24 hodin.
 *
 *   ascset 0,sh-lic              "LIC[on|off] STATE[..] MIN[5000] ID[..]" (also port 4028)
 *   ascset 0,sh-lic,buy-<sats>   an invoice for <sats>, at least SH_LIC_MIN_SATS (login)
 *   ascset 0,sh-lic,cancel       stop waiting; a payment sent later still counts
 *   ascset 0,sh-lic,restore      fetch the license of an earlier payment (after a new flash)
 *
 * SH_LIC_PAID_FILE holds "lic <message> <signature>" (for good) or "temp <until> <sats>
 * <payment hash>". The invoices are kept on the flash (SH_LIC_KEEP newest) until the license
 * is there: a restart between the payment and its confirmation loses nothing. The page reads
 * SH_LIC_FILE.
 */
#include "api_plugin_cmds.h"
#include "sh_lic.h"
#include "sh_lic_key.h"
#include "sh_quiet.h"
#include "sh_stat.h"
#include "sh_tls.h"

#include "osif.h"
#include "otp_dev.h"

#include <openssl/evp.h>

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

#define POLL_FAST_MS  5000u  /* while the code is fresh */
#define POLL_SLOW_MS  20000u /* after POLL_FAST_FOR */
#define POLL_FAST_FOR (600u * 1000u)
#define POLL_LATE_S   600 /* polled this long after the invoice ran out */
#define ASK_SERVER_N  12  /* every so many polls the server is asked for the license too */
#define BOOT_TRIES    20  /* after a start: the network may not be up yet */
#define BOOT_RETRY_MS 30000u
#define TEMP_RETRY_MS (600u * 1000u)  /* unlocked for now, the license is asked for */
#define OWED_RETRY_MS (3600u * 1000u) /* the 24 hours are over, still asked for */
#define CLOCK_SET     1700000000      /* before this the clock was never set and TLS cannot work */
#define DNA_LEN       8
#define LIC_CAP       192
#define SIG_HEX       128

enum { ST_IDLE = 0, ST_ASKING, ST_WAIT, ST_PAID, ST_TEMP, ST_OWED, ST_EXPIRED, ST_ERROR };
static const char *const g_st[] = { "idle", "asking", "wait", "paid", "temp", "owed", "expired",
    "error" };

typedef struct pending {
    uint32_t sats;
    char     path[SH_LIC_PATH_CAP];
    char     pr[SH_LIC_PR_CAP];
} pending;

static pthread_mutex_t g_lm = PTHREAD_MUTEX_INITIALIZER; /* guards everything below */
static int             g_loaded, g_lic, g_running;
static int             g_state;
static uint32_t        g_buy;     /* sats asked for by the page, 0 none */
static int             g_restore; /* the page asked to fetch the license */
static int             g_boot;    /* tries left of the check after a start */
static int             g_quick;   /* quick retries left while waiting for the license */
static const char     *g_err = "";
static pending         g_pend[SH_LIC_KEEP]; /* newest first; the newest is the one shown */
static int             g_npend;
static long long       g_temp_until; /* paid, no license yet */
static char            g_temp_hash[65];
static uint32_t        g_temp_sats;
static uint64_t        g_shown_ms;
static unsigned        g_polls;

__attribute__((weak)) int sh_lic_tls_get(const char *host, const char *path, char *resp, size_t cap,
        size_t *len, const char **err)
{
    return sh_tls_get(host, 443, path, NULL, resp, cap, len, err);
}

__attribute__((weak)) long long sh_lic_now(void)
{
    return (long long)time(NULL);
}

static uint64_t mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

static int write_file(const char *path, const char *text)
{
    char tmp[160];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp)
        return -1;
    FILE *f  = fopen(tmp, "we");
    int   ok = f && fputs(text, f) >= 0 && fflush(f) == 0;
    if (ok)
        (void)fsync(fileno(f));
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* ---- the license ------------------------------------------------------------ */

/* the chip number as the API shows it: 16 hex digits; -1 when it cannot be read */
static int dna_hex(char out[DNA_LEN * 2 + 1])
{
    uint8_t dna[DNA_LEN] = { 0 }, any = 0;
    if (mm_dna_read(dna, sizeof dna) != 0)
        return -1;
    for (int i = 0; i < DNA_LEN; i++) {
        any |= dna[i];
        snprintf(out + 2 * i, 3, "%02x", dna[i]);
    }
    return any ? 0 : -1;
}

static int unhex(const char *s, uint8_t *out, size_t n)
{
    static const char digits[] = "0123456789abcdef";
    if (strlen(s) != 2 * n || strspn(s, digits) != 2 * n)
        return -1;
    for (size_t i = 0; i < n; i++)
        out[i] = (uint8_t)((strchr(digits, s[2 * i]) - digits) << 4 |
                (strchr(digits, s[2 * i + 1]) - digits));
    return 0;
}

/* NULL: no key built in, or a libcrypto without Ed25519 */
static EVP_PKEY *server_key(void)
{
    uint8_t raw[32];
    if (unhex(SH_LIC_PUBKEY_HEX, raw, sizeof raw) != 0)
        return NULL;
    return EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, NULL, raw, sizeof raw);
}

/* 1: "shlic1|<this chip>|<sats>|<id>|<time>" signed by the server */
static int license_ok(const char *lic, const char *sig_hex)
{
    char     dna[DNA_LEN * 2 + 1], theirs[DNA_LEN * 2 + 1];
    unsigned sats = 0;
    uint8_t  sig[SIG_HEX / 2];
    size_t   n = strlen(lic);
    if (!n || n >= LIC_CAP ||
            strspn(lic, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789|-") != n)
        return 0;
    if (sscanf(lic, "shlic1|%16[0-9a-f]|%u|", theirs, &sats) != 2 || sats < SH_LIC_MIN_SATS ||
            dna_hex(dna) != 0 || strcmp(dna, theirs) || unhex(sig_hex, sig, sizeof sig) != 0)
        return 0;
    EVP_PKEY   *key = server_key();
    EVP_MD_CTX *ctx = key ? EVP_MD_CTX_new() : NULL;
    int         ok  = ctx && EVP_DigestVerifyInit(ctx, NULL, NULL, NULL, key) == 1 &&
            EVP_DigestVerify(ctx, sig, sizeof sig, (const unsigned char *)lic, n) == 1;
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(key);
    return ok;
}

/* ---- the state -------------------------------------------------------------- */

/* g_lm held */
static void load(void)
{
    static char line[SH_LIC_PR_CAP + SH_LIC_PATH_CAP + 32];
    if (g_loaded)
        return;
    g_loaded = 1;
    FILE *f  = fopen(SH_LIC_PAID_FILE, "re");
    if (f) {
        char     lic[LIC_CAP], sig[SIG_HEX + 1], hash[65];
        unsigned sats = 0;
        if (fgets(line, sizeof line, f)) {
            if (sscanf(line, "lic %191s %128s", lic, sig) == 2) {
                g_lic = license_ok(lic, sig);
            } else if (sscanf(line, "temp %lld %u %64s", &g_temp_until, &sats, hash) == 3 &&
                    strlen(hash) == 64) {
                memcpy(g_temp_hash, hash, sizeof g_temp_hash);
                g_temp_sats = sats;
            }
        }
        fclose(f);
    }
    g_npend = 0;
    if (!(f = fopen(SH_LIC_PENDING_FILE, "re")))
        return;
    while (g_npend < SH_LIC_KEEP && fgets(line, sizeof line, f)) {
        pending *p = &g_pend[g_npend];
        if (sscanf(line, "%u %191s %1199s", &p->sats, p->path, p->pr) == 3 && p->path[0] == '/')
            g_npend++;
    }
    fclose(f);
}

/* g_lm held: paid, waiting for the license */
static int owed(void)
{
    return !g_lic && g_temp_hash[0];
}

/* g_lm held: the 24 hours are running */
static int temp_active(void)
{
    long long now = sh_lic_now();
    return owed() && now >= CLOCK_SET && g_temp_until > now && g_temp_until - now <= SH_LIC_TEMP_S;
}

/* g_lm held */
static void store_pending(void)
{
    static char text[SH_LIC_KEEP * (SH_LIC_PR_CAP + SH_LIC_PATH_CAP + 16)];
    size_t      o = 0;
    text[0]       = '\0';
    for (int i = 0; i < g_npend; i++)
        o += (size_t)snprintf(text + o, sizeof text - o, "%u %s %s\n", g_pend[i].sats,
                g_pend[i].path, g_pend[i].pr);
    if (write_file(SH_LIC_PENDING_FILE, text) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash paid mode: %s cannot be written", SH_LIC_PENDING_FILE);
}

/* g_lm held: seconds the newest invoice is still valid, may be negative */
static long long left_s(void)
{
    sh_lic_invoice inv;
    if (!g_npend || sh_lic_bolt11(g_pend[0].pr, &inv) != 0)
        return -(long long)POLL_LATE_S - 1;
    return (long long)inv.created + inv.expiry - sh_lic_now();
}

/* g_lm held: the state for the page */
static void publish(void)
{
    static char out[SH_LIC_PR_CAP + 256];
    int         show = g_state == ST_WAIT && g_npend;
    long long   left = show ? left_s() : g_state == ST_TEMP ? g_temp_until - sh_lic_now() : 0;
    snprintf(out, sizeof out,
            "{\"v\":1,\"unlocked\":%s,\"state\":\"%s\",\"min\":%u,\"sats\":%u,\"left\":%lld,"
            "\"err\":\"%s\",\"pr\":\"%s\"}\n",
            g_lic || temp_active() ? "true" : "false", g_st[g_state], SH_LIC_MIN_SATS,
            show ? g_pend[0].sats : 0, left > 0 ? left : 0, g_err, show ? g_pend[0].pr : "");
    if (write_file(SH_LIC_FILE, out) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash paid mode: %s cannot be written", SH_LIC_FILE);
}

/* g_lm held */
static void set_state(int st, const char *err)
{
    g_state = st;
    g_err   = err;
    publish();
}

/* ---- the server and coinos -------------------------------------------------- */

static int get_json(const char *host, const char *path, char *resp, size_t cap, const char **body,
        const char **err)
{
    size_t len = 0, blen = 0;
    int    code = 0;
    if (sh_lic_tls_get(host, path, resp, cap, &len, err) != 0)
        return -1;
    int r = sh_stat_http_body(resp, len, body, &blen, &code);
    if (r != 0) {
        *err = r == -2 ? "http" : "answer";
        return -1;
    }
    resp[(size_t)(*body - resp) + blen] = '\0';
    return 0;
}

/* 1: the server has a license for this chip and it is now on the flash; 0 it has none;
 * -1 it did not answer or sent a wrong one */
static int fetch_license(const char **err)
{
    static char resp[4096]; /* the one job thread */
    char        dna[DNA_LEN * 2 + 1], path[96], lic[LIC_CAP], sig[SIG_HEX + 1];
    char        line[LIC_CAP + SIG_HEX + 8];
    const char *body = NULL;
    if (dna_hex(dna) != 0) {
        *err = "dna";
        return -1;
    }
    snprintf(path, sizeof path, SH_LIC_BASE "/license?dna=%s", dna);
    if (get_json(SH_LIC_SERVER, path, resp, sizeof resp, &body, err) != 0) {
        *err = "server";
        return -1;
    }
    if (sh_lic_json_str(body, "lic", lic, sizeof lic) != 0)
        return 0;
    if (sh_lic_json_str(body, "sig", sig, sizeof sig) != 0 || !license_ok(lic, sig)) {
        *err = "answer";
        return -1;
    }
    snprintf(line, sizeof line, "lic %s %s\n", lic, sig);
    int wr = write_file(SH_LIC_PAID_FILE, line);
    pthread_mutex_lock(&g_lm);
    g_lic          = 1;
    g_temp_hash[0] = '\0';
    set_state(ST_PAID, wr ? "flash" : "");
    pthread_mutex_unlock(&g_lm);
    if (!wr)
        unlink(SH_LIC_PENDING_FILE); /* kept when the license could not be written */
    osif_log(OSIF_LOG_OP, "SolarHash paid mode: license received, unlocked%s",
            wr ? " (NOT written to the flash)" : "");
    return 1;
}

/* 1 paid, 0 not yet, -1 no answer. Trust: TLS to SH_LIC_HOST and the invoice itself. */
static int check_paid(const pending *p, const char **err)
{
    static char    resp[8192], pr[SH_LIC_PR_CAP]; /* the one job thread */
    char           pre[80];
    const char    *body = NULL;
    sh_lic_invoice inv;
    if (sh_lic_bolt11(p->pr, &inv) != 0 || inv.msat < (uint64_t)SH_LIC_MIN_SATS * 1000) {
        *err = "answer";
        return -1;
    }
    if (get_json(SH_LIC_HOST, p->path, resp, sizeof resp, &body, err) != 0)
        return -1;
    if (sh_lic_json_bool(body, "settled") != 1)
        return 0;
    if (sh_lic_json_str(body, "pr", pr, sizeof pr) == 0 && strcmp(pr, p->pr))
        return 0; /* settled, but another invoice */
    /* LUD-21 gives the preimage of a paid invoice; a wrong one is not believed */
    if (sh_lic_json_str(body, "preimage", pre, sizeof pre) == 0 && pre[0] &&
            !sh_lic_preimage_ok(pre, inv.hash))
        return 0;
    return 1;
}

/* the invoice is paid: the license, or 24 hours until the server has it */
static void on_paid(const pending *p)
{
    const char    *err = "";
    char           line[128], hex[65];
    sh_lic_invoice inv;
    if (fetch_license(&err) == 1)
        return;
    memset(&inv, 0, sizeof inv);
    sh_lic_bolt11(p->pr, &inv);
    for (int i = 0; i < 32; i++)
        snprintf(hex + 2 * i, 3, "%02x", inv.hash[i]);
    pthread_mutex_lock(&g_lm);
    if (strcmp(hex, g_temp_hash)) { /* once per payment */
        g_temp_until = sh_lic_now() + SH_LIC_TEMP_S;
        g_temp_sats  = p->sats;
        memcpy(g_temp_hash, hex, sizeof g_temp_hash);
        snprintf(line, sizeof line, "temp %lld %u %s\n", g_temp_until, g_temp_sats, g_temp_hash);
        if (write_file(SH_LIC_PAID_FILE, line) != 0)
            osif_log(OSIF_LOG_WARN, "SolarHash paid mode: %s cannot be written", SH_LIC_PAID_FILE);
        osif_log(OSIF_LOG_OP,
                "SolarHash paid mode: %u sats paid, unlocked for 24 h until the license comes",
                p->sats);
    }
    g_quick = BOOT_TRIES;
    set_state(temp_active() ? ST_TEMP : ST_OWED, err);
    pthread_mutex_unlock(&g_lm);
}

/* every remembered invoice once; 1 one was paid, 0 none, -1 nothing answered */
static int check_all(const char **err)
{
    static pending p; /* the one job thread */
    int            answered = 0;
    for (int i = 0;; i++) {
        pthread_mutex_lock(&g_lm);
        int more = i < g_npend;
        if (more)
            p = g_pend[i];
        pthread_mutex_unlock(&g_lm);
        if (!more)
            break;
        int r = check_paid(&p, err);
        if (r == 1) {
            on_paid(&p);
            return 1;
        }
        answered |= r == 0;
    }
    return answered ? 0 : -1;
}

/* a new invoice for sats from the server into *p; 0 ok */
static int ask_invoice(uint32_t sats, pending *p, const char **err)
{
    static char    resp[8192], url[512]; /* the one job thread */
    char           dna[DNA_LEN * 2 + 1], query[128];
    const char    *body = NULL;
    sh_lic_invoice inv;

    if (dna_hex(dna) != 0) {
        *err = "dna";
        return -1;
    }
    snprintf(query, sizeof query, SH_LIC_BASE "/invoice?dna=%s&sats=%u", dna, sats);
    if (get_json(SH_LIC_SERVER, query, resp, sizeof resp, &body, err) != 0) {
        *err = "server";
        return -1;
    }
    memset(p, 0, sizeof *p);
    p->sats = sats;
    /* the invoice must ask for exactly what was chosen, and its check must be on coinos */
    if (sh_lic_json_str(body, "pr", p->pr, sizeof p->pr) || sh_lic_bolt11(p->pr, &inv) ||
            inv.msat != (uint64_t)sats * 1000 || sh_lic_json_str(body, "verify", url, sizeof url) ||
            sh_lic_url_path(url, p->path, sizeof p->path)) {
        *err = "answer";
        return -1;
    }
    return 0;
}

static void fail_asking(const char *err)
{
    pthread_mutex_lock(&g_lm);
    if (g_state == ST_ASKING) /* not cancelled meanwhile */
        set_state(ST_ERROR, err);
    pthread_mutex_unlock(&g_lm);
}

/* before anything can be sold or restored: a key, the chip number and the clock */
static const char *not_ready(void)
{
    char      dna[DNA_LEN * 2 + 1];
    EVP_PKEY *key = server_key();
    int       has = key != NULL;
    EVP_PKEY_free(key);
    if (!has)
        return "nokey";
    if (dna_hex(dna) != 0)
        return "dna";
    return sh_lic_now() < CLOCK_SET ? "time" : NULL;
}

/* the page asked for an invoice */
static void buy(uint32_t sats)
{
    static pending p; /* the one job thread */
    const char    *err = not_ready();

    if (err) {
        fail_asking(err);
        return;
    }
    /* paid before: unlocked at once. The server away: no code is shown */
    int r = fetch_license(&err);
    if (r == 1)
        return;
    if (r < 0) {
        fail_asking(err);
        return;
    }
    if (check_all(&err) == 1) /* an earlier code was paid after all */
        return;
    pthread_mutex_lock(&g_lm);
    for (int i = 0; i < g_npend; i++) { /* the same amount and still valid: the same code */
        sh_lic_invoice inv;
        if (g_pend[i].sats == sats && sh_lic_bolt11(g_pend[i].pr, &inv) == 0 &&
                (long long)inv.created + inv.expiry - sh_lic_now() > 120) {
            p = g_pend[i];
            memmove(g_pend + 1, g_pend, sizeof g_pend[0] * (size_t)i);
            g_pend[0]  = p;
            g_shown_ms = mono_ms();
            if (g_state == ST_ASKING) /* not cancelled meanwhile */
                set_state(ST_WAIT, "");
            pthread_mutex_unlock(&g_lm);
            return;
        }
    }
    pthread_mutex_unlock(&g_lm);
    if (ask_invoice(sats, &p, &err) != 0) {
        osif_log(OSIF_LOG_WARN, "SolarHash paid mode: no invoice (%s)", err);
        fail_asking(err);
        return;
    }
    pthread_mutex_lock(&g_lm);
    if (g_npend == SH_LIC_KEEP)
        g_npend--;
    memmove(g_pend + 1, g_pend, sizeof g_pend[0] * (size_t)g_npend);
    g_pend[0] = p;
    g_npend++;
    store_pending(); /* before the code is shown: nobody pays what a restart would forget */
    g_shown_ms = mono_ms();
    if (g_state == ST_ASKING)
        set_state(ST_WAIT, "");
    pthread_mutex_unlock(&g_lm);
}

/* the page asked for the license of an earlier payment */
static void restore(void)
{
    const char *err = not_ready();
    if (err) {
        fail_asking(err);
        return;
    }
    int r = fetch_license(&err);
    if (r == 1 || check_all(&err) == 1)
        return;
    fail_asking(r < 0 ? "server" : "none");
}

/* one piece of work; the milliseconds to the next one, 0 = nothing left to do */
unsigned sh_lic_step(void)
{
    static pending p; /* the one job thread */
    const char    *err = "";

    pthread_mutex_lock(&g_lm);
    load();
    uint32_t sats = g_buy;
    int      back = g_restore, boot = g_boot, state = g_state, lic = g_lic, wait = owed();
    int      n = g_npend;
    g_buy      = 0;
    g_restore  = 0;
    pthread_mutex_unlock(&g_lm);
    if (lic)
        return 0;
    if (wait) { /* paid: only the license is missing */
        if (fetch_license(&err) == 1)
            return 0;
        pthread_mutex_lock(&g_lm);
        set_state(temp_active() ? ST_TEMP : ST_OWED, err);
        unsigned next = OWED_RETRY_MS;
        if (g_quick > 0) {
            g_quick--;
            next = BOOT_RETRY_MS;
        } else if (temp_active()) {
            long long left = (g_temp_until - sh_lic_now() + 1) * 1000;
            next           = left < (long long)TEMP_RETRY_MS ? (unsigned)left : TEMP_RETRY_MS;
        }
        pthread_mutex_unlock(&g_lm);
        return next;
    }
    if (back) {
        restore();
        return 100;
    }
    if (sats) {
        buy(sats);
        return 100;
    }
    if (boot > 0 && n) { /* after a start: was one of the codes paid meanwhile? */
        int r = check_all(&err);
        if (r == 1)
            return 100;
        pthread_mutex_lock(&g_lm);
        g_boot = r == 0 ? 0 : g_boot - 1;
        if (r == 0 && g_state == ST_IDLE && left_s() > 0) { /* still valid: show it again */
            g_shown_ms = mono_ms();
            set_state(ST_WAIT, "");
        }
        int again = g_boot > 0, waiting = g_state == ST_WAIT;
        pthread_mutex_unlock(&g_lm);
        return again ? BOOT_RETRY_MS : waiting ? POLL_FAST_MS : 0;
    }
    if (state != ST_WAIT || !n)
        return 0;
    ++g_polls;
    if (g_polls % ASK_SERVER_N == 0) {
        if (fetch_license(&err) == 1)
            return 0; /* the server saw the payment although the Nano does not reach coinos */
        err = "";     /* the page must not say "do not pay" while a code is waiting */
    }
    if (g_polls % 6 == 0) { /* now and then the older codes too */
        if (check_all(&err) == 1)
            return 100;
    } else {
        pthread_mutex_lock(&g_lm);
        p = g_pend[0];
        pthread_mutex_unlock(&g_lm);
        if (check_paid(&p, &err) == 1) {
            on_paid(&p);
            return 100;
        }
    }
    pthread_mutex_lock(&g_lm);
    unsigned next = 0;
    if (g_state == ST_WAIT) {
        if (left_s() < -(long long)POLL_LATE_S) {
            set_state(ST_EXPIRED, "");
        } else {
            set_state(ST_WAIT, err); /* err: the page says the check does not get through */
            next = mono_ms() - g_shown_ms < POLL_FAST_FOR ? POLL_FAST_MS : POLL_SLOW_MS;
        }
    }
    pthread_mutex_unlock(&g_lm);
    return next;
}

static void *lic_thread(void *arg)
{
    (void)arg;
    for (;;) {
        unsigned ms = sh_lic_step();
        pthread_mutex_lock(&g_lm);
        if (!ms && !g_buy && !g_restore) {
            g_running = 0;
            pthread_mutex_unlock(&g_lm);
            return NULL;
        }
        pthread_mutex_unlock(&g_lm);
        for (unsigned t = 0; t < ms; t += 200) { /* a new request wakes it */
            usleep(200000);
            pthread_mutex_lock(&g_lm);
            int asked = g_buy != 0 || g_restore;
            pthread_mutex_unlock(&g_lm);
            if (asked)
                break;
        }
    }
}

/* g_lm held */
__attribute__((weak)) int sh_lic_spawn(void)
{
    pthread_t t;
    if (g_running)
        return 0;
    if (pthread_create(&t, NULL, lic_thread, NULL) != 0)
        return -1;
    pthread_detach(t);
    g_running = 1;
    return 0;
}

int sh_lic_unlocked(void)
{
    pthread_mutex_lock(&g_lm);
    load();
    int r = g_lic || temp_active();
    pthread_mutex_unlock(&g_lm);
    return r;
}

void sh_lic_core_start(void)
{
    pthread_mutex_lock(&g_lm);
    load();
    set_state(g_lic ? ST_PAID : temp_active() ? ST_TEMP : owed() ? ST_OWED : ST_IDLE, "");
    if (!g_lic && (g_npend || owed())) {
        g_boot  = BOOT_TRIES;
        g_quick = BOOT_TRIES;
        (void)sh_lic_spawn();
    }
    pthread_mutex_unlock(&g_lm);
}

int sh_lic_reads(const char *args)
{
    return !args || !*args;
}

mc_set_result sh_lic_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    uint32_t sats = 0;
    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    int what = sh_lic_args(args, &sats);
    if (what == SH_LIC_ARG_BAD) {
        snprintf(msg, msgcap, "sh-lic: use buy-<sats, %u..%u>, restore or cancel", SH_LIC_MIN_SATS,
                SH_LIC_MAX_SATS);
        return MC_SET_ERR_ARG;
    }
    pthread_mutex_lock(&g_lm);
    load();
    if (what == SH_LIC_ARG_READ) {
        /* the 24 hours run by the clock, not by the job thread */
        int st = !owed() ? g_state : temp_active() ? ST_TEMP : ST_OWED;
        int n  = snprintf(msg, msgcap, "LIC[%s] STATE[%s] MIN[%u]",
                g_lic || temp_active() ? "on" : "off", g_st[st], SH_LIC_MIN_SATS);
        /* the code of this Nano: the same 8 digits the payment carries as its comment */
        char dna[DNA_LEN * 2 + 1];
        if (n > 0 && (size_t)n < msgcap && dna_hex(dna) == 0)
            snprintf(msg + n, msgcap - (size_t)n, " ID[%s]", dna + DNA_LEN * 2 - 8);
        pthread_mutex_unlock(&g_lm);
        sh_read_quiet();
        return MC_SET_INFO;
    }
    mc_set_result res = MC_SET_OK;
    if (g_lic) {
        snprintf(msg, msgcap, "sh-lic: already unlocked");
        set_state(ST_PAID, "");
    } else if (what == SH_LIC_ARG_CANCEL) {
        g_buy     = 0;
        g_restore = 0;
        g_boot    = 0;
        if (!owed())
            set_state(ST_IDLE, "");
        snprintf(msg, msgcap, "sh-lic: cancelled");
    } else {
        if (owed()) { /* paid already: both only fetch the license now */
            g_restore = 1;
            snprintf(msg, msgcap, "sh-lic: already paid, fetching the license");
        } else if (what == SH_LIC_ARG_RESTORE) {
            g_restore = 1;
            set_state(ST_ASKING, "");
            snprintf(msg, msgcap, "sh-lic: fetching the license");
        } else {
            g_buy = sats;
            set_state(ST_ASKING, "");
            snprintf(msg, msgcap, "sh-lic: asking for an invoice of %u sats", sats);
        }
        if (sh_lic_spawn() != 0) {
            g_buy     = 0;
            g_restore = 0;
            set_state(ST_ERROR, "start");
            snprintf(msg, msgcap, "sh-lic: cannot start");
            res = MC_SET_ERR_HW;
        }
    }
    pthread_mutex_unlock(&g_lm);
    return res;
}
