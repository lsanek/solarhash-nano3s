// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the paid mode (sh_lic.c, sh_lic_core.c, 0.8.32, ADR-0054).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test placeného režimu: faktura, ověření platby, podepsaná licence, výpadek serveru
 *     (24 hodin), restarty, cizí Nano a které povely jsou placené. Faktury vyrobil nezávislý
 *     kodér, licence podepsal Node (soukromý klíč testu už neexistuje).
 */
#include "api_plugin_cmds.h"
#include "sh_lic.h"
#include "sh_tls.h"

#include "osif.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

unsigned sh_lic_step(void);

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        int ok_ = !!(cond); \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        if (!ok_) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

#define T0 1797940000 /* the invoices were made then */
/* 5 000 sats, 1 h */
#define PRE_A  "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define HASH_A "e0e77a507412b120f6ede61f62295b1a7b2ff19d3dcc8f7253e51663470c888e"
static const char *const PR_A =
        "lnbc50u1p4j5ceqpp5urnh55r5z2cjpahduc0ky22mrfajluva8hxg7ujnu5txx3cv3z8qdp92pshj6t"
        "wvusxcumpdejkksrrda5kummn9e5k7sp5yg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3"
        "zyg3qv9f2wg9wtnd0ydslufpen05u8e8c6w57svxwxe8e8ezf54ckzyjzjec80q7gr3e6mt2pyret5r8"
        "ysjcw52awafnyx9u4epxgxy9z6qqqumjg4y";
/* 21 000 sats, 1 day */
#define PRE_B  "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define HASH_B "4ca14526b2751b640d549ce7caf8ac39438592211a0ec370064d57666a682ad6"
static const char *const PR_B =
        "lnbc210u1p4j5ceqpp5fjs52f4jw5dkgr25nnnu479v89pcty3prg8vxuqxf4tkv6ng9ttqdp92pshj6"
        "twvusxcumpdejkksrrda5kummn9e5k7sp5yg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg"
        "3zyg3qxqyz5vq4wt55awfyqpk5dgagus3lefv0dyh33ynj4hdk8ahrlaa70klfxakjufe2kt058ueygl"
        "mjkcvd4gnzqszg7zj56xqqhcstfputyt7drgqw09l7s";
/* 4 999 sats, 10 min */
#define PRE_C  "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
#define HASH_C "c2f480d4dda9f4522b9f6d590011636d904accfe59f12f9d66a0221c2558e3a2"
static const char *const PR_C =
        "lnbc49990n1p4j5ceqpp5ct6gp4xa4869y2uld4vsqytrdkgy4n87t8cjl8tx5q3pcf2cuw3qdp92psh"
        "j6twvusxcumpdejkksrrda5kummn9e5k7sp5yg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3z"
        "yg3zyg3qxqzjc33v9wdunwkfs02truu9eu0ucgw7886k3gmunvj6sskmhp9z3zy5zptqkan4le6tcha9"
        "xx2y6xypxxhhytf4jcpm8ps7wh8qvas3v88sphvz48w";
/* 100 000 sats, 1 h */
#define PRE_D  "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
#define HASH_D "2b26816b927877095c29b14358af3c137109084ba54aa6aa6e19734940d7ae98"
static const char *const PR_D =
        "lnbc1m1p4j5ceqpp59vngz6uj0pmsjhpfk9p43teuzdcsjzzt5492d2nwr9e5jsxh46vqdp92pshj6tw"
        "vusxcumpdejkksrrda5kummn9e5k7sp5yg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3zyg3z"
        "yg3q8kx8wshqz0zklrdf6jgny3pw97kauguhnq5crwh9dhggwmdrgxjp6p8w54p7nn2jmuv76xjzaw7v"
        "7z9wrv95h4y07ct6zwyhymctcxsqy4cnkg";

/* licenses signed by the test key; SH_LIC_PUBKEY_HEX of this build is its public half */
#define LIC_GOOD  "shlic1|0102030405060708|5000|0b7e-11|1797940100"
#define LIC_OTHER "shlic1|020100005ac0be17|5000|0b7e-11|1797940100" /* another chip */
#define LIC_CHEAP "shlic1|0102030405060708|4999|0b7e-11|1797940100"
#define SIG_GOOD \
    "5d50aac72dc79598d304d07228514d7e8f7c50cb88d14f68796666f7508fc749" \
    "ba1aa8dc051574cad0b47fef3a0b49e31bc3857c70fc4acc59fe870d7509c705"
#define SIG_OTHER \
    "9edf602a72cc20952ab4a6d80f72d8cf95f46401fdadb7152ecf96da7187289d" \
    "677c0c24baae589fb71ef94b711f310c9e5d5ed4ccd2fb3b35b8dcbca8843303"
#define SIG_CHEAP \
    "5406d2b8211801d2e16c6b10bdc383ba775f6f53845d8b178b2f36dddc2abf39" \
    "ecef5b47a6215697de1f704b2d180a934ebc8696bbf48be23cc1caefdd7acc01"

static long long   g_now = T0 + 10;
static const char *g_invoice, *g_verify, *g_license; /* the servers' answers */
static const char *g_net, *g_down;                   /* no network / solarhash.cz away */
static char        g_asked[8][256];
static int         g_nasked, g_spawned;

void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}

void sh_read_quiet(void)
{
}

long long sh_lic_now(void)
{
    return g_now;
}

int sh_lic_spawn(void)
{
    g_spawned++;
    return 0;
}

/* the real client is not linked: every request goes through sh_lic_tls_get() below */
int sh_tls_get(const char *host, int port, const char *path, const char *extra_pem, char *resp,
        size_t cap, size_t *len, const char **err)
{
    (void)host;
    (void)port;
    (void)path;
    (void)extra_pem;
    (void)resp;
    (void)cap;
    (void)len;
    *err = "not linked";
    return -1;
}

/* this chip is 0102030405060708, or SH_TEST_DNA */
int mm_dna_read(uint8_t *dna, size_t len)
{
    const char *e = getenv("SH_TEST_DNA");
    for (size_t i = 0; i < len; i++)
        dna[i] = e ? (uint8_t)atoi(e) : (uint8_t)(i + 1);
    return 0;
}

int sh_lic_tls_get(const char *host, const char *path, char *resp, size_t cap, size_t *len,
        const char **err)
{
    int server = !strcmp(host, "solarhash.cz") && !strncmp(path, "/nano-license/v1/", 17);
    int coinos = !strcmp(host, "coinos.io") && strstr(path, "/verify/") != NULL;
    if (g_nasked < 8)
        snprintf(g_asked[g_nasked], sizeof g_asked[0], "%s %s", host, path);
    g_nasked++;
    if (g_net || (server && g_down) || (!server && !coinos)) {
        *err = g_net ? g_net : "connect";
        return -1;
    }
    const char *body = coinos                  ? g_verify
            : strstr(path, "/v1/license?dna=") ? g_license
            : strstr(path, "/v1/invoice?dna=") ? g_invoice
                                               : NULL;
    *len             = (size_t)snprintf(resp, cap,
                        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n%s", body ? body : "{}");
    return 0;
}

static const char *invoice(const char *pr, const char *verify)
{
    static char b[2048];
    snprintf(b, sizeof b, "{\"pr\":\"%s\",\"routes\":[],\"verify\":\"%s\"}", pr, verify);
    return b;
}

static const char *verify(const char *settled, const char *pre, const char *pr)
{
    static char b[2048];
    snprintf(b, sizeof b, "{\"status\":\"OK\",\"settled\":%s,\"preimage\":%s%s%s,\"pr\":\"%s\"}",
            settled, pre ? "\"" : "", pre ? pre : "null", pre ? "\"" : "", pr);
    return b;
}

static const char *license(const char *lic, const char *sig)
{
    static char b[512];
    snprintf(b, sizeof b, "{\"lic\":\"%s\",\"sig\":\"%s\"}", lic, sig);
    return b;
}

static const char *page(void)
{
    static char b[2048];
    FILE       *f = fopen(SH_LIC_FILE, "re");
    size_t      n = f ? fread(b, 1, sizeof b - 1, f) : 0;
    if (f)
        fclose(f);
    b[n] = '\0';
    return b;
}

static const char *cmd(const char *args)
{
    static char msg[128];
    msg[0] = '\0';
    sh_lic_setter(0, args, NULL, msg, sizeof msg, NULL);
    return msg;
}

static void hexs(const uint8_t *p, char *out)
{
    for (int i = 0; i < 32; i++)
        sprintf(out + 2 * i, "%02x", p[i]);
}

#define VERIFY_URL "https://coinos.io/api/lnurl/verify/0b7e-11"

/* core_miner started anew: the statics are fresh in a new process */
static int run_phase(const char *phase);

int main(int argc, char **argv)
{
    if (argc > 1)
        return run_phase(argv[1]);

    printf("== the invoice\n");
    sh_lic_invoice inv;
    char           h[65];
    uint8_t        d[32];
    sh_lic_sha256("abc", 3, d);
    hexs(d, h);
    CHECK(!strcmp(h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
            "SHA-256 of \"abc\"");
    char long_[200];
    memset(long_, 'a', 119);
    sh_lic_sha256(long_, 119, d);
    hexs(d, h);
    CHECK(!strcmp(h, "31eba51c313a5c08226adf18d4a359cfdfd8d2e816b13f4af952f7ea6584dcfb"),
            "SHA-256 over two blocks");
    CHECK(sh_lic_bolt11(PR_A, &inv) == 0 && inv.msat == 5000000 && inv.created == T0 &&
                    inv.expiry == 3600,
            "5 000 sats: amount, time, default expiry");
    hexs(inv.hash, h);
    CHECK(!strcmp(h, HASH_A), "payment hash");
    CHECK(sh_lic_preimage_ok(PRE_A, inv.hash) && !sh_lic_preimage_ok(PRE_B, inv.hash) &&
                    !sh_lic_preimage_ok("zz", inv.hash),
            "the preimage of this invoice only");
    CHECK(sh_lic_bolt11(PR_B, &inv) == 0 && inv.msat == 21000000 && inv.expiry == 86400,
            "21 000 sats, expiry from the invoice");
    CHECK(sh_lic_bolt11(PR_C, &inv) == 0 && inv.msat == 4999000, "4 999 sats (n multiplier)");
    CHECK(sh_lic_bolt11(PR_D, &inv) == 0 && inv.msat == 100000000, "100 000 sats (m)");
    char bad[1200];
    snprintf(bad, sizeof bad, "%s", PR_A);
    bad[4] = '9'; /* 90u instead of 50u: the checksum no longer fits */
    CHECK(sh_lic_bolt11(bad, &inv) != 0, "a changed amount: refused");
    CHECK(sh_lic_bolt11("lnbc1qqqqqqqqqqqqqqqqqqq", &inv) != 0 && sh_lic_bolt11("", &inv) != 0,
            "nonsense: refused");

    printf("== answers of the server\n");
    char s[64];
    CHECK(sh_lic_json_str("{\"a\":1,\"lic\":\"x|y\"}", "lic", s, sizeof s) == 0 &&
                    !strcmp(s, "x|y"),
            "a member of the top object");
    CHECK(sh_lic_json_str("{\"a\":{\"pr\":\"x\"}}", "pr", s, sizeof s) != 0, "not a nested one");
    CHECK(sh_lic_json_str("{\"m\":\"\\\"pr\\\":\\\"x\\\"\",\"pr\":\"y\"}", "pr", s, sizeof s) ==
                            0 &&
                    !strcmp(s, "y"),
            "not one quoted inside a string");
    CHECK(sh_lic_url_path("https://coinos.io/api/x", s, sizeof s) == 0 && !strcmp(s, "/api/x"),
            "a link to coinos.io");
    CHECK(sh_lic_url_path("https://coinos.io.evil.example/api", s, sizeof s) != 0 &&
                    sh_lic_url_path("http://coinos.io/api", s, sizeof s) != 0 &&
                    sh_lic_url_path("https://coinos.io/a b", s, sizeof s) != 0 &&
                    sh_lic_url_path("https://coinos.io/a\r\nHost:x", s, sizeof s) != 0,
            "another host, plain http, a space or a new line: refused");

    printf("== commands\n");
    uint32_t sats = 0;
    CHECK(sh_lic_args("buy-5000", &sats) == SH_LIC_ARG_BUY && sats == 5000, "buy-5000");
    CHECK(sh_lic_args("buy-4999", &sats) == SH_LIC_ARG_BAD &&
                    sh_lic_args("buy-1000001", &sats) == SH_LIC_ARG_BAD &&
                    sh_lic_args("buy--5000", &sats) == SH_LIC_ARG_BAD &&
                    sh_lic_args("buy-5000x", &sats) == SH_LIC_ARG_BAD,
            "under 5 000, over the top, other texts: refused");
    CHECK(sh_lic_args("restore", &sats) == SH_LIC_ARG_RESTORE &&
                    sh_lic_args("cancel", &sats) == SH_LIC_ARG_CANCEL,
            "restore, cancel");
    static const char *const paid[]  = { "volt-3600", "freq-400", "save", "chip-3-10", "guard-0",
         "slot-store-1-t-41", "slot-edit-1", "chiptune-start", "tuned-base", "slot-use-1",
         "slot-l-use-2", "slot-drop-1", "slot-l-name-2-41", "tuned-off", "tuned-on" };
    static const char *const free_[] = { "off", "ping", "clear", "boost-on", "boost-off",
        "autotest-start", "autotest-new", "autotest-stop", "chip-3-0", "chip-all-0", "guard-1",
        "slot-use-0", "slot-l-use-0" };
    sh_tune_req              r;
    for (size_t i = 0; i < sizeof paid / sizeof paid[0]; i++)
        CHECK(sh_tune_parse_args(paid[i], &r) == 0 && sh_lic_paid_cmd(&r), "paid: %s", paid[i]);
    for (size_t i = 0; i < sizeof free_ / sizeof free_[0]; i++)
        CHECK(sh_tune_parse_args(free_[i], &r) == 0 && !sh_lic_paid_cmd(&r), "free: %s", free_[i]);

    /* the flow: every phase is one life of core_miner (a restart between them) */
    static const char *const ph[] = { "clean", "ask", "restart", "noserver", "temp", "license",
        "after", "copied", "clean", "online", "clean", "restore", "clean", "flashed" };
    for (size_t i = 0; i < sizeof ph / sizeof ph[0]; i++) {
        if (!strcmp(ph[i], "clean")) {
            unlink(SH_LIC_PAID_FILE);
            unlink(SH_LIC_PENDING_FILE);
            unlink(SH_LIC_FILE);
            continue;
        }
        char c[600];
        snprintf(c, sizeof c, "%s%s %s", strcmp(ph[i], "copied") ? "" : "SH_TEST_DNA=7 ", argv[0],
                ph[i]);
        fflush(stdout);
        CHECK(system(c) == 0, "phase %s", ph[i]);
    }
    printf("%d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}

static int file_has(const char *path, const char *text)
{
    static char b[8192];
    FILE       *f = fopen(path, "re");
    size_t      n = f ? fread(b, 1, sizeof b - 1, f) : 0;
    if (f)
        fclose(f);
    b[n] = '\0';
    return f && strstr(b, text) != NULL;
}

/* the job thread is not started here: run its steps until it would sleep longer than 100 ms */
static unsigned step(void)
{
    unsigned ms = sh_lic_step();
    return ms == 100 ? sh_lic_step() : ms;
}

#define NONE  "{\"status\":\"none\"}"
#define DNA_Q "dna=0102030405060708"

static int run_phase(const char *phase)
{
    g_license = NONE;
    if (!strcmp(phase, "nokey")) { /* a build without the server's key sells nothing */
        printf("== no key built in\n");
        sh_lic_core_start();
        cmd("buy-5000");
        step();
        CHECK(!sh_lic_unlocked() && strstr(page(), "\"err\":\"nokey\"") && g_nasked == 0,
                "refused, nobody asked");
        return g_fail ? 1 : 0;
    }
    sh_lic_core_start();
    if (!strcmp(phase, "ask")) {
        printf("== a new invoice\n");
        CHECK(!sh_lic_unlocked() && strstr(page(), "\"unlocked\":false,\"state\":\"idle\""),
                "locked, nothing asked");
        CHECK(strstr(cmd(""), "LIC[off] STATE[idle] MIN[5000] ID[") != NULL, "read, with the code");
        CHECK(strstr(cmd("buy-100"), "use buy-") != NULL && g_spawned == 0, "100 sats: no");
        g_down    = "connect";
        g_invoice = invoice(PR_A, VERIFY_URL);
        cmd("buy-5000");
        CHECK(g_spawned == 1 && strstr(page(), "\"state\":\"asking\""), "asking");
        step();
        CHECK(strstr(page(), "\"state\":\"error\"") && strstr(page(), "\"err\":\"server\"") &&
                        !strstr(page(), "lnbc") && access(SH_LIC_PENDING_FILE, F_OK) != 0,
                "solarhash.cz away: said so, no code, nothing to pay");
        g_down    = NULL;
        g_invoice = invoice(PR_C, VERIFY_URL);
        cmd("buy-5000");
        step();
        CHECK(strstr(page(), "\"err\":\"answer\"") && access(SH_LIC_PENDING_FILE, F_OK) != 0,
                "another amount in the invoice: refused, nothing kept");
        g_invoice = invoice(PR_A, "https://evil.example/verify/1");
        cmd("buy-5000");
        step();
        CHECK(strstr(page(), "\"state\":\"error\""), "a check on another host: refused");
        g_invoice = invoice(PR_A, VERIFY_URL);
        g_nasked  = 0;
        cmd("buy-5000");
        step();
        CHECK(!strcmp(g_asked[0], "solarhash.cz /nano-license/v1/license?" DNA_Q),
                "first: was this chip paid before? (%s)", g_asked[0]);
        CHECK(!strcmp(g_asked[1], "solarhash.cz /nano-license/v1/invoice?" DNA_Q "&sats=5000"),
                "then the invoice for this chip (%s)", g_asked[1]);
        CHECK(strstr(page(), "\"state\":\"wait\"") && strstr(page(), "\"sats\":5000") &&
                        strstr(page(), PR_A) && strstr(page(), "\"left\":3590"),
                "the code and its time on the page");
        CHECK(file_has(SH_LIC_PENDING_FILE, "5000 /api/lnurl/verify/0b7e-11 lnbc"),
                "kept on the flash before anybody pays");
        g_verify = verify("false", NULL, PR_A);
        CHECK(step() == 5000 && !sh_lic_unlocked(), "not paid yet: again in 5 s");
        g_verify = verify("true", PRE_B, PR_A);
        step();
        CHECK(!sh_lic_unlocked(), "\"settled\" with a preimage of something else: not believed");
        g_verify = verify("true", PRE_B, PR_B);
        step();
        CHECK(!sh_lic_unlocked(), "\"settled\" for another invoice: no");
        g_net = "tls verify";
        step();
        CHECK(!sh_lic_unlocked() && strstr(page(), "\"state\":\"wait\"") &&
                        strstr(page(), "\"err\":\"tls verify\""),
                "the certificate does not fit: still locked, said so");
        g_net = NULL;
        cmd("cancel");
        CHECK(strstr(page(), "\"state\":\"idle\"") && !strstr(page(), "lnbc"), "cancel");
        g_nasked = 0;
        g_verify = verify("false", NULL, PR_A);
        cmd("buy-5000");
        step();
        CHECK(strstr(g_asked[1], "coinos.io ") && !strstr(g_asked[2], "/invoice?") &&
                        strstr(page(), PR_A),
                "asked again: the same code, no new invoice");
    } else if (!strcmp(phase, "restart")) {
        printf("== restart before the payment is seen\n");
        g_net = "dns";
        CHECK(step() == 30000 && !sh_lic_unlocked(), "no network yet: tried again");
        g_net    = NULL;
        g_verify = verify("false", NULL, PR_A);
        CHECK(step() == 5000 && strstr(page(), "\"state\":\"wait\"") && strstr(page(), PR_A),
                "not paid: the code is shown again");
        g_now += 3600 + 700;
        CHECK(step() == 0 && strstr(page(), "\"state\":\"expired\""), "ran out");
    } else if (!strcmp(phase, "noserver")) {
        printf("== paid, but solarhash.cz does not answer\n");
        g_verify = verify("true", PRE_A, PR_A);
        g_down   = "connect";
        g_now    = T0 + 86400;
        step();
        CHECK(sh_lic_unlocked(), "unlocked for now");
        CHECK(strstr(page(), "\"unlocked\":true,\"state\":\"temp\"") &&
                        strstr(page(), "\"left\":86400"),
                "the page knows: 24 hours");
        CHECK(file_has(SH_LIC_PAID_FILE, "temp 1798112800 5000 " HASH_A), "written to the flash");
        CHECK(access(SH_LIC_PENDING_FILE, F_OK) == 0, "the invoice is kept");
        CHECK(strstr(cmd("buy-5000"), "already paid") != NULL, "no second payment asked");
    } else if (!strcmp(phase, "temp")) {
        printf("== the 24 hours\n");
        g_down = "connect";
        g_now  = T0 + 86400 + 100;
        CHECK(sh_lic_unlocked() && strstr(cmd(""), "LIC[on] STATE[temp]"), "still unlocked");
        g_nasked = 0;
        CHECK(step() == 30000 && g_nasked == 1 && strstr(g_asked[0], "/v1/license?"),
                "only the license is asked for, soon again");
        for (int i = 0; i < 30; i++)
            step();
        CHECK(step() == 600000, "later every 10 minutes");
        g_now = 100;
        CHECK(!sh_lic_unlocked(), "a clock that was never set: locked");
        g_now = T0;
        CHECK(!sh_lic_unlocked(), "a clock turned back beyond the 24 hours: locked");
        g_now = T0 + 2 * 86400 + 1;
        CHECK(!sh_lic_unlocked(), "24 hours over: locked");
        g_verify = verify("true", PRE_A, PR_A);
        g_nasked = 0;
        CHECK(step() == 3600000 && !sh_lic_unlocked() && g_nasked == 1,
                "the same payment gives no new 24 hours; asked every hour");
        CHECK(strstr(page(), "\"unlocked\":false,\"state\":\"owed\""), "the page knows");
    } else if (!strcmp(phase, "license")) {
        printf("== the server is back\n");
        g_now     = T0 + 3 * 86400;
        g_license = license(LIC_OTHER, SIG_OTHER);
        step();
        CHECK(!sh_lic_unlocked(), "a license of another chip: refused");
        g_license = license(LIC_GOOD, SIG_OTHER);
        step();
        CHECK(!sh_lic_unlocked(), "a signature that does not fit: refused");
        g_license = license(LIC_CHEAP, SIG_CHEAP);
        step();
        CHECK(!sh_lic_unlocked(), "signed, but under 5 000 sats: refused");
        g_license = license(LIC_GOOD, SIG_GOOD);
        CHECK(step() == 0 && sh_lic_unlocked(), "the license: unlocked for good");
        CHECK(strstr(page(), "\"unlocked\":true,\"state\":\"paid\""), "the page knows");
        CHECK(file_has(SH_LIC_PAID_FILE, "lic " LIC_GOOD " " SIG_GOOD), "written to the flash");
        CHECK(access(SH_LIC_PENDING_FILE, F_OK) != 0, "nothing waits any more");
    } else if (!strcmp(phase, "after")) {
        printf("== next start\n");
        g_nasked = 0;
        g_now    = 100; /* even before the clock is set */
        CHECK(sh_lic_unlocked() && step() == 0 && g_nasked == 0, "stays unlocked, asks nobody");
        CHECK(strstr(cmd("buy-5000"), "already unlocked") != NULL, "nothing to buy");
    } else if (!strcmp(phase, "copied")) {
        printf("== the file copied to another Nano\n");
        CHECK(!sh_lic_unlocked(), "locked there");
    } else if (!strcmp(phase, "online")) {
        printf("== paid with the server there\n");
        g_invoice = invoice(PR_A, VERIFY_URL);
        g_verify  = verify("false", NULL, PR_A);
        cmd("buy-5000");
        step();
        g_verify  = verify("true", PRE_A, PR_A);
        g_license = license(LIC_GOOD, SIG_GOOD);
        step();
        CHECK(sh_lic_unlocked() && strstr(page(), "\"state\":\"paid\"") &&
                        file_has(SH_LIC_PAID_FILE, "lic "),
                "unlocked for good at once");
    } else if (!strcmp(phase, "restore")) {
        printf("== an earlier payment\n");
        cmd("restore");
        step();
        CHECK(!sh_lic_unlocked() && strstr(page(), "\"err\":\"none\""), "none for this chip");
        g_down = "connect";
        cmd("restore");
        step();
        CHECK(strstr(page(), "\"err\":\"server\""), "server away: said so");
        g_down    = NULL;
        g_license = license(LIC_GOOD, SIG_GOOD);
        cmd("restore");
        step();
        CHECK(sh_lic_unlocked(), "found: unlocked");
    } else {
        printf("== buying again after a new flash\n");
        g_license = license(LIC_GOOD, SIG_GOOD);
        g_nasked  = 0;
        cmd("buy-5000");
        step();
        CHECK(sh_lic_unlocked() && g_nasked == 1, "the old license, no new invoice");
    }
    return g_fail ? 1 : 0;
}
