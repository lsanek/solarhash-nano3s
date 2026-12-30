// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – unit test of the sh-tune logic (sh_tune.c, ADR-0012).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test logiky ladění (příkazy, pojistky, profil, razítko, use-…).
 */
#include "sh_tune.h"

#include <stdio.h>
#include <string.h>

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        int ok_ = (cond); \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        if (!ok_) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

static int parses(const char *a, int kind, int x, int y)
{
    sh_tune_req r;
    return sh_tune_parse_args(a, &r) == 0 && r.kind == kind && r.a == x && r.b == y;
}
static int refused(const char *a)
{
    sh_tune_req r;
    return sh_tune_parse_args(a, &r) != 0;
}

/* 0.8.5 Ruční Boost (ADR-0034) */
static void test_085(void)
{
    sh_tune_req r;
    char        b[256], h[80];

    printf("== 0.8.5: names (UTF-8, hex on the wire)\n");
    CHECK(sh_tune_name_ok("Ruční léto 2") && sh_tune_name_ok("") &&
                    sh_tune_name_ok("12345678901234567890123456789012"),
            "Czech, empty and 32 bytes ok");
    /* 0.8.6 (Libor 11. 12.): every printable character, only control characters, length and
     * broken UTF-8 are refused */
    CHECK(sh_tune_name_ok("a,\"c\"'<e>\\|=;#[]% 5/5") && sh_tune_name_ok("Léto, noc"),
            "comma, quotes and the rest ok");
    const char *badn[] = { "a\tb", "a\nb", "\x7f", "123456789012345678901234567890123", "\xc3",
        "\xc3\x28", "\xff", "\xe2\x82" };
    for (size_t i = 0; i < sizeof badn / sizeof badn[0]; i++)
        CHECK(!sh_tune_name_ok(badn[i]), "name refused (case %zu)", i);
    CHECK(sh_tune_name_to_hex("Léto", h, sizeof h) == 0 && !strcmp(h, "4cc3a9746f"),
            "\"Léto\" -> %s", h);
    char nm[SH_TUNE_NAME_MAX + 1];
    CHECK(sh_tune_name_from_hex("4cc3a9746f", nm, sizeof nm) == 0 && !strcmp(nm, "Léto"),
            "hex -> \"%s\"", nm);
    CHECK(sh_tune_name_from_hex("4CC3A9746F", nm, sizeof nm) == 0 && !strcmp(nm, "Léto"),
            "upper case hex too");
    CHECK(sh_tune_name_from_hex("", nm, sizeof nm) == 0 && nm[0] == '\0', "empty name");
    const char *badh[] = { "4", "zz", "0a", "00", "4c00", "c3" };
    CHECK(sh_tune_name_from_hex("2c22", nm, sizeof nm) == 0 && !strcmp(nm, ",\""),
            "0.8.6: hex of a comma and a quote");
    for (size_t i = 0; i < sizeof badh / sizeof badh[0]; i++)
        CHECK(sh_tune_name_from_hex(badh[i], nm, sizeof nm) != 0 && nm[0] == '\0',
                "hex refused \"%s\"", badh[i]);
    CHECK(sh_tune_name_to_hex("abcd", h, 8) != 0, "to hex: short buffer refused");

    printf("== 0.8.5: slot commands\n");
    CHECK(sh_tune_parse_args("slot-store-3-t-4cc3a9746f", &r) == 0 &&
                    r.kind == SH_TUNE_SLOT_STORE && r.a == 3 && r.b == 0 && !strcmp(r.name, "Léto"),
            "slot-store-3-t-<Léto>");
    CHECK(sh_tune_parse_args("slot-store-5-g-", &r) == 0 && r.kind == SH_TUNE_SLOT_STORE &&
                    r.a == 5 && r.b == 1 && !r.name[0],
            "slot-store-5-g- (no name)");
    sh_tune_name_to_hex("12345678901234567890123456789012", h, sizeof h);
    snprintf(b, sizeof b, "slot-store-1-t-%s", h);
    CHECK(sh_tune_parse_args(b, &r) == 0 && strlen(r.name) == 32, "longest: %zu chars of args",
            strlen(b));
    CHECK(parses("slot-use-1", SH_TUNE_SLOT_USE, 1, 0) &&
                    parses("slot-edit-5", SH_TUNE_SLOT_EDIT, 5, 0) &&
                    parses("slot-drop-2", SH_TUNE_SLOT_DROP, 2, 0),
            "slot-use-1, slot-edit-5, slot-drop-2");
    CHECK(sh_tune_parse_args("slot-name-4-41", &r) == 0 && r.kind == SH_TUNE_SLOT_NAME &&
                    r.a == 4 && !strcmp(r.name, "A"),
            "slot-name-4-41 = \"A\"");
    CHECK(parses("guard-0", SH_TUNE_GUARD, 0, 0) && parses("guard-1", SH_TUNE_GUARD, 1, 0),
            "guard-0, guard-1");
    CHECK(parses("chiptune-start", SH_TUNE_CHIP_START, 0, 0) &&
                    parses("chiptune-start-5", SH_TUNE_CHIP_START, 5, 0) &&
                    parses("chiptune-start-15", SH_TUNE_CHIP_START, 15, 0) &&
                    parses("chiptune-start-hold", SH_TUNE_CHIP_START, SH_TUNE_TOL_HOLD, 0) &&
                    parses("chiptune-start-more", SH_TUNE_CHIP_START, SH_TUNE_TOL_MORE, 0) &&
                    parses("chiptune-start-more-1", SH_TUNE_CHIP_START, SH_TUNE_TOL_MORE_N + 1, 0) &&
                    parses("chiptune-start-more-10", SH_TUNE_CHIP_START, SH_TUNE_TOL_MORE_N + 10, 0),
            "chiptune-start with the tolerated errors");
    CHECK(parses("tuned-off-b1", SH_TUNE_TUNED, SH_TUNE_TUNED_OFF, 1) &&
                    parses("tuned-on-b1-5", SH_TUNE_TUNED, SH_TUNE_TUNED_ON, 81) &&
                    parses("tuned-new", SH_TUNE_TUNED, SH_TUNE_TUNED_NEW, 0) &&
                    parses("tuned-on-l5", SH_TUNE_TUNED, SH_TUNE_TUNED_ON, 5) &&
                    parses("tuned-drop-m2", SH_TUNE_TUNED, SH_TUNE_TUNED_DROP, 2),
            "the tuned one of a named profile");
    {
        static const char *const no[] = { "tuned-off-l0", "tuned-off-b6", "tuned-off-x1",
            "tuned-off-b", "tuned-off-b11", "tuned-off-b1-0", "tuned-off-b1-6", "tuned-off-b1-",
            "tuned-off-b1-11", "tuned-keep-b1", "tuned-" };
        sh_tune_req              r;
        int                      ok = 1;
        for (size_t i = 0; i < sizeof no / sizeof no[0]; i++)
            ok &= sh_tune_parse_args(no[i], &r) != 0;
        CHECK(ok, "nothing else");
        CHECK(sh_tune_parse_args("tuned-off-b0-2", &r) == 0 && r.c == 4 &&
                        r.b == 2 * SH_TUNE_TUNED_NTH,
                "ADR-0082: b0 = the Boost of the search");
    }
    const char *bad[] = { "chiptune-start-4", "chiptune-start-16", "chiptune-start-",
        "chiptune-start-1x", "chiptune-startx", "slot-edit-0", "slot-drop-0", "slot-store-0-t-41",
        "slot-name-0-41", "slot-x-use-1", "slot-L-use-1", "slot-l-", "slot-l-l-use-1",
        "slot-b-use-6", "slot-use-6", "slot-use-1x", "slot-use-", "slot-edit-11",
        "slot-store-1-x-41", "slot-store-1-t", "slot-store-1-t41", "slot-store-6-t-41",
        "slot-store-1-t-0a", "slot-name-1", "slot-name-1-zz", "slot-drop-1-41", "slot-x-1",
        "guard-2", "guard-", "guard-01" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(refused(bad[i]), "refused \"%s\"", bad[i]);
    const char *round[] = { "slot-store-3-t-4cc3a9746f", "slot-store-1-g-", "slot-use-2",
        "slot-edit-4", "slot-name-5-41", "slot-drop-1", "guard-0", "guard-1", "slot-use-0",
        "slot-l-use-3", "slot-m-use-0", "slot-h-drop-2", "slot-b-name-1-41", "slot-l-edit-1",
        "slot-h-store-2-g-41" };
    for (size_t i = 0; i < sizeof round / sizeof round[0]; i++) {
        sh_tune_parse_args(round[i], &r);
        sh_tune_format(&r, b, sizeof b);
        CHECK(!strcmp(b, round[i]), "format is the inverse: %s", b);
    }

    printf("== ADR-0046: profiles by mode – set letter and the sets\n");
    CHECK(sh_tune_parse_args("slot-l-use-3", &r) == 0 && r.kind == SH_TUNE_SLOT_USE && r.a == 3 &&
                    r.c == 1,
            "slot-l-use-3: Low (c 1), place 3");
    CHECK(sh_tune_parse_args("src-test", &r) == 0 && r.kind == SH_TUNE_SRC_TEST, "src-test");
    CHECK(sh_tune_parse_args("slot-b-drop-5", &r) == 0 && r.c == 4 && r.a == 5, "b = Boost (c 4)");
    CHECK(sh_tune_parse_args("slot-use-0", &r) == 0 && r.c == 0 && r.a == 0,
            "slot-use-0: the mode that runs, no profile");
    CHECK(sh_tune_set_of(0, 1) == 0 && sh_tune_set_of(1, 1) == 1 && sh_tune_set_of(2, 0) == 2 &&
                    sh_tune_set_of(2, 1) == SH_TUNE_SET_BOOST && sh_tune_set_of(3, 1) == -1,
            "work mode + Boost -> set: Low, Mid, High, Boost");
    CHECK(sh_tune_set_mode(0) == 0 && sh_tune_set_mode(2) == 2 &&
                    sh_tune_set_mode(SH_TUNE_SET_BOOST) == 2,
            "set -> work mode (High and Boost both 2)");

    printf("== 0.8.5: profile text with the guard flag and the name\n");
    sh_tune_profile p, q;
    memset(&p, 0, sizeof p);
    p.valid     = 1;
    p.mode      = 2;
    p.volt_mv   = 3730;
    p.base_mhz  = 426;
    p.unguarded = 1;
    int offs[]  = { 22, 12, 6, -6, -8, 16, 16, 10, 8, -4, -4, 18 }; /* Libor's of 11. 12. */
    for (int i = 0; i < 12; i++)
        p.off[i] = (int16_t)offs[i];
    snprintf(p.name, sizeof p.name, "Ruční léto");
    CHECK(sh_tune_profile_format(&p, b, sizeof b) == 0 &&
                    !strcmp(b,
                            "2 3730 426 22,12,6,-6,-8,16,16,10,8,-4,-4,18 g0 "
                            "n=5275c48d6ec3ad206cc3a9746f"),
            "format: %s", b);
    CHECK(sh_tune_profile_parse(b, &q) == 0 && q.valid && q.unguarded && q.volt_mv == 3730 &&
                    q.off[11] == 18 && !strcmp(q.name, "Ruční léto"),
            "parse is the inverse");
    CHECK(sh_tune_profile_parse("2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0", &q) == 0 && q.valid &&
                    !q.unguarded && !q.name[0],
            "a text of 0.5.2-0.8.4: power guard on, no name");
    CHECK(sh_tune_profile_parse("2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 n=41 g1", &q) == 0 &&
                    !q.unguarded && !strcmp(q.name, "A"),
            "g1 and the name in any order");
    const char *badp[] = { "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 g0 g0",
        "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 g2", "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 n=0a",
        "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 n=41 n=41", "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 x" };
    for (size_t i = 0; i < sizeof badp / sizeof badp[0]; i++)
        CHECK(sh_tune_profile_parse(badp[i], &q) != 0 && !q.valid, "refused \"%s\"", badp[i]);
    memset(&q, 0, sizeof q);
    snprintf(q.name, sizeof q.name, "12345678901234567890123456789012");
    q.valid = 1;
    q.mode  = 2;
    for (int i = 0; i < 12; i++)
        q.off[i] = -100;
    q.volt_mv    = 4000;
    q.base_mhz   = 600;
    q.unguarded  = 1;
    q.fan        = 1; /* ADR-0046 */
    q.fan_fixed  = 100;
    q.fan_target = 105;
    CHECK(sh_tune_profile_format(&q, b, SH_TUNE_PROFILE_TEXT_CAP) == 0 &&
                    strlen(b) < SH_TUNE_PROFILE_TEXT_CAP,
            "the longest text (with the fan) fits SH_TUNE_PROFILE_TEXT_CAP (%zu)", strlen(b));
    sh_tune_profile_parse(b, &q);
    CHECK(q.valid && q.off[0] == -100 && strlen(q.name) == 32 && q.fan && q.fan_fixed == 100 &&
                    q.fan_target == 105,
            "and parses back");

    printf("== ADR-0046: the fan of a profile\n");
    {
        const char *t = "0 3320 200 0,0,6,0,0,0,0,0,0,0,0,0 f40-0 n=4c6f77";
        CHECK(sh_tune_profile_parse(t, &q) == 0 && q.valid && q.fan && q.fan_fixed == 40 &&
                        q.fan_target == 0 && !strcmp(q.name, "Low"),
                "f40-0: fixed 40 %%, target as calibrated (any order)");
        sh_tune_profile_format(&q, b, sizeof b);
        CHECK(!strcmp(b, "0 3320 200 0,0,6,0,0,0,0,0,0,0,0,0 n=4c6f77 f40-0"), "format: %s", b);
        CHECK(sh_tune_profile_parse("2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 f0-95", &q) == 0 && q.fan &&
                        !q.fan_fixed && q.fan_target == 95,
                "f0-95: auto, hottest chip 95 degC");
        CHECK(sh_tune_profile_parse("2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0", &q) == 0 && !q.fan,
                "a text before ADR-0046: no fan of its own");
        const char *badf[] = { "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 f24-0",
            "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 f101-0", "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 f0-69",
            "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 f0-106", "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 f40",
            "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 f40-0 f40-0",
            "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 f-40-0",
            "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 f+40-0",
            "2 3730 426 0,0,0,0,0,0,0,0,0,0,0,0 f40--1" };
        for (size_t i = 0; i < sizeof badf / sizeof badf[0]; i++)
            CHECK(sh_tune_profile_parse(badf[i], &q) != 0 && !q.valid, "refused \"%s\"",
                    badf[i] + 36);
        char js[512];
        sh_tune_profile_parse("0 3320 200 0,0,6,0,0,0,0,0,0,0,0,0 f40-0 n=4c6f77", &q);
        sh_tune_profiles_json(NULL, 0, 0, &q, NULL, NULL, -1, -1, js, sizeof js);
        CHECK(strstr(js, "\"off\":[0,0,6,0,0,0,0,0,0,0,0,0],\"fan\":[40,0]}") != NULL,
                "the page gets the fan: %s", js);
    }

    printf("== 0.8.5: the sh-tune read fits 111 characters (11. 12.: cut at \"BOO\")\n");
    sh_tune_profile_describe(&p, 3, b, sizeof b);
    CHECK(!strcmp(b, "PROFILE[mode 2 volt 3730 freq 426 n12 t s3]"), "read: %s", b);
    char prof[64];
    snprintf(prof, sizeof prof, "%s", b);
    const char *idle[] = { prof, " BOOST[off]", " CHIPS[restart 99 chip 12]", " LOW[20 wait 10]",
        " AUTO[idle]", " LAST[test:refused]" };
    sh_tune_read_join(idle, 6, b, 112);
    CHECK(strlen(b) <= 111 && strstr(b, "BOOST[off]") && strstr(b, "CHIPS[") && strstr(b, "LOW[") &&
                    strstr(b, "AUTO[idle]") && !strstr(b, "LAST["),
            "worst without a job: %zu chars, LAST left out whole: %s", strlen(b), b);
    const char *job[] = { " BOOST[on]",
        " AUTO[run 99] ETA[19800] PH[measure] AT[600 4000 100] STEP[4000 10] WIN[999]",
        " LOW[20 wait 10]", prof, " CHIPS[restart 99 chip 12]", "" };
    sh_tune_read_join(job, 6, b, 112);
    CHECK(strlen(b) <= 111 && strstr(b, "BOOST[on]") && strstr(b, "WIN[999]") &&
                    strstr(b, "LOW[") && !strstr(b, "PROFILE"),
            "worst with a search running: %zu chars, AUTO whole: %s", strlen(b), b);
    const char *use[] = { " BOOST[on]",
        " AUTO[use] PH[check] ETA[9999] AT[600 4000 100] STEP[4000 10] WIN[999] TRY[600]", "",
        prof };
    sh_tune_read_join(use, 4, b, 112);
    CHECK(strlen(b) <= 111 && strstr(b, "TRY[600]"), "Použít: %zu chars: %s", strlen(b), b);
    const char *two[] = { "abc", "defg", "hi" };
    sh_tune_read_join(two, 3, b, 7);
    CHECK(!strcmp(b, "abchi"), "a part that does not fit is left out, a later one still fits");

    printf("== 0.8.5: the profile list for the page\n");
    sh_tune_profile sl[SH_TUNE_SLOTS];
    memset(sl, 0, sizeof sl);
    sl[2] = p;
    char js[2048];
    CHECK(sh_tune_profiles_json(sl, 3, 0, &p, NULL, NULL, -1, -1, js, sizeof js) == 0 &&
                    !strncmp(js,
                            "{\"active\":3,\"edit\":0,\"boost\":{\"name\":\"Ruční léto\",\"t\":1,"
                            "\"mode\":2,\"v\":3730,\"f\":426,\"off\":[22,12,6,-6,-8,16,16,10,8,"
                            "-4,-4,18]},\"slots\":[null,null,{\"name\":",
                            125) &&
                    strstr(js, "]},null,null]}\n"),
            "json: %s", js);
    for (int i = 0; i < SH_TUNE_SLOTS; i++)
        sl[i] = q;
    CHECK(sh_tune_profiles_json(sl, 5, 5, &q, NULL, NULL, -1, -1, js, sizeof js) == 0 &&
                    strlen(js) < 2048,
            "5 longest slots fit the 2048 B of mm_miner (%zu)", strlen(js));
    CHECK(sh_tune_profiles_json(sl, 0, 0, NULL, NULL, NULL, -1, -1, js, 100) != 0,
            "too small refused");
    snprintf(sl[0].name, sizeof sl[0].name, "a,\"b\"\\c");
    sl[0].valid = 1;
    CHECK(sh_tune_profiles_json(sl, 0, 0, NULL, NULL, NULL, -1, -1, js, sizeof js) == 0 &&
                    strstr(js, "\"name\":\"a,\\\"b\\\"\\\\c\""),
            "0.8.6: quote and backslash escaped in the JSON");
    memset(&q, 0, sizeof q);
    snprintf(q.name, sizeof q.name, "%s",
            "\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"");
    q.valid = 1;
    for (int i = 0; i < SH_TUNE_SLOTS; i++)
        sl[i] = q;
    CHECK(sh_tune_profiles_json(sl, 5, 5, &q, NULL, NULL, -1, -1, js, sizeof js) == 0,
            "32 quotes in all 6 names still fit the 2048 B (%zu)", strlen(js));
    {
        /* ADR-0046: Low, Mid, High places after the Boost's, "run" and "eset" */
        sh_tune_profile sets[SH_TUNE_SET_BOOST * SH_TUNE_SLOTS];
        int             acts[SH_TUNE_SET_BOOST] = { 2, 0, 0 };
        char            big[6144];
        memset(sets, 0, sizeof sets);
        sets[1]       = p;
        sets[1].mode  = 0;
        sets[1].valid = 1;
        CHECK(sh_tune_profiles_json(sl, 0, 0, NULL, sets, acts, 0, -1, big, sizeof big) == 0 &&
                        strstr(big, "]],\"run\":0") == NULL &&
                        strstr(big,
                                "],\"run\":0,\"eset\":-1,\"sets\":[{\"active\":2,"
                                "\"slots\":[null,{\"name\":\"Ruční léto\",\"t\":1,\"mode\":0,") &&
                        strstr(big,
                                "]},{\"active\":0,\"slots\":[null,null,null,null,null]},"
                                "{\"active\":0,\"slots\":[null,null,null,null,null]}]}\n"),
                "sets in the json: %s", strstr(big, "\"run\"") ? strstr(big, "\"run\"") : big);
        for (int i = 0; i < SH_TUNE_SET_BOOST * SH_TUNE_SLOTS; i++)
            sets[i] = q;
        CHECK(sh_tune_profiles_json(sl, 5, 5, &q, sets, acts, 3, 3, big, sizeof big) == 0,
                "20 places with 32 quotes in every name fit the 6144 B of mm_miner (%zu)",
                strlen(big));
    }

    printf("== 0.8.5: only 105 degC (unguarded)\n");
    sh_tune_state st;
    memset(&st, 0, sizeof st);
    st.active      = 1;
    st.mode        = 2;
    st.persistent  = 1;
    st.unguarded   = 1;
    st.last_cmd_ms = 0;
    CHECK(sh_tune_safety(&st, 90, 158, 150, 2, 1000) == NULL &&
                    sh_tune_safety(&st, 90, 158, 150, 2, 60000) == NULL,
            "158 W for a minute: no trip (Libor: only the temperature)");
    CHECK(sh_tune_safety(&st, 105, 140, 150, 2, 61000) != NULL, "105 degC: factory");
    CHECK(sh_tune_safety(&st, 90, 140, 150, 1, 62000) != NULL, "work mode change: factory");
    st.persistent = 0;
    CHECK(sh_tune_safety(&st, 90, 140, 150, 2, SH_TUNE_WATCHDOG_MS + 1) != NULL,
            "manual: the 15 min watchdog stays");
    st.editing = 1;
    CHECK(sh_tune_safety(&st, 90, 140, 150, 2, SH_TUNE_WATCHDOG_MS + 1) == NULL,
            "krok 77: editing a stored profile: no watchdog");
    CHECK(sh_tune_safety(&st, 105, 140, 150, 2, SH_TUNE_WATCHDOG_MS + 2) != NULL,
            "... but 105 degC still");
    st.editing      = 0;
    st.unguarded    = 0;
    st.persistent   = 1;
    st.pout_over_ms = 0;
    CHECK(sh_tune_safety(&st, 90, 165, 150, 2, 1000) != NULL,
            "guarded: 165 W at once (155 W before ADR-0045)");
    st.pout_over_ms = 0;
    CHECK(sh_tune_safety(&st, 90, 158, 150, 2, 1000) == NULL,
            "guarded: 158 W is no longer at once – the 150 W / 10 s fuse catches it");
}

/* ADR-0045 (Libor 17. 12.): over 155 W a 30 s countdown, then a Nano restart */
static void test_pover(void)
{
    sh_pover_state s = { 0 };
    CHECK(sh_pover_step(&s, 155, 1000) == 0 && !s.since_ms, "155 W is the limit itself: fine");
    CHECK(sh_pover_step(&s, 156, 1000) == 30 && s.since_ms == 1000, "156 W: 30 s to the restart");
    CHECK(sh_pover_step(&s, 160, 1500) == 30, "0.5 s later: still 30 s (rounded up)");
    CHECK(sh_pover_step(&s, 160, 21000) == 10, "20 s later: 10 s");
    CHECK(sh_pover_step(&s, 160, 30999) == 1, "just under 30 s: 1 s");
    CHECK(sh_pover_step(&s, 160, 31000) == -1 && !s.since_ms, "30 s over 155 W: restart");
    CHECK(sh_pover_step(&s, 157, 40000) == 30, "after a failed restart the count starts again");
    CHECK(sh_pover_step(&s, 154, 50000) == 0 && !s.since_ms, "back under 155 W: cancelled");
    CHECK(sh_pover_step(&s, 157, 60000) == 30 && sh_pover_step(&s, 150, 61000) == 0 &&
                    sh_pover_step(&s, 157, 62000) == 30,
            "a drop under the limit starts the count from 30 again");
    s.since_ms = 0;
    CHECK(sh_pover_step(&s, -1, 1000) == 0, "power not read: no count");
    CHECK(sh_pover_step(&s, 170, 0) == 30 && s.since_ms == 1, "clock at 0: counts");
    CHECK(sh_pover_step(NULL, 170, 1000) == 0, "no state: nothing");
    CHECK(sh_pover_left(0, 5000) == 0 && sh_pover_left(-5, 5000) == 0, "no restart: 0");
    CHECK(sh_pover_left(35000, 5000) == 30 && sh_pover_left(17500, 5000) == 13 &&
                    sh_pover_left(5001, 5000) == 1,
            "seconds left rounded up, at most 30");
    CHECK(sh_pover_left(99000, 5000) == 30, "a wrong far deadline shows at most 30");
    CHECK(sh_pover_left(5000, 5000) == 1 && sh_pover_left(5000, 14999) == 1,
            "past the deadline: the restart is on its way (1)");
    CHECK(sh_pover_left(5000, 15000) == 0, "10 s past the deadline: an old file, 0");
}

int main(void)
{
    printf("== sh-tune: parsing\n");
    CHECK(parses("off", SH_TUNE_OFF, 0, 0), "off");
    CHECK(parses("ping", SH_TUNE_PING, 0, 0), "ping");
    CHECK(parses("volt-3200", SH_TUNE_VOLT, 3200, 0), "volt-3200 (board floor)");
    CHECK(parses("volt-4000", SH_TUNE_VOLT, 4000, 0), "volt-4000 (board ceiling)");
    CHECK(parses("freq-402", SH_TUNE_FREQ, 402, 0), "freq-402");
    CHECK(parses("chip-1-20", SH_TUNE_CHIP, 1, 20), "chip-1-20");
    CHECK(parses("chip-12--100", SH_TUNE_CHIP, 12, -100), "chip-12--100");
    CHECK(parses("chip-all-0", SH_TUNE_CHIP, SH_TUNE_ALL, 0), "chip-all-0");
    const char *bad[] = { "", "volt-3199", "volt-4001", "volt--3300", "volt-+3300", "volt-",
        "freq-99", "freq-601", "freq-", "chip-0-10", "chip-13-10", "chip-1-101", "chip-1--101",
        "chip-all-20", "chip--1", "chip-1", "chip-x-1", "chip-1-1x", "volt-33000", "OFF",
        "volt-3300;reboot", "chip-1-+5000" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(refused(bad[i]), "refused \"%s\"", bad[i]);
    CHECK(refused(NULL), "refused NULL");
    {
        const char *round[] = { "off", "ping", "volt-3400", "freq-382", "chip-5--20",
            "chip-all-0" };
        for (size_t i = 0; i < sizeof round / sizeof round[0]; i++) {
            sh_tune_req r;
            char        b[32] = "";
            sh_tune_parse_args(round[i], &r);
            sh_tune_format(&r, b, sizeof b);
            CHECK(!strcmp(b, round[i]), "%s -> %s", round[i], b);
        }
    }

    printf("== sh-tune: state\n");
    sh_tune_state st;
    sh_tune_req   r;
    memset(&st, 0, sizeof st);
    sh_tune_parse_args("volt-3400", &r);
    CHECK(sh_tune_state_apply(&st, &r, 2, 1000) == 0 && st.active && st.volt_mv == 3400 &&
                    st.mode == 2 && st.last_cmd_ms == 1000,
            "volt-3400 makes the state active in mode 2");
    sh_tune_parse_args("chip-5--20", &r);
    sh_tune_state_apply(&st, &r, 2, 2000);
    sh_tune_parse_args("chip-1-20", &r);
    sh_tune_state_apply(&st, &r, 2, 3000);
    char d[96];
    sh_tune_describe_state(&st, d, sizeof d);
    CHECK(!strcmp(d, "TUNE[volt 3400 freq 0 off 1:+20 5:-20]"), "describe: %s", d);
    sh_tune_parse_args("ping", &r);
    sh_tune_state_apply(&st, &r, 2, 9000);
    CHECK(st.last_cmd_ms == 9000 && st.volt_mv == 3400, "ping only feeds the watchdog");
    sh_tune_parse_args("chip-all-0", &r);
    sh_tune_state_apply(&st, &r, 2, 9100);
    CHECK(st.active && st.off[0] == 0 && st.off[4] == 0, "chip-all-0 clears offsets, volt stays");
    sh_tune_req evil = { SH_TUNE_VOLT, 0, 3000, 0, "" };
    CHECK(sh_tune_state_apply(&st, &evil, 2, 9200) != 0 && st.volt_mv == 3400,
            "a bad payload (3000 mV) is refused in mm too");
    sh_tune_parse_args("off", &r);
    sh_tune_state_apply(&st, &r, 2, 9300);
    CHECK(!st.active && !st.volt_mv, "off clears everything");
    sh_tune_describe_state(&st, d, sizeof d);
    CHECK(!strcmp(d, "TUNE[off]"), "describe off: %s", d);

    printf("== sh-tune: power limit 150 W, no reserve (Libor 27. 11.)\n");
    CHECK(sh_tune_pout_limit(140) == 150 && sh_tune_pout_limit(0) == 150 &&
                    sh_tune_pout_limit(200) == 150,
            "150 W whatever the PD source reports");

    printf("== sh-tune: safety\n");
    memset(&st, 0, sizeof st);
    CHECK(sh_tune_safety(&st, 120, 200, 137, 2, 0) == NULL, "inactive: never trips");
    sh_tune_parse_args("volt-3500", &r);
    sh_tune_state_apply(&st, &r, 2, 1000);
    CHECK(sh_tune_safety(&st, 100, 150, 150, 2, 2000) == NULL, "100 degC, 150 W, mode 2: fine");
    CHECK(sh_tune_safety(&st, 105, 135, 150, 2, 2000) != NULL, "105 degC trips");
    CHECK(sh_tune_safety(&st, 100, 151, 150, 2, 2000) == NULL, "151 W: one tick does not trip");
    CHECK(sh_tune_safety(&st, 100, 152, 150, 2, 4000) == NULL, "151 W: 2 s still fine");
    CHECK(sh_tune_safety(&st, 100, 141, 150, 2, 6000) == NULL, "settles at 141 W: window reset");
    CHECK(sh_tune_safety(&st, 100, 151, 150, 2, 8000) == NULL, "over again: new window");
    CHECK(sh_tune_safety(&st, 100, 151, 150, 2, 17999) == NULL, "over 150 W just under 10 s: fine");
    CHECK(sh_tune_safety(&st, 100, 151, 150, 2, 18000) != NULL, "over 150 W for 10 s trips");
    st.pout_over_ms = 0;
    CHECK(sh_tune_safety(&st, 100, 165, 150, 2, 2000) != NULL, "165 W trips at once (ADR-0045)");
    CHECK(sh_tune_safety(&st, 100, -1 /* MM_TELEM_POUT_NONE */, 150, 2, 2000) == NULL,
            "power not read: no trip");
    st.pout_over_ms = 0;
    CHECK(sh_tune_safety(&st, 100, 135, 150, 1, 2000) != NULL, "work mode change trips");
    CHECK(sh_tune_safety(&st, 100, 135, 150, 2, 1000 + SH_TUNE_WATCHDOG_MS) == NULL,
            "15 min exactly: still fine");
    CHECK(sh_tune_safety(&st, 100, 135, 150, 2, 1001 + SH_TUNE_WATCHDOG_MS) != NULL,
            "no command for more than 15 min trips");

    printf("== 0.5.2: profile text\n");
    CHECK(parses("save", SH_TUNE_SAVE, 0, 0) && parses("clear", SH_TUNE_CLEAR, 0, 0),
            "save, clear");
    CHECK(parses("boost-on", SH_TUNE_BOOST_ON, 0, 0) &&
                    parses("boost-off", SH_TUNE_BOOST_OFF, 0, 0),
            "0.6.0: boost-on, boost-off");
    CHECK(sh_tune_boost_parse(NULL) == 1 && sh_tune_boost_parse("on") == 1 &&
                    sh_tune_boost_parse("off") == 0 && sh_tune_boost_parse("x") == 1,
            "boost key: missing/on/unknown = on, off = off");
    {
        sh_tune_profile p, q;
        char            b[96];
        memset(&p, 0, sizeof p);
        p.valid    = 1;
        p.mode     = 2;
        p.volt_mv  = 3756;
        p.base_mhz = 422;
        p.off[4]   = -20;
        p.off[9]   = -14;
        sh_tune_profile_format(&p, b, sizeof b);
        CHECK(!strcmp(b, "2 3756 422 0,0,0,0,-20,0,0,0,0,-14,0,0"), "format: %s", b);
        CHECK(sh_tune_profile_parse(b, &q) == 0 && q.valid && q.mode == 2 && q.volt_mv == 3756 &&
                        q.base_mhz == 422 && q.off[4] == -20 && q.off[9] == -14,
                "parse is the inverse");
        sh_tune_profile_log(&q, b, sizeof b);
        CHECK(!strcmp(b, "PROFILE[mode 2 volt 3756 freq 422 off 5:-20 10:-14]"), "log: %s", b);
        sh_tune_profile_describe(&q, 0, b, sizeof b);
        CHECK(!strcmp(b, "PROFILE[mode 2 volt 3756 freq 422 n2]"), "0.8.5 read: %s", b);
        CHECK(sh_tune_profile_parse("off", &q) == 0 && !q.valid, "\"off\" = no profile");
        CHECK(sh_tune_profile_parse(NULL, &q) == 0 && !q.valid, "missing = no profile");
        const char *bad[] = { "2 3100 422 0,0,0,0,0,0,0,0,0,0,0,0", "2 3756 422 0,0,0",
            "3 3756 422 0,0,0,0,0,0,0,0,0,0,0,0", "2 3756 422 0,0,0,0,0,0,0,0,0,0,0,200",
            "2 3756 422 0,0,0,0,0,0,0,0,0,0,0,0,0", "garbage", "2 3756" };
        for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
            CHECK(sh_tune_profile_parse(bad[i], &q) != 0 && !q.valid, "refused stored \"%s\"",
                    bad[i]);
        sh_tune_profile_describe(NULL, 3, b, sizeof b);
        CHECK(!strcmp(b, "PROFILE[off]"), "describe none: %s", b);
    }

    printf("== 0.7.1: mark and the stamp of mm_miner (ADR-0016)\n");
    CHECK(parses("mark-1", SH_TUNE_MARK, 1, 0) && parses("mark-9999", SH_TUNE_MARK, 9999, 0),
            "mark-1, mark-9999");
    {
        const char *bad[] = { "mark-0", "mark-10000", "mark--1", "mark-+1", "mark-", "mark-x",
            "mark-1x" };
        for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
            CHECK(refused(bad[i]), "refused \"%s\"", bad[i]);
        sh_tune_req r;
        char        b[32] = "";
        sh_tune_parse_args("mark-42", &r);
        sh_tune_format(&r, b, sizeof b);
        CHECK(!strcmp(b, "mark-42"), "mark-42 -> %s", b);
    }
    {
        sh_tune_stamp s = { "812.43215-3", 17, "power above 150 W for 10 s" }, q;
        char          b[160];
        CHECK(sh_tune_stamp_format(&s, b, sizeof b) == 0 &&
                        !strcmp(b, "r=812.43215-3 m=17 why=power above 150 W for 10 s\n"),
                "stamp line: %s", b);
        CHECK(sh_tune_stamp_parse(b, &q) == 0 && !strcmp(q.id, s.id) && q.mark == 17 &&
                        !strcmp(q.why, s.why),
                "read back: id %s, mark %d, why \"%s\"", q.id, q.mark, q.why);
        CHECK(sh_tune_stamp_parse("r=1.1-1 m=0 why=\n", &q) == 0 && q.why[0] == 0, "empty reason");
        const char *bad[] = { "", "garbage", "r=1-1", "r=1-1 m=x why=a", "r=1-1 m=2" };
        for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
            CHECK(sh_tune_stamp_parse(bad[i], &q) != 0, "refused stamp \"%s\"", bad[i]);
        char small[8];
        CHECK(sh_tune_stamp_format(&s, small, sizeof small) != 0, "too small a buffer: refused");
    }

    printf("== 0.7.2: use-<MHz>-<mV>[-<fan>] (ADR-0017)\n");
    {
        sh_tune_req r;
        char        b[32];
        CHECK(parses("use-432-3808", SH_TUNE_USE, 432, 3808), "use-432-3808");
        CHECK(sh_tune_parse_args("use-432-3808", &r) == 0 && r.c == 0,
                "without a fan target: c = 0");
        CHECK(sh_tune_parse_args("use-432-3808-85", &r) == 0 && r.kind == SH_TUNE_USE &&
                        r.a == 432 && r.b == 3808 && r.c == 85,
                "use-432-3808-85: fan 85");
        CHECK(sh_tune_format(&r, b, sizeof b) == 0 && !strcmp(b, "use-432-3808-85"),
                "formats back: %s", b);
        CHECK(sh_tune_parse_args("use-432-3808-70", &r) == 0 && r.c == 70 &&
                        sh_tune_parse_args("use-432-3808-100", &r) == 0 && r.c == 100,
                "fan 70 and 100 accepted");
        const char *bad[] = { "use-432-3808-69", "use-432-3808-101", "use-432-3808-",
            "use-432-3808--90", "use-432-3808-+90", "use-432-3808-9x", "use-432--85",
            "use-432-3808-85-1", "use-432-4010-85", "use-99-3808-85" };
        for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
            CHECK(refused(bad[i]), "refused \"%s\"", bad[i]);
        CHECK(sh_tune_parse_args("volt-3500", &r) == 0 && r.c == 0, "other settings keep c = 0");
    }

    printf("== 0.7.11 guard of a running Boost (ADR-0028)\n");
    {
        sh_tune_guard g;
        uint64_t      t = 1000000;
        int           d = 0;
        memset(&g, 0, sizeof g);
        for (int i = 0; i <= 600; i++)
            d |= sh_tune_guard_step(&g, 148, 150, 0, 0, t + i * 1000ULL);
        CHECK(d == 0, "148 W for 10 min, nothing under its point: nothing to do");
        memset(&g, 0, sizeof g);
        CHECK(sh_tune_guard_step(&g, 149, 150, 0, 0, t) == 0 &&
                        sh_tune_guard_step(&g, 149, 150, 0, 0, t + SH_TUNE_GUARD_MS - 1000) == 0,
                "149 W (148.5 and more): not before %d s", SH_TUNE_GUARD_MS / 1000);
        CHECK(sh_tune_guard_step(&g, 149, 150, 0, 0, t + SH_TUNE_GUARD_MS) == SH_TUNE_GUARD_STEP,
                "149 W for %d s: %d MHz lower", SH_TUNE_GUARD_MS / 1000, SH_TUNE_GUARD_STEP);
        CHECK(sh_tune_guard_step(&g, 149, 150, 2, 0, t + SH_TUNE_GUARD_MS + 1000) == 0,
                "then it counts again from 0");
        memset(&g, 0, sizeof g);
        sh_tune_guard_step(&g, 149, 150, 0, 0, t);
        sh_tune_guard_step(&g, 147, 150, 0, 0, t + 5000);
        CHECK(sh_tune_guard_step(&g, 148, 150, 0, 0, t + SH_TUNE_GUARD_MS) == 0,
                "krok 232: the average decides – 149, 147, 148 W is not over");
        /* krok 232, ADR-0099: in 0.1 W – 140.8 W stays, 140.9 W goes 1 MHz down */
        memset(&g, 0, sizeof g);
        sh_tune_guard_step_at(&g, 1408, 1430, 0, 0, t, 1408, 1399);
        CHECK(sh_tune_guard_step_at(&g, 1408, 1430, 0, 0, t + SH_TUNE_GUARD_MS, 1408, 1399) == 0,
                "140.8 W on average: nothing");
        memset(&g, 0, sizeof g);
        sh_tune_guard_step_at(&g, 1409, 1430, 0, 0, t, 1408, 1399);
        CHECK(sh_tune_guard_step_at(&g, 1409, 1430, 0, 0, t + SH_TUNE_GUARD_MS, 1408, 1399) == 1,
                "140.9 W on average: 1 MHz lower");
        memset(&g, 0, sizeof g);
        sh_tune_guard_step_at(&g, 1435, 1430, 0, 0, t, 1408, 1399);
        CHECK(sh_tune_guard_step_at(&g, 1435, 1430, 0, 0, t + 3000, 1408, 1399) == 1 &&
                        sh_tune_guard_step_at(&g, 1435, 1430, 1, 0, t + 3500, 1408, 1399) == 0 &&
                        sh_tune_guard_step_at(&g, 1435, 1430, 1, 0, t + 4000, 1408, 1399) == 1,
                "over 143 W: 1 MHz after 3 s and 1 MHz more every second");
        memset(&g, 0, sizeof g);
        CHECK(sh_tune_guard_step(&g, 151, 150, 0, 0, t) == 0 &&
                        sh_tune_guard_step(&g, 151, 150, 0, 0, t + 2000) == 0 &&
                        sh_tune_guard_step(&g, 151, 150, 0, 0, t + SH_TUNE_GUARD_HOT_MS) ==
                                SH_TUNE_GUARD_HOT_STEP,
                "151 W (over the limit) for %d s: %d MHz lower at once (the fuse waits 10 s)",
                SH_TUNE_GUARD_HOT_MS / 1000, SH_TUNE_GUARD_HOT_STEP);
        memset(&g, 0, sizeof g);
        sh_tune_guard_step(&g, 151, 150, 18, 0, t);
        CHECK(sh_tune_guard_step(&g, 151, 150, 18, 0, t + SH_TUNE_GUARD_HOT_MS) == 1,
                "never more than %d MHz under the point (18 -> 20)", SH_TUNE_LOW_MAX);
        memset(&g, 0, sizeof g);
        sh_tune_guard_step(&g, 151, 150, SH_TUNE_LOW_MAX, 0, t);
        CHECK(sh_tune_guard_step(&g, 151, 150, SH_TUNE_LOW_MAX, 0, t + 60000) == 0,
                "at %d MHz under: nothing more (the 150 W fuse stays)", SH_TUNE_LOW_MAX);
        memset(&g, 0, sizeof g);
        int up_s = -1;
        for (int k = 0; k <= SH_TUNE_GUARD_UP_MS / 1000 + 20 && up_s < 0; k++)
            if (sh_tune_guard_step(&g, 147, 150, 6, 0, t + k * 1000ULL) == -SH_TUNE_GUARD_STEP)
                up_s = k;
        CHECK(up_s >= SH_TUNE_GUARD_UP_MS / 1000 && up_s <= SH_TUNE_GUARD_UP_MS / 1000 + 16,
                "147 W for %d min, 6 MHz under: %d MHz back up (after %d s)",
                SH_TUNE_GUARD_UP_MS / 60000, SH_TUNE_GUARD_STEP, up_s);
        memset(&g, 0, sizeof g);
        sh_tune_guard_step(&g, 148, 150, 6, 0, t);
        CHECK(sh_tune_guard_step(&g, 148, 150, 6, 0, t + 2 * SH_TUNE_GUARD_UP_MS) == 0,
                "148 W: no step up (only at 147 W and less)");
        memset(&g, 0, sizeof g);
        sh_tune_guard_step(&g, 140, 150, 6, 1, t);
        CHECK(sh_tune_guard_step(&g, 140, 150, 6, 1, t + 2 * SH_TUNE_GUARD_UP_MS) == 0,
                "no step up while the rail is still being raised");
        memset(&g, 0, sizeof g);
        sh_tune_guard_step(&g, 151, 150, 0, 0, t);
        CHECK(sh_tune_guard_step(&g, -1, 150, 0, 0, t + 5000) == 0 &&
                        sh_tune_guard_step(&g, 151, 150, 0, 0, t + 6000) == 0,
                "no reading: nothing, and the count starts again");

        char      b[64];
        int       low, stop;
        long long w;
        CHECK(sh_tune_guard_format(4, 1796919683LL, 0, b, sizeof b) == 0 &&
                        !strcmp(b, "low=4 wait=1796919683 st=0\n") &&
                        sh_tune_guard_parse(b, &low, &w, &stop) == 0 && low == 4 &&
                        w == 1796919683LL && stop == 0,
                "guard file line round trip: %s", b);
        CHECK(sh_tune_guard_parse("low=121 wait=0 st=0", &low, &w, &stop) != 0 &&
                        sh_tune_guard_parse("low=4 wait=0 st=3", &low, &w, &stop) != 0 &&
                        sh_tune_guard_parse("low=4 wait=0", &low, &w, &stop) != 0 &&
                        sh_tune_guard_parse(NULL, &low, &w, &stop) != 0,
                "guard file: garbage refused");
        sh_tune_req sr;
        CHECK(sh_tune_parse_args("limit-150", &sr) == 0 && sr.kind == SH_TUNE_LIMIT && sr.a == 150 &&
                        sh_tune_parse_args("limit-151", &sr) != 0 &&
                        sh_tune_parse_args("limit-170", &sr) != 0 &&
                        sh_tune_parse_args("limit-", &sr) != 0 &&
                        sh_tune_parse_args("limit-150x", &sr) != 0,
                "ADR-0084: limit-<140..168 by 2>");
        CHECK(sh_tune_parse_args("supply-strong", &sr) == 0 && sr.kind == SH_TUNE_SUPPLY &&
                        sr.a == 1 && sh_tune_format(&sr, b, sizeof b) == 0 &&
                        !strcmp(b, "supply-strong") &&
                        sh_tune_parse_args("supply-orig", &sr) == 0 && sr.a == 0 &&
                        sh_tune_format(&sr, b, sizeof b) == 0 && !strcmp(b, "supply-orig") &&
                        sh_tune_parse_args("supply-x", &sr) != 0,
                "ADR-0070: supply-strong / supply-orig there and back");
        sh_tune_guard_describe(0, 0, 0, 100, b, sizeof b);
        CHECK(b[0] == '\0', "read: nothing when the Boost runs at its point");
        sh_tune_guard_describe(6, 0, 0, 100, b, sizeof b);
        CHECK(!strcmp(b, " LOW[6]"), "read: \"%s\"", b);
        sh_tune_guard_describe(8, 100 + 541, 0, 100, b, sizeof b);
        CHECK(!strcmp(b, " LOW[8 wait 10 541]"),
                "read: \"%s\" (541 s = 10 min rounded up, and the seconds)", b);
        sh_tune_guard_describe(8, 50, 0, 100, b, sizeof b);
        CHECK(!strcmp(b, " LOW[8]"), "read: \"%s\" (the wait is over)", b);
        sh_tune_guard_describe(20, 0, 1, 100, b, sizeof b);
        CHECK(!strcmp(b, " LOW[20 stop]"), "read: \"%s\"", b);
        sh_tune_guard_describe(0, 0, SH_TUNE_GST_RAMP, 100, b, sizeof b);
        CHECK(!strcmp(b, " LOW[0 ramp]"), "read: \"%s\" (the rail is being raised)", b);
    }
    test_085();
    test_pover();
    printf("== 0.8.11: pt-drop (delete a setting from the Boost results)\n");
    {
        sh_tune_req r;
        char        b[64];
        CHECK(sh_tune_parse_args("pt-drop-438-3808-85", &r) == 0 && r.kind == SH_TUNE_PT_DROP &&
                        r.a == 438 && r.b == 3808 && r.c == 85 &&
                        sh_tune_format(&r, b, sizeof b) == 0 && !strcmp(b, "pt-drop-438-3808-85"),
                "pt-drop-438-3808-85 there and back");
        CHECK(sh_tune_parse_args("pt-drop-438-3808", &r) != 0 &&
                        sh_tune_parse_args("pt-drop-438-3808-60", &r) != 0 &&
                        sh_tune_parse_args("pt-drop-438-9999-85", &r) != 0 &&
                        sh_tune_parse_args("pt-drop--1-3808-85", &r) != 0 &&
                        sh_tune_parse_args("pt-drop-", &r) != 0 && r.kind == 0,
                "refused: no fan, fan out of 70..100, voltage out of range, minus, empty");
    }
    printf("test_sh_tune: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
