/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ventilátor: cíl teploty pro každý režim, pevné otáčky, noční výkon, dočasný cíl a dočasné
 *     pevné otáčky pro test a Použít (0.7.10);
 *     uloženo v systemcfg.ini.
 *
 * Změna B – fan settings (ADR-0006).
 *
 * The SDK fan PID already follows the hottest chip (TMax), goes to 100 % when
 * no chip temperature arrives for 90 s, and takes its target temperature from
 * the calibration of the running work mode (80 / 85 / 90 degC). It offers no way
 * to change that target or to fix the fan duty. sh-fan adds both, stored in
 * systemcfg.ini section [solarhash] so they survive a reboot and an OTA:
 *
 *   ascset 0,sh-fan                         read the stored settings
 *   ascset 0,sh-fan,target-<mode>-<degC>    target of work mode 0..2 or "all",
 *                                           70..95 degC; 0 = calibration default
 *   ascset 0,sh-fan,fixed-<pct>             fixed duty 25..100 %
 *   ascset 0,sh-fan,fixed-auto              back to the PID
 *   ascset 0,sh-fan,test-<degC>|test-off    0.7.1: temporary target of work mode 2 for the
 *                                           Boost autotest, never stored, ends after 15 min
 *   ascset 0,sh-fan,use-<pct|auto>-<degC|def>  krok 78: the fan of the running work mode now, RAM
 *                                           only, as a profile's fan: "store" puts it into the
 *                                           profile; a restart, a profile or a mode change ends it
 *   ascset 0,sh-fan,testfix-<pct>|testfix-off  0.7.10: temporary fixed duty 25..100 % of work
 *                                           mode 2 (at least this, more over the target),
 *                                           never stored, ends after 15 min (Použít cools)
 *
 * Safety: a fixed duty is dropped for the PID while the hottest chip is at
 * least SH_FAN_GUARD_C above the target and taken back once it is at or below
 * the target. The SDK thermal shutdown (113 degC), the 90 s no-temperature
 * failsafe and the soft-off fan pinning run before the plugin and stay as they are.
 *
 * This header holds the pure logic shared by core_miner and mm_miner; it does
 * not include ctrl_cmds.h because ctrl_cmds.h includes it (payload type).
 */
#ifndef SH_FAN_H
#define SH_FAN_H

#include <stddef.h>
#include <stdint.h>

#define SH_FAN_T_MIN    70  /* lowest target a user may set, degC */
#define SH_FAN_T_MAX    105 /* highest target a user may set (hottest chip; 113 = shutdown), degC */
#define SH_FAN_DUTY_MIN 25  /* lowest fixed duty, percent (the SDK idles at 25 %) */
#define SH_FAN_DUTY_MAX 100 /* highest fixed duty, percent */
#define SH_FAN_MODES    3   /* work modes 0..2 of the Nano 3S */
#define SH_FAN_GUARD_C  5   /* fixed duty yields to the PID at target + this, degC */
#define SH_FAN_ALL      255 /* mode value meaning every work mode */
#define SH_FAN_AUTO     0   /* fixed value meaning automatic (PID) */
#define SH_FAN_DEFAULT  0   /* target value meaning the calibration default */

#define SH_FAN_SECT       "solarhash"
#define SH_FAN_KEY_FIXED  "fan_fixed"     /* 0 auto or 25..100 */
#define SH_FAN_KEY_TARGET "fan_target_%u" /* 0 default or 70..95, per work mode */

enum sh_fan_kind {
    SH_FAN_TARGET = 1, /* mode, value = target degC or SH_FAN_DEFAULT */
    SH_FAN_FIXED  = 2, /* value = duty percent or SH_FAN_AUTO */
    SH_FAN_NIGHT =
            3, /* value = night cap percent or SH_FAN_NIGHT_OFF; mode = from hour, to = to hour */
    SH_FAN_NMODE = 4, /* 0.6.1: value = night work mode + 1 (1 Low, 2 Mid; 0.8.11: 3 High,
                        * 4 Standby) or SH_FAN_NMODE_OFF;
                        * 0.6.2: mode = from hour, to = to hour (own window, not the fan's) */
    SH_FAN_TEST = 5, /* 0.7.1: value = temporary target degC of work mode 2 or SH_FAN_DEFAULT (off);
                        * RAM only (ADR-0016): a restart gives the stored settings back */
    SH_FAN_TESTFIX = 6, /* 0.7.10: value = temporary fixed duty % of work mode 2 or SH_FAN_AUTO
                         * (off); RAM only, ends after SH_FAN_TEST_MS (ADR-0027) */
    SH_FAN_USE     = 7, /* krok 78 (Libor 18. 12.): value = fixed duty % or SH_FAN_AUTO, to = target
                     * degC or SH_FAN_DEFAULT, of the running work mode; RAM only */
};
/* krok 78: the fan used now (mm_miner -> core_miner, RAM): "on=1 mode=2 fixed=0 target=92" */
#ifndef SH_FAN_USE_FILE
#define SH_FAN_USE_FILE "/tmp/sh_fan_use"
#endif

/* a temporary target ends by itself this long after the last "test-<degC>", ms */
#define SH_FAN_TEST_MS 900000

/* 0.6.1 night power (Libor 27. 11.: at night Low or Mid, in the morning back); 0.6.2 (Libor
 * 28. 11.: "vybírat mezi mid a low a ne podle procent ventilátoru") has its own hours
 * [nm_from, nm_to), independent of the fan's quiet night. Inside them the Nano runs in the
 * night work mode, at the end of
 * the window the mode from before is restored (kept in night_day_mode, survives a restart).
 * A manual change during the night is left alone; the restore happens anyway. */
#define SH_FAN_NMODE_OFF 0
/* 0.8.11 (Libor 12. 12.: "přidej tam i vysoký a pohotovost"): any mode in its hours, also High
 * and Standby (soft-off: not mining, online). It switches whenever the mode differs (0.6.1 only
 * switched down). High keeps a Boost: Boost is High with the stored profile. */
#define SH_FAN_NMODE_MAX  4            /* value 1..4 = mode 0..3 */
#define SH_FAN_NMODE_STBY 3            /* the mode index of Standby */
#define SH_FAN_KEY_NMODE  "night_mode" /* "off", "0" Low, "1" Mid, "2" High, "3" Standby */
#define SH_FAN_KEY_NSTBY \
    "night_standby" /* 0.8.11: "1" = soft-off by the night power, on at the end */
#define SH_FAN_KEY_NSAVED     "night_day_mode"  /* work mode to restore in the morning, "-1" none */
#define SH_FAN_KEY_NMFROM     "night_mode_from" /* 0.6.2: own night power hours */
#define SH_FAN_KEY_NMTO       "night_mode_to"
#define SH_FAN_NMODE_RETRY_MS 300000 /* a refused switch (aging) is retried after, ms */
enum sh_fan_nmode_act {
    SH_NMODE_NONE       = 0,
    SH_NMODE_TO_NIGHT   = 1, /* work mode *to, the day mode (cur) kept */
    SH_NMODE_RESTORE    = 2, /* work mode *to (the kept day mode); after Standby soft-on first */
    SH_NMODE_TO_STANDBY = 3, /* 0.8.11: soft-off, the day mode (cur = *to) kept */
};

/* Změna C (0.4.1) – quiet night: between from and to (local hours) the fan runs at most
 * cap %, unless the hottest chip reaches SH_FAN_NIGHT_TMAX: safety goes before silence
 * (uncapped until it is back at SH_FAN_NIGHT_TMAX - SH_FAN_NIGHT_HYST). */
#define SH_FAN_NIGHT_OFF   0
#define SH_FAN_NIGHT_TMAX  102 /* hottest chip at which the night cap is lifted, degC */
#define SH_FAN_NIGHT_HYST  3   /* cap back once the hottest chip is this much lower, degC */
#define SH_FAN_NIGHT_TGT   100 /* night controller target without a user target (~factory), degC */
#define SH_FAN_KEY_NCAP    "fan_night_cap"
#define SH_FAN_KEY_NFROM   "fan_night_from"
#define SH_FAN_KEY_NTO     "fan_night_to"
#define SH_FAN_NIGHT_DFROM 22 /* default night window, local hours */
#define SH_FAN_NIGHT_DTO   7

/* control-op payload (mc_ctrl_cmd.v.sh_fan), 3 bytes */
typedef struct sh_fan_req {
    uint8_t kind; /* enum sh_fan_kind */
    uint8_t mode; /* work mode 0..2 or SH_FAN_ALL; 0 for SH_FAN_FIXED; from hour for SH_FAN_NIGHT */
    uint8_t value; /* see enum sh_fan_kind */
    uint8_t to;    /* SH_FAN_NIGHT: to hour, else 0 */
} sh_fan_req;

/* stored settings */
typedef struct sh_fan_cfg {
    uint8_t target[SH_FAN_MODES]; /* SH_FAN_DEFAULT or SH_FAN_T_MIN..SH_FAN_T_MAX */
    uint8_t fixed;                /* SH_FAN_AUTO or SH_FAN_DUTY_MIN..SH_FAN_DUTY_MAX */
    uint8_t night_cap;            /* SH_FAN_NIGHT_OFF or SH_FAN_DUTY_MIN..SH_FAN_DUTY_MAX */
    uint8_t night_from, night_to; /* local hours 0..23 */
    uint8_t night_mode;           /* SH_FAN_NMODE_OFF or work mode + 1 (0.6.1) */
    uint8_t nm_from, nm_to;       /* night power hours 0..23 (0.6.2) */
} sh_fan_cfg;

/* "target-<0|1|2|all>-<0|70..105>", "fixed-<25..100>", "fixed-auto",
 * "night-<25..100>-<0..23>-<0..23>", "night-off" -> 0, else -1 */
int sh_fan_parse_args(const char *args, sh_fan_req *out);
/* request -> its argument text, the inverse of sh_fan_parse_args() */
int sh_fan_format(const sh_fan_req *r, char *buf, size_t cap);
/* apply a valid request to stored settings; -1 if the request is invalid */
int sh_fan_cfg_apply(sh_fan_cfg *cfg, const sh_fan_req *r);
/* one stored value text (NULL = missing) -> value; out-of-range text -> default */
uint8_t sh_fan_cfg_target_value(const char *text);
uint8_t sh_fan_cfg_fixed_value(const char *text);
/*
 * Fill *cfg from stored text: get(ctx, key, buf, cap) returns the stored value of
 * [solarhash] key or NULL. Shared by core_miner (ini file) and mm_miner (cfgstore).
 * Night defaults (no keys stored): off, 22-7.
 */
typedef const char *(*sh_fan_get_fn)(void *ctx, const char *key, char *buf, size_t cap);
void sh_fan_cfg_load(sh_fan_cfg *cfg, sh_fan_get_fn get, void *ctx);
/* the [solarhash] keys and values a request changes (n <= SH_FAN_MAX_KEYS) */
#define SH_FAN_MAX_KEYS 3
size_t sh_fan_cfg_keys(const sh_fan_cfg *cfg, const sh_fan_req *r, char keys[][24], char vals[][8]);
/* stored hour text -> 0..23 (missing/bad -> dflt) */
uint8_t sh_fan_cfg_hour_value(const char *text, uint8_t dflt);
/* settings -> "FIXED[auto] TARGET[0:def 1:85 2:90] NIGHT[off|35 22-7] NMODE[off 22-7|1 22-7]" */
int sh_fan_cfg_describe(const sh_fan_cfg *cfg, char *buf, size_t cap);

/*
 * --- 0.4.0: own controller on the HOTTEST chip (ADR-0008) -----------------------
 * The SDK fan PID of the Nano 3S regulates the AVERAGE chip temperature (the board
 * has no hashboard MCU, CAP_HB_MCU 0, so fan_pid_pick_input() returns TAvg). The
 * user target is meant for the hottest chip, so whenever the user has set a target
 * or a fixed duty, the plugin drives the fan itself (hands a duty to the SDK as a
 * "fixed" duty) with this PI controller:
 *   - auto + user target T:   PI on TMax towards T, floor 25 %
 *   - fixed duty F:           PI towards T (or SH_FAN_FIXED_TMAX without a target)
 *                             with floor F – so F is held while the chips are cool
 *                             enough and the fan only ever goes FASTER than F
 *   - auto, no target:        SDK PID untouched (factory behaviour)
 * The SDK keeps everything in front of the fixed duty: soft-off pinning, 100 %
 * after 90 s without a chip temperature, 113 degC shutdown.
 */
#define SH_FAN_FIXED_TMAX 102  /* fixed duty yields upwards above this hottest chip, degC */
#define SH_FAN_CTL_MS     2000 /* controller period, ms */
#define SH_FAN_KP_X10     20   /* +2.0 % duty per degC change of the error */
#define SH_FAN_KI_X10     3    /* +0.3 % duty per degC of error per period */
#define SH_FAN_UP_X10     100  /* largest increase per period, 0.1 % (10 %) */
#define SH_FAN_DOWN_X10   30   /* largest decrease per period, 0.1 % (3 %) */

typedef struct sh_fan_ctl {
    int      active;   /* controller running flag */
    int      duty_x10; /* duty handed out, 0.1 % */
    int      e_prev;   /* previous error, degC */
    uint64_t last_ms;  /* time of the last step */
} sh_fan_ctl;

/*
 * One controller step; returns the duty in whole percent. The first call (or the
 * first after sh_fan_ctl_stop) starts from start_x10 (the duty the fan runs at
 * now, bumpless). tmax <= 0 (unknown) holds the duty.
 */
int  sh_fan_ctl_step(sh_fan_ctl *c, int tmax, int target, int floor_pct, int start_x10,
        uint64_t now_ms);
void sh_fan_ctl_stop(sh_fan_ctl *c);

/* what drives the fan for these settings: 0 = SDK PID, else the plugin controller;
 * *target and *floor_pct get the controller inputs */
int sh_fan_plan(const sh_fan_cfg *cfg, uint8_t mode, int *target, int *floor_pct);

/* is the local hour inside the night window [from, to) (wraps over midnight)? */
int sh_fan_is_night(const sh_fan_cfg *cfg, int hour);
/* hour inside [from, to) (over midnight); an empty window never */
int sh_fan_in_window(int from, int to, int hour);
/* mm: read the stored settings again (host tests) */
void sh_fan_reload_for_test(void);
/* one decision of the night power: cur = running work mode, saved = mode to restore or -1,
 * *seen = this night was handled (RAM). Returns enum sh_fan_nmode_act, *to = mode to set. */
int sh_fan_nmode_step(const sh_fan_cfg *cfg, int hour, int cur, int saved, int *seen, int *to);
/*
 * 0.4.1 full plan incl. the night cap. hour: local hour or -1 (clock not set ->
 * no night). tmax: hottest chip. *night_lift: hysteresis state kept by the caller.
 * Returns 0 = SDK PID, 1 = plugin controller with *target, *floor_pct, *ceil_pct.
 * At night: ceiling = cap, floor at most the cap; when lifted (hottest chip reached
 * SH_FAN_NIGHT_TMAX) no ceiling and target at least SH_FAN_NIGHT_TGT (no louder
 * than needed), until the hottest chip is back at SH_FAN_NIGHT_TMAX - SH_FAN_NIGHT_HYST.
 */
int sh_fan_plan2(const sh_fan_cfg *cfg, uint8_t mode, int hour, int tmax, int *night_lift,
        int *target, int *floor_pct, int *ceil_pct);
/* controller step with an upper limit (ceil_pct 25..100) */
int sh_fan_ctl_step2(sh_fan_ctl *c, int tmax, int target, int floor_pct, int ceil_pct,
        int start_x10, uint64_t now_ms);

/*
 * (0.3.x, kept for the unit test) Fixed duty to hand to the SDK PID this tick, -1 = automatic.
 * fixed: stored setting; tmax: hottest chip degC (<= 0 unknown);
 * target: target in force degC; *guard: hysteresis flag kept by the caller.
 * Unknown temperature keeps the fixed duty: the SDK failsafe handles that case.
 */
int sh_fan_effective_fixed(uint8_t fixed, int tmax, int target, int *guard);

#endif /* SH_FAN_H */
