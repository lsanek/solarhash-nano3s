// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – long profile names in core_miner (0.8.14,
 * krok 76). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Příkaz sh-pname: dlouhé jméno místa profilu do souboru v Nanu (stránka ho čte).
 */
#include "api_plugin_cmds.h"
#include "sh_pname.h"
#include "sh_quiet.h"

#include "osif.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

static pthread_mutex_t g_pn = PTHREAD_MUTEX_INITIALIZER;

int sh_pname_reads(const char *args)
{
    return !args || !*args;
}

static void load(sh_pname_list *l)
{
    static char buf[SH_PNAME_JSON_CAP]; /* under g_pn */
    FILE       *f = fopen(SH_PNAME_FILE, "re");
    memset(l, 0, sizeof *l);
    if (!f)
        return;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    if (sh_pname_parse(buf, l) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash names: %s unreadable, no long names", SH_PNAME_FILE);
}

static int store(const sh_pname_list *l)
{
    static char buf[SH_PNAME_JSON_CAP]; /* under g_pn */
    if (sh_pname_json(l, buf, sizeof buf) != 0)
        return -1;
    FILE *f  = fopen(SH_PNAME_FILE ".tmp", "we");
    int   ok = f && fputs(buf, f) >= 0;
    if (f && fflush(f) == 0)
        (void)fsync(fileno(f));
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(SH_PNAME_FILE ".tmp", SH_PNAME_FILE) != 0) {
        unlink(SH_PNAME_FILE ".tmp");
        return -1;
    }
    return 0;
}

mc_set_result sh_pname_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    static sh_pname_list list; /* under g_pn */
    char                 name[SH_PNAME_BYTES + 1];
    int                  idx = 0;
    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    int what = sh_pname_args(args, &idx, name, sizeof name);
    if (what < 0) {
        snprintf(msg, msgcap,
                "sh-pname: use set-<l|m|h|b><1..5>[t<1..5>]-<hex, up to %d characters> or "
                "del-<l|m|h|b><1..5>[t[1..5]]",
                SH_PNAME_CHARS);
        return MC_SET_ERR_ARG;
    }
    pthread_mutex_lock(&g_pn);
    load(&list);
    if (what == SH_PNAME_READ) {
        snprintf(msg, msgcap, "PNAMES[%d]", sh_pname_count(&list));
        pthread_mutex_unlock(&g_pn);
        sh_read_quiet();
        return MC_SET_INFO;
    }
    if (what == SH_PNAME_SET)
        memcpy(list.n[idx], name, strlen(name) + 1);
    else if (what == SH_PNAME_DELT)
        for (int i = 0; i < SH_PNAME_TUNED; i++)
            list.n[idx + i][0] = '\0';
    else
        list.n[idx][0] = '\0';
    int rc = store(&list);
    pthread_mutex_unlock(&g_pn);
    if (rc != 0) {
        snprintf(msg, msgcap, "sh-pname: the names cannot be written");
        return MC_SET_ERR_HW;
    }
    char id[8];
    sh_pname_id(idx, id, sizeof id);
    snprintf(msg, msgcap, "sh-pname: %s %s", id, what == SH_PNAME_SET ? "named" : "name deleted");
    return MC_SET_OK;
}
