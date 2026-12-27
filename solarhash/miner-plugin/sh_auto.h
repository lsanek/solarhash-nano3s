/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – Boost autotest, pure logic.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Hledání Boostu od továrního High: řadí podle GHSspd, finále a krok níž podle ověřených TH/s
 *     do stropu 148 W (body 147,5–148 W; 0.7.8 strop klesne, když adaptér vypne), dorovnání
 *     hlídá chyby (frekvence nad hranicí chyb se neměří), pokračování po restartu,
 *     cíle ventilátoru 85–100 °C, finále střídavě; meze (strop, 100/102 °C, u cíle 100 °C
 *     101/104 °C, chyby 4 % / 10 %) a formát výsledků.
 *
 * 0.7.3 (ADR-0019), Libor 4. 12. 12:56-13:05: "test se mi nelíbí, mám pořád lepší hodnoty",
 * "máš nový Avalon Nano a musíš najít ty nejlepší hodnoty, ne kopírovat moje", "říkal jsem
 * 150 W a testy jsou pořád kolem 146 W", fan targets "od 85-100 °C". What the 0.7.2 search
 * did wrong (sh_boost.json 4. 12. 12:46 against the main page at the same time):
 *   - it took the lowest voltage above the error cliff; there the chips give fewer TH/s per
 *     MHz long before the errors jump (422 MHz: 3704 mV 6.31 TH/s, 3756 mV 6.83 TH/s), and
 *     the points stayed at 145-147 W because only the frequency (10 MHz ~ 1.3 W) filled up;
 *   - the first point set the TH/s-per-MHz reference itself, so a weak first point passed;
 *   - two points within 1 % counted as equal, while the points differ by about that much;
 *   - its start voltage came from Libor's map of 27. 11. (3756 mV at 422 MHz);
 *   - the table showed TH/s after the errors and the worst chip's errors, the main page the
 *     raw TH/s and the average errors: the same point looked worse in the table.
 *
 * The search now. Every point is "filled": at a rail voltage V the PLL base is moved (2 MHz
 * steps, short power windows) until the average power is just under 149 W, then measured in
 * full. So each voltage gives the most hashing the 149 W allow at that voltage, and the
 * search is over the voltage alone:
 *   - starts at the rail voltage the factory High runs on this Nano (nothing taken over from
 *     a stored profile or an earlier map), steps it up 26 mV at a time while the useful TH/s
 *     (raw TH/s * (1 - average chip errors)) grow, then down from the start when going up
 *     did not help; a direction ends after SH_AUTO_PATIENCE points without a new best (the
 *     first fan target 2, so one noisy window does not end it), or at the error cliff;
 *   - fan targets 90, 85, 95, 100 degC (the temperature the fan holds on the hottest chip);
 *     the first in full, the others from the best voltage so far; a target the fan cannot
 *     hold (hottest chip on average over 100 degC or a peak over 102 degC) ends that target
 *     and every hotter one;
 *   - errors: the two worst chips of a window are not judged by the 4 % limit (Libor: they
 *     get their own frequency by hand), only by a 10 % cap;
 *   - final: the best two points (most useful TH/s, no tie band) run alternately A B A B for
 *     10 min each, so a drift of the room temperature hits both; the winner has the most
 *     useful TH/s over its final windows, every one of them within the limits.
 *
 * 0.7.6 (ADR-0023), measured 4. 12. 20:00-20:53 (faze4_frekvence.sh): at 466 MHz base / 3782 mV
 * the chips lose hashes that GHSspd does not show (GHSspd 6.99 TH/s, verified nonces 5.93); at
 * 432 MHz GHSspd 6.86, verified 7.45. 0.7.3 ranked by GHSspd and so chose 466. Now:
 *   - the TH/s of the nonces the CPU verified (Diff1 Work) are kept per window ("ths");
 *     0.7.7 (ADR-0024): the chips send ~25 a minute (difficulty 4096; 64 did not take), too
 *     few to rank windows: the search ranks by GHSspd minus the errors (precise), throws out a
 *     point under 75 % of it ("lost"), 3 finalists 2 x 15 min are decided by the verified
 *     TH/s (not over GHSspd), a winner losing hashes is tried 16 MHz lower ("down");
 *   - a fill is done between 148.5 and 149.0 W, aiming at 148.75 (Libor 4. 12.: "kde je
 *     149 W?" – the points of 0.7.3 were 147.1-148.2 W);
 *   - the fan target 100 degC gets its own limits (101 average, 104 peak): with 100/102 it
 *     could never pass (Libor: "kde je test teploty 95 100");
 *   - the real average frequency of the chips (the PLL points) is kept per point ("fr"):
 *     the MHz of sh-tune is the PLL base (432 base = 477 MHz on average).
 *
 * 0.7.8 (ADR-0025), 5. 12. 11:01-11:30 (miner_op.log): the fill at the factory rail 3626 mV went
 * 400 -> 440 -> 480 -> 520 MHz although the errors were 9.9 % at 480 and 54 % at 520 (fill windows
 * were not judged), measured 520 for 5 min (79 %), stepped the rail up at 520 (147.1 W), then
 * 518 MHz / 3678 mV (~148.6 W foreseen) – and 90 s later the PD adapter switched the Nano off
 * (BOOTBY PowerOn, no log line before). The adapter offers 140 W (28 V x 5 A, the most USB-C PD
 * gives); 146-147 W ran for days, ~149 W did not. Libor 5. 12. 11:50: limit "148". Now:
 *   - the power limit is a->cap_x10, 138.0 W since ADR-0052 (before 148.0), never more; when the Nano
 *     lost its power in the middle of a step that was foreseen within 3 W of it, the resumed
 *     search lowers it to 2 W under that step (sh_auto_resume), at least 140 W;
 *   - a fill window is judged by the chip errors too: over the limits the frequency goes down
 *     (halving between the highest good and the lowest bad one) and is never measured there;
 *     the point is measured at the highest good one; the driver ends a window with gross
 *     errors early (sh_auto_gross); the fill moves at most 20 MHz a window (was 40);
 *   - the next voltage of an error-bound point starts at most 10 MHz over its frequency
 *     (going up) or at it (going down), not at what the power alone would allow;
 *   - the whole state is kept (sh_auto_resume): after a restart or a stop the search goes on
 *     from the step it was at; a final or a step down that was cut is run again in full.
 * sh_auto_run.c drives it (I/O, safety), sh_auto_core.c runs it in core_miner.
 */
#ifndef SH_AUTO_H
#define SH_AUTO_H

#include <stddef.h>
#include <stdint.h>

#define SH_AUTO_FAN_N 4
/* clang-format off */
#define SH_AUTO_FANS           { 90, 85, 95, 100 } /* fan targets, degC; the first one in full */
/* clang-format on */
#define SH_AUTO_FREQ_START 400 /* MHz, first guess of the first fill (factory High ~396-402) */
#define SH_AUTO_FREQ_MIN   340 /* a voltage that fills below this is far too high */
#define SH_AUTO_FREQ_MAX   520 /* never above */
#define SH_AUTO_FREQ_FINE  2   /* MHz, the fill steps (the PLL table has 1-2 MHz steps) */
#define SH_AUTO_FILL_MOVE \
    20 /* MHz, one fill moves the frequency at most this much (0.7.8: was 40) */
#define SH_AUTO_FILLS         6    /* power windows per point at most (0.7.6: narrower band) */
#define SH_AUTO_VOLT_STEP     26   /* mV, one rail step of the DC-DC (register 0xF8) */
#define SH_AUTO_VOLT_REF      3600 /* the rail steps are 3600 +- k * 26 mV */
#define SH_AUTO_VOLT_FLOOR    3400 /* never below */
#define SH_AUTO_VOLT_CEIL     4000 /* never above */
#define SH_AUTO_IGNORE        2    /* worst chips of a window not judged by the 4 % limit */
#define SH_AUTO_ERR_MAX_X100  400  /* 4.00 %: the other chips */
#define SH_AUTO_ERR_IGN_X100  1000 /* 10.00 %: the ignored ones */
#define SH_AUTO_WEAK_X100     200  /* an ignored chip above 2 % is named as "tune by hand" */
#define SH_AUTO_TAVG_MAX      100  /* degC, hottest chip on average over a window, at most */
#define SH_AUTO_TPEAK_MAX     102  /* degC, hottest chip in any sample of a window, at most */
#define SH_AUTO_FAN_HOT       100  /* 0.7.6: this fan target holds the chips at 100 degC, so */
#define SH_AUTO_TAVG_MAX_HOT  101  /* ... its average may be 101 degC */
#define SH_AUTO_TPEAK_MAX_HOT 104  /* ... and its peak 104 (mm_miner falls back at 105) */
/* ADR-0052 (Libor 22. 12.): the search is for every customer with the original 140 W adapter –
 * the average stays at 138 W at most (148 W before), a->cap_x10; the fill aims 0.2 W and is done
 * 0.5 W under it */
#define SH_AUTO_W_MAX_X10      1380 /* 138.0 W average */
#define SH_AUTO_W_TOP_X10      1680 /* ADR-0084: the owner may raise it up to this */
#define SH_AUTO_W_FILL_X10     1378 /* a fill aims here */
#define SH_AUTO_W_NEAR_X10     1375 /* a fill from here up to the limit is done */
#define SH_AUTO_CAP_MIN_X10    1300 /* a lowered limit never goes under 130 W */
#define SH_AUTO_CAP_CUT_X10    20   /* 2 W under the step the power went away in */
#define SH_AUTO_CAP_NEAR_X10   30   /* ... when that step was foreseen within 3 W of the limit */
#define SH_AUTO_ERR_GAP        6    /* MHz: good and bad frequency this close: the good one */
#define SH_AUTO_ERR_UP_MHZ     10   /* MHz over an error-bound point for the next voltage up */
#define SH_AUTO_GROSS_X100     1200 /* 12 %: a judged chip this bad ends a window early */
#define SH_AUTO_GROSS_IGN_X100 3000 /* 30 %: an ignored one */
#define SH_AUTO_GROSS_MIN      3    /* samples before a window may end early */
#define SH_AUTO_NONCE_MIN_S    30   /* 0.7.6: a window needs this long of verified nonces */
#define SH_AUTO_PATIENCE_FIRST 2    /* points without a new best that end a direction, fan 1 */
#define SH_AUTO_PATIENCE       1    /* the same, the other fan targets */
#define SH_AUTO_POINTS_FIRST   8    /* measured voltages of the first fan target, at most */
#define SH_AUTO_POINT_PER_X10  75   /* ADR-0084: ... and one more for every 7.5 W over 138 */
#define SH_AUTO_POINTS_OTHER   4    /* measured voltages of each other fan target, at most */
#define SH_AUTO_FINALISTS      3    /* 0.7.7: 3, decided by verified nonces (ADR-0024) */
#define SH_AUTO_FINAL_ROUNDS   2
#define SH_AUTO_FILL_SETTLE_S  60
#define SH_AUTO_FILL_S         60
#define SH_AUTO_SETTLE_S       60 /* the fill has settled the chips already */
#define SH_AUTO_MEASURE_S      300
#define SH_AUTO_FINAL_RETRY    5 /* krok 214: a finalist over the power goes lower so many times, */
#define SH_AUTO_FINAL_DROP     12 /* ... by at most this many MHz at once */
#define SH_AUTO_FINAL_SETTLE_S 120
#define SH_AUTO_FINAL_S        900 /* 0.7.7: 15 min (~360 verified nonces per window) */
#define SH_AUTO_LOST_PCT       75  /* 0.7.7: verified under 75 % of GHSspd useful: hashes lost */
#define SH_AUTO_FINAL_TIE_PCT  3   /* 0.7.7: finalists within 3 % verified: GHSspd decides */
#ifndef SH_AUTO_DOWN_STEP
#define SH_AUTO_DOWN_PCT      92   /* 0.7.7: winner verified under 92 % of GHSspd useful: */
#define SH_AUTO_DOWN_STEP     16   /* ... 16 MHz lower, */
#define SH_AUTO_DOWN_S        1500 /* ... 25 min each (~600 nonces, +-4 %), */
#define SH_AUTO_DOWN_MAX      3    /* ... at most 3 times, */
#define SH_AUTO_DOWN_STOP_PCT 95   /* ... until verified >= 95 % of it */
#endif
#define SH_AUTO_FAN_SETTLE_S 120 /* after a fan target change, before anything else is set */
#define SH_AUTO_FAN_COOL     85  /* the driver falls back to it when a chip gets too hot */
#define SH_AUTO_SAMPLE_S     10
#define SH_AUTO_MAX_POINTS   48  /* windows kept for the details (measure and final) */
#define SH_AUTO_MAX_STEPS    220 /* windows of every kind, a hard end */
#ifndef SH_AUTO_FILE
#define SH_AUTO_FILE "/data/userconfig/sh_boost.json"
#endif
#define SH_AUTO_WEB_NAME "sh-boost.json" /* POST /runlog body (web_plugin_file) */

/* rail voltage on the DC-DC grid (3600 +- k * 26) at or above mv */
int sh_auto_grid_up(int mv);

/* one window (averages over it) */
typedef struct sh_auto_meas {
    int samples;
    int w_x10;                    /* board power, 0.1 W */
    int ghs;                      /* hashrate, GH/s: verified nonces (0.7.6), else GHSspd */
    int eff_ghs;                  /* 0.7.7: GHSspd * (1 - errors), the ranking of the search */
    int spd_ghs;                  /* 0.7.6: GHSspd average (the main page), GH/s */
    int nonce;                    /* 0.7.6: 1 = ghs from verified nonces */
    int fr_mhz;                   /* 0.7.6: real average frequency of the chips, MHz */
    int tmax;                     /* hottest chip, highest sample, degC */
    int tavg;                     /* hottest chip, average of the samples, degC */
    int err_x100;                 /* worst chip that is judged, 0.01 % */
    int err_chip;                 /* that chip, 1..12 */
    int err_avg_x100;             /* average over all chips (as on the main page) */
    int ign_chip[SH_AUTO_IGNORE]; /* the ignored chips, 1..12, 0 none */
    int ign_x100[SH_AUTO_IGNORE]; /* their errors */
    int rail_mv;                  /* measured rail, average */
    /* 0.7.6 (Libor 5. 12.: per chip, for the manual tuning of 0.8.0): chip_n chips, each with
     * its share of the verified TH/s (by its verified nonces, GH/s, -1 unknown), its errors
     * (0.01 %), its average temperature (degC), voltage (mV) and real frequency (MHz) */
    int chip_n;
    int chip_ghs[12], chip_e[12], chip_t[12], chip_mv[12], chip_fr[12];
} sh_auto_meas;

/* 0.7.7: SH_STEP_DOWN – the winner lost hashes: its frequency lower, 15 min each (ADR-0024) */
enum sh_auto_kind { SH_STEP_FILL = 0, SH_STEP_MEASURE, SH_STEP_FINAL, SH_STEP_DOWN };

typedef struct sh_auto_point {
    int          mhz, mv, fan;
    int          kind;    /* SH_STEP_MEASURE or SH_STEP_FINAL */
    int          verdict; /* enum sh_auto_verdict */
    int          ok;      /* within every limit */
    sh_auto_meas m;
} sh_auto_point;

/* 0.7.1: why a test or a "Boost = point" job ended */
enum sh_auto_why {
    SH_WHY_OK = 0,
    SH_WHY_USER,    /* autotest-stop, or the user switched the power mode / sh-tune off */
    SH_WHY_MODE,    /* the work mode changed (user or night power) */
    SH_WHY_MINING,  /* not mining */
    SH_WHY_POWER,   /* the power safety of mm_miner took over */
    SH_WHY_HOT,     /* the temperature safety of mm_miner took over */
    SH_WHY_RESET,   /* the factory behaviour came back otherwise (restart) or mm_miner silent */
    SH_WHY_RAIL,    /* rail not where it was set */
    SH_WHY_DATA,    /* no measurement */
    SH_WHY_REFUSED, /* a command was refused */
    SH_WHY_LIMIT,   /* "use": the point is over the power or temperature limit */
    SH_WHY_SAVE,    /* "use": the stored profile is not the point */
    SH_WHY_NONE,    /* 0.7.2: test finished without a point that passed */
};
const char *sh_auto_why_code(int why); /* "ok", "user", "mode", ... for the file and the page */

enum sh_auto_verdict {
    SH_AUTO_KEPT = 0,
    SH_AUTO_ERRORS,   /* a judged chip > 4 %, an ignored one > 10 % */
    SH_AUTO_HOT,      /* hottest chip over 100 degC on average or a peak over 102 degC */
    SH_AUTO_POWER,    /* average over 149 W */
    SH_AUTO_REVERTED, /* rail not where it was set: the firmware safety took over */
    SH_AUTO_NODATA,
    SH_AUTO_LOST, /* 0.7.7: verified nonces far under GHSspd: the chips lose hashes (ADR-0024) */
};

enum sh_auto_phase { SH_PH_SEARCH = 0, SH_PH_FINAL, SH_PH_DONE, SH_PH_DOWN };

typedef struct sh_auto {
    int phase;   /* enum sh_auto_phase */
    int fi;      /* index into SH_AUTO_FANS */
    int fan;     /* fan target of the step now */
    int mhz, mv; /* point of the step now */
    int kind;    /* enum sh_auto_kind of the step now */
    /* the point (voltage) being filled and measured */
    int fills;    /* power windows of this point so far */
    int retry;    /* the measurement was repeated 2 MHz lower (over 149 W) */
    int last_mhz; /* frequency of the last fill window, its power: the next guess */
    int last_w_x10;
    int fill_f0, fill_w0; /* the fill window before the last one of this voltage */
    int fill_over;        /* 0.7.6: lowest MHz of this voltage that went over the limit, 0 none */
    int fill_bad;    /* 0.7.8: lowest MHz of this voltage with errors over the limits, 0 none */
    int fill_good;   /* 0.7.8: highest MHz of this voltage within the errors and the power */
    int last_mv;     /* 0.7.8: rail of the last window (last_mhz, last_w_x10) */
    int err_mhz;     /* 0.7.8: the point before was bound by the errors at this MHz, 0 not */
    int cap_x10;     /* 0.7.8: power limit, 0.1 W (SH_AUTO_W_MAX_X10, lower after a cut) */
    int cap_cut_x10; /* 0.7.8: the step the power went away in was foreseen at, 0 none */
    int resumed;     /* 0.7.8: times the search was taken up again */
    /* the fan target being searched */
    int start_mv;   /* rail voltage of the factory High at the start of the test */
    int origin_mv;  /* first voltage of this fan target */
    int origin_mhz; /* first frequency guess there */
    int dir;        /* +1 up, -1 down */
    int went_down;  /* the down direction was started */
    int misses;     /* points in a row without a new best of this fan target */
    int fan_points; /* voltages measured at this fan target */
    int fan_best;   /* index of the best point of this fan target, -1 none */
    int origin_i;   /* index of the point at origin_mv, -1 none */
    int origin_err; /* 0.7.8: err_mhz of that point (it was bound by the errors), 0 not */
    int hot_from;   /* the fan could not hold this target: it and hotter ones skipped, 0 none */
    /* final */
    int          fin_n;                      /* finalists */
    int          fin_i[SH_AUTO_FINALISTS];   /* their measure points */
    int          fin_mhz[SH_AUTO_FINALISTS]; /* their frequency (2 MHz lower after 149 W) */
    int          fin_retry[SH_AUTO_FINALISTS];
    int          fin_bad[SH_AUTO_FINALISTS];
    int          fin_cnt[SH_AUTO_FINALISTS];
    sh_auto_meas fin_sum[SH_AUTO_FINALISTS]; /* sums (max for tmax, the errors of the worst) */
    int          fin_step;                   /* final window now, 0.. */
    int          fin_k;                      /* finalist of this window */
    /* over all */
    int           tried;     /* windows done */
    int           n;         /* points recorded */
    int           result;    /* index of the winner's measure point, -1 none */
    int           res_mhz;   /* the winner's frequency */
    int           res_n;     /* 0.7.7: windows in res (final rounds, 1 after a step down) */
    int           down_n;    /* 0.7.7: steps down done */
    int           down_v;    /* 0.7.7: verified GH/s of the winner so far */
    int           down_half; /* 0.7.8: the half step back up after the loss ended is done */
    sh_auto_meas  res;       /* the winner over its final windows */
    int           done;      /* 1 finished, 2 aborted */
    int           why;       /* enum sh_auto_why */
    int           last_verdict;
    sh_auto_point pt[SH_AUTO_MAX_POINTS];
} sh_auto;

/* start_mv: the rail the factory High runs on now (read by the driver after "off") */
void sh_auto_start(sh_auto *a, int start_mv);
/* 0.7.8: power of the step now, foreseen from the last window (P ~ f * V^2), 0.1 W; 0 unknown */
int sh_auto_est_x10(const sh_auto *a);
/* 0.7.8: a window with errors this gross may end early (the driver checks every sample) */
int sh_auto_gross(const sh_auto_meas *m);
/* 0.7.8: take a kept search up again (a as saved after its last window). cut: the Nano lost
 * its power (or core_miner died) in the middle of the step now – a step foreseen within
 * SH_AUTO_CAP_NEAR_X10 of the limit lowers the limit to SH_AUTO_CAP_CUT_X10 under it. A final
 * or a step down starts over in full. 0 taken up, -1 nothing to take up (finished). */
int sh_auto_resume(sh_auto *a, int cut);

/* 0.7.8: the kept state of a search (SH_AUTO_STATE_FILE): this header, then the sh_auto as it is
 * in memory. Another version, size or limits: not taken up (a new search). */
#ifndef SH_AUTO_STATE_FILE
#define SH_AUTO_STATE_FILE "/data/userconfig/sh_boost.state"
#endif
#define SH_AUTO_STATE_MAGIC 0x53484253u /* "SHBS" */
#define SH_AUTO_STATE_VER   0x01000201u /* bump with every change of the struct or the search */
typedef struct sh_auto_state_hdr {
    uint32_t magic, ver, size;
    int32_t ended; /* 0 the job was running (power lost, core_miner died), 1 it ended (stop, mode) */
} sh_auto_state_hdr;
void sh_auto_state_hdr_fill(sh_auto_state_hdr *h, int ended);
int  sh_auto_state_hdr_ok(const sh_auto_state_hdr *h); /* 1 this firmware can take it up */
/* the window of the step now (a->kind at a->fan / a->mhz / a->mv) -> verdict; sets the next
 * step or a->done */
int sh_auto_result(sh_auto *a, const sh_auto_meas *m);
/* the step was given up before it was measured (a limit was foreseen or exceeded):
 * v = SH_AUTO_POWER or SH_AUTO_HOT, then the next step as after a window with it */
void        sh_auto_skip(sh_auto *a, int v);
const char *sh_auto_verdict_text(int v);
const char *sh_auto_kind_text(int k); /* "fill", "measure", "final" */
/* settling and measuring seconds of the step now */
int sh_auto_settle_s(const sh_auto *a);
int sh_auto_meas_s(const sh_auto *a);
/* rough seconds until the end of the test */
int sh_auto_left_s(const sh_auto *a);
/* index of the best measure point within the limits (most useful TH/s), -1 none */
int sh_auto_best(const sh_auto *a);

/* measuring window: add one sample, then sh_auto_win_meas() */
typedef struct sh_auto_win {
    int      samples;
    int      w_samples, rail_samples; /* 0.7.1: samples that had a reading */
    long     w_mw_sum;
    double   ghs_sum;
    int      tmax;
    long     t_sum;
    long     rail_sum;
    int      chips;
    uint64_t pass[12], fail[12];
    /* 0.7.6: verified nonces (Diff1 Work) at the first and the last sample, and when */
    double   d1_first, d1_last;
    uint64_t ms_first, ms_last;
    int      d1_n;
    long     fr_sum;
    int      fr_n;
    /* 0.7.6: per chip – verified nonces at the first and the last sample, sums of temperature,
     * voltage and real frequency */
    int      c_chips, c_n, mw_n;
    uint64_t mw_first[12], mw_last[12];
    long     ct_sum[12], cv_sum[12], cf_sum[12];
} sh_auto_win;
void sh_auto_win_add(sh_auto_win *w, int pin_mw, double ghs, int tmax, int rail_mv, int chips,
        const uint32_t *pass, const uint32_t *fail);
/* 0.7.6: Diff1 Work (cumulative, the hashes of the verified nonces / 2^32), a clock in ms and
 * the real average chip frequency (MHz, 0 unknown) of the same sample */
void sh_auto_win_nonce(sh_auto_win *w, double diff1, uint64_t ms, int fr_mhz);
/* 0.7.6: per chip of the same sample: verified nonces (cumulative), temperature degC, voltage mV,
 * real frequency MHz (NULL: not known) */
void sh_auto_win_chips(sh_auto_win *w, int chips, const uint64_t *mw, const int *t, const int *mv,
        const int *fr);
void sh_auto_win_meas(const sh_auto_win *w, sh_auto_meas *m);

/* results file (0.7.6, "v":4; 0.7.3 wrote "v":3 with ths = GHSspd):
 * {"v":4,"state":"run|done|stopped|aborted","why":"ok|mode|..|none","when":"04.12. 14:05",
 *  "i":<windows>,"eta_s":..,"ph":"fill|measure|final|-","now":{"f":..,"v":..,"fan":..},
 *  "start":<factory rail mV>,"cap":148.0,"cut":148.6|0,"rs":<times taken up>,
 *  "go":1 the search can go on (autotest-start takes it up), 0 finished,
 *  "best":{"f":432,"v":3782,"fan":90,"w":148.8,"ths":7.45,"eths":7.45,"spd":6.86,"nv":1,
 *          "fr":477,"jth":19.97,"t":91,"ta":90,"e":1.58,"ew":2.07,"c":11,"n":2,
 *          "weak":[{"c":4,"e":2.82}]} | null,
 *  "points":[{"f":..,"v":..,"fan":..,"k":"measure|final","ok":1,"why":"kept|..","w":..,
 *             "ths":..,"eths":..,"spd":..,"nv":..,"fr":..,"jth":..,"t":..,"ta":..,"e":..,
 *             "ew":..,"c":..,"weak":[..],"chips":[[ghs,e,t,mv,fr],..]},..]}
 * chips (also in best): per chip 1..12 its verified GH/s (-1 unknown), errors %, average degC,
 * mV and real MHz.
 * ths TH/s of the verified nonces (nv 1; nv 0: GHSspd, no nonces in the window), eths the
 * ranking (= ths with nv 1), spd GHSspd (the main page), fr real average chip frequency MHz,
 * jth W / ths, e average errors of all chips, ew the worst judged chip (c), t / ta hottest
 * chip peak / average, n final windows. */
/* 0.8.11 (Libor 12. 12.: "profily nalezené Boostem ať se dají mazat"): remove from a results text
 * of sh_auto_json every point of that setting ({"f":f,"v":v,"fan":fan,...}) and the best when it
 * is that setting ("best":null); in place. The count removed (best included), 0 none, -1 not a
 * results text (left as it was) */
int sh_auto_json_drop(char *json, int f, int v, int fan);
int sh_auto_json(const sh_auto *a, const char *state, const char *when, int eta_s, char *buf,
        size_t cap);

#endif /* SH_AUTO_H */
