// SPDX-License-Identifier: Elastic-2.0
/*
 * Tests of the diary of the Nano (krok 211, ADR-0079). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test deníku: minutové řádky, události, výstrahy, které jen problikly, střídání souborů.
 */
#include "sh_bbox.h"
#include "sh_diary.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        if (cond) { \
            printf("  ok: "); \
        } else { \
            printf("  FAIL: "); \
            g_fail++; \
        } \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

static char g_text[2 * SH_DIARY_SEG];

static const char *file(long n)
{
    char p[256];
    snprintf(p, sizeof p, "%s/" SH_DIARY_NAME "%ld.csv", SH_DIARY_DIR, n);
    FILE  *f = fopen(p, "r");
    size_t k = 0;
    if (f) {
        k = fread(g_text, 1, sizeof g_text - 1, f);
        fclose(f);
    }
    g_text[k] = '\0';
    return g_text;
}

static int count(const char *text, const char *what)
{
    int n = 0;
    for (const char *p = text; (p = strstr(p, what)) != NULL; p++)
        n++;
    return n;
}

static void now_file(int w, int state)
{
    sh_bbox_rec r = { .t = (long long)time(NULL),
        .w               = w,
        .vin_mv          = 27900,
        .iin_ma          = 5700,
        .rail_mv         = 3840,
        .pll             = 504,
        .tmax            = 97,
        .fan             = 40,
        .state           = state };
    char        line[96];
    FILE       *f = fopen(SH_BBOX_NOW, "w");
    if (f && sh_bbox_line(&r, line, sizeof line) == 0)
        fprintf(f, "%s\n", line);
    if (f)
        fclose(f);
}

static sh_light_in          g_in;
static sh_light_keys        g_w, g_c;
static struct sh_diary_look g_l = { .in = &g_in, .warn = &g_w, .caut = &g_c };
static uint64_t             g_t = 1000;

static void looks(int seconds)
{
    for (int i = 0; i < seconds; i += 2) {
        g_t += 2000;
        sh_diary_look(&g_l, g_t);
    }
}

static void key(sh_light_keys *k, const char *name)
{
    k->n = name ? 1 : 0;
    if (name)
        snprintf(k->k[0], sizeof k->k[0], "%s", name);
}

int main(void)
{
    long first, last;
    char out[64], big[200];
    CHECK(system("rm -rf '" SH_DIARY_DIR "' && mkdir -p '" SH_DIARY_DIR "'") == 0, "folder");
    CHECK(sh_diary_range(&first, &last) == 0 && !first && !last, "nothing yet");

    printf("== the first minutes\n");
    g_in.chips = 12;
    for (int i = 0; i < 12; i++) {
        g_in.temp[i] = 80 + i;
        g_in.pass[i] = 990;
        g_in.fail[i] = 10;
    }
    g_in.wifi_q     = 34;
    g_l.ths_x100    = 722;
    g_l.tboard      = 45;
    g_l.mode        = 2;
    g_l.pool_url    = "stratum+tcp://a.example:3333";
    g_l.boot_reason = 0x0D;
    g_l.version     = "test";
    now_file(160, SH_BBOX_PROF);
    looks(10);
    CHECK(!count(file(1), "start"), "the board did not answer yet: no start line");
    g_l.ready = 1;
    looks(20);
    now_file(165, SH_BBOX_PROF);
    looks(40);
    const char *t = file(1);
    CHECK(count(t, ";start;0x0D.0 test\n") == 1 && count(t, "E;") == 1, "one start:\n%s", t);
    CHECK(count(t, "M;") == 1 && strstr(t, ";165;27900;3840;504;7.22;91;45;40;100;34;0;2;prof;0\n"),
            "one line a minute");
    CHECK(count(t, "C;") == 1 && strstr(t, ";80/100;81/100;"), "the chips");
    g_l.fan = 57; /* krok 231: what the page shows, not the 0 of the crash record */
    now_file(165, SH_BBOX_PROF);
    looks(62);
    t = file(1);
    CHECK(strstr(t, ";91;45;57;"), "krok 231: the fan duty of core_miner in the line");
    sh_diary_reset();
    looks(10);
    CHECK(count(file(1), ";start;") == 1, "core_miner started again in the same run: no new start");

    printf("== alerts\n");
    looks(200);
    for (int i = 0; i < 40; i++) { /* a weak Wi-Fi at its limit, as on 24. 12. */
        key(&g_c, i % 2 ? "wifi" : NULL);
        looks(6);
    }
    CHECK(count(file(1), ";caut;wifi") == 20 && count(file(1), ";ok;wifi") == 19,
            "krok 232: every coming and going, however short");
    key(&g_c, NULL);
    looks(2);
    CHECK(count(file(1), ";ok;wifi") == 20, "it goes: there at once");
    key(&g_c, "wifi");
    looks(2);
    CHECK(count(file(1), ";caut;wifi") == 21, "and it comes");
    key(&g_c, NULL);
    looks(2);
    key(&g_w, "hot");
    looks(2);
    CHECK(count(file(1), ";warn;hot") == 1, "a red one at once");
    key(&g_w, NULL);
    looks(80);
    CHECK(count(file(1), ";ok;hot") == 1, "over");

    printf("== changes\n");
    g_l.pool     = 1;
    g_l.pool_url = "stratum+tcp://b.example;x,\"3333";
    looks(6);
    g_l.pool = 0;
    looks(12);
    CHECK(count(file(1), ";pool;") == 2, "krok 232: a pool for 6 s is there too, and back");
    g_l.pool = 1;
    looks(14);
    CHECK(count(file(1), ";pool;2 stratum+tcp://b.example x  3333\n") == 2,
            "the other pool, cleaned");
    g_l.mode    = 0;
    g_l.standby = 1;
    g_l.search  = 2;
    g_l.block   = 1;
    now_file(60, SH_BBOX_FACTORY);
    looks(16);
    t = file(1);
    CHECK(count(t, ";mode;0\n") == 1 && count(t, ";standby;on\n") == 1 &&
                    count(t, ";search;chips\n") == 1 && count(t, ";block;\n") == 1 &&
                    count(t, ";run;fac\n") == 1,
            "mode, standby, tuning, block, factory");

    printf("== commands of the user\n");
    sh_diary_set("sh-tune", "slot-use-2", 1);
    sh_diary_set("sh-tune", "slot-use-2", 1);
    sh_diary_set("sh-tune", "slot-use-3", 1);
    sh_diary_set("sh-wnet", "join-44c5af6d-74616a6e65", 1);
    sh_diary_set("sh-pools", "set-1-secret", 0);
    sh_diary_set("sh-tune", "slot-name-1-4c69626f72", 1);
    t = file(1);
    CHECK(count(t, ";set;ok sh-tune slot-use-2\n") == 2 &&
                    count(t, ";set;ok sh-tune slot-use-3\n") == 1,
            "krok 232: every command with its words");
    CHECK(count(t, ";set;ok sh-wnet\n") == 1 && count(t, ";set;no sh-pools\n") == 1 &&
                    !count(t, "join") && !count(t, "secret") && !count(t, "4c69"),
            "no password, pool or name");
    sh_diary_clean("a;b\n\"c\"|\xc3\xa1", out, sizeof out);
    CHECK(!strcmp(out, "a b  c    "), "clean: [%s]", out);

    printf("== messages of the plugin (krok 231)\n");
    sh_diary_note("SolarHash fan: hottest chip 91 degC; now 80 %, target 70 – \"APPLY\"");
    sh_diary_note("SolarHash fan: hottest chip 91 degC; now 80 %, target 70 – \"APPLY\"");
    sh_diary_note("not one of ours");
    sh_diary_note(
            "SolarHash pool: payout bc1qxy2kgdygjrsqtzq2n0yrf2493p83kkfjhx0wlh.nano2 refused");
    sh_diary_flush();
    t = file(1);
    CHECK(count(t, ";msg;SolarHash fan: hottest chip 91 degC  now 80 %, target 70 – \"APPLY\"\n") ==
                    2,
            "krok 232: the whole message every time it comes, no field mark inside");
    CHECK(!count(t, "not one of ours"), "only messages of the plugin");
    CHECK(count(t, "payout ....nano2 refused") == 1 && !count(t, "bc1q"), "no wallet address");

    printf("== files\n");
    unlink(SH_BBOX_NOW);
    looks(62);
    CHECK(strstr(file(1), ";0;2;fac;") || strstr(file(1), "M;"),
            "without the tick the line goes on");
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    int bad             = 0;
    for (long i = 0; i < (long)SH_DIARY_SEG / 200 * 3; i++)
        bad += sh_diary_put('M', big) != 0;
    int n = sh_diary_range(&first, &last);
    CHECK(!bad && n >= 3 && first == 1 && last == n, "a new file each %d kB: %ld to %ld",
            SH_DIARY_SEG / 1024, first, last);
    struct stat st;
    char        p[256];
    snprintf(p, sizeof p, "%s/" SH_DIARY_NAME "2.csv", SH_DIARY_DIR);
    CHECK(stat(p, &st) == 0 && st.st_size <= SH_DIARY_SEG, "%ld bytes", (long)st.st_size);
    for (long i = 0; i < (long)SH_DIARY_SEG / 200 * (SH_DIARY_KEEP + 3); i++)
        (void)sh_diary_put('M', big);
    n = sh_diary_range(&first, &last);
    CHECK(n == SH_DIARY_KEEP && last - first == n - 1 && first > 1, "%d kept, the oldest go", n);

    printf("== everything is written (krok 232)\n");
    int took = 0;
    for (int i = 0; i < 500; i++)
        took += sh_diary_event("wifi", "x") == 0;
    CHECK(took == 500, "%d of 500 written", took);

    printf("== the log of the firmware (krok 232)\n");
    char log[256], want[64];
    snprintf(log, sizeof log, "%s/test_miner.log", SH_DIARY_DIR);
    unlink(SH_DIARY_TAIL_FILE);
    FILE *l = fopen(log, "w");
    fputs("[2026-12-29 10:00:00.000] [OP] mm_miner: IP 10.0.0.5\n"
          "[2026-12-29 10:00:01.000] [OP] mm_miner: SolarHash fan: ours is there already\n"
          "[2026-12-29 10:00:02.000] [OP] core_miner: setpool workerpassword is tajne123\n"
          "[2026-12-29 10:00:03.000] [WARN] core_miner: half a li",
            l);
    fclose(l);
    int kept = sh_diary_tail(log);
    (void)sh_diary_range(&first, &last);
    snprintf(want, sizeof want, ";log;[OP] mm_miner: IP 10.0.0.5\n");
    CHECK(kept == 2 && count(file(last), want) == 1, "%d lines: the message of the firmware", kept);
    CHECK(!count(file(last), "ours is there") && !count(file(last), "tajne123") &&
                    count(file(last), "workerpassword is ***") == 1 && !count(file(last), "half a"),
            "not ours again, no password, not a half line");
    l = fopen(log, "a");
    fputs("ne\n", l);
    fclose(l);
    kept = sh_diary_tail(log);
    (void)sh_diary_range(&first, &last);
    CHECK(kept == 1 && count(file(last), "half a line\n") == 1 && sh_diary_tail(log) == 0,
            "only what is new");
    l = fopen(log, "w"); /* a new log */
    fputs("[2026-12-29 11:00:00.000] [OP] mm_miner: new log\n", l);
    fclose(l);
    CHECK(sh_diary_tail(log) == 1, "a cut log is read from its start");
    l = fopen(log, "a"); /* krok 241 */
    fputs("[2026-12-30 21:59:00.000] [INFO] miner_web: REST sh-tune requested from "
          "/api/v1/solarhash\n"
          "[2026-12-30 21:59:00.000] [OP] miner_web: file sh-pool.json downloaded from the web "
          "page\n",
            l);
    fclose(l);
    (void)sh_diary_range(&first, &last);
    long before = (long)strlen(file(last));
    kept        = sh_diary_tail(log);
    CHECK(kept == 0 && (long)strlen(file(last)) == before,
            "the reads of an open page: not kept, nothing written to the flash");
    l = fopen(log, "a");
    fputs("[2026-12-30 21:59:01.000] [INFO] miner_web: REST workmode requested from /api/v1/mode\n"
          "[2026-12-30 21:59:01.000] [WARN] miner_web: REST /api/v1/solarhash refused: not logged "
          "in\n"
          "[2026-12-30 21:59:01.000] [INFO] miner_web: reboot requested from the web page\n"
          "[2026-12-30 21:59:01.000] [OP] miner_web: file miner.log downloaded from the web page\n",
            l);
    fclose(l);
    CHECK(sh_diary_tail(log) == 4, "changes, refusals, a restart and a saved log stay");
    l = fopen(log, "a");
    fputs("[2026-12-29 11:00:01.000] [OP] mm_miner: just before the rotation\n", l);
    fclose(l);
    char cmd[900];
    snprintf(cmd, sizeof cmd, "cp '%s' '%s.1' && : > '%s'", log, log, log);
    CHECK(system(cmd) == 0, "rotated as mm_logrot does it");
    kept = sh_diary_tail(log);
    (void)sh_diary_range(&first, &last);
    CHECK(kept == 1 && count(file(last), "just before the rotation") == 1,
            "nothing lost at the rotation: %d", kept);
    snprintf(cmd, sizeof cmd, "%s.1", log);
    unlink(cmd);
    unlink(log);
    unlink(SH_DIARY_TAIL_FILE);

    printf("test_sh_diary: %d FAIL\n", g_fail);
    return g_fail != 0;
}
