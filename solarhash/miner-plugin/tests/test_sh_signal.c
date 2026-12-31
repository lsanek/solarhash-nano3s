// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – unit test of the messages to Signal (krok 242, ADR-0103).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test zpráv na Signal: nastavení, příkaz, kdy se co pošle, výpadek spojení, žádný klíč venku.
 */
#include "api_plugin_cmds.h"
#include "sh_diary.h"
#include "sh_signal.h"

#include "osif.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int  g_fail;
static void check(int ok, const char *what)
{
    printf("  %s: %s\n", ok ? "ok" : "FAIL", what);
    g_fail += !ok;
}

/* ---- the service ---- */
static int         g_net    = 1, g_calls;
static const char *g_answer = "HTTP/1.1 200 OK\r\n\r\nMessage sent", *g_err = "connect";
static char        g_path[4096], g_text[2048];
static char        g_logged[65536];

static uint64_t g_now;

void osif_log(osif_loglvl_t level, const char *fmt, ...) /* everything the module logs */
{
    va_list ap;
    size_t  n = strlen(g_logged);
    (void)level;
    va_start(ap, fmt);
    vsnprintf(g_logged + n, sizeof g_logged - n, fmt, ap);
    va_end(ap);
}
uint64_t osif_now_ms(void)
{
    return g_now;
}

int sh_signal_tls_get(const char *host, const char *path, char *resp, size_t cap, size_t *len,
        const char **err)
{
    g_calls++;
    if (strcmp(host, "signal.callmebot.com"))
        return -1;
    if (!g_net) {
        *err = g_err;
        return -1;
    }
    snprintf(g_path, sizeof g_path, "%s", path);
    const char *p = strstr(path, "&text=");
    size_t      n = 0;
    for (p = p ? p + 6 : ""; *p && n + 1 < sizeof g_text; p++) {
        unsigned c = (unsigned char)*p;
        if (c == '%') {
            sscanf(p + 1, "%2x", &c);
            p += 2;
        }
        g_text[n++] = (char)c;
    }
    g_text[n] = 0;
    *len      = (size_t)snprintf(resp, cap, "%s", g_answer);
    return 0;
}
int sh_tls_get(const char *h, int p, const char *a, const char *e, char *r, size_t c, size_t *l,
        const char **x);
int sh_tls_get(const char *h, int p, const char *a, const char *e, char *r, size_t c, size_t *l,
        const char **x)
{
    (void)h, (void)p, (void)a, (void)e, (void)r, (void)c, (void)l;
    *x = "tls";
    return -1;
}
__thread int sh_tls_wait_s;

static int g_page = 1; /* the page after the login; 0 = port 4028 */
int        mc_api_peer_trusted(void)
{
    return g_page;
}

static char g_msg[112]; /* the reply of the API holds 111 characters */
static int  cmd(const char *args)
{
    return (int)sh_signal_setter(0, args, NULL, g_msg, sizeof g_msg, NULL);
}

/* ---- a Nano that mines well ---- */
static sh_light_in          g_in;
static sh_light_keys        g_w, g_c;
static struct sh_diary_look g_l;

static void fresh(void)
{
    unlink(SH_SIGNAL_FILE);
    unlink(SH_SIGNAL_BOOT_FILE);
    sh_signal_reset();
    memset(&g_in, 0, sizeof g_in);
    memset(&g_l, 0, sizeof g_l);
    g_in.now         = 1798000000;
    g_in.guard_low   = -1;
    g_in.chips       = 12;
    g_in.pool_ok     = 1;
    g_in.wifi_q      = 80;
    g_in.softoff_api = 3;
    for (int i = 0; i < 12; i++)
        g_in.temp[i] = 85, g_in.mw[i] = 1000, g_in.pass[i] = 10000;
    g_l.in          = &g_in;
    g_l.warn        = &g_w;
    g_l.caut        = &g_c;
    g_l.boot_reason = 0x03;
    g_l.ready       = 1;
    g_now           = 1000000;
    g_net           = 1;
    g_calls         = 0;
    g_answer        = "HTTP/1.1 200 OK\r\n\r\nMessage sent";
    g_text[0]       = 0;
}

/* seconds of the real loop: the light every 2 s, the sender every 5 s; all texts sent */
static char g_all[16384];
static int  run(int s)
{
    int sent = 0;
    g_all[0] = 0;
    for (int i = 0; i < s; i += 2) {
        g_now += 2000;
        g_in.now += 2;
        sh_light_eval(&g_in, &g_w, &g_c);
        g_l.standby = g_in.softoff == g_in.softoff_api;
        sh_signal_look(&g_l, g_now);
        if (i % 6 == 0 && sh_signal_pump(g_now) == 1) {
            sent++;
            strncat(g_all, g_text, sizeof g_all - strlen(g_all) - 2);
            strcat(g_all, "|");
        }
    }
    return sent;
}
static int count(const char *in, const char *what)
{
    int n = 0;
    for (; (in = strstr(in, what)) != NULL; in += strlen(what))
        n++;
    return n;
}

/* +420777111222, Abc123456, Dilna */
#define SET_CS "set-cs-2b343230373737313131323232-416263313233343536-44696c6e61"
static void ready(void)
{
    fresh();
    (void)cmd(SET_CS);
    (void)run(40); /* the test message is out */
}

int main(void)
{
    sh_signal_cfg c, d;
    char          line[256], url[2048];
    int           ev = -1;

    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    printf("== settings\n");
    check(sh_signal_parse("", &c) < 0 && !c.on && c.ev == SH_SIG_DEFAULT && c.end && !c.to[0],
            "nothing set: off, all but the errors");
    check(sh_signal_args(NULL, &c, &ev) == SH_SIG_OP_READ && !sh_signal_args("", &c, &ev),
            "no arguments = read");
    check(sh_signal_args(SET_CS, &c, &ev) == SH_SIG_OP_SET && !strcmp(c.to, "+420777111222") &&
                    !strcmp(c.key, "Abc123456") && !strcmp(c.name, "Dilna") && !c.en,
            "set");
    c.on = 1;
    check(!sh_signal_line(&c, line, sizeof line) && !sh_signal_parse(line, &d) && d.on &&
                    !strcmp(d.to, c.to) && !strcmp(d.key, c.key) && !strcmp(d.name, c.name) &&
                    d.ev == c.ev && d.end == c.end && d.en == c.en,
            "the file and back");
    strcpy(c.name, "Nano 1 - sklep");
    check(!sh_signal_line(&c, line, sizeof line) && !sh_signal_parse(line, &d) &&
                    !strcmp(d.name, c.name),
            "a name with spaces");
    c.name[0] = 0;
    check(!sh_signal_line(&c, line, sizeof line) && !sh_signal_parse(line, &d) && !d.name[0],
            "no name");
    const char *bad[] = { "set", "set-cs-", "set-cs--", "set-de---", "set-cs-2b34--",
        "set-cs-2b34323037373731313132323-616263-", "set-cs-2b343230373737313131323232-6126-",
        "set-cs-2b343230373737313131323232-616263-0a", "set-cs-2b343230373737313131323232-616263",
        "set-cs-2b343230373737313131323232-616263-41-41", "heat", "heat-", "heat-on-off", "x-on",
        "onn", "set-cs-343230373737313131323232-616263-", "set-cs-zz-616263-",
        "set-cs-2b343230373737313131323232-616263-41414141414141414141414141414141"
        "41" };
    int         ok    = 1;
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        if (sh_signal_args(bad[i], &c, &ev) >= 0) {
            printf("  taken: %s\n", bad[i]);
            ok = 0;
        }
    check(ok, "bad commands, numbers, keys and names are refused");
    static const char *const kinds[] = { "heat", "stop", "chips", "pool", "guard", "boot", "block",
        "err" };
    for (int i = 0; i < SH_SIG_KINDS; i++) {
        char a[24];
        snprintf(a, sizeof a, "%s-on", kinds[i]);
        ok = ok && sh_signal_args(a, &c, &ev) == SH_SIG_OP_EV_ON && ev == i;
        snprintf(a, sizeof a, "%s-off", kinds[i]);
        ok = ok && sh_signal_args(a, &c, &ev) == SH_SIG_OP_EV_OFF && ev == i;
    }
    check(ok, "every kind on and off");
    check(sh_signal_args("end-on", &c, &ev) == SH_SIG_OP_END_ON &&
                    sh_signal_args("end-off", &c, &ev) == SH_SIG_OP_END_OFF &&
                    sh_signal_args("test", &c, &ev) == SH_SIG_OP_TEST &&
                    sh_signal_args("del", &c, &ev) == SH_SIG_OP_DEL,
            "the other words");

    printf("== texts\n");
    ok = 1;
    for (int k = 0; k < SH_SIG_KINDS; k++)
        for (int en = 0; en < 2; en++)
            for (int v = 1; v <= 3; v++)
                for (int o = 0; o < 2; o++) {
                    int r    = sh_signal_text(k, o, v, en, line, sizeof line);
                    int none = o && (k == SH_SIG_BOOT || k == SH_SIG_BLOCK);
                    if ((r == 0) == none ||
                            (!r &&
                                    (strstr(line, "error") || strchr(line, '\n') ||
                                            strlen(line) + 7 > SH_SIG_LINE)))
                        ok = 0;
                }
    check(ok, "every kind has its words in both languages (no word the answer is judged by)");
    check(!sh_signal_text(SH_SIG_HEAT, 0, 107, 0, line, sizeof line) &&
                    strstr(line, "nejteplejší čip má 107 °C"),
            "the temperature");
    strcpy(c.to, "+420777111222");
    strcpy(c.key, "Abc123456");
    check(!sh_signal_url(&c, "a b&c\nž+%", url, sizeof url) &&
                    !strcmp(url,
                            "/signal/send.php?phone=%2B420777111222&apikey=Abc123456&text="
                            "a%20b%26c%0A%C5%BE%2B%25"),
            "the address");
    check(sh_signal_url(&c, "aaaaaaaaaa", url, 60) < 0, "too long: refused, not cut");

    printf("== the command\n");
    fresh();
    check(cmd("") == MC_SET_INFO &&
                    !strcmp(g_msg, "SIGNAL[off] TO[] EV[7f] END[1] LAST[- 0] NAME[]"),
            g_msg);
    check(cmd("on") != MC_SET_OK && cmd("test") != MC_SET_OK && cmd("heat-off") != MC_SET_OK,
            "without a number and a key: refused");
    check(cmd(SET_CS) == MC_SET_OK && cmd("") == MC_SET_INFO &&
                    strstr(g_msg, "SIGNAL[on] TO[222] EV[7f] END[1] LAST[wait 0] NAME[Dilna]"),
            g_msg);
    struct stat sb;
    check(stat(SH_SIGNAL_FILE, &sb) == 0 && (sb.st_mode & 0777) == 0600, "the file only for root");
    check(run(10) == 1 && strstr(g_text, "SolarHash – Dilna\n") && strstr(g_text, "Zkouška"),
            g_text);
    check(cmd("") == MC_SET_INFO && strstr(g_msg, "LAST[ok 1") && !strstr(g_msg, "Abc") &&
                    !strstr(g_msg, "777"),
            "the read shows neither the number nor the key");
    g_page = 0;
    check(cmd("") != MC_SET_INFO && !strstr(g_msg, "222") && !strstr(g_msg, "Dilna") &&
                    !strstr(g_msg, "LAST"),
            "port 4028 (no login): not even the end of the number");
    g_page = 1;
    check(cmd("set-en---4e616e6f") == MC_SET_OK && run(40) == 1 &&
                    strstr(g_path, "phone=%2B420777111222&apikey=Abc123456&") &&
                    strstr(g_text, "SolarHash – Nano\n") && strstr(g_text, "Test: messages"),
            "a new name and language, the number and the key stay");
    /* krok 244: the code of an account with a hidden number (36 characters) */
    check(cmd("set-cs-32356137643332622d306335312d343464382d623131622d633562633733323934616263-"
              "313233343536-"
              "41414141414141414141414141414141") == MC_SET_OK &&
                    run(40) == 1 &&
                    strstr(g_path, "phone=25a7d32b-0c51-44d8-b11b-c5bc73294abc&apikey=123456&"),
            "the code of the account instead of the number");
    sh_signal_reset();
    check(cmd("") == MC_SET_INFO && strstr(g_msg, "TO[abc]") && !strstr(g_msg, "25a7"),
            "kept over a restart, only its end is shown");
    (void)cmd(SET_CS);
    check(cmd("err-on") == MC_SET_OK && cmd("pool-off") == MC_SET_OK && cmd("end-off") == 0, "set");
    sh_signal_reset(); /* a restart of the Nano */
    check(cmd("") == MC_SET_INFO && strstr(g_msg, "SIGNAL[on] TO[222] EV[f7] END[0]"), g_msg);
    check(cmd("del") == MC_SET_OK && access(SH_SIGNAL_FILE, F_OK) != 0 && cmd("") == MC_SET_INFO &&
                    strstr(g_msg, "SIGNAL[off] TO[] EV[7f] END[1] LAST[- 0]"),
            "deleted: nothing is left");

    printf("== what is sent and when\n");
    ready();
    check(run(3600) == 0, "an hour of good mining: nothing");
    g_in.temp[4] = 106;
    check(run(40) == 1 && strstr(g_all, "nejteplejší čip má 106 °C"), "heat: at once");
    check(run(3600) == 0, "still hot: not again");
    g_in.temp[4] = 90;
    check(run(50) == 0 && run(60) == 1 && strstr(g_all, "🟢 Teplota"), "over after a minute");
    ready();
    ev = 0;
    for (int i = 0; i < 90; i++) { /* around the limit */
        g_in.temp[4] = i % 2 ? 106 : 104;
        ok           = run(20);
        ev += ok;
    }
    check(ev == 1, "around the limit for half an hour: one message");
    ready();
    g_in.pool_ok = 0;
    ok           = run(170) == 0;
    g_in.pool_ok = 1;
    check(ok && run(600) == 0, "a pool away for under 3 min: nothing");
    g_in.pool_ok = 0;
    check(run(200) == 1 && strstr(g_all, "Pool neodpovídá"), "a pool away for 3 min");
    g_in.pool_ok = 1;
    check(run(90) == 1 && strstr(g_all, "Pool zase odpovídá"), "and back");
    ready();
    g_in.softoff = 1;
    check(run(110) == 0 && run(60) == 1 && strstr(g_all, "Těžba stojí"), "the mining stands 2 min");
    ready();
    g_in.softoff = 3;
    for (int i = 0; i < 12; i++)
        g_in.mw[i] = g_in.pass[i] = 0;
    g_in.pool_ok = 0;
    check(run(3600) == 0, "the user's standby: nothing");
    ready();
    g_in.mw[3] = g_in.pass[3] = 0;
    check(run(590) == 0 && run(60) == 1 && strstr(g_all, "počítá jen 11"), "a chip out for 10 min");
    ready();
    g_in.guard_low = 4, g_in.guard_st = 0, g_in.guard_wait = 1;
    check(run(20) == 1 && strstr(g_all, "nad pojistkou"), "the power fuse");
    g_in.guard_st = 1;
    ready();
    g_in.guard_low = 4, g_in.guard_st = 1;
    check(run(20) == 1 && strstr(g_all, "třikrát 105"), "three times 105 degC");
    ready();
    g_in.fail[6] = 900;
    check(run(3600) == 0, "errors: off from the start");
    check(cmd("err-on") == 0 && run(3600) == 1 && strstr(g_all, "Čip 7"), "switched on: told");
    ready();
    g_l.block = 1;
    check(run(60) == 1 && strstr(g_all, "NALEZEN BLOK"), "a block, once");
    g_l.block = 0;
    ready();
    (void)cmd("heat-off");
    g_in.temp[0] = 110;
    check(run(600) == 0, "a kind switched off: nothing");
    ready();
    (void)cmd("end-off");
    g_in.temp[0] = 110;
    ok           = run(60) == 1;
    g_in.temp[0] = 80;
    check(ok && run(600) == 0, "without the messages that it is over");
    ready();
    (void)cmd("off");
    g_in.temp[0] = 110;
    check(run(600) == 0, "all off: nothing");
    ready();
    (void)cmd("set-en---");
    (void)run(40);
    g_in.temp[0] = 110;
    check(run(20) == 1 && strstr(g_all, "Overheating") && strstr(g_all, "SolarHash\n"),
            "in English, no name");

    printf("== a start\n");
    for (int b = 0; b < 4; b++) {
        static const struct {
            unsigned r;
            int      n;
        } t[] = { { 0x01, 1 }, { 0x02, 0 }, { 0x03, 0 }, { 0x0D, 0 } };
        ready();
        unlink(SH_SIGNAL_BOOT_FILE);
        sh_signal_reset();
        g_l.boot_reason = t[b].r;
        g_in.now        = 1000; /* the clock is not set yet */
        ok              = run(30) == 0;
        g_in.now        = 1798000000;
        ok              = ok && run(60) == t[b].n && (!t[b].n || strstr(g_all, "znovu běží"));
        sh_signal_reset(); /* only core_miner again */
        ok = ok && run(60) == 0;
        check(ok, b ? "asked for: nothing" : "after a power cut: told once, with the clock set");
    }
    ready();
    unlink(SH_SIGNAL_BOOT_FILE);
    sh_signal_reset();
    g_in.plast_t = g_in.now - 100;
    check(run(60) == 1 && strstr(g_all, "nad 155 W") && !strstr(g_all, "znovu běží"),
            "the restart over the power limit");

    printf("== the connection\n");
    ready();
    g_net        = 0;
    g_in.temp[0] = 110;
    ok           = run(60) == 0;
    g_in.pool_ok = 0;
    ok           = ok && run(3600) == 0;
    check(ok && g_calls < 15, "no connection for an hour: a few tries only");
    check(cmd("") == MC_SET_INFO && strstr(g_msg, "LAST[connect "), g_msg);
    g_net = 1;
    check(run(620) == 1 && strstr(g_all, "Přehřátí") && strstr(g_all, "Pool neodpovídá") &&
                    count(g_all, "SolarHash") == 1,
            "then both in one message");
    ready();
    g_net        = 0;
    g_in.temp[0] = 110;
    (void)run(13 * 3600);
    g_net = 1;
    check(run(1200) == 0, "older than 12 hours: no longer news");
    ready();
    g_answer     = "HTTP/1.1 200 OK\r\n\r\n<b>APIKey is invalid</b>";
    g_calls      = 0;
    g_in.temp[0] = 110;
    check(run(7200) == 0 && g_calls == 3 && cmd("") == MC_SET_INFO &&
                    strstr(g_msg, "LAST[refused "),
            "a wrong key: three tries, said why");
    ready();
    g_net = 0, g_err = "no answer", g_calls = 0;
    g_in.temp[0] = 110;
    check(run(7200) == 0 && g_calls == 3, "no answer (it may have gone out): not for ever");
    g_err = "connect";
    ready();
    g_answer     = "HTTP/1.1 503 Busy\r\n\r\nerror";
    g_in.temp[0] = 110;
    ok           = run(600) == 0;
    g_answer     = "HTTP/1.1 200 OK\r\n\r\nqueued";
    check(ok && run(700) == 1, "the service is busy: later");
    ready();
    g_net = 0;
    (void)cmd("end-on");
    for (int i = 0; i < 40; i++) { /* the queue is full, the newest stay */
        g_l.block = !g_l.block;
        (void)run(2);
    }
    g_net = 1;
    check(run(700) == 1 && count(g_all, "BLOK") == SH_SIG_QUEUE, "a full queue: the newest 12");

    check(!strstr(g_logged, "777111222") && !strstr(g_logged, "Abc123456") &&
                    strstr(g_logged, "message sent"),
            "neither the number nor the key in the log");
    printf("test_sh_signal: %d FAIL\n", g_fail);
    return g_fail != 0;
}
