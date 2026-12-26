/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the status light (0.8.14, ADR-0047).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Světlo podle stavu: co je zle (jako MASTER VÝSTRAHA / POZOR na kokpitu), odpočet 155 W,
 *     hledání Boostu, Pohotovost a trefený blok; jinak svítí barva uživatele. Jen čistá logika.
 *
 * Libor 18. 12. 2026: all fine = his own colour (panel Světlo); VÝSTRAHA red, POZOR amber, the
 * standby, the Boost search, and a strobe when the Nano hits a block; dark mode = dark, nothing
 * lights; the status light can be switched off on the page. POZOR and VÝSTRAHA light until
 * POTVRDIT on the page (the 155 W countdown cannot be acknowledged), the strobe 5 minutes.
 *
 * Who knows what:
 *   core_miner (sh_light_core.c) every SH_LIGHT_PERIOD_MS: the same alerts as the cockpit
 *     (C.alerts in web/sh-cockpit.js) from its snapshot, the guard file, the chip watchdog, the
 *     Wi-Fi link; the block; the acknowledged keys (RAM) -> SH_LIGHT_FILE "state=<n> on=<0|1>";
 *     ascset 0,sh-light                read: LIGHT[on|off] STATE[..] W[keys] C[keys]
 *     ascset 0,sh-light,ack-w | ack-c   acknowledge the VÝSTRAHA / POZOR keys lit now
 *     ascset 0,sh-light,on | off        status light on / off (SH_LIGHT_CFG_FILE, flash)
 *     ascset 0,sh-light,sched-HHMM-HHMM | sched-off   the light dark from-to (Nano clock), krok 75
 *     ascset 0,sh-light,exc-on | exc-off  in the dark hours still the 155 W countdown and a block
 *   mm_miner (sh_light_mm.c): reads SH_LIGHT_FILE, adds its own 155 W countdown at once, and
 *     draws the frame from Canaan's LED thread (mm_led.c hook, ADR-0047) – never in dark mode,
 *     never stored: the user's colour comes back as soon as the state is gone.
 */
#ifndef SH_LIGHT_H
#define SH_LIGHT_H

#include <stddef.h>
#include <stdint.h>

#ifndef SH_LIGHT_FILE
#define SH_LIGHT_FILE "/tmp/sh_light" /* core -> mm, RAM */
#endif
#ifndef SH_LIGHT_CFG_FILE
#define SH_LIGHT_CFG_FILE \
    "/data/userconfig/sh_light" /* sh_light_cfg_line(); "0"/"1" before krok 75 */
#endif
#define SH_LIGHT_PERIOD_MS 2000
#define SH_LIGHT_BLOCK_MS  300000 /* the strobe after a block */
#define SH_LIGHT_STALE_S   10     /* mm: an older SH_LIGHT_FILE is ignored (core not running) */
#define SH_LIGHT_ERR_X100  250    /* chip errors over 2.50 % = POZOR (as the cockpit) */
#define SH_LIGHT_ERR_OFF   230 /* lit, it goes out only under 2.30 %: a chip near 2.5 % blinked */
#define SH_LIGHT_HOT_C     105
#define SH_LIGHT_LOW_MHZ   10 /* the guard took more than 10 MHz = POZOR */
#define SH_LIGHT_WIFI_Q    30 /* link quality under 30 % = POZOR */
#define SH_LIGHT_PLAST_S   86400
#define SH_LIGHT_CHIPS     12
#define SH_LIGHT_KEYS      24
#define SH_LIGHT_KEY_CAP   32

/* what the light shows, the higher the more important */
enum sh_light_state {
    SH_LIGHT_NONE    = 0, /* the user's colour */
    SH_LIGHT_STANDBY = 1, /* blue breathing */
    SH_LIGHT_SEARCH  = 2, /* yellow breathing */
    SH_LIGHT_TUNE    = 3, /* violet breathing: the chip tuning (0.8.45) */
    SH_LIGHT_CAUT    = 4, /* amber */
    SH_LIGHT_WARN    = 5, /* red */
    SH_LIGHT_POVER   = 6, /* red blinking fast */
    SH_LIGHT_BLOCK   = 7, /* white strobe */
    SH_LIGHT_STATES
};

#define SH_LIGHT_RGB_RED    0xFF0000u
#define SH_LIGHT_RGB_AMBER  0xFF4000u
#define SH_LIGHT_RGB_YELLOW 0xFFB000u
#define SH_LIGHT_RGB_BLUE   0x0000FFu
#define SH_LIGHT_RGB_VIOLET 0x9000FFu
#define SH_LIGHT_RGB_WHITE  0xFFFFFFu

/* krok 75 (Libor 18. 12. 19:54 "proč nemůžu vypnout v nastaveném čase?"): the whole light dark
 * from-to by the Nano's clock (the user's colour too), with the choice to still show the 155 W
 * countdown and a block then */
typedef struct sh_light_cfg {
    int on;       /* status light on */
    int sch;      /* dark hours on */
    int from, to; /* minutes of the day, 0..1439 */
    int exc;      /* in the dark hours still 155 W and a block */
} sh_light_cfg;
void sh_light_cfg_default(sh_light_cfg *c); /* on, dark hours off (22:00-07:00 kept), no exc */
int  sh_light_cfg_parse(const char *text, sh_light_cfg *c); /* 0 ok, else defaults */
int  sh_light_cfg_line(const sh_light_cfg *c, char *buf, size_t cap);
int  sh_light_in_window(int from, int to, int minute); /* minute -1 (clock not set) = no */

typedef struct sh_light_keys {
    int  n;
    char k[SH_LIGHT_KEYS][SH_LIGHT_KEY_CAP];
} sh_light_keys;

/* the facts behind the alerts; -1 = not known */
typedef struct sh_light_in {
    long long now;                  /* unix s */
    long long plast_t;              /* last 155 W restart, unix s, 0 none */
    int       guard_low;            /* MHz the guard took, -1 no guard file */
    int       guard_st;             /* SH_TUNE_GST_.. */
    int       guard_wait;           /* 1 the guard waits for the next try */
    int       chips;                /* enumerated chips */
    int       temp[SH_LIGHT_CHIPS]; /* degC */
    uint32_t  pass[SH_LIGHT_CHIPS], fail[SH_LIGHT_CHIPS];
    uint64_t  mw[SH_LIGHT_CHIPS];
    int       softoff;     /* MC_SOFTOFF_.., 0 mining */
    int       softoff_api; /* the value meaning "the user's standby" (MC_SOFTOFF_API) */
    int       chip_state;  /* 0 ok, 1 restart, 2 gave up */
    int       pool_ok;     /* 1 ok, 0 problem, -1 unknown */
    int       wifi_q;      /* link quality 0..100 %, -1 unknown */
    int       tuning;      /* the chip tuning runs: it works on the errors, they are no POZOR */
    unsigned  err_was;     /* bit i: chip i was over the errors at the last look */
} sh_light_in;

/* VÝSTRAHA and POZOR keys like C.alerts of the cockpit (without "pover": mm shows it itself) */
void sh_light_eval(const sh_light_in *in, sh_light_keys *warn, sh_light_keys *caut);
/* a key lit now that was not acknowledged */
int sh_light_lit(const sh_light_keys *now, const sh_light_keys *acked);
/* the most important state */
/* search: 1 the Boost search or Použít, 2 the chip tuning */
int sh_light_pick(int block, int pover, int warn_lit, int caut_lit, int search, int standby);
/* a new best share at or over the network difficulty = a block; *last starts at -1 */
int sh_light_block(double best, double net_diff, double *last);

/* SH_LIGHT_FILE line "state=<n> on=<0|1> t=<unix s> dark=<0|1> exc=<0|1>" */
int sh_light_line(int state, int on, int dark, int exc, long long now, char *buf, size_t cap);
int sh_light_parse(const char *line, int *state, int *on, int *dark, int *exc, long long *t);

/* the frame of a state at ms; 1 = drawn (the status light), 0 = SH_LIGHT_NONE (user's colour) */
int sh_light_frame_of(int state, uint64_t ms, uint32_t *frame, int n);
/* what mm_miner draws: the state, or all dark in the dark hours (with exc: 155 W and a block
 * still); 1 = frame drawn, 0 = the user's colour */
int sh_light_draw(int state, int on, int dark, int exc, int pover, uint64_t ms, uint32_t *frame,
        int n);
/* 0.8.15 (Libor 19. 12.: "když se nahrává firmware, chci aby jel žlutý pás zleva doprava"):
 * the upload of a firmware – a yellow band of 3 LEDs runs from the left (the last pixel) to the
 * right, one LED every SH_LIGHT_OTA_STEP_MS; 100 % = all yellow until the reboot.
 * 0.8.17 krok 87 (Libor 19. 12. 15:47, the first upload with it): it ran right to left and a dim
 * fill of the percent done stood beside it – the direction turned, the fill gone */
#define SH_LIGHT_OTA_STEP_MS 200
int  sh_light_ota_frame(int percent, uint64_t ms, uint32_t *frame, int n);
void sh_light_ota(int percent);     /* mm_ota.c (weak there): 0..100 during an upload, -1 none */
#define SH_LIGHT_OTA_STALE_MS 60000 /* no progress this long = the upload is gone */
/* mm_miner, from Canaan's LED thread every 20 ms (mm_led.c, weak there): 1 = frame drawn */
int sh_light_frame(uint64_t now_ms, uint8_t ledmode, uint32_t *frame, int n);

enum {
    SH_LIGHT_OP_READ = 0,
    SH_LIGHT_OP_ACK_W,
    SH_LIGHT_OP_ACK_C,
    SH_LIGHT_OP_ON,
    SH_LIGHT_OP_OFF,
    SH_LIGHT_OP_SCHED, /* *from, *to minutes */
    SH_LIGHT_OP_SCHED_OFF,
    SH_LIGHT_OP_EXC_ON,
    SH_LIGHT_OP_EXC_OFF
};
int sh_light_args(const char *args, int *from, int *to); /* SH_LIGHT_OP_.., -1 unknown */
/* "LIGHT[on] SCH[2200-0700 exc dark] STATE[warn] W[hot,chips] C[err5]" (SCH[off] when off):
 * key lists cut to fit cap (111 for the API) */
int         sh_light_describe(const sh_light_cfg *c, int dark, int state, const sh_light_keys *warn,
                const sh_light_keys *caut, char *buf, size_t cap);
const char *sh_light_name(int state);

#endif /* SH_LIGHT_H */
