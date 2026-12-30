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
 * Kind "msg" (krok 231, ADR-0097): the whole message of the plugin as it is in the log.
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
#define SH_DIARY_LINE     480
#define SH_DIARY_NOTE_CAP 400     /* one message of the plugin */
#define SH_DIARY_NOTES     512     /* waiting for the flash */
/* krok 232: every line of the firmware's own log (Canaan's messages; MINER_LOG_PATH and where the
 * older SDK had it) goes into the black box as well */
#ifndef SH_DIARY_MAIN_LOG
#define SH_DIARY_MAIN_LOG  "/tmp/log/miner.log"
#define SH_DIARY_MAIN_LOG2 "/data/userdata/log/miner.log"
#endif
#ifndef SH_DIARY_TAIL_FILE
#define SH_DIARY_TAIL_FILE "/tmp/sh_diary_tail" /* RAM: how far the log is copied */
#endif
#define SH_DIARY_TAIL_MS 2000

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

/* alerts: which are lit and were said */
typedef struct {
    struct {
        char k[SH_LIGHT_KEY_CAP + 1];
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
int sh_diary_event(const char *kind, const char *detail); /* 0 written, -1 not */
/* a message of the plugin: queued, written by its own thread – never waits for the flash */
void sh_diary_note(const char *text);
void sh_diary_flush(void); /* all queued ones are on the flash (host tests) */
/* the new lines of a log into the black box, without our own (already there); how many */
int  sh_diary_tail(const char *path);
void sh_diary_tail_start(void); /* mm_miner: a thread that does it every SH_DIARY_TAIL_MS */

/* core_miner: from the light thread, every 2 s */
struct sh_diary_look {
    const sh_light_in   *in;
    const sh_light_keys *warn, *caut;
    int                  light, search, standby, block;
    int                  ths_x100, tboard, mode, pool; /* pool: the one that mines, -1 none */
    int                  fan;                          /* duty, %, as the page shows it */
    const char          *pool_url;
    unsigned             boot_reason, boot_sub;
    const char          *version;
    int                  ready; /* the board answered: the reason and the mode are known */
};
void sh_diary_look(const struct sh_diary_look *l, uint64_t now_ms);
void sh_diary_set(const char *cmd, const char *args, int ok); /* a command of the user */
void sh_diary_reset(void);                                    /* host tests */

#endif /* SH_DIARY_H */
