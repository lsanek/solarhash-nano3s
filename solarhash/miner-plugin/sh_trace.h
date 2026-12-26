/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – detailed trace before a restart (ADR-0057).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Podrobný záznam: vstupní napětí a proud po 100 ms, každou vteřinu řádek na flash a zprávy
 *     jádra; po neplánovaném restartu zůstane jako sh_crash_<čas>.csv.
 *
 * mm_miner (sh_trace_mm.c) writes, core_miner reads (sh_bbox.c: "list", "get-<id>-<offset>").
 */
#ifndef SH_TRACE_H
#define SH_TRACE_H

#include <stddef.h>
#include <stdint.h>

#include "sh_bbox.h"

#ifndef SH_TRACE_DIR
#define SH_TRACE_DIR "/data/userconfig"
#endif
#ifndef SH_TRACE_KMSG
#define SH_TRACE_KMSG "/dev/kmsg"
#endif
#ifndef SH_TRACE_THREAD
#define SH_TRACE_THREAD 1 /* 0: the tests call sh_trace_step themselves */
#endif

#define SH_TRACE_CUR        "sh_trace.csv"
#define SH_TRACE_OLD        "sh_trace_old.csv"
#define SH_TRACE_CRASH      "sh_crash_" /* + <id>.csv */
#define SH_TRACE_KEEP       8           /* crash files kept */
#define SH_TRACE_ROTATE     300         /* lines of the current file */
#define SH_TRACE_TAIL       240         /* lines of a crash file */
#define SH_TRACE_SAMPLE_MS  100
#define SH_TRACE_LINE_MS    1000
#define SH_TRACE_LINE_CAP   160
#define SH_TRACE_THIN_S     (3 * 24 * 3600L) /* so long without a crash (0.8.44): the flash gets .. */
#define SH_TRACE_THIN_MS    60000            /* .. the lines once a minute, not every second */
#define SH_TRACE_KMSG_LINES 5                /* kernel messages a second, at most */
#define SH_TRACE_CHUNK      96               /* bytes of one read: fits the 128 byte reply */
#define SH_TRACE_HEAD       "t;up;W;VINmin;VINmax;Imax;n;rail;pll;Tmax;fan;state;age;THs;memkB;load"

/* the fast samples of one second */
typedef struct {
    int n;       /* samples read */
    int w_max;   /* input power, W */
    int vin_min; /* mV */
    int vin_max; /* mV */
    int iin_max; /* mA */
} sh_trace_acc;

typedef struct {
    long long    t;  /* wall clock, s */
    long         up; /* uptime, s */
    sh_trace_acc a;
    sh_bbox_rec  tick; /* the newest sample of the V/F tick */
    long         age;  /* its age, s; -1 none */
    int          ghs;
    long         mem_kb;
    int          load_x100;
} sh_trace_rec;

void sh_trace_add(sh_trace_acc *a, int vin_mv, int iin_ma);
int  sh_trace_line(const sh_trace_rec *r, char *buf, size_t cap); /* with the newline; 0 ok */
/* one raw /dev/kmsg record -> "K;<t>;<level>;<text>\n"; 1 keep, 0 drop */
int sh_trace_kmsg(const char *raw, long long t, char *buf, size_t cap);
/* where the last n data lines of a trace start (head lines are not data) */
const char *sh_trace_tail(const char *text, int n);
/* ids of the crash files of a folder, newest first; returns the count (<= max) */
int sh_trace_list(const char *dir, long long *ids, int max);
/* one chunk of a crash file from off, newlines as '~'; returns the next offset, -1 no such data */
long sh_trace_chunk(const char *dir, long long id, long off, char *buf, size_t cap, long *size);

/* mm_miner: called every V/F tick; the first call keeps the trace of the run before */
void sh_trace_tick(unsigned boot_reason, unsigned boot_sub);
/* one turn of the writer (the thread, or a test): a sample, and a line once a second */
void sh_trace_step(uint64_t now_ms);
/* what the first tick does, without the thread */
void sh_trace_begin(unsigned boot_reason, unsigned boot_sub);

#endif /* SH_TRACE_H */
