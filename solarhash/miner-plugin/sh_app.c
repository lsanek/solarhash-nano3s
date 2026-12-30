// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ovládání z aplikace v telefonu: přepínač uložený v Nanu a povolené příkazy (sh_app.h).
 */
#include "api_plugin_cmds.h"
#include "sh_app.h"
#include "sh_quiet.h"

#include "cfgwr_client.h"
#include "ini.h"
#include "mc_api_qrlogin.h"
#include "mc_paths.h"
#include "osif.h"

#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

/* what canaan.io documents for the Nano 3S on 4028, and what checks its own password or proof */
static const char *const g_ok[] = { "workmode", "worklevel", "work_mode_lvl", "ledset", "ledmode",
    "nightlamp", "lcd", "filter-clean", "softon", "softoff", "reboot", "password", "qr_auth",
    "activate" };

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int             g_on   = -1; /* -1: not read from the flash yet */
static char            g_seen[SH_APP_SEEN][SH_APP_NAME_CAP];

/* ADR-0076: what checks a password or a proof by itself. The web closes the login for a minute
 * after 5 wrong ones within a minute; the same here, for everybody: the API server does not say
 * who asks. */
static const char *const g_guard[] = { "password", "qr_auth", "activate" };
static unsigned          g_tries;      /* wrong ones since g_try_from */
static uint64_t          g_try_from;   /* the first of them */
static uint64_t          g_shut_until; /* refused until then */

int sh_app_reads(const char *args)
{
    return !args || !*args;
}

static int on(void) /* under g_lock */
{
    if (g_on < 0)
        g_on = access(SH_APP_FILE, F_OK) == 0;
    return g_on;
}

/* the name of a refused setting, only plain characters; it comes from the network */
static void seen_add(const char *name) /* under g_lock */
{
    char   s[SH_APP_NAME_CAP];
    size_t n = 0;
    int    k = 0;
    for (; name[n] && n + 1 < sizeof s; n++) {
        unsigned char c = (unsigned char)name[n];
        s[n]            = isalnum(c) || c == '-' || c == '_' ? (char)c : '.';
    }
    s[n] = '\0';
    if (!n)
        return;
    while (k < SH_APP_SEEN - 1 && g_seen[k][0] && strcmp(g_seen[k], s))
        k++;
    if (!strcmp(g_seen[k], s))
        return;
    if (g_seen[k][0]) /* full: the oldest goes */
        memmove(g_seen[0], g_seen[1], sizeof g_seen - sizeof g_seen[0]);
    memcpy(g_seen[k], s, sizeof s);
}

static int guarded(const char *subcmd)
{
    for (size_t i = 0; i < sizeof g_guard / sizeof g_guard[0]; i++)
        if (!strcasecmp(subcmd, g_guard[i]))
            return 1;
    return 0;
}

/* the result of a setting (sh_api_set_done): a wrong password that came over 4028 counts */
void sh_app_result(const char *subcmd, int result)
{
    if (!subcmd || !guarded(subcmd) || mc_api_peer_trusted())
        return; /* the web has its own guard */
    uint64_t now = osif_now_ms();
    pthread_mutex_lock(&g_lock);
    if (result == MC_SET_OK || result == MC_SET_INFO) {
        g_tries = 0;
    } else {
        if (!g_tries || now - g_try_from >= SH_APP_TRY_MS) {
            g_try_from = now;
            g_tries    = 0;
        }
        if (++g_tries >= SH_APP_TRY_MAX) {
            g_tries      = 0;
            g_shut_until = now + SH_APP_TRY_MS;
            osif_log(OSIF_LOG_WARN,
                    "SolarHash: %d wrong passwords on port 4028, refused there for %u s",
                    SH_APP_TRY_MAX, SH_APP_TRY_MS / 1000u);
        }
    }
    pthread_mutex_unlock(&g_lock);
}

int sh_app_allows(const char *subcmd)
{
    int ok = 0;
    if (!subcmd)
        return 0;
    for (size_t i = 0; i < sizeof g_ok / sizeof g_ok[0]; i++)
        ok |= !strcasecmp(subcmd, g_ok[i]);
    pthread_mutex_lock(&g_lock);
    ok = ok && on();
    if (!ok)
        seen_add(subcmd);
    else if (guarded(subcmd) && osif_now_ms() < g_shut_until)
        ok = 0; /* a known one, only not now */
    pthread_mutex_unlock(&g_lock);
    return ok;
}

static int store(int want)
{
    if (!want)
        return unlink(SH_APP_FILE) == 0 || access(SH_APP_FILE, F_OK) != 0 ? 0 : -1;
    FILE *f  = fopen(SH_APP_FILE, "we");
    int   ok = f && fputs("1\n", f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (f && fclose(f) != 0)
        ok = 0;
    return ok ? 0 : -1;
}

/* 0.8.52 (ADR-0066, Libor 24. 12.: "přidal jsem ho ale aktivovat nejde"): the activation the Nano
 * had with the original firmware, lost when ours was installed. Sent once by the script on the PC,
 * which found it in the backup of this Nano; mm_miner writes the file, as after a signed one */
static mc_set_result restore_activation(const mc_api_stats *s, char *msg, size_t msgcap)
{
    if (s && s->activation) {
        snprintf(msg, msgcap, "sh-app: activated already");
        return MC_SET_OK;
    }
    if (cfgwr_write_activation(MC_ACTIVATION_DEFAULT) != 0) {
        snprintf(msg, msgcap, "sh-app: the activation cannot be written");
        return MC_SET_ERR_HW;
    }
    osif_log(OSIF_LOG_INFO, "SolarHash: activation restored from the backup");
    snprintf(msg, msgcap, "sh-app: activation restored");
    return MC_SET_OK;
}

/* the password of the web is still the one from the factory ("admin") */
static int factory_password(const char *systemcfg)
{
    ini_t      *ini = systemcfg ? ini_load(systemcfg) : NULL;
    const char *p   = ini ? ini_get(ini, "syscfg", "webpass") : NULL;
    int         yes = p && !strcasecmp(p, SH_APP_FACTORY_PASS);
    if (ini)
        ini_free(ini);
    return yes;
}

mc_set_result sh_app_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    if (args && !strcmp(args, "restore-activation"))
        return restore_activation(s, msg, msgcap);
    /* told only to the page after a login, never on 4028 */
    int fresh = sh_app_reads(args) && mc_api_peer_trusted() && factory_password(ctx);
    pthread_mutex_lock(&g_lock);
    if (sh_app_reads(args)) {
        size_t n = (size_t)snprintf(msg, msgcap, "APP[%s]%s SEEN[", on() ? "on" : "off",
                fresh ? " PW[factory]" : "");
        for (int i = 0; i < SH_APP_SEEN && g_seen[i][0] && n + SH_APP_NAME_CAP + 2 < msgcap; i++)
            n += (size_t)snprintf(msg + n, msgcap - n, "%s%s", i ? " " : "", g_seen[i]);
        if (n + 1 < msgcap)
            snprintf(msg + n, msgcap - n, "]");
        pthread_mutex_unlock(&g_lock);
        sh_read_quiet();
        return MC_SET_INFO;
    }
    int want = !strcmp(args, "on") ? 1 : !strcmp(args, "off") ? 0 : -1;
    int rc   = want < 0 ? -1 : store(want);
    if (want >= 0 && rc == 0) {
        g_on = want;
        memset(g_seen, 0, sizeof g_seen);
    }
    pthread_mutex_unlock(&g_lock);
    if (want < 0) {
        snprintf(msg, msgcap, "sh-app: use on or off");
        return MC_SET_ERR_ARG;
    }
    if (rc != 0) {
        snprintf(msg, msgcap, "sh-app: the setting cannot be written");
        return MC_SET_ERR_HW;
    }
    osif_log(OSIF_LOG_INFO, "SolarHash: control from the phone app %s", want ? "on" : "off");
    snprintf(msg, msgcap, "sh-app: %s", want ? "on" : "off");
    return MC_SET_OK;
}
