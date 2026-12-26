/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Změřené hodnoty profilů: TH/s, příkon, chyby a nejvyšší teplota každého profilu
 *     i laděného, jak na tomhle Nanu opravdu běžel. Podle nich se vybírá.
 *
 * ADR-0071 (Libor 24. 12. 10:12: "do těch uložených profilů musí být vidět hodnoty jaké jsou").
 * A record belongs to settings (mode, PLL base, rail, the 12 chip offsets), not to a place: a
 * profile saved elsewhere or renamed keeps its values, a changed one has none until it runs. The
 * page finds it by the same settings. No IO here.
 */
#ifndef SH_PSTAT_H
#define SH_PSTAT_H

#include <stddef.h>
#include <stdint.h>

#define SH_PSTAT_CHIPS    12
#define SH_PSTAT_MAX      64 /* records; then the one that ran longest ago goes */
#define SH_PSTAT_POLL_S   10
#define SH_PSTAT_SETTLE_S 240  /* unchanged this long first (as the chip tuning) */
#define SH_PSTAT_MIN_S    300  /* then measured this long: the first values */
#define SH_PSTAT_MEAN_S   3600 /* a mean over about this long */
#define SH_PSTAT_TEXT_CAP (64 + SH_PSTAT_MAX * 160)

typedef struct sh_pstat_key {
    int     set, base, mv; /* 0..3 = Low, Mid, High, Boost; MHz; the rail it runs with */
    int16_t off[SH_PSTAT_CHIPS];
} sh_pstat_key;

typedef struct sh_pstat_rec {
    sh_pstat_key k;
    long         at;   /* unix s of the newest value */
    int          min;  /* measured, minutes in all */
    int          w10;  /* wall power, 0.1 W */
    int          ghs;  /* GH/s */
    int          err;  /* 0.001 % */
    int          tmax; /* the hottest chip, mean, degC */
} sh_pstat_rec;

/* one reading, every SH_PSTAT_POLL_S */
typedef struct sh_pstat_now {
    int          ok; /* a stored profile runs complete and mines */
    sh_pstat_key k;
    long         at;
    double       w, ghs, pass, fail;
    int          tmax;
} sh_pstat_now;

typedef struct sh_pstat {
    int          n;
    sh_pstat_rec r[SH_PSTAT_MAX];
    /* the run being measured */
    sh_pstat_key k;
    int          still_s, sum_s, all_s;
    double       w, ghs, pass, fail, tmax;
} sh_pstat;

/* 0 nothing new, 1 values changed (the page), 2 also worth the flash (the first ones, each hour) */
int sh_pstat_feed(sh_pstat *p, const sh_pstat_now *now);
/* {"v":1,"r":[[set,MHz,mV,12 offsets,0.1 W,GH/s,0.001 %,degC,minutes,unix],..]}; -1 no room */
int sh_pstat_format(const sh_pstat *p, char *buf, size_t cap);
int sh_pstat_parse(sh_pstat *p, const char *text); /* 0 ok, -1 garbage: nothing kept */

#endif
