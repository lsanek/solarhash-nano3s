// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the health record (sh_health.c, 0.7.3, ADR-0021).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test záznamu o zdraví Nana: formát souboru, počty za den a celkem, popis pro stránku,
 *     dva procesy najednou, nečekaný konec (výpadek proudu) a vynulování.
 *
 * Built with SH_HEALTH_FILE / SH_HEALTH_LOCK / SH_HEALTH_RUNNING in a scratch directory.
 */
#include "sh_health.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int g_fail;

static int utf8_ok(const char *s)
{
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        int n = *p < 0x80             ? 0
                : (*p & 0xE0) == 0xC0 ? 1
                : (*p & 0xF0) == 0xE0 ? 2
                : (*p & 0xF8) == 0xF0 ? 3
                                      : -1;
        if (n < 0)
            return 0;
        p++;
        for (; n > 0; n--, p++)
            if ((*p & 0xC0) != 0x80)
                return 0;
    }
    return 1;
}
#define CHECK(cond, ...) \
    do { \
        int ok_ = (cond); \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        if (!ok_) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

int main(void)
{
    sh_health h, g;
    char      buf[2048];
    time_t    day1 = 1796374800; /* 4. 12. 2026 ~12:00 local */

    setenv("TZ", "Europe/Prague", 1);
    tzset();
    unlink(SH_HEALTH_FILE);
    unlink(SH_HEALTH_RUNNING);

    printf("== counts per day and in total, the last reason\n");
    memset(&h, 0, sizeof h);
    sh_health_add(&h, SH_H_CHIP, "chip 12 gives no nonce", day1);
    sh_health_add(&h, SH_H_CHIP, "chip 12 gives no nonce [2]", day1 + 600);
    CHECK(sh_health_today(&h, SH_H_CHIP, day1 + 700) == 2 && h.e[SH_H_CHIP].total == 2,
            "two restarts today, two in total");
    CHECK(!strcmp(h.e[SH_H_CHIP].detail, "chip 12 gives no nonce (2)"),
            "brackets of a reason made round (the page parses LAST[..]): %s",
            h.e[SH_H_CHIP].detail);
    CHECK(sh_health_today(&h, SH_H_CHIP, day1 + 86400) == 0, "the next day: 0 today");
    sh_health_add(&h, SH_H_CHIP, "again", day1 + 86400);
    CHECK(sh_health_today(&h, SH_H_CHIP, day1 + 86400) == 1 && h.e[SH_H_CHIP].total == 3,
            "the next day: 1 today, 3 in total");
    CHECK(sh_health_date(day1) == 20261204, "local date %ld", sh_health_date(day1));

    printf("== file format: written and read back the same\n");
    sh_health_add(&h, SH_H_SAFETY, "power above 150 W for 10 s (151 W, 92 degC)", day1 + 900);
    CHECK(sh_health_format(&h, buf, sizeof buf) == 0, "formatted (%zu bytes)", strlen(buf));
    sh_health_parse(buf, &g);
    int same = 1;
    for (int k = 0; k < SH_H_KINDS; k++)
        same &= g.e[k].total == h.e[k].total && g.e[k].day == h.e[k].day &&
                g.e[k].today == h.e[k].today && g.e[k].last == h.e[k].last &&
                !strcmp(g.e[k].detail, h.e[k].detail);
    CHECK(same, "parsed back the same");
    sh_health_parse("chip 5 20261204 5 1796374800 x\nnonsense\nwifi -3 0 0 0\n", &g);
    CHECK(g.e[SH_H_CHIP].total == 5 && g.e[SH_H_WIFI].total == 0,
            "a damaged line is left out, the others kept");
    CHECK(sh_health_format(&h, buf, 40) == -1, "too small a buffer: -1, nothing half written");

    printf("== the line for the page with long reasons (576 B buffer)\n");
    for (int k = 0; k < SH_H_KINDS; k++)
        sh_health_add(&h, k,
                "a very long reason that goes on and on to fill the eighty bytes of the record",
                day1 + 1000 + k);
    CHECK(sh_health_describe(&h, day1 + 2000, buf, 576) == 0 && strlen(buf) < 576, "%zu bytes: %s",
            strlen(buf), buf);
    CHECK(!strncmp(buf,
                  " HEALTH[start 1/1 unclean 1/1 chip 1/4 gave 1/1 wifi 1/1 boot 1/1 "
                  "safety 2/2] LAST[safety ",
                  86),
            "counts today/total, newest event first");
    int lasts = 0;
    for (const char *p = buf; (p = strstr(p, " LAST[")); p++)
        lasts++;
    CHECK(lasts == 3, "the three newest events (%d)", lasts);

    /* 0.7.5: the setter gets 128 bytes (MC_API_SET_REASON_CAP), not 576 – 4. 12. after a power
     * cut (long "unclean" reason) 0.7.4 answered sh-health with nothing at all */
    printf("== the line fits the 128 bytes a setter really gets\n");
    CHECK(sh_health_describe(&h, day1 + 2000, buf, 128) == 0 && strlen(buf) < 128 &&
                    !strncmp(buf, " HEALTH[start 1/1 unclean 1/1 chip 1/4", 38) &&
                    strstr(buf, "safety 2/2] LAST[safety ") && buf[strlen(buf) - 1] == ']',
            "%zu bytes, counts whole, newest event with the reason cut: %s", strlen(buf), buf);
    CHECK(sh_health_describe(&h, day1 + 2000, buf, 104) == 0 && strstr(buf, "] LAST[safety ") &&
                    buf[strlen(buf) - 1] == ']',
            "104 bytes: the event without its reason: %s", buf);
    {
        /* 0.8.1 (ADR-0030): the real answer is "ASC 0 set info: " + the line in 128 bytes; the
         * line from SH_HEALTH_REPLY_CAP fits it whole, the last event with its "]" */
        char full[128];
        CHECK(sh_health_describe(&h, day1 + 2000, buf, SH_HEALTH_REPLY_CAP) == 0, "describe 112");
        snprintf(full, sizeof full, "ASC %d set %s: %s", 0, "info", buf);
        CHECK(!strcmp(full + 16, buf) && full[strlen(full) - 1] == ']' &&
                        strstr(full, " LAST[safety "),
                "answer with the prefix keeps the last ']' (%zu bytes): %s", strlen(full), full);
    }
    {
        /* "–" (3 bytes) moved over the 128-byte end one byte at a time: cut before it, never
         * inside (mc_api_msg_safe would turn half a character into garbage on the page) */
        int bad = 0, cut = 0;
        for (int pad = 0; pad < 8; pad++) {
            sh_health u;
            char      why[80], b2[128];
            memset(&u, 0, sizeof u);
            snprintf(why, sizeof why, "chip 12 gives no nonce %.*s\xe2\x80\x93 restart", pad,
                    "xxxxxxxx");
            sh_health_add(&u, SH_H_CHIP, why, day1 + 10);
            if (sh_health_describe(&u, day1 + 20, b2, 128) != 0 || !utf8_ok(b2))
                bad++;
            cut += !strstr(b2, "\xe2\x80\x93");
        }
        CHECK(!bad && cut > 0, "a cut reason ends on a whole character (%d cut before it)", cut);
    }
    CHECK(sh_health_describe(&h, day1 + 2000, buf, 84) == 0 && !strstr(buf, "LAST[") &&
                    buf[strlen(buf) - 1] == ']',
            "84 bytes: counts only: %s", buf);

    printf("== the file: events of two processes at once (mm_miner and core_miner)\n");
    pid_t pid = fork();
    if (pid == 0) {
        for (int i = 0; i < 60; i++)
            sh_health_event(SH_H_WIFI, "child");
        _exit(0);
    }
    for (int i = 0; i < 60; i++)
        sh_health_event(SH_H_CHIP, "parent");
    waitpid(pid, NULL, 0);
    CHECK(sh_health_load(&g) == 0 && g.e[SH_H_WIFI].total == 60 && g.e[SH_H_CHIP].total == 60,
            "no event lost (wifi %ld, chip %ld)", g.e[SH_H_WIFI].total, g.e[SH_H_CHIP].total);
    CHECK(sh_health_count_today(SH_H_CHIP) == 60, "count of today from the file");
    CHECK(access(SH_HEALTH_FILE ".tmp", F_OK) != 0, "no temporary file left");

    printf("== start: a clean one, then one after a power cut\n");
    sh_health_clear();
    unlink(SH_HEALTH_RUNNING);
    pid = fork();
    if (pid == 0) { /* mm_miner started by init; its rule calls it every 2 s */
        sh_health_boot();
        sh_health_boot();
        _exit(0);
    }
    waitpid(pid, NULL, 0);
    sh_health_load(&g);
    CHECK(g.e[SH_H_START].total == 1 && g.e[SH_H_UNCLEAN].total == 0 &&
                    access(SH_HEALTH_RUNNING, F_OK) == 0,
            "clean start: start 1 (once per process), unclean 0, running mark set");
    pid = fork();
    if (pid == 0) { /* the next start of mm_miner: the mark is still there (no init stop) */
        sh_health_boot();
        _exit(0);
    }
    waitpid(pid, NULL, 0);
    sh_health_load(&g);
    CHECK(g.e[SH_H_START].total == 2 && g.e[SH_H_UNCLEAN].total == 1,
            "start after a power cut: unclean 1 (%s)", g.e[SH_H_UNCLEAN].detail);

    printf("== 0.8.4: the firmware's own restart (update, web, API) is a start, not an unclean "
           "end\n");
    {
        const unsigned rs[]   = { SH_BOOTBY_UPGRADE, SH_BOOTBY_WEB, SH_BOOTBY_API,
              0x01 /* power on */ };
        const char    *want[] = { "firmware update", "web page", "API", NULL };
        for (int i = 0; i < 4; i++) {
            sh_health_load(&g);
            long st0 = g.e[SH_H_START].total, un0 = g.e[SH_H_UNCLEAN].total;
            pid = fork();
            if (pid == 0) { /* the mark is still there: the reboot skipped the init stop */
                sh_health_boot_reason(rs[i]);
                sh_health_boot();
                _exit(0);
            }
            waitpid(pid, NULL, 0);
            sh_health_load(&g);
            if (want[i])
                CHECK(g.e[SH_H_START].total == st0 + 1 && g.e[SH_H_UNCLEAN].total == un0 &&
                                strstr(g.e[SH_H_START].detail, want[i]),
                        "reason 0x%02X: start (%s), unclean stays %ld", rs[i],
                        g.e[SH_H_START].detail, un0);
            else
                CHECK(g.e[SH_H_START].total == st0 + 1 && g.e[SH_H_UNCLEAN].total == un0 + 1,
                        "power on with the mark left: still unclean (%s)",
                        g.e[SH_H_UNCLEAN].detail);
        }
    }

    printf("== ADR-0045: the 155 W restart is a planned start, the mark is used once\n");
    {
        sh_health_load(&g);
        long st0 = g.e[SH_H_START].total, un0 = g.e[SH_H_UNCLEAN].total;
        int  fd = open(SH_HEALTH_POVER_MARK, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0)
            close(fd);
        pid = fork();
        if (pid == 0) { /* Canaan's reason is "system fault", the mark says it was planned */
            sh_health_boot_reason(0x06);
            sh_health_boot();
            _exit(0);
        }
        waitpid(pid, NULL, 0);
        sh_health_load(&g);
        CHECK(g.e[SH_H_START].total == st0 + 1 && g.e[SH_H_UNCLEAN].total == un0 &&
                        strstr(g.e[SH_H_START].detail, "155 W") &&
                        access(SH_HEALTH_POVER_MARK, F_OK) != 0,
                "155 W restart: start (%s), unclean stays %ld, mark removed",
                g.e[SH_H_START].detail, un0);
        pid = fork();
        if (pid == 0) { /* the next power cut: no mark, unclean again */
            sh_health_boot_reason(0x01);
            sh_health_boot();
            _exit(0);
        }
        waitpid(pid, NULL, 0);
        sh_health_load(&g);
        CHECK(g.e[SH_H_UNCLEAN].total == un0 + 1, "the mark counts once: the next cut is unclean");
    }

    printf("== start before the network time (0.7.4)\n");
    sh_health_clear();
    unlink(SH_HEALTH_RUNNING);
    pid = fork();
    if (pid == 0) { /* the clock is still 1970: the mark at once, the lines wait */
        int r1 = sh_health_boot_at(5, 100);
        int m1 = access(SH_HEALTH_RUNNING, F_OK) == 0;
        sh_health_load(&g);
        int    s1   = (int)g.e[SH_H_START].total;
        int    r2   = sh_health_boot_at(60, 155);
        time_t real = SH_HEALTH_CLOCK_OK + 337L * 86400; /* 4. 12. 2026 */
        int    r3   = sh_health_boot_at(real, 160);
        int    r4   = sh_health_boot_at(real + 2, 162);
        _exit(r1 == 0 && m1 && s1 == 0 && r2 == 0 && r3 == 1 && r4 == 1 ? 0 : 1);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    sh_health_load(&g);
    CHECK(WEXITSTATUS(st) == 0 && g.e[SH_H_START].total == 1 &&
                    g.e[SH_H_START].last == SH_HEALTH_CLOCK_OK + 337L * 86400 &&
                    g.e[SH_H_UNCLEAN].total == 0,
            "mark at once, start written once with the network time (last %ld)",
            g.e[SH_H_START].last);
    pid = fork();
    if (pid == 0) { /* next start after a power cut, and no network time ever */
        int r1 = sh_health_boot_at(5, 1000);
        int r2 = sh_health_boot_at(800, 1000 + SH_HEALTH_CLOCK_WAIT_S - 1);
        int r3 = sh_health_boot_at(905, 1000 + SH_HEALTH_CLOCK_WAIT_S);
        _exit(r1 == 0 && r2 == 0 && r3 == 1 ? 0 : 1);
    }
    waitpid(pid, &st, 0);
    sh_health_load(&g);
    CHECK(WEXITSTATUS(st) == 0 && g.e[SH_H_START].total == 2 && g.e[SH_H_UNCLEAN].total == 1 &&
                    g.e[SH_H_UNCLEAN].last == 905,
            "no network time: after %ld s written anyway, the power cut kept",
            SH_HEALTH_CLOCK_WAIT_S);

    printf("== clear\n");
    CHECK(sh_health_clear() == 0 && sh_health_load(&g) == 0 && g.e[SH_H_START].total == 0 &&
                    sh_health_count_today(SH_H_CHIP) == 0,
            "every count 0");
    unlink(SH_HEALTH_FILE);
    CHECK(sh_health_load(&g) == 0 && g.e[SH_H_CHIP].total == 0, "no file yet: all 0, no error");

    unlink(SH_HEALTH_FILE);
    unlink(SH_HEALTH_RUNNING);
    printf("test_sh_health: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
