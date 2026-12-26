// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ladění v core_miner: čtení stavu (profil, Boost, hledání, hlídač čipů) a předání příkazů.
 *
 * Změna I – the core_miner side of sh-tune: checks the argument and forwards it to
 * mm_miner as control op SH_TUNE. Always a write: only through the logged-in REST API.
 * The tuning state itself is visible in estats (rail PS[5], per-chip CF0_x / PLLCNT0_x).
 */
#include "api_plugin_cmds.h"
#include "core_ascset_internal.h"
#include "sh_health.h"
#include "sh_lic.h"
#include "sh_quiet.h"
#include "sh_src.h"
#include "sh_tune.h"

#include "ini.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

/* 0.7.11 (ADR-0028): how far under its point the Boost runs, from mm_miner's guard file */
static void guard_state(char *buf, size_t cap)
{
    char      line[64];
    int       low = 0, st = 0;
    long long wait = 0;
    FILE     *f    = fopen(SH_TUNE_GUARD_FILE, "re");
    buf[0]         = '\0';
    if (!f)
        return;
    int ok = fgets(line, sizeof line, f) != NULL;
    fclose(f);
    if (ok && sh_tune_guard_parse(line, &low, &wait, &st) == 0)
        sh_tune_guard_describe(low, wait, st, (long long)time(NULL), buf, cap);
}

/* ADR-0056: " NOPD[1]" on a supply without PD that has not passed the whole test (the stored
 * profile does not run on it) */
static void nopd_state(char *buf, size_t cap)
{
    char  line[128] = "";
    FILE *f         = fopen(SH_SRC_STATE_FILE, "re");
    buf[0]          = '\0';
    if (!f)
        return;
    if (fgets(line, sizeof line, f) && !strstr(line, "\"state\":\"full\""))
        snprintf(buf, cap, " NOPD[1]");
    fclose(f);
}

/* no argument = read the stored profile (also on the read-only port 4028) */
int sh_tune_reads(const char *args)
{
    return !args || !*args;
}

mc_set_result sh_tune_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    sh_tune_req r;

    (void)op;
    (void)s;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    if (!args || !*args) {
        /* 0.8.5 (ADR-0034): the reply is cut at 111 characters (mc_api_setter); parts are put
         * whole or not at all, the most needed first: 11. 12. a profile with 12 offsets cut the
         * read at "BOO" (the offsets are now in SH_TUNE_PROFILES_FILE, here only their count) */
        sh_tune_profile p;
        char            prof[64], boost[16], aut[SH_HEALTH_REPLY_CAP], *last, lst[48];
        char            chips[48], low[32];
        ini_t          *ini = ctx ? ini_load((const char *)ctx) : NULL;
        sh_tune_profile_parse(ini ? ini_get(ini, "solarhash", SH_TUNE_KEY_PROFILE) : NULL, &p);
        int on = sh_tune_boost_parse(ini ? ini_get(ini, "solarhash", SH_TUNE_KEY_BOOST) : NULL);
        const char *act = ini ? ini_get(ini, "solarhash", SH_TUNE_KEY_ACTIVE) : NULL;
        int         slot =
                act && act[0] >= '1' && act[0] <= '0' + SH_TUNE_SLOTS && !act[1] ? act[0] - '0' : 0;
        if (ini)
            ini_free(ini);
        /* 0.8.33: without the paid mode a manual profile does not run, so it is not reported */
        if (!sh_lic_unlocked() && !sh_tune_profile_free(&p, SH_TUNE_SET_BOOST, slot)) {
            memset(&p, 0, sizeof p);
            slot = 0;
        }
        sh_tune_profile_describe(&p, slot, prof, sizeof prof);
        snprintf(boost, sizeof boost, " BOOST[%s]", on ? "on" : "off");
        sh_auto_core_state(aut, sizeof aut); /* 0.7.0: " AUTO[..]", 0.7.1 ETA / LAST */
        lst[0] = '\0';
        if ((last = strstr(aut, " LAST[")) != NULL) {
            snprintf(lst, sizeof lst, "%s", last);
            *last = '\0';
        }
        sh_chip_core_state(chips, sizeof chips); /* 0.7.2: " CHIPS[..]" (ADR-0018) */
        guard_state(low, sizeof low);            /* 0.7.11: " LOW[..]" (ADR-0028) */
        char nopd[12];
        nopd_state(nopd, sizeof nopd);
        size_t cap = msgcap < SH_HEALTH_REPLY_CAP ? msgcap : SH_HEALTH_REPLY_CAP;
        if (sh_auto_core_busy()) { /* a search or Použít: its state first, the profile waits */
            const char *parts[] = { boost, nopd, aut, low, prof, chips, lst };
            sh_tune_read_join(parts, sizeof parts / sizeof parts[0], msg, cap);
        } else {
            const char *parts[] = { prof, boost, nopd, chips, low, aut, lst };
            sh_tune_read_join(parts, sizeof parts / sizeof parts[0], msg, cap);
        }
        sh_read_quiet(); /* 0.7.3: a read, not an operator event */
        return MC_SET_INFO;
    }
    if (sh_tune_parse_args(args, &r) != 0) {
        snprintf(msg, msgcap,
                "sh-tune: use volt-<%d..%d>, freq-<%d..%d>, chip-<1..%d>-<-%d..%d>, chip-all-0, "
                "ping, off, save, clear, boost-on, boost-off, autotest-start, autotest-new, "
                "autotest-stop, use-<MHz>-<mV>[-<fan 70..100>], pt-drop-.., slot-.., guard-<0|1>",
                SH_TUNE_VOLT_MIN, SH_TUNE_VOLT_MAX, SH_TUNE_FREQ_MIN, SH_TUNE_FREQ_MAX,
                SH_TUNE_CHIPS, SH_TUNE_OFF_MAX, SH_TUNE_OFF_MAX);
        return MC_SET_ERR_ARG;
    }
    /* 0.8.32 (ADR-0054): manual tuning and tuning chip by chip are the paid mode. Using a point of
     * the Boost search stays free; numbers of one's own do not. */
    if (!sh_lic_unlocked() &&
            (sh_lic_paid_cmd(&r) ||
                    (r.kind == SH_TUNE_USE && !sh_auto_core_has_point(r.a, r.b, r.c)))) {
        snprintf(msg, msgcap, "sh-tune: paid mode only – unlock it on the Chips page");
        return MC_SET_ERR_ARG;
    }
    if (r.kind == SH_TUNE_AUTO_START || r.kind == SH_TUNE_AUTO_NEW || r.kind == SH_TUNE_AUTO_STOP ||
            r.kind == SH_TUNE_USE || r.kind == SH_TUNE_PT_DROP || r.kind == SH_TUNE_CHIP_START)
        return sh_auto_core(&r, s, msg, msgcap); /* 0.7.0: core only (sh_auto_core.c) */
    if (sh_auto_core_manual(&r, msg, msgcap) != MC_SET_OK)
        return MC_SET_ERR_ARG; /* 0.7.1: not while a job runs */
    return core_ascset_forward(CTRL_OP_SH_TUNE, args, msg, msgcap, "sh-tune");
}
