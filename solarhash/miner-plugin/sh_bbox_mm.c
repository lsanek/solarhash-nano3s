// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the black box in mm_miner (0.8.16, krok 84).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Černá skříňka v mm_miner: vzorek každou sekundu (z ladění), zápis na flash každých 10 s
 *     při vysokém příkonu, nízkém napětí nebo teplotě, jinak každou minutu (sh_bbox.h).
 */
#include "sh_bbox.h"

#include "osif.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

static sh_bbox  g_bb; /* only the V/F tick thread */
static int      g_started;
static uint64_t g_wrote_ms;
static int      g_warned;

static int write_file(const char *path, const char *text, int sync)
{
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    size_t  len = strlen(text);
    ssize_t w   = write(fd, text, len);
    int     ok  = w == (ssize_t)len;
    if (sync && fsync(fd) != 0)
        ok = 0;
    if (close(fd) != 0)
        ok = 0;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

void sh_bbox_sample(const sh_bbox_rec *r, uint64_t now_ms)
{
    static char csv[SH_BBOX_CSV_CAP];
    char        line[96];
    if (!r)
        return;
    if (!g_started) { /* the trace of the run before (up to its last write) stays readable */
        g_started = 1;
        if (access(SH_BBOX_FILE, F_OK) == 0 && rename(SH_BBOX_FILE, SH_BBOX_PREV) != 0)
            osif_log(OSIF_LOG_WARN, "SolarHash black box: %s not kept", SH_BBOX_FILE);
        g_wrote_ms = now_ms;
    }
    sh_bbox_push(&g_bb, r);
    if (sh_bbox_line(r, line, sizeof line - 1) == 0) {
        strcat(line, "\n");
        (void)write_file(SH_BBOX_NOW, line, 0); /* RAM: every second */
    }
    uint64_t every = r->state == SH_BBOX_RAMP || r->state == SH_BBOX_FRAMP ? SH_BBOX_MOVE_MS
            : sh_bbox_hot(r)                                               ? SH_BBOX_HOT_MS
                                                                           : SH_BBOX_COOL_MS;
    if (now_ms - g_wrote_ms < every)
        return;
    g_wrote_ms = now_ms;
    if (sh_bbox_csv(&g_bb, csv, sizeof csv) != 0 ||
            write_file(SH_BBOX_FILE, csv, SH_BBOX_SYNC) != 0) {
        if (!g_warned++)
            osif_log(OSIF_LOG_WARN, "SolarHash black box: %s not written", SH_BBOX_FILE);
    } else {
        g_warned = 0;
    }
}
