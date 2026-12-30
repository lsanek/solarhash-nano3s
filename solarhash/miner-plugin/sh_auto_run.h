/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – driver of the Boost autotest and of
 * "Boost = measured point" (0.7.1 ADR-0016, 0.7.2 ADR-0017, 0.7.3 ADR-0019).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Řadič hledání Boostu – pravidla bezpečnosti a rozhraní k Nanu (pro testy na počítači).
 *
 * No hardware and no SDK here: everything goes through sh_auto_io, so the whole sequence,
 * aborts included, runs on a host against the real mm_miner code (test_sh_auto_run.c).
 *
 * Rules:
 *  - the job remembers the stamp of mm_miner (SH_TUNE_STAMP_FILE) and ends as soon as it
 *    changes: some safety, restart or "off" gave the factory behaviour back, so nothing more
 *    may be set on top of it;
 *  - it ends when the work mode is not High or the Nano stops mining;
 *  - it never steps the rail or the frequency up into more than 149 W (power ~ f * V^2 from
 *    the power now, measured 27./28. 11.);
 *  - 0.7.2 (Libor 4. 12.: "špičky v testu do 154 W bez přerušení"): a short peak is no
 *    reason to stop; it steps the rail down at once when a reading is over 154 W, when the
 *    power stays over 150 W for 5 s or the hottest chip at 103 degC for 5 s – before
 *    mm_miner has to (150 W for 10 s, 165 W, 105 degC). The average of a kept point is at
 *    most 149 W (sh_auto.c);
 *  - 0.7.3 (ADR-0019): the test starts at the rail the factory High runs on; the rail is taken
 *    over even where it is already; over a limit the first step down goes as far as the
 *    power says (the points sit just under 149 W);
 *  - 0.7.2 (Libor 3. 12.): the rail changes in 26 mV steps 10 s apart, the countdown is on
 *    the page; only a step down for safety goes at once (3 s apart);
 *  - 0.7.8 (ADR-0025): every power limit is relative to the limit of the test (a->cap_x10,
 *    148 W; the PD adapter switched the Nano off at ~149 W 5. 12.): never set into more, step
 *    down after 5 s over it + 1 W (a reading over 154 W at once, as before), and after 3 s with
 *    the input voltage
 *    0.5 V under where it was at the start (an adapter at its end lets it sag); a window with
 *    gross chip errors ends after 3 samples; a kept search is taken up again (resume).
 *  - no setting is sent while the Nano is not mining (mm_miner checks nothing then);
 *  - the fan target of the test is temporary ("sh-fan test-<degC>"), never stored; "use"
 *    stores the fan target of the point ("target-2-<degC>") only after the point passed.
 */
#ifndef SH_AUTO_RUN_H
#define SH_AUTO_RUN_H

#include "sh_auto.h"
#include "sh_tune.h"

#define SH_AUTO_IDLE_S 30 /* not mining this long: end */
/* 0.7.8: over the power limit of the test (sh_auto.h SH_AUTO_W_MAX_X10, a->cap_x10) */
#define SH_AUTO_W_HARD_OVER    10 /* +1.0 W: step down after SH_AUTO_HARD_HOLD_S over */
#define SH_AUTO_HARD_HOLD_S    5
#define SH_AUTO_W_PEAK_OVER    40   /* +4.0 W (142 W at 138): step down at once (ADR-0052) */
#define SH_AUTO_VIN_SAG_MV     500  /* input this far under the start of the job: the adapter */
#define SH_AUTO_VIN_HOLD_S     3    /* ... this long: step down */
#define SH_AUTO_TMAX_EARLY     103  /* degC */
#define SH_AUTO_TMAX_EARLY_HOT 104  /* 0.7.6: with the 100 degC fan target (mm_miner: 105) */
#define SH_AUTO_LIMIT_HOLD_S   5    /* hottest chip over the early limit this long: step down */
#define SH_AUTO_BACKOFF_MAX    6    /* rail steps down after a limit */
#define SH_AUTO_BACKOFF_STEP_S 3    /* between two safety steps down */
#define SH_AUTO_RAMP_STEP_S    10   /* between two rail steps (Libor 3. 12.: 10 s, countdown) */
#define SH_AUTO_SYNC_S         60   /* mm_miner must answer a mark within */
#define SH_AUTO_PING_S         30   /* sh-tune watchdog is 15 min */
#define SH_AUTO_FAN_REFRESH_S  300  /* the temporary fan target ends after 15 min */
#define SH_AUTO_USE_HOLD_S     60   /* "use": watch the point this long before saving it */
/* 0.7.9 (ADR-0026): 8. 12. Použít of 430 / 3730 (147.5 W in the search) went over the limit twice
 * 7 s after the last rail step – from the factory 133 W up 15 W in 50 s with hot chips. Over a
 * limit (or the average) it now goes SH_AUTO_USE_STEP lower and tries again, at most
 * SH_AUTO_USE_TRIES times; what holds is saved. */
/* krok 231 (Libor 29. 12.): 4 MHz of all chips at once was too much – 410 MHz ran 138 W where
 * 140 W are allowed. 1 MHz, and again 1 MHz while it does not fit.
 * CZ: Když bod bere víc W, jde se po 1 MHz níž, dokud se nevejde. */
#define SH_AUTO_USE_STEP  1  /* MHz */
#define SH_AUTO_USE_TRIES 21 /* the point and at most 20 MHz under it */
/* 0.7.10 (ADR-0027, Libor 10. 12.): the old way set the fan target first and waited 2 min, so the
 * chips were at 100-102 degC before the power went up 15 W – the overshoot went over the limit.
 * Now: cool (fixed duty), rail with cool chips, the fan target up step by step, wait until the
 * temperature holds, then the check – the power is then that of the running Boost. */
#define SH_AUTO_USE_COOL_PCT   50 /* % fan for cooling (Libor: "dejme tomu 50 na 1 min") */
#define SH_AUTO_USE_COOL_S     60
#define SH_AUTO_USE_COOL_T     85  /* fan target meanwhile: over it the fan gives more than 50 % */
#define SH_AUTO_USE_WARM_STEP  2   /* degC the fan target goes up ... */
#define SH_AUTO_USE_WARM_S     20  /* ... every this many seconds */
#define SH_AUTO_USE_NEAR_C     2   /* the hottest chip this close to the target ... */
#define SH_AUTO_USE_NEAR_S     30  /* ... this long: the temperature holds */
#define SH_AUTO_USE_FLAT_S     60  /* or it moved at most 1 degC in this long (a cool point) */
#define SH_AUTO_USE_SETTLE_MAX 240 /* the check starts after this at the latest */
/* phases of "use" for the page (sh_auto_live.ph) */
enum { SH_USE_NONE = 0, SH_USE_COOL, SH_USE_RAMP, SH_USE_WARM, SH_USE_CHECK };
const char *sh_auto_use_ph_text(int ph); /* "cool", "ramp", "warm", "check", "-" */
#define SH_AUTO_USE_OVER_X10 8           /* "use": average at most the limit + 0.8 W (krok 231) */
/* krok 233, ADR-0100: on a stronger supply "use" keeps the limit + 0.5 W */
#define SH_AUTO_USE_OVER_STRONG_X10 5

/* what the driver sees every second */
typedef struct sh_auto_now {
    int      mode, in_work;
    int      pin_mw, tmax, rail_mv;
    int      vin_mv; /* 0.7.8: input voltage (INA226), 0 unknown */
    double   ghs;
    int      chips;
    uint32_t pass[12], fail[12];
    /* 0.7.6: Diff1 Work (hashes of the verified nonces / 2^32, -1 unknown), a clock in ms and
     * the real average chip frequency (MHz, 0 unknown) */
    double   diff1;
    uint64_t ms;
    int      fr_mhz;
    /* 0.7.6: per chip – verified nonces (cumulative), degC, mV, real MHz; c_ok 0: not known */
    int      c_ok;
    uint64_t mw[12];
    int      ct[12], cv[12], cf[12];
} sh_auto_now;

/* what the page shows while a job runs (core state line) */
typedef struct sh_auto_live {
    int job;     /* 1 test, 2 use */
    int kind;    /* enum sh_auto_kind of the test step, -1 "use" */
    int mhz, mv; /* point of the step */
    int fan;     /* fan target of the step, 0 none */
    int rail_mv; /* rail set now (0 not yet) */
    int step_to; /* next rail step goes to this, 0 none waiting */
    int step_s;  /* seconds until that step */
    int win_s;   /* seconds left in the window (settling included), 0 none */
    int eta_s;   /* test: rough seconds until the end; 0.7.10 "use" too */
    int tried;   /* test: steps done */
    int ph;      /* 0.7.10 "use": SH_USE_* */
    int try_mhz; /* 0.7.10 "use": the frequency tried now when lower than the point, else 0 */
} sh_auto_live;

typedef struct sh_auto_io {
    void *ctx;
    int (*tune)(void *ctx, const char *args); /* sh-tune argument; 0 sent */
    int (*fan)(void *ctx, const char *args);  /* sh-fan argument; 0 sent */
    void (*sample)(void *ctx, sh_auto_now *n);
    int (*stamp)(void *ctx, sh_tune_stamp *st);    /* 0 read */
    int (*profile)(void *ctx, sh_tune_profile *p); /* stored Boost profile; 0 read */
    int (*stop)(void *ctx);                        /* 1: stop asked */
    int (*w_max)(void *ctx);   /* ADR-0084: the limit the owner allows, 0.1 W; NULL = 138 W */
    int (*strong)(void *ctx);  /* ADR-0100: 1 a stronger supply confirmed; NULL = original */
    void (*sleep1)(void *ctx); /* one second */
    void (*live)(void *ctx, const sh_auto_live *l); /* every second */
    /* test results: state "run" | "done" | "stopped" | "aborted" */
    void (*save)(void *ctx, const sh_auto *a, const char *state, int eta_s);
    void (*log)(void *ctx, int warn, const char *text);
} sh_auto_io;

/* the whole test; returns SH_WHY_*. When it cannot even start, *a stays untouched by
 * io->save (the results of the last test stay). 0.7.8 how:
 *   SH_RUN_NEW      a new search, power limit SH_AUTO_W_MAX_X10
 *   SH_RUN_NEW_CAP  a new search keeping a->cap_x10 (lowered by an earlier one, the adapter)
 *   SH_RUN_RESUME   *a is a kept search: taken up where it was (sh_auto_resume done already) */
enum { SH_RUN_NEW = 0, SH_RUN_NEW_CAP, SH_RUN_RESUME };
int sh_auto_w_max(const sh_auto_io *io);
int sh_auto_cap_lowered(const sh_auto *a);
int sh_auto_run_test(const sh_auto_io *io, sh_auto *a, int how);
/* "use-<MHz>-<mV>[-<fan>]": go there, watch, save as the Boost profile, boost on, store the
 * fan target of work mode 2 (fan 0: leave it); 0.7.9: over a limit SH_AUTO_USE_STEP lower,
 * SH_AUTO_USE_TRIES times, what holds is saved (the log says how much lower); SH_WHY_* */
int sh_auto_run_use(const sh_auto_io *io, int mhz, int mv, int fan);

#endif /* SH_AUTO_RUN_H */
