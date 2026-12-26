// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Učení čipů – co Nano o každém čipu ví: chybovost podle napětí větve a frekvence.
 *
 * ADR-0059 (Libor 23. 12. 13:00). One point = chip, rail, lowest PLL point of the chip -> mean
 * errors, how many 2 minute samples it is made of, temperature. Filled all the time while the Nano
 * mines, not only during the chip tuning, so a higher rail teaches it too. No IO here.
 */
#ifndef SH_LEARN_H
#define SH_LEARN_H

#include <stddef.h>
#include <stdint.h>

#define SH_LEARN_CHIPS    12
#define SH_LEARN_MAX      1000 /* points; then the one with the fewest samples goes */
#define SH_LEARN_N_MAX    500  /* a mean over at most so many samples: old chips change */
#define SH_LEARN_MV_NEAR  6    /* rails this close are one (its step is 26 mV) */
#define SH_LEARN_SETTLE_S 240  /* unchanged this long before a sample (as the chip tuning) */
#define SH_LEARN_SAMPLE_S 120
#define SH_LEARN_POLL_S   10
#define SH_LEARN_TEXT_CAP (SH_LEARN_MAX * 34 + 256)
#define SH_LEARN_OLD_COLS 53 /* columns of the tuning journal of 0.8.43 */

typedef struct sh_learn_pt {
    int16_t  mv, mhz;
    uint8_t  chip; /* 0.. */
    uint8_t  temp;
    uint16_t n;
    float    err; /* 0.001 % */
} sh_learn_pt;

typedef struct sh_learn {
    int         n;
    sh_learn_pt p[SH_LEARN_MAX];
} sh_learn;

/* one reading, every SH_LEARN_POLL_S */
typedef struct sh_learn_now {
    int      ok; /* mines with all chips */
    int      mv;
    int      mhz[SH_LEARN_CHIPS];
    int      temp[SH_LEARN_CHIPS];
    uint32_t pass[SH_LEARN_CHIPS], fail[SH_LEARN_CHIPS];
} sh_learn_now;

/* the window being filled */
typedef struct sh_learn_win {
    int    mv, mhz[SH_LEARN_CHIPS];
    int    still_s; /* unchanged for */
    int    n;
    double pass[SH_LEARN_CHIPS], fail[SH_LEARN_CHIPS], temp[SH_LEARN_CHIPS];
} sh_learn_win;

/* one sample into its point; 1 = a new point */
int sh_learn_add(sh_learn *l, int chip, int mv, int mhz, double err, int temp);
/* a reading; -1 nothing yet, 0 a sample was added, 1 also a new point */
int sh_learn_feed(sh_learn *l, sh_learn_win *w, const sh_learn_now *now);
/* the file for the flash and the page:
 * {"v":1,"mv":,"mhz":[12],"pts":[[mv,chip,mhz,err,n,temp],..]}; -1 does not fit */
int sh_learn_format(const sh_learn *l, const sh_learn_now *now, char *buf, size_t cap);
int sh_learn_parse(sh_learn *l, const char *text);
/* one line of the tuning journal of 0.8.43; base = MHz of each chip without an offset; 1 used */
int sh_learn_journal(sh_learn *l, const char *line, int mv, const int base[SH_LEARN_CHIPS]);

/* errors (1 = 100 %) that 1 MHz of each chip brings on this rail, from the points; 0 where there are
 * fewer than SH_LEARN_FIT_PTS or they are closer than SH_LEARN_FIT_MHZ */
#define SH_LEARN_FIT_PTS 3
#define SH_LEARN_FIT_MHZ 12
void sh_learn_slopes(const sh_learn *l, int mv, double slope[SH_LEARN_CHIPS]);

#endif
