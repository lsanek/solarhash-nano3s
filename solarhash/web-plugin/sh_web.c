// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for miner_web (Canaan SDK WEB_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Rozšíření webu Nana: REST /api/v1/solarhash pro naše stránky a výdej výsledků Boostu.
 *
 * REST resource for the SolarHash pages:
 *   POST /api/v1/solarhash  {"command":"sh-power"}  ->  core_miner "ascset 0,sh-power"
 *   POST /api/v1/solarhash  {"command":"sh-fan"[,"parameter":"<args>"]}
 *                                                    ->  core_miner "ascset 0,sh-fan[,<args>]"
 * Login required (as every REST write that is not activation/qr-auth). sh-power only
 * reads, but the router logs every POST, so pages call it at most once a minute;
 * sh-fan is read on page load and then once a minute (0.4.1: a change made elsewhere
 * shows up) and written only when the user saves.
 * One extra file (0.7.0): web_plugin_file() maps "sh-boost.json" to the autotest results;
 * 0.8.5 (ADR-0034) a second one, "sh-profiles.json", the five Boost profiles (mm_miner);
 * 0.8.7 (ADR-0035) "sh-hist.json" and "sh-pool.json" (core_miner);
 * 0.8.32 (ADR-0054) "sh-lic.json" (core_miner).
 * 0.10.2 (krok 191) "sh-chiptune.csv", the journal of the chip tuning (core_miner).
 */
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "web_plugin.h"

/* 0.8.1: sh-net (Wi-Fi link, read only) for the cockpit's Wi-Fi window (ADR-0030) */
/* 0.8.9: sh-pools (the list of pools kept in the Nano, ADR-0036) */
/* 0.8.14: sh-light (the status light, ADR-0047), sh-pname (long profile names, krok 76);
 * 0.8.16: sh-bbox (the black box, krok 84); 0.8.18: sh-sound (krok 91), sh-wnet (krok 92) */
static const char *const sh_ascset[] = { "sh-power", "sh-fan", "sh-tune", "sh-wifi", "sh-health",
    "sh-net", "sh-pools", "sh-light", "sh-pname", "sh-bbox", "sh-sound", "sh-wnet", "sh-lic",
    "sh-app", "sh-split", "sh-sv2", "sh-flash", "sh-signal", NULL };

static const web_rest_resource sh_rest[] = {
    { "solarhash", NULL, sh_ascset },
};

/* 0.7.0 (ADR-0015): the Boost autotest results, POST /runlog body "sh-boost.json" (login),
 * written by core_miner (miner-plugin/sh_auto.h SH_AUTO_FILE) */
#define SH_BOOST_NAME "sh-boost.json"
#ifndef SH_BOOST_PATH /* = SH_AUTO_FILE of the miner plugin; a test sets its own */
#define SH_BOOST_PATH "/data/userconfig/sh_boost.json"
#endif

/* 0.8.5 (ADR-0034): the Boost profiles, written by mm_miner (miner-plugin/sh_tune.h
 * SH_TUNE_PROFILES_FILE) */
#define SH_PROFILES_NAME "sh-profiles.json"
#ifndef SH_PROFILES_PATH
#define SH_PROFILES_PATH "/data/userconfig/sh_profiles.json"
#endif

/* 0.8.7 (ADR-0035): hashrate by the hour and the pool's statistics, written by core_miner
 * (miner-plugin/sh_stat.h SH_STAT_HIST_FILE, SH_STAT_POOL_FILE) */
#ifndef SH_HIST_PATH
#define SH_HIST_PATH "/tmp/sh_hist.json"
#endif
#ifndef SH_POOL_PATH
#define SH_POOL_PATH "/tmp/sh_pool.json"
#endif

/* ADR-0051: the status of the chip tuning, written by core_miner (miner-plugin/sh_ct.h
 * SH_CT_FILE) */
#ifndef SH_CHIPTUNE_PATH
#define SH_CHIPTUNE_PATH "/tmp/sh_chiptune.json"
#endif

/* krok 191: its journal (miner-plugin/sh_ct.h SH_CT_LOG): of the last tuning with the part put
 * aside as ".1" when it grew long, and of the one before */
#ifndef SH_CT_CSV_PATH
#define SH_CT_CSV_PATH "/data/userconfig/sh_chiptune.csv"
#endif

/* 0.8.32 (ADR-0054): the invoice and the state of the paid mode (miner-plugin/sh_lic.h
 * SH_LIC_FILE) */
#ifndef SH_LIC_PATH
#define SH_LIC_PATH "/tmp/sh_lic.json"
#endif

/* ADR-0056: the state of the test of a supply without PD (miner-plugin/sh_src.h
 * SH_SRC_STATE_FILE) */
#ifndef SH_SRC_PATH
#define SH_SRC_PATH "/tmp/sh_source.json"
#endif

/* 0.8.9 (ADR-0036): the list of pools kept in the Nano (miner-plugin/sh_pools.h SH_POOLS_FILE) */
#ifndef SH_POOLS_PATH
#define SH_POOLS_PATH "/data/userconfig/sh_pools.json"
#endif

/* 0.8.14 krok 76: long profile names (miner-plugin/sh_pname.h SH_PNAME_FILE) */
#ifndef SH_PNAMES_PATH
#define SH_PNAMES_PATH "/data/userconfig/sh_pnames.json"
#endif

/* 0.8.16 krok 84: the black box traces (miner-plugin/sh_bbox.h) */
/* 0.8.44 (ADR-0059): what the Nano learned about its chips (miner-plugin/sh_learn_core.c) */
#define SH_LEARN_PATH "/tmp/sh_learn.json"
#define SH_PSTAT_PATH "/tmp/sh_pstat.json" /* ADR-0071: the values of the profiles */
#ifndef SH_BBOX_PATH
#define SH_BBOX_PATH "/data/userconfig/sh_bbox.csv"
#endif
#ifndef SH_BBOX_PREV_PATH
#define SH_BBOX_PREV_PATH "/data/userconfig/sh_bbox_prev.csv"
#endif

/* krok 210: the records before a crash, "sh-crash-<id>.csv" (miner-plugin/sh_trace.h
 * SH_TRACE_CRASH); krok 211: the diary, "sh-diary-<n>.csv" (sh_diary.h). The number: only digits */
#ifndef SH_CRASH_PATH
#define SH_CRASH_PATH "/data/userconfig/sh_crash_"
#endif
#ifndef SH_DIARY_PATH
#define SH_DIARY_PATH "/data/userconfig/sh_diary_"
#endif

static int numbered(const char *name, const char *pre, const char *dir, char *path, size_t cap)
{
    if (!name || strncmp(name, pre, strlen(pre)) != 0)
        return -1;
    const char *id = name + strlen(pre);
    size_t      n  = strspn(id, "0123456789");
    if (!n || n > 12 || strcmp(id + n, ".csv") != 0)
        return -1;
    int l = snprintf(path, cap, "%s%s", dir, id);
    return l > 0 && (size_t)l < cap ? 0 : -1;
}

int web_plugin_file(const char *name, char *path, size_t cap, int *concat)
{
    if (path && cap &&
            (numbered(name, "sh-crash-", SH_CRASH_PATH, path, cap) == 0 ||
                    numbered(name, "sh-diary-", SH_DIARY_PATH, path, cap) == 0)) {
        if (concat)
            *concat = 0;
        return 0;
    }
    const char *p = !name                       ? NULL
            : !strcmp(name, SH_BOOST_NAME)      ? SH_BOOST_PATH
            : !strcmp(name, SH_PROFILES_NAME)   ? SH_PROFILES_PATH
            : !strcmp(name, "sh-hist.json")     ? SH_HIST_PATH
            : !strcmp(name, "sh-pool.json")     ? SH_POOL_PATH
            : !strcmp(name, "sh-chiptune.json") ? SH_CHIPTUNE_PATH
            : !strcmp(name, "sh-chiptune.csv")  ? SH_CT_CSV_PATH
            : !strcmp(name, "sh-ct-prev.csv")   ? SH_CT_CSV_PATH ".prev"
            : !strcmp(name, "sh-learn.json")    ? SH_LEARN_PATH
            : !strcmp(name, "sh-pstat.json")    ? SH_PSTAT_PATH
            : !strcmp(name, "sh-lic.json")      ? SH_LIC_PATH
            : !strcmp(name, "sh-source.json")   ? SH_SRC_PATH
            : !strcmp(name, "sh-pools.json")    ? SH_POOLS_PATH
            : !strcmp(name, "sh-pnames.json")   ? SH_PNAMES_PATH
            : !strcmp(name, "sh-bbox.csv")      ? SH_BBOX_PATH
            : !strcmp(name, "sh-bbox-prev.csv") ? SH_BBOX_PREV_PATH
                                                : NULL;
    if (!p || !path || !cap || strlen(p) >= cap)
        return -1;
    memcpy(path, p, strlen(p) + 1);
    if (concat)
        *concat = !strcmp(name, "sh-chiptune.csv"); /* "<path>.1" goes first */
    return 0;
}

const web_rest_resource *web_plugin_rest(size_t *n)
{
    *n = sizeof sh_rest / sizeof sh_rest[0];
    return sh_rest;
}

/* 0.8.27 krok 119 (0.8.19 krok 98, Libor 19. 12.: "odhlášení zneplatní relaci"): Canaan's cookie is
 * <nonce><proof of the password> and Canaan checks only the proof, so it stays valid after ODHLÁSIT
 * and with any nonce. 0.8.19 kept the nonces that logged out: another nonce went round it. Now the
 * nonces of the logins are kept (on the flash, so a restart logs nobody out) and router.c and
 * upload.c take no other. The proof itself is Canaan's: only a new password ends a copied one. */
#ifndef SH_WEB_SESSIONS_PATH
#define SH_WEB_SESSIONS_PATH "/data/userconfig/sh_web_sessions"
#endif
#define SH_WEB_NONCE_HEX  8  /* = MC_AUTH_NONCE_HEX */
#define SH_WEB_SESSIONS_N 64 /* the newest kept */

static pthread_mutex_t g_rv = PTHREAD_MUTEX_INITIALIZER;
static char            g_rv_n[SH_WEB_SESSIONS_N][SH_WEB_NONCE_HEX + 1];
static int             g_rv_count, g_rv_loaded;

static int nonce_of(const char *cookie, char out[SH_WEB_NONCE_HEX + 1])
{
    if (!cookie || strlen(cookie) < SH_WEB_NONCE_HEX)
        return -1;
    for (int i = 0; i < SH_WEB_NONCE_HEX; i++) {
        char c = cookie[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
            return -1;
        out[i] = (char)(c >= 'A' && c <= 'F' ? c + 32 : c);
    }
    out[SH_WEB_NONCE_HEX] = '\0';
    return 0;
}

static void rv_load(void) /* g_rv held */
{
    char  line[32];
    FILE *f;
    g_rv_loaded = 1;
    g_rv_count  = 0;
    if (!(f = fopen(SH_WEB_SESSIONS_PATH, "re")))
        return;
    while (g_rv_count < SH_WEB_SESSIONS_N && fgets(line, sizeof line, f))
        if (nonce_of(line, g_rv_n[g_rv_count]) == 0)
            g_rv_count++;
    fclose(f);
}

static void rv_store(void) /* g_rv held */
{
    char  tmp[sizeof SH_WEB_SESSIONS_PATH + 8];
    FILE *f;
    snprintf(tmp, sizeof tmp, "%s.tmp", SH_WEB_SESSIONS_PATH);
    if (!(f = fopen(tmp, "we")))
        return;
    for (int i = 0; i < g_rv_count; i++)
        fprintf(f, "%s\n", g_rv_n[i]);
    if (fclose(f) == 0)
        rename(tmp, SH_WEB_SESSIONS_PATH);
    else
        remove(tmp);
}

static int rv_find(const char *n) /* g_rv held */
{
    for (int i = 0; i < g_rv_count; i++)
        if (!strcmp(g_rv_n[i], n))
            return i;
    return -1;
}

int sh_web_cookie_revoked(const char *cookie)
{
    char n[SH_WEB_NONCE_HEX + 1];
    if (!cookie)
        return 0;
    if (nonce_of(cookie, n) != 0)
        return 1; /* never given out by a login */
    pthread_mutex_lock(&g_rv);
    if (!g_rv_loaded)
        rv_load();
    int r = rv_find(n) < 0;
    pthread_mutex_unlock(&g_rv);
    return r;
}

/* g_rv held: the session i out of the list */
static void rv_drop(int i)
{
    memmove(g_rv_n[i], g_rv_n[i + 1], sizeof g_rv_n[0] * (size_t)(g_rv_count - i - 1));
    g_rv_count--;
}

void sh_web_cookie_revoke(const char *cookie)
{
    char n[SH_WEB_NONCE_HEX + 1];
    if (nonce_of(cookie, n) != 0)
        return;
    pthread_mutex_lock(&g_rv);
    if (!g_rv_loaded)
        rv_load();
    int i = rv_find(n);
    if (i >= 0) {
        rv_drop(i);
        rv_store();
    }
    pthread_mutex_unlock(&g_rv);
}

void sh_web_cookie_login(const char *cookie)
{
    char n[SH_WEB_NONCE_HEX + 1];
    if (nonce_of(cookie, n) != 0)
        return;
    pthread_mutex_lock(&g_rv);
    if (!g_rv_loaded)
        rv_load();
    int i = rv_find(n);
    if (i < 0 || i != g_rv_count - 1) { /* the newest last */
        if (i >= 0)
            rv_drop(i);
        else if (g_rv_count == SH_WEB_SESSIONS_N)
            rv_drop(0); /* the oldest goes */
        memcpy(g_rv_n[g_rv_count++], n, sizeof n);
        rv_store();
    }
    pthread_mutex_unlock(&g_rv);
}

/* back to a fresh start (host tests) */
void sh_web_cookie_reset(void)
{
    pthread_mutex_lock(&g_rv);
    g_rv_loaded = 0;
    g_rv_count  = 0;
    pthread_mutex_unlock(&g_rv);
}
