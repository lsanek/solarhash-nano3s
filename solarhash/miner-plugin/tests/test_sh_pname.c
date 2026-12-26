// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the long profile names (sh_pname.c, sh_pname_core.c,
 * 0.8.14, krok 76). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test dlouhých jmen profilů: 60 znaků s diakritikou, kontrola UTF-8, soubor, příkaz.
 */
#include "api_plugin_cmds.h"
#include "sh_pname.h"

#include "osif.h"

#include <stdio.h>
#include <string.h>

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

void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}

static void hex(const char *s, char *out)
{
    for (; *s; s++, out += 2)
        sprintf(out, "%02x", (unsigned char)*s);
    *out = '\0';
}

int main(void)
{
    /* 60 characters with Czech accents (2 bytes each): Libor's kind of description */
    const char *longn = "Noc 22–7, tichý ventilátor 55 %, čip 9 −10 MHz žluťoučký kůň";
    char        h[1024], arg[1100], name[SH_PNAME_BYTES + 1], msg[128];
    int         idx = -1;

    printf("== names\n");
    CHECK(sh_pname_ok("Noc") && sh_pname_ok(longn), "short and 60 characters with accents ok");
    CHECK(!sh_pname_ok(""), "empty: no (del- instead)");
    char s61[80];
    memset(s61, 'a', 61);
    s61[61] = '\0';
    CHECK(!sh_pname_ok(s61), "61 characters: no");
    CHECK(!sh_pname_ok("a\nb") && !sh_pname_ok("a\x7f"), "control characters: no");
    CHECK(!sh_pname_ok("\xc3") && !sh_pname_ok("\xc0\xaf") && !sh_pname_ok("a\xe2\x80"),
            "broken UTF-8: no");
    CHECK(sh_pname_ok("a\"b\\c,%"), "quote, backslash, comma, percent: yes (escaped in JSON)");

    printf("== command\n");
    hex(longn, h);
    snprintf(arg, sizeof arg, "set-b2-%s", h);
    CHECK(sh_pname_args(arg, &idx, name, sizeof name) == SH_PNAME_SET && idx == 16 &&
                    !strcmp(name, longn),
            "set-b2: Boost place 2 (%zu bytes of hex)", strlen(h));
    CHECK(sh_pname_args("set-l1-4e6f63", &idx, name, sizeof name) == SH_PNAME_SET && idx == 0 &&
                    !strcmp(name, "Noc"),
            "set-l1 Noc");
    CHECK(sh_pname_args("del-h5", &idx, name, sizeof name) == SH_PNAME_DEL && idx == 14, "del-h5");
    CHECK(sh_pname_args(NULL, &idx, name, sizeof name) == SH_PNAME_READ, "read");
    CHECK(sh_pname_args("set-x1-4e", &idx, name, sizeof name) < 0 &&
                    sh_pname_args("set-b6-4e", &idx, name, sizeof name) < 0 &&
                    sh_pname_args("set-b1-4", &idx, name, sizeof name) < 0 &&
                    sh_pname_args("set-b1-4E6F", &idx, name, sizeof name) < 0 &&
                    sh_pname_args("set-b1-", &idx, name, sizeof name) < 0 &&
                    sh_pname_args("set-b1-4e00", &idx, name, sizeof name) < 0 &&
                    sh_pname_args("del-b0", &idx, name, sizeof name) < 0,
            "refused: set x, place 6, odd hex, capitals, empty, NUL inside, place 0");

    printf("== file\n");
    sh_pname_list l, b;
    memset(&l, 0, sizeof l);
    strcpy(l.n[16], longn);
    strcpy(l.n[0], "a\"b\\c");
    static char js[SH_PNAME_JSON_CAP];
    CHECK(sh_pname_json(&l, js, sizeof js) == 0 &&
                    !strncmp(js, "{\"v\":1,\"n\":{\"l1\":\"a\\\"b\\\\c\",\"b2\":", 32),
            "%.48s…", js);
    CHECK(sh_pname_parse(js, &b) == 0 && !memcmp(&l, &b, sizeof l) && sh_pname_count(&b) == 2,
            "read back, 2 names");
    for (int i = 0; i < SH_PNAME_N; i++) { /* the worst case: 120 names of 60 4-byte characters */
        char *p = l.n[i];
        for (int k = 0; k < SH_PNAME_CHARS; k++, p += 4)
            memcpy(p, "\xf0\x9f\x98\x80", 4);
        *p = '\0';
    }
    CHECK(sh_pname_json(&l, js, sizeof js) == 0 && sh_pname_parse(js, &b) == 0 &&
                    sh_pname_count(&b) == SH_PNAME_N,
            "all places and tuned ones, 60 emoji each, fit (%zu B)", strlen(js));
    CHECK(sh_pname_parse("{\"v\":1,\"n\":{\"b2\":\"x}}", &b) != 0 && sh_pname_count(&b) == 0,
            "junk: empty list");
    CHECK(sh_pname_parse("{\"v\":1,\"n\":{}}", &b) == 0 && sh_pname_count(&b) == 0, "no names");

    printf("== sh-pname in core_miner\n");
    remove(SH_PNAME_FILE);
    CHECK(sh_pname_setter(0, NULL, NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    !strcmp(msg, "PNAMES[0]"),
            "%s", msg);
    CHECK(sh_pname_setter(0, arg, NULL, msg, sizeof msg, NULL) == MC_SET_OK, "%s", msg);
    CHECK(sh_pname_setter(0, "set-l1-4e6f63", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                    sh_pname_setter(0, NULL, NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    !strcmp(msg, "PNAMES[2]"),
            "two names kept: %s", msg);
    FILE  *f = fopen(SH_PNAME_FILE, "r");
    size_t n = f ? fread(js, 1, sizeof js - 1, f) : 0;
    if (f)
        fclose(f);
    js[n] = '\0';
    CHECK(sh_pname_parse(js, &b) == 0 && !strcmp(b.n[16], longn) && !strcmp(b.n[0], "Noc"),
            "the file the page reads");
    CHECK(sh_pname_setter(0, "del-b2", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                    sh_pname_setter(0, NULL, NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    !strcmp(msg, "PNAMES[1]"),
            "del-b2: %s", msg);
    /* krok 178 (Libor 24. 12. 9:59): the names of the tuned ones */
    CHECK(sh_pname_args("set-b2t3-4e", &idx, name, sizeof name) == SH_PNAME_SET &&
                    idx == 20 + 16 * 5 + 2 &&
                    sh_pname_args("del-l1t1", &idx, name, sizeof name) == SH_PNAME_DEL &&
                    idx == 20 &&
                    sh_pname_args("del-b5t", &idx, name, sizeof name) == SH_PNAME_DELT &&
                    idx == 115,
            "a tuned one: set-b2t3, del-l1t1, all of a place del-b5t");
    CHECK(sh_pname_args("set-b2t6-4e", &idx, name, sizeof name) < 0 &&
                    sh_pname_args("set-b2t0-4e", &idx, name, sizeof name) < 0 &&
                    sh_pname_args("set-b2t-4e", &idx, name, sizeof name) < 0 &&
                    sh_pname_args("del-b6t", &idx, name, sizeof name) < 0 &&
                    sh_pname_args("del-b", &idx, name, sizeof name) < 0 &&
                    sh_pname_args("del", &idx, name, sizeof name) < 0,
            "refused: tuned 6, 0, none; place 6; too short");
    CHECK(sh_pname_setter(0, "set-l1t1-41", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                    sh_pname_setter(0, "set-l1t5-42", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                    !strcmp(msg, "sh-pname: l1t5 named") &&
                    sh_pname_setter(0, "set-l2t1-43", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                    sh_pname_setter(0, "del-l1", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                    sh_pname_setter(0, NULL, NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    !strcmp(msg, "PNAMES[3]"),
            "beside the name of the profile: %s", msg);
    CHECK(sh_pname_setter(0, "del-l1t", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                    sh_pname_setter(0, NULL, NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    !strcmp(msg, "PNAMES[1]"),
            "the profile goes: its tuned ones lose theirs, the others not: %s", msg);
    CHECK(sh_pname_setter(0, "set-b2-0a", NULL, msg, sizeof msg, NULL) == MC_SET_ERR_ARG,
            "a control character refused");
    CHECK(sh_pname_reads(NULL) && !sh_pname_reads("del-b2"), "only the read on port 4028");
    remove(SH_PNAME_FILE);

    printf(g_fail ? "test_sh_pname: %d FAIL\n" : "test_sh_pname: OK\n", g_fail);
    return g_fail ? 1 : 0;
}
