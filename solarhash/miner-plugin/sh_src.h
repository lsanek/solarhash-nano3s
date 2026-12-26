/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – test of a supply without USB-C PD.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Zkouška zdroje bez PD ve dvou stupních: Střední a plný výkon jako s PD, oba s rezervou
 *     10 % (ADR-0056).
 *
 * A source without PD tells nothing about itself, so it is loaded and watched in two levels: the
 * Mid mode with the rail up to SH_SRC_LOAD_W, then (from SH_SRC_FULL_MIN_MV) the High mode up to
 * SH_SRC_FULL_LOAD_W, each held for SH_SRC_HOLD_MS. A supply that passes both runs everything as
 * a 140 W PD source does. "try"/"try2" is stored before the load, so a brownout counts as a fail
 * of that level.
 */
#ifndef SH_SRC_H
#define SH_SRC_H

#include <stddef.h>
#include <stdint.h>

#define SH_SRC_KEY "source" /* stored: "<idle mV> try|mid|low" */
/* stored: "<idle mV>" and W, lowest mV, most mA, result of both levels */
#define SH_SRC_MEAS_KEY "source_m"
#ifndef SH_SRC_STATE_FILE
#define SH_SRC_STATE_FILE "/tmp/sh_source.json" /* RAM: the line of the Power page */
#endif

#define SH_SRC_MIN_MV      22500 /* under it the Mid load needs too much current */
#define SH_SRC_LOAD_W      111   /* level 1: the rail goes up to this */
#define SH_SRC_PASS_W      109   /* ... and has to hold this (0.9 x 109 W = Mid + 3 W) */
#define SH_SRC_MID_BUDGET  98    /* W: admits Mid (95 + 3), not High */
#define SH_SRC_FULL_MIN_MV 27000 /* level 2: under it the load needs too much current */
#define SH_SRC_FULL_LOAD_W 153
#define SH_SRC_FULL_PASS_W 151  /* 0.9 x 151 W = 136 W, High + 3 W */
#define SH_SRC_FULL_BUDGET 140  /* W: what a 28 V 5 A PD source gives */
#define SH_SRC_MAX_MA      5700 /* the Nano takes 5.6 A from its own adapter (155 W, 27.9 V) */
#define SH_SRC_SAG_PCT     95   /* of the idle voltage */
#define SH_SRC_ABS_MV      17500
#define SH_SRC_NEAR_MA     5600   /* passing and this close to the limit: no further rail step */
#define SH_SRC_CONFIRM_MS  900000 /* mining this long proves a stored result again */
#define SH_SRC_NEW_MV      500    /* the idle voltage moved this far: another supply */
#define SH_SRC_WARM_MS     180000 /* mining in Low before the test */
#define SH_SRC_SETTLE_MS   180000 /* in Mid before the rail goes up */
#define SH_SRC_STEP_MS     30000  /* one rail step */
#define SH_SRC_STEP_MV     26
#define SH_SRC_MAX_STEPS   20 /* rail steps over the Mid point */
#define SH_SRC_HOLD_MS     300000
#define SH_SRC_LOST_MS     60000 /* not mining or no reading this long: interrupted */
#define SH_SRC_BAD_TICKS   3     /* a sag or too much current this many ticks in a row */

enum sh_src_phase {
    SH_SRC_OFF = 0, /* PD source, nothing to do */
    SH_SRC_WARM,    /* mining in Low */
    SH_SRC_SETTLE,  /* Mid */
    SH_SRC_LOAD,    /* rail up */
    SH_SRC_HOLD,
    SH_SRC_DONE_MID,
    SH_SRC_DONE_LOW, /* the supply did not hold */
    SH_SRC_WEAK,     /* under SH_SRC_MIN_MV: not tried */
    SH_SRC_ABORTED,  /* interrupted, no verdict */
    SH_SRC_DONE_FULL /* everything, as with a PD source */
};

/* one tick's readings */
typedef struct {
    int idle_mv; /* input with the chips off, from the power driver */
    int vin_mv;  /* now */
    int pin_w;   /* input power, < 0 no reading */
    int mining;
    int rail_mv;
} sh_src_in;

/* what one level of the test measured (0.8.37) */
typedef struct {
    int w;       /* the hold's average; before the hold the most drawn */
    int vmin_mv; /* the lowest input under load */
    int amax_ma; /* the most current */
    int res;     /* 0 no verdict, 1 passed, 2 failed */
} sh_src_meas;

/* what the glue has to do after a tick */
typedef struct {
    int store_try;  /* store "try" before the load starts */
    int store;      /* sh_src_record() code, 'c' clear the record; 0 nothing */
    int mode;       /* -1 the user's mode, 1 Mid, 2 High for the test */
    int budget;     /* W, 0 the driver's own */
    int hold_rail;  /* 1: Canaan's power regulation off, the rail is ours */
    int set_rail;   /* mV, 0 nothing */
    int store_meas; /* store sh_src_meas_record() */
} sh_src_out;

typedef struct {
    int         phase;
    int         idle_mv;
    int         steps, bad, last_w;
    int         level;   /* 1 Mid, 2 High */
    int         confirm; /* code to store after SH_SRC_CONFIRM_MS of mining, 0 none */
    uint64_t    since, lost_since, step_at, confirm_since;
    long        hold_sum, hold_n;
    sh_src_meas m[2]; /* level 1, level 2 */
} sh_src;

/* rec: the stored record or "" */
void sh_src_start(sh_src *s, int idle_mv, const char *rec, uint64_t now, sh_src_out *o);
void sh_src_step(sh_src *s, const sh_src_in *in, uint64_t now, sh_src_out *o);
/* what: 't' "try", 'u' "try2", 'm' "mid", 'M' "midb", 'f' "full", 'F' "fullb", 'l' "low" */
int sh_src_record(int idle_mv, int what, char *buf, size_t cap);
int sh_src_json(const sh_src *s, uint64_t now, char *buf, size_t cap);
/* the measured values as one stored line; load takes them back for the same supply only */
int  sh_src_meas_record(const sh_src *s, char *buf, size_t cap);
void sh_src_meas_load(sh_src *s, const char *rec);
/* 0.8.51: the record after a restart the software asked for (update, web, Wi-Fi): the supply has
 * nothing to do with it, so no mark counts and a test cut by it runs again */
void sh_src_rec_soft(char *rec);

/* mm_miner side (sh_src_mm.c) */
void sh_src_tick(void);
void sh_src_boot(unsigned reason); /* MC_BOOTBY_* of this start, before the first tick */
int  sh_src_full(void);            /* 1: the supply without PD passed everything */
void sh_src_again(void);           /* "src-test": forget the result and test again */
void sh_src_respawn(void);
void sh_src_restart(void); /* host tests: as after a start of the Nano */

#endif
