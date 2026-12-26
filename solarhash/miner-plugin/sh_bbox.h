/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the black box (0.8.16, krok 84).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Černá skříňka: posledních 120 s (po 1 s) příkon, napětí adaptéru, proud, napětí větve,
 *     frekvence ladění, teplota a ventilátor; na flash se ukládá průběžně, aby po výpadku
 *     napájení bylo vidět, co mu předcházelo.
 *
 * Libor 19. 12.: two power losses under the Boost (~150 W on a 140 W adapter); the MiniPC
 * measurement only sees what reaches it over Wi-Fi. mm_miner keeps a ring of SH_BBOX_N samples
 * (one a second, sh_tune_tick) and writes it to SH_BBOX_FILE every SH_BBOX_HOT_MS while it runs
 * hot (power, low input voltage or temperature), else every SH_BBOX_COOL_MS – a power loss
 * leaves at most that much unwritten. At the start mm_miner moves the file of the run before to
 * SH_BBOX_PREV, so the trace up to the last stop stays readable after the restart:
 *   ascset 0,sh-bbox   "NOW[<pll> <rail> <state>] PREV[<end hh:mm:ss> <s>s max <W>W min <V>V
 *                      end <W>W <mV>mV <MHz>MHz <degC>C <state>]"  (port 4028 too)
 *   web /sh-bbox.csv, /sh-bbox-prev.csv  the traces (cookie, like the other files)
 * Flash: about 6 kB a write; at 10 s about 52 MB a day, spread by UBIFS over the data partition.
 */
#ifndef SH_BBOX_H
#define SH_BBOX_H

#include <stddef.h>
#include <stdint.h>

#ifndef SH_BBOX_FILE
#define SH_BBOX_FILE "/data/userconfig/sh_bbox.csv"
#endif
#ifndef SH_BBOX_PREV
#define SH_BBOX_PREV "/data/userconfig/sh_bbox_prev.csv"
#endif
#ifndef SH_BBOX_NOW
#define SH_BBOX_NOW "/tmp/sh_bbox_now" /* the newest sample, for the read in core_miner */
#endif
#ifndef SH_BBOX_SYNC
#define SH_BBOX_SYNC 1 /* fsync the flash file (the simulations of the tuning tests: 0) */
#endif
#define SH_BBOX_N       120   /* samples kept, one a second */
#define SH_BBOX_HOT_MS  10000 /* written this often while hot ... */
#define SH_BBOX_COOL_MS 60000 /* ... else this often */
#define SH_BBOX_MOVE_MS \
    1000                      /* krok 114: every second while a profile goes up / glides (ramp,
                               * framp; 20. 12. 08:15 the last 12 s before the cut were lost) */
#define SH_BBOX_HOT_W   140   /* hot: power at or above, W */
#define SH_BBOX_HOT_VIN 27000 /* ... input voltage below, mV */
#define SH_BBOX_HOT_T   100   /* ... hottest chip at or above, degC */
#define SH_BBOX_CSV_CAP (96 + SH_BBOX_N * 64)
#define SH_BBOX_HEAD    "t;W;VIN_mV;I_mA;rail_mV;pll_MHz;Tmax;fan;state"

/* how the tuning runs at the sample */
enum {
    SH_BBOX_FACTORY = 0, /* Canaan's regulation */
    SH_BBOX_PROF    = 1, /* a stored profile at its point */
    SH_BBOX_RAMP    = 2, /* a profile, the rail still going up */
    SH_BBOX_FRAMP   = 3, /* a profile, the PLL still going up (0.8.15) */
    SH_BBOX_MANUAL  = 4, /* manual tuning or a profile being edited */
};

typedef struct {
    long long t;       /* wall clock, s */
    int       w;       /* PSU output power, W */
    int       vin_mv;  /* PD input voltage, mV */
    int       iin_ma;  /* PD input current, mA */
    int       rail_mv; /* hash rail, mV */
    int       pll;     /* PLL base of the tuning, MHz; 0 = factory */
    int       tmax;    /* hottest chip, degC */
    int       fan;     /* fan duty, % */
    int       state;   /* SH_BBOX_* */
} sh_bbox_rec;

typedef struct {
    sh_bbox_rec r[SH_BBOX_N];
    int         head; /* next place */
    int         n;    /* samples in the ring */
} sh_bbox;

/* what the read shows of a trace */
typedef struct {
    int         n;    /* samples */
    int         maxw; /* W */
    int         minv; /* mV */
    sh_bbox_rec last;
} sh_bbox_sum;

const char *sh_bbox_state_name(int state);
void        sh_bbox_push(sh_bbox *b, const sh_bbox_rec *r);
int         sh_bbox_hot(const sh_bbox_rec *r);
/* one sample as a CSV line without the newline; 0 ok */
int sh_bbox_line(const sh_bbox_rec *r, char *buf, size_t cap);
int sh_bbox_parse_line(const char *line, sh_bbox_rec *r);
/* the ring, oldest first, with SH_BBOX_HEAD; 0 ok */
int sh_bbox_csv(const sh_bbox *b, char *buf, size_t cap);
/* a written trace (sh_bbox_csv); 0 ok, -1 nothing usable */
int sh_bbox_summary(const char *csv, sh_bbox_sum *s);
/* the read: NOW from a sample line (NULL = none), PREV from a summary (NULL = none) */
int sh_bbox_describe(const sh_bbox_rec *now, const sh_bbox_sum *prev, char *buf, size_t cap);

/* mm_miner (sh_bbox_mm.c): one sample a second from the V/F tick, outside the tuning lock */
void sh_bbox_sample(const sh_bbox_rec *r, uint64_t now_ms);

#endif /* SH_BBOX_H */
