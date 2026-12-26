/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the diary of the Nano (1.0.2, krok 211,
 * ADR-0079). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Deník Nana: asi 30 dní zpátky každou minutu jeden řádek a každá událost s časem, v kouscích
 *     na flash, nejstarší se maže. Jen zapisuje, nic neomezuje.
 *
 * Lines (boot = the same for one run of the Nano, t = unix s or 0 while the clock is not set,
 * up = s since the power came on):
 *   M;boot;t;up;W;Wmax;VINmin;rail;pll;ths;Tmax;Tboard;fan;err;wifi;pool;mode;state;light
 *   C;boot;t;up;<temp>/<err>, 12 times (every 10 minutes; err = 1/100 %)
 *   E;boot;t;up;<kind>;<detail>
 */
#ifndef SH_DIARY_H
#define SH_DIARY_H

#include "sh_light.h"

#include <stddef.h>
#include <stdint.h>

#ifndef SH_DIARY_DIR
#define SH_DIARY_DIR "/data/userconfig"
#endif
#ifndef SH_DIARY_BOOT_FILE
#define SH_DIARY_BOOT_FILE "/tmp/sh_diary_boot" /* RAM: the start of this run is written */
#endif
#define SH_DIARY_NAME      "sh_diary_"        /* + <number>.csv */
#define SH_DIARY_SEG       (128 * 1024)       /* bytes of one file, about a day */
#define SH_DIARY_KEEP      36                 /* files kept: 4.5 MB, about 30 days */
#define SH_DIARY_FREE      (6 * 1024 * 1024L) /* less free on the flash: only SH_DIARY_LOW */
#define SH_DIARY_LOW       4
#define SH_DIARY_MINUTE_MS 60000u
#define SH_DIARY_CHIPS_N   10 /* the chips every so many minutes */
#define SH_DIARY_HOLD_MS \
    60000u                   /* an alert is an event once it lasts, and is over once it stays off */
#define SH_DIARY_HOUR_MAX 60 /* events of one process an hour: a loop does not flood the flash */
#define SH_DIARY_LINE     256

/* sums of one minute */
typedef struct {
    int       n, pn; /* looks, looks with the input meter */
    long long w, ths;
    int       w_max, vin_min, tmax, fan, rail, pll, wifi_min, state;
} sh_diary_acc;

typedef struct {
    int w, vin_mv, rail, pll, fan, state; /* the V/F tick; w < 0 = no sample */
    int ths_x100, tmax, wifi_q;           /* wifi_q -1 unknown */
} sh_diary_now;

/* alerts that last: when each came or went */
typedef struct {
    struct {
        char     k[SH_LIGHT_KEY_CAP];
        uint64_t since; /* lit or dark since */
        int      lit, told;
    } a[SH_LIGHT_KEYS * 2];
} sh_diary_alerts;

void sh_diary_add(sh_diary_acc *a, const sh_diary_now *n);
/* the errors of the chips together, 1/100 %; -1 no shares */
int sh_diary_err(const sh_light_in *in);
/* the next event of the alerts: 1 = kind ("warn", "caut", "ok") and key filled, 0 = no more */
int sh_diary_alert(sh_diary_alerts *d, const sh_light_keys *warn, const sh_light_keys *caut,
        uint64_t now_ms, const char **kind, char *key, size_t cap);
/* text of a detail: only characters the file can hold */
void sh_diary_clean(const char *in, char *out, size_t cap);

/* the files (both processes): the oldest and the newest number; returns the count */
int sh_diary_range(long *first, long *last);
int sh_diary_put(char kind, const char *rest); /* one line "<kind>;boot;t;up;<rest>"; 0 written */
int sh_diary_event(const char *kind, const char *detail); /* 0 written, -1 not (or too many) */

/* core_miner: from the light thread, every 2 s */
struct sh_diary_look {
    const sh_light_in   *in;
    const sh_light_keys *warn, *caut;
    int                  light, search, standby, block;
    int                  ths_x100, tboard, mode, pool; /* pool: the one that mines, -1 none */
    const char          *pool_url;
    unsigned             boot_reason, boot_sub;
    const char          *version;
    int                  ready; /* the board answered: the reason and the mode are known */
};
void sh_diary_look(const struct sh_diary_look *l, uint64_t now_ms);
void sh_diary_set(const char *cmd, const char *args, int ok); /* a command of the user */
void sh_diary_reset(void);                                    /* host tests */

#endif /* SH_DIARY_H */
