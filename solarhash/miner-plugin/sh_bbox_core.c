// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the black box read in core_miner
 * (0.8.16, krok 84). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Příkaz sh-bbox: co právě běží (NOW) a souhrn záznamu před posledním zastavením (PREV).
 */
#include "api_plugin_cmds.h"
#include "sh_bbox.h"
#include "sh_diary.h"
#include "sh_health.h"
#include "sh_quiet.h"
#include "sh_trace.h"

#include <stdio.h>
#include <string.h>

/* all of them only read */
int sh_bbox_reads(const char *args)
{
    return !args || !*args || !strcmp(args, "list") || !strcmp(args, "diary") ||
            !strncmp(args, "get-", 4);
}

/* ADR-0057: "list" -> "CRASH[<id> ...]", "get-<id>-<off>" -> "D[<next> <size>]<bytes>" */
static mc_set_result trace_read(const char *args, char *msg, size_t cap)
{
    if (!strcmp(args, "list")) {
        long long ids[SH_TRACE_KEEP];
        int       n   = sh_trace_list(SH_TRACE_DIR, ids, SH_TRACE_KEEP);
        size_t    len = (size_t)snprintf(msg, cap, "CRASH[");
        for (int i = 0; i < n && len + 24 < cap; i++)
            len += (size_t)snprintf(msg + len, cap - len, "%s%lld", i ? " " : "", ids[i]);
        if (len + 1 < cap)
            snprintf(msg + len, cap - len, "]");
        return MC_SET_INFO;
    }
    if (!strcmp(args, "diary")) { /* krok 211: the numbers of its files */
        long first, last;
        int  n = sh_diary_range(&first, &last);
        snprintf(msg, cap, "DIARY[%ld %ld %d]", first, last, n);
        return MC_SET_INFO;
    }
    long long id  = 0;
    long      off = 0, size = 0;
    char      data[SH_TRACE_CHUNK + 1];
    char      rest;
    if (sscanf(args, "get-%lld-%ld%c", &id, &off, &rest) != 2) {
        snprintf(msg, cap, "sh-bbox: get-<id>-<offset>");
        return MC_SET_ERR_ARG;
    }
    long next = sh_trace_chunk(SH_TRACE_DIR, id, off, data, sizeof data, &size);
    if (next < 0) {
        snprintf(msg, cap, "sh-bbox: no such record");
        return MC_SET_ERR_ARG;
    }
    snprintf(msg, cap, "D[%ld %ld]%s", next, size, data);
    return MC_SET_INFO;
}

static size_t slurp(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "re");
    if (!f) {
        buf[0] = '\0';
        return 0;
    }
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = '\0';
    return n;
}

mc_set_result sh_bbox_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    static char csv[SH_BBOX_CSV_CAP]; /* one API thread answers at a time (mc_api_setter) */
    char        line[96];
    sh_bbox_rec now;
    sh_bbox_sum prev;
    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    if (args && *args) {
        if (!sh_bbox_reads(args)) {
            snprintf(msg, msgcap, "sh-bbox: only reads (list, get-<id>-<offset>)");
            return MC_SET_ERR_ARG;
        }
        sh_read_quiet();
        return trace_read(args, msg, msgcap);
    }
    int    have_now  = slurp(SH_BBOX_NOW, line, sizeof line) && sh_bbox_parse_line(line, &now) == 0;
    int    have_prev = slurp(SH_BBOX_PREV, csv, sizeof csv) && sh_bbox_summary(csv, &prev) == 0;
    size_t cap       = msgcap < SH_HEALTH_REPLY_CAP ? msgcap : SH_HEALTH_REPLY_CAP;
    if (sh_bbox_describe(have_now ? &now : NULL, have_prev ? &prev : NULL, msg, cap) != 0)
        snprintf(msg, cap, "NOW[-] PREV[-]");
    sh_read_quiet(); /* a read, not an operator event */
    return MC_SET_INFO;
}
