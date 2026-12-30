/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ladění (sh-tune): napětí větve, frekvence, posun po čipech, uložený profil Boost, pojistky
 *     a razítko pro hledání Boostu.
 *
 * Změna I – sh-tune (ADR-0012): rail voltage, PLL base and per-chip frequency offsets
 * for efficiency tuning. Nothing is stored: a restart of the Nano or asic_miner, a work
 * mode change or a safety limit gives the factory behaviour back.
 *
 *   ascset 0,sh-tune,volt-<3200..4000>     rail voltage, Canaan power regulation off
 *   ascset 0,sh-tune,freq-<100..600>       PLL base, points base + k * interval
 *   ascset 0,sh-tune,chip-<1..12>-<-100..100>   chip offset to every PLL point, MHz
 *   ascset 0,sh-tune,chip-all-0            every chip back on the common points
 *   ascset 0,sh-tune,ping                  watchdog: the tuning script is alive
 *   ascset 0,sh-tune,off                   factory behaviour now
 *   ascset 0,sh-tune,save                  0.5.2: store the current tuning as the profile;
 *                                          it is applied after every start (same work mode)
 *   ascset 0,sh-tune,clear                 0.5.2: delete the profile and go back to factory
 *   ascset 0,sh-tune,mark-<1..9999>        0.7.1: write the mark to SH_TUNE_STAMP_FILE, nothing
 *                                          else; everything sent before it has been processed
 *   ascset 0,sh-tune                       read the stored profile (also on port 4028)
 * ADR-0051 per-chip tuning; "Laděný" is kept with the profile it was tuned from:
 *   ascset 0,sh-tune,chiptune-start-more[-<1..10>]  core: more TH/s for so many W (ADR-0094)
 *   ascset 0,sh-tune,chiptune-start[-<5..15>]  core: tune the running profile chip by chip; the
 *                                          tolerated errors in 0.1 %, 0.8 % without; -hold: the same
 *                                          hash rate and power, fewer errors (ADR-0064), -more: more
 *                                          TH/s up to the limit of the supply (ADR-0075)
 *                                          (stopped by autotest-stop)
 *   ascset 0,sh-tune,tuned-<on|off>        the running profile with / without its tuned chips
 *   ascset 0,sh-tune,tuned-drop            delete its tuned chips ("Vrátit vše")
 *   ascset 0,sh-tune,tuned-<on|off|drop>-<l|m|h|b><1..5>[-<1..5>]  the same for that profile and
 *                                          which of its tuned ones (0.8.51, ADR-0067), also
 *                                          while the test of the supply holds all profiles
 *   ascset 0,sh-tune,tuned-keep            keep the offsets that run now as its tuned chips
 *   ascset 0,sh-tune,tuned-base            factory mode: keep what runs as a profile (ADR-0053)
 *   ascset 0,sh-tune,tuned-back            back to the profile as stored (confirmed)
 * 0.8.5 Ruční Boost (ADR-0034), names travel as hex of their UTF-8 bytes:
 *   ascset 0,sh-tune,slot-store-<1..5>-<t|g>-<hex>  the tuning now into slot N and run it as
 *                                          the Boost (t = only 105 degC, g = power guard too)
 *   ascset 0,sh-tune,slot-use-<1..5>       slot N becomes the Boost (applied by the ramp)
 *   ascset 0,sh-tune,slot-edit-<1..5>      slot N as manual tuning (15 min watchdog), not stored
 *   ascset 0,sh-tune,slot-name-<1..5>-<hex>   rename slot N
 *   ascset 0,sh-tune,slot-drop-<1..5>      delete slot N (the running Boost too, if it is N)
 *   ascset 0,sh-tune,guard-<0|1>           manual tuning now: 0 only 105 degC, 1 power too
 *   volt-<mV> more than one step up goes in SH_TUNE_RAMP_MV steps (down at once)
 */
#ifndef SH_TUNE_H
#define SH_TUNE_H

#include <stddef.h>
#include <stdint.h>

#define SH_TUNE_VOLT_MIN 3200 /* = boardconf VOL_MIN, rail mV */
#define SH_TUNE_VOLT_MAX 4000 /* = boardconf VOL_MAX, rail mV */
#define SH_TUNE_FREQ_MIN 100  /* = INIT_FREQ, MHz */
#define SH_TUNE_FREQ_MAX 600  /* MHz */
#define SH_TUNE_OFF_MAX  100  /* = MC_VF_CHIP_OFF_MAX, MHz */
#define SH_TUNE_CHIPS    12   /* chips on the Nano 3S board */
#define SH_TUNE_ALL      0    /* chip "all" */

/* safety (sh_tune_mm.c): factory behaviour back when */
#define SH_TUNE_TMAX_LIMIT 105 /* hottest chip reaches this, degC */
/* Libor 27. 11.: up to 150 W, no reserve. Above the PD source rating the source itself
 * cuts the power; the SDK treats readings above 175 W as invalid (MAX_POUT_LIMIT_ABNORMAL, 155 W
 * in Canaan's SDK, 165 W since ADR-0045, 175 W since ADR-0073). */
#define SH_TUNE_POUT_ABS_MAX 150
#define SH_TUNE_WIDE_W       172    /* ADR-0084: instead of 150 W for SH_TUNE_POUT_HOLD_MS ... */
#define SH_TUNE_WIDE_DOWN_MS 300000 /* ... still this long after the limit was lowered */
#define SH_TUNE_WIDE_HARD    174    /* ... and of 165 W at once: before the cut over 175 W */
#define SH_TUNE_WATCHDOG_MS  900000 /* no command from the tuning script for 15 min */
/* 0.5.3: a rail step (3600 -> 3756 mV at 422 MHz) reads above 150 W for one tick and then
 * settles at 141 W (miner.log 27. 11. 18:14). Over 150 W must last this long to trip;
 * a reading at or above SH_TUNE_POUT_HARD trips at once. */
#define SH_TUNE_POUT_HOLD_MS 10000
#define SH_TUNE_POUT_HARD    165 /* a guarded profile only, W (155 before ADR-0045) */

/* ADR-0045 (Libor 17. 12.: "ochrana 155 W ať není okamžitá"): over 155 W the Nano is not cut at
 * once. The page warns and counts down; still over after SH_POVER_HOLD_MS, the Nano restarts
 * with the same settings (and the page asks for a change). Over 175 W 3 readings in a row
 * Canaan's latch cuts the chip power at once as before (MAX_POUT_LIMIT_ABNORMAL). Output
 * power pout_w, as Canaan's protection. Whatever runs: factory, Boost, manual tuning. */
#define SH_POVER_LIMIT_W 155   /* over this ... */
#define SH_POVER_HOLD_MS 30000 /* ... this long: Nano restart, ms */
/* mm_miner -> core_miner (sh-power read): the monotonic ms of the restart, a line; no file or
 * "0": not over the limit. RAM. */
#ifndef SH_POVER_FILE
#define SH_POVER_FILE "/tmp/sh_pover"
#endif
/* the last 155 W restart, "<unix s> <W>", on the flash: after the restart the page asks for a
 * change of the settings (sh-power read PLAST[]) */
#ifndef SH_POVER_LAST_FILE
#define SH_POVER_LAST_FILE "/data/userconfig/sh_pover_last"
#endif
typedef struct {
    uint64_t since_ms; /* first reading over SH_POVER_LIMIT_W, 0 none */
} sh_pover_state;
/* one reading (pout_w < 0: none, counts as under): 0 under the limit, 1..30 seconds to the
 * restart, -1 restart now (the state is cleared) */
int sh_pover_step(sh_pover_state *s, int pout_w, uint64_t now_ms);
/* the restart at deadline_ms, now now_ms (both monotonic): seconds left 1..30, 0 none */
int sh_pover_left(long long deadline_ms, long long now_ms);
/* ADR-0080: over this the chip power goes off until the Nano is unplugged: Canaan's own 155 W
 * without the paid mode, 175 W with it and SH_POUT_GRACE_MS after it ended (the rail goes down) */
#define SH_POUT_FACTORY_W 155
#define SH_POUT_PAID_W    175
#define SH_POUT_GRACE_MS  180000
int sh_pout_limit(void);
int sh_tune_paid(void); /* mm_miner: the paid mode as the tuning sees it */
/* 0.7.1 (ADR-0016): after a safety, a work mode change or an asic_miner restart, settings
 * (volt, freq, chip) are refused this long: one sent before the trip and still queued must
 * not switch the tuning on again on the factory state */
#define SH_TUNE_COOLDOWN_MS 5000
/* 0.7.2: fan target a Boost point may carry ("use-..-<fan>"), degC */
#define SH_TUNE_USE_FAN_MIN 70
#define SH_TUNE_USE_FAN_MAX 100

enum sh_tune_kind {
    SH_TUNE_OFF       = 1,
    SH_TUNE_VOLT      = 2, /* a = rail mV */
    SH_TUNE_FREQ      = 3, /* a = base MHz */
    SH_TUNE_CHIP      = 4, /* a = chip 1..12 or SH_TUNE_ALL, b = offset MHz */
    SH_TUNE_PING      = 5,
    SH_TUNE_SAVE      = 6,
    SH_TUNE_CLEAR     = 7,
    SH_TUNE_BOOST_ON  = 8, /* 0.6.0: the stored profile is used (default) */
    SH_TUNE_BOOST_OFF = 9, /* 0.6.0: the stored profile is kept but not used */
    /* 0.7.0 Boost autotest (ADR-0015), handled in core_miner (sh_auto_core.c), never forwarded */
    SH_TUNE_AUTO_START = 10, /* "autotest-start" */
    SH_TUNE_AUTO_STOP  = 11, /* "autotest-stop" */
    SH_TUNE_USE        = 12, /* "use-<MHz>-<mV>[-<fan>]": a = MHz, b = mV, c = fan target of
                              * work mode 2 (0.7.2, 70..100 degC, 0 = leave it), saved as the Boost */
    SH_TUNE_MARK       = 13, /* 0.7.1 "mark-<n>": a = n, answered in SH_TUNE_STAMP_FILE */
    SH_TUNE_AUTO_NEW   = 14, /* 0.7.8 "autotest-new": a new search, a kept one is dropped */
    /* 0.8.5 Ruční Boost (ADR-0034): a = slot 1..SH_TUNE_SLOTS */
    SH_TUNE_SLOT_STORE = 15, /* b = guard 0/1, name */
    SH_TUNE_SLOT_USE   = 16,
    SH_TUNE_SLOT_EDIT  = 17,
    SH_TUNE_SLOT_NAME  = 18, /* name */
    SH_TUNE_SLOT_DROP  = 19,
    SH_TUNE_GUARD      = 20, /* a = 0 only 105 degC, 1 power guard too (manual tuning now) */
    /* 0.8.11 (Libor 12. 12.): "pt-drop-<MHz>-<mV>-<fan>" deletes that setting from the Boost
     * search results (SH_AUTO_FILE), core only; a = MHz, b = mV, c = fan target */
    SH_TUNE_PT_DROP    = 21,
    SH_TUNE_TUNED      = 22, /* ADR-0051: a = SH_TUNE_TUNED_* (mm_miner) */
    SH_TUNE_CHIP_START = 23, /* "chiptune-start", core only */
    SH_TUNE_SRC_TEST   = 24, /* ADR-0056: "src-test", test the supply without PD again */
    SH_TUNE_SUPPLY     = 25, /* ADR-0070: "supply-strong" a = 1, "supply-orig" a = 0 */
    SH_TUNE_LIMIT      = 26, /* ADR-0084: "limit-<W>", the power limit of the Boost of the search */
};
enum {
    SH_TUNE_TUNED_OFF = 0,
    SH_TUNE_TUNED_ON,
    SH_TUNE_TUNED_KEEP,
    SH_TUNE_TUNED_BACK,
    SH_TUNE_TUNED_DROP,
    SH_TUNE_TUNED_BASE, /* ADR-0053 */
    SH_TUNE_TUNED_NEW,  /* ADR-0067: a new one, a copy of what runs */
    SH_TUNE_TUNED_DONE, /* ADR-0067: the tuning ended; a new one that changed nothing goes */
};

/* 0.8.5 (ADR-0034, Libor 11. 12.): five named profiles */
#define SH_TUNE_SLOTS    5
#define SH_TUNE_NAME_MAX 32 /* name, UTF-8 bytes (the page allows 20 characters) */
/* name <-> hex of its bytes (the wire); 0 ok, -1 refused: not UTF-8, longer than
 * SH_TUNE_NAME_MAX or a control character (0.8.6: any other one, also , " \\ %) */
int sh_tune_name_from_hex(const char *hex, char *name, size_t cap);
int sh_tune_name_to_hex(const char *name, char *hex, size_t cap);
int sh_tune_name_ok(const char *name);

/* 0.7.1 (ADR-0016): what mm_miner tells core_miner about the tuning. core_miner cannot see
 * what mm did with a forwarded command, nor that a safety put the factory behaviour back;
 * mm writes this file (tmpfs) at start, on every return to factory and on "mark-<n>":
 *   "r=<pid>.<start ms>-<count> m=<mark> why=<reason of the last return to factory>"
 * r changes when the tuning went back to factory, when mm_miner restarted and when a setting
 * (volt, freq, chip) was refused – each time the tuning is no longer what core_miner sent. */
#ifndef SH_TUNE_STAMP_FILE
#define SH_TUNE_STAMP_FILE "/tmp/sh_tune_stamp"
#endif
#define SH_TUNE_MARK_MAX 9999
typedef struct sh_tune_stamp {
    char id[32];  /* "<pid>.<start ms>-<count>" */
    int  mark;    /* last "mark-<n>" processed, 0 none */
    char why[64]; /* reason of the last change of r */
} sh_tune_stamp;
int sh_tune_stamp_format(const sh_tune_stamp *st, char *buf, size_t cap);
int sh_tune_stamp_parse(const char *line, sh_tune_stamp *st);

/* the stored profile, systemcfg.ini [solarhash] (0.5.2) */
#define SH_TUNE_KEY_PROFILE    "tune_profile" /* "<mode> <mV> <MHz> <off1>,...,<off12>" or "off" */
#define SH_TUNE_APPLY_DELAY_MS 120000 /* after the work mode is reached before applying, ms */
/* 0.6.0 (Libor 27. 11.): High = factory 133 W, Boost = the stored profile; both in work
 * mode 2. "on" or no key = the profile is used, "off" = kept but not used. */
#define SH_TUNE_KEY_BOOST     "tune_boost"
#define SH_TUNE_BOOST_SOON_MS 10000     /* boost-on while mining in the profile's mode, ms */
int sh_tune_boost_parse(const char *v); /* 1 on (also NULL / unknown), 0 off */
typedef struct sh_tune_profile {
    int     valid;
    int     mode, volt_mv, base_mhz;
    int16_t off[SH_TUNE_CHIPS];
    int     unguarded;                  /* 0.8.5: 1 = only 105 degC (no power guard, no fuse) */
    char    name[SH_TUNE_NAME_MAX + 1]; /* 0.8.5: slot name, "" none */
    /* ADR-0046 (Libor 17. 12.: "profil musí být uložený přesně i s nastavením ventilátoru"):
     * the fan of its work mode as it was when stored; it runs while the profile runs */
    int fan;        /* 1 = the profile has its fan, 0 = the fan of the Teploty page */
    int fan_fixed;  /* SH_FAN_AUTO (0) or a fixed duty SH_FAN_DUTY_MIN..MAX % */
    int fan_target; /* SH_FAN_DEFAULT (0) or the hottest chip target SH_FAN_T_MIN..MAX degC */
} sh_tune_profile;
/* profile <-> stored text "<mode> <mV> <MHz> <off1>,...,<off12>[ g0][ n=<hex>][ f<%>-<degC>]"
 * or "off"; without " g0" the profile has the power guard (every text before 0.8.5), without
 * " f" no fan of its own (every text before ADR-0046).
 * parse: 0 ok (valid or "off"), -1 garbage (treated as off) */
#define SH_TUNE_PROFILE_TEXT_CAP 160
int sh_tune_profile_format(const sh_tune_profile *p, char *buf, size_t cap);
int sh_tune_profile_parse(const char *text, sh_tune_profile *p);
/* 0.8.33 (ADR-0054): without the paid mode only the factory settings or the Boost of the search
 * run. 1: p is that Boost (the Boost set, from no place, no chip offset - the search moves none) */
int sh_tune_profile_free(const sh_tune_profile *p, int set, int slot);
/* for the log: "PROFILE[off]" / "PROFILE[mode 2 volt 3756 freq 422 off 5:-20]" */
int sh_tune_profile_log(const sh_tune_profile *p, char *buf, size_t cap);
/* 0.8.5 for the sh-tune read (128 B reply): "PROFILE[off]" /
 * "PROFILE[mode 2 volt 3756 freq 422 n2 t s3]": n = chips with an offset (the offsets are in
 * SH_TUNE_PROFILES_FILE), t = only 105 degC, s = the slot it came from (none = 0) */
int sh_tune_profile_describe(const sh_tune_profile *p, int slot, char *buf, size_t cap);
/* 0.8.5: slots in systemcfg.ini [solarhash], the slot the Boost came from (0 none) */
#define SH_TUNE_KEY_SLOT   "tune_prof_" /* + 1..5 */
#define SH_TUNE_KEY_ACTIVE "tune_active"
/* ADR-0046 (Libor 17. 12.: "žádný režim nesmí ovlivnit jiný"): profiles by what runs. A set
 * is 0 Low (work mode 0), 1 Mid (1), 2 High (work mode 2, Boost off), 3 Boost (work mode 2,
 * Boost on). Every set has SH_TUNE_SLOTS places and its own active place (0 = factory). The
 * Boost set keeps the keys of 0.8.5 (tune_prof_<n>, tune_active, tune_profile = the Boost that
 * runs, also one of the search without a place); sets 0..2 use tune_p<set>_<n>, tune_act<set>.
 * A switch to another set gives the factory behaviour back; the active profile of the new set
 * is applied after SH_TUNE_APPLY_DELAY_MS of mining, as the Boost. */
#define SH_TUNE_SETS        4
#define SH_TUNE_SET_BOOST   3
#define SH_TUNE_KEY_SETSLOT "tune_p"   /* + "<set>_<n>", sets 0..2 */
#define SH_TUNE_KEY_SETACT  "tune_act" /* + "<set>", sets 0..2 */
/* work mode + Boost on/off -> set, -1 unknown work mode */
int sh_tune_set_of(int mode, int boost);
/* the work mode a set runs in */
int sh_tune_set_mode(int set);
/* ADR-0055: what feeds the Nano, "pd|plain|low <mV>", written by the power driver
 * (= hal/psu_ops.h). "plain" = supply without PD: no tuning and no profiles until it passed the test of
 * sh_src.h */
#ifndef SH_SOURCE_FILE
#define SH_SOURCE_FILE "/tmp/sh_source"
#endif

/* the list for the page (mm_miner writes it, miner_web hands it out as "sh-profiles.json") */
#ifndef SH_TUNE_PROFILES_FILE
#define SH_TUNE_PROFILES_FILE "/data/userconfig/sh_profiles.json"
#endif
/* {"active":3,"edit":0,"boost":<p>|null,"slots":[<p>|null x5]} – the Boost set as in 0.8.5;
 * ADR-0046 with sets (3 x SH_TUNE_SLOTS: Low, Mid, High) and acts (3) also
 * ,"run":<set that runs, -1 unknown>,"eset":<set of "edit">,"sets":[{"active":a,"slots":[..]} x3];
 * <p> = {"name":"..","t":0|1,"mode":2,"v":3756,"f":422,"off":[12]}; 0 ok, -1 too small */
int sh_tune_profiles_json(const sh_tune_profile *slots, int active, int edit,
        const sh_tune_profile *boost, const sh_tune_profile *sets, const int *acts, int run,
        int eset, char *buf, size_t cap);
/* 0.8.5: the sh-tune read is cut at 111 characters (mc_api_setter: 128 B with "ASC 0 set
 * info: "); parts are added in this order only when they fit whole, never a cut part */
int sh_tune_read_join(const char *const *parts, size_t n, char *buf, size_t cap);

typedef struct sh_tune_req {
    uint8_t kind; /* enum sh_tune_kind */
    uint8_t c;    /* 0.7.2: SH_TUNE_USE fan target; ADR-0046: slot commands set + 1 (0 = the
                   * set that runs); else 0 */
    int16_t a, b;
    char    name[SH_TUNE_NAME_MAX + 1]; /* 0.8.5: SH_TUNE_SLOT_STORE / _NAME */
} sh_tune_req;

/* argument text -> request; 0 ok, -1 refused */
int sh_tune_parse_args(const char *args, sh_tune_req *out);
/* request -> argument text (inverse of parse) */
int sh_tune_format(const sh_tune_req *r, char *buf, size_t cap);

/* tuning state, kept by sh_tune_mm.c; pure helpers below are unit tested */
typedef struct sh_tune_state {
    int      active;             /* anything differs from the factory behaviour */
    int      volt_mv;            /* rail set by sh-tune, 0 = Canaan regulation */
    int      base_mhz;           /* PLL base held by sh-tune, 0 = Canaan */
    int16_t  off[SH_TUNE_CHIPS]; /* per-chip offsets, MHz */
    int      mode;               /* work mode when tuning started */
    uint64_t last_cmd_ms;        /* last command (incl. ping), for the watchdog */
    int      persistent;         /* applied from the stored profile: no watchdog */
    uint64_t pout_over_ms;       /* first tick above the power limit, 0 = not above */
    int      unguarded;          /* 0.8.5: only 105 degC, no power limit (ADR-0034) */
    int      wide;               /* ADR-0084: the fuse of a raised limit (SH_TUNE_WIDE_*) */
    int      editing; /* krok 76/77 (Libor 18. 12.): a stored profile is being edited – no
                       * 15 min watchdog, it stays until "store" or "off" */
} sh_tune_state;

/* apply a request to the state (no hardware); 0 ok, -1 refused */
int sh_tune_state_apply(sh_tune_state *st, const sh_tune_req *r, int mode, uint64_t now_ms);
/* safety check: NULL = fine, else the reason text for the log */
const char *sh_tune_safety(sh_tune_state *st, int tmax, int pout_w, int pout_limit, int mode,
        uint64_t now_ms);
/* 0.7.11 (ADR-0028, Libor 10. 12. 17:27): the stored Boost runs 147-148.5 W, 1.5-2 W under the
 * 150 W fuse; 10. 12. 17:04 it was applied in one jump and the fuse switched it off until the
 * next restart. Now it is applied in rail steps, a guard keeps it under the fuse by lowering
 * the frequency, and after a trip it comes back 10 min later a bit lower. Readings are whole W,
 * rounded (psu_dcdc_pd.c): 149 = 148.5 W and more. */
#define SH_TUNE_RAMP_MV 26    /* rail step when the profile is applied, mV ... */
#define SH_TUNE_RAMP_MS 10000 /* ... every this long */
/* 0.8.15 (Libor 19. 12. 11:03: "nesmí dělat špičky"): a profile's PLL base above the factory one
 * goes up in SH_TUNE_FRAMP_MHZ steps every SH_TUNE_FRAMP_MS, after the rail is up; 19. 12. 10:53
 * the jump 402 -> 418 MHz at 3808 mV came a minute before the adapter cut the power */
#ifndef SH_TUNE_FRAMP_MHZ
#define SH_TUNE_FRAMP_MHZ 2
#endif
#ifndef SH_TUNE_FRAMP_MS
#define SH_TUNE_FRAMP_MS 3000
#endif
#define SH_TUNE_GUARD_W 149 /* at or above this ... */
/* ADR-0052: the stored Boost of the search (place 0) is for the 140 W adapter */
#define SH_TUNE_BOOST_W     140 /* at or above this it goes down, W */
#define SH_TUNE_BOOST_UP_W  137 /* at or below this back up, W */
#define SH_TUNE_BOOST_HOT_W 142 /* above this for SH_TUNE_GUARD_HOT_MS: down at once, W */
/* krok 122: only 105 degC: from this power a step up waits for the one before to settle ... */
#define SH_TUNE_SLOW_W 147
#ifndef SH_TUNE_SLOW_RAMP_MS
#define SH_TUNE_SLOW_RAMP_MS 90000 /* ... a rail step this long */
#endif
#define SH_TUNE_SLOW_FRAMP_MS 12000   /* ... a PLL or chip step this long */
int sh_tune_only_temp(void);          /* mm_miner: a tuning that watches only 105 degC runs */
#define SH_TUNE_GUARD_MS       15000  /* ... this long: SH_TUNE_GUARD_STEP lower */
#define SH_TUNE_GUARD_STEP     1      /* MHz (krok 232: as "use", ADR-0099) */
#define SH_TUNE_GUARD_HOT_MS   3000   /* above the 150 W limit this long (fuse: 10 s) ... */
#define SH_TUNE_GUARD_HOT_STEP 1      /* ... this much lower, MHz ... */
#define SH_TUNE_GUARD_HOT_NEXT 1000   /* ... and again this often while still over, ms */
#define SH_TUNE_GUARD_UP_W     147    /* at or below this ... */
#define SH_TUNE_GUARD_UP_MS    600000 /* ... this long: SH_TUNE_GUARD_STEP back up */
/* ADR-0070 (Libor 24. 12. 9:57): the owner confirmed a supply stronger than the original 140 W one.
 * Not confirmed: every profile has the guard of the Boost of the search, down to this far */
#define SH_TUNE_LOW_FAR    120
#define SH_TUNE_KEY_SUPPLY "supply" /* "strong" or "orig" */
#ifndef SH_TUNE_SUPPLY_FILE
#define SH_TUNE_SUPPLY_FILE "/tmp/sh_supply" /* mm_miner -> core_miner: "1 <W>" strong, "0 140" */
#endif
/* ADR-0084 (Libor 27. 12.: "zvyšování výkonu chci po krocích ... určím si to sám"): the owner raises
 * the limit of the Boost of the search himself; only with the paid mode and a confirmed supply */
/* krok 232, ADR-0099: the marks of the 140 W hold, in 0.1 W, the same tolerance as "use": down
 * when the 15 s average is over the limit + 0.8 W, back up after 10 min under the limit */
#define SH_TUNE_TOL_X10    8    /* = SH_AUTO_USE_OVER_X10 */
#define SH_TUNE_UP_X10     1    /* back up at the limit - 0.1 W and under */
#define SH_TUNE_ORIG_HOT   1430 /* original supply: over this, down at once */
/* krok 233, ADR-0100 (Libor 29. 12.): the 0.8 W above are for the original supply only; a stronger
 * one keeps its marks (limit + 2 / + 4 / - 1 W), at a 140 W limit 141 / 143 / 138 W */
#define SH_TUNE_STRONG_W   139
#define SH_TUNE_LIMIT_MIN  140 /* the original adapter, W; ADR-0093, before 138 (ADR-0052) */
#define SH_TUNE_LIMIT_MAX  168 /* a step overshoots by 3-4 W and over 175 W the chips are cut */
#define SH_TUNE_LIMIT_STEP 2
#define SH_TUNE_KEY_LIMIT  "boost_w"
#define SH_TUNE_LIMIT_HI   2 /* the guard: from the limit + 2 W down ... */
#define SH_TUNE_LIMIT_HOT  4 /* ... over the limit + 4 W at once ... */
#define SH_TUNE_LIMIT_UP   1 /* ... from the limit - 1 W back up */
int sh_tune_limit_ok(int w);
/* the first line of SH_TUNE_SUPPLY_FILE: 1 = strong; *limit_w the limit (SH_TUNE_LIMIT_MIN when it
 * is not there, not valid or the supply is the original one) */
int sh_tune_supply_line(const char *line, int *limit_w);
#define SH_TUNE_LOW_MAX   20     /* the guard and the trips go at most this far down, MHz */
#define SH_TUNE_TRIP_STEP 4      /* a fuse trip: the profile again this much lower ... */
#define SH_TUNE_RETRY_MS  600000 /* ... after this long */
typedef struct sh_tune_guard {
    uint64_t win_ms, hot_ms, under_ms; /* since when, 0 = not */
    long     sum_x10;                  /* readings of the window from win_ms, 0.1 W */
    int      n;
    int      low_max;                   /* MHz under the point at most, 0 = SH_TUNE_LOW_MAX */
} sh_tune_guard;
/* one tick of the guard of a running profile: > 0 = go this many MHz lower, < 0 = this many
 * back up, 0 = nothing. low = MHz the profile runs under its own frequency now; ramping = the
 * rail is still being raised (no step up then); pout_w < 0 = no reading. */
int sh_tune_guard_step(sh_tune_guard *g, int pout_w, int pout_limit, int low, int ramping,
        uint64_t now_ms);
/* krok 232: the same in 0.1 W with its own marks: a SH_TUNE_GUARD_MS average over over_x10 goes
 * down, up_x10 and less for SH_TUNE_GUARD_UP_MS back up; over limit_x10 down at once */
int sh_tune_guard_step_at(sh_tune_guard *g, int pout_x10, int limit_x10, int low, int ramping,
        uint64_t now_ms, int over_x10, int up_x10);
/* 0.7.11: mm_miner tells core_miner how the Boost runs (tmpfs, one line):
 *   "low=<MHz under the profile> wait=<unix s of the next try, 0 none> st=<SH_TUNE_GST_..>" */
enum { SH_TUNE_GST_RUN = 0, SH_TUNE_GST_STOP = 1, SH_TUNE_GST_RAMP = 2 };
#ifndef SH_TUNE_GUARD_FILE
#define SH_TUNE_GUARD_FILE "/tmp/sh_tune_guard"
#endif
int sh_tune_guard_format(int low, long long wait_unix, int st, char *buf, size_t cap);
int sh_tune_guard_parse(const char *line, int *low, long long *wait_unix, int *st);
/* for the sh-tune read: "" when all is normal, else " LOW[4]", " LOW[4 wait 9 521]" (minutes, 0.8.16 also seconds),
 * " LOW[20 stop]", " LOW[0 ramp]" (the rail is being raised) */
int sh_tune_guard_describe(int low, long long wait_unix, int st, long long now_unix, char *buf,
        size_t cap);
/* ADR-0051: a profile (set, slot; slot 0 = the Boost of the search) and two sets of chip offsets.
 * mm_miner writes SH_TUNE_RUN_FILE while a stored profile runs complete (no ramp, not lowered):
 * parent = as the profile has them, off = what runs now (its tuned chips or the parent's).
 * The same text is the stored record of "Laděný" (systemcfg.ini tuned_<set>_<slot>, off = the
 * tuned chips): "<set> <slot> <on> <mV> <MHz> <p1,..,p12> <o1,..,o12>[ <mV of o>]" or "none". */
#ifndef SH_TUNE_RUN_FILE
#define SH_TUNE_RUN_FILE "/tmp/sh_tune_run"
#endif
#define SH_TUNE_KEY_TUNED    "tuned_" /* + "<set>_<slot>", from the 2nd on + "_<2..5>" (ADR-0067) */
#define SH_TUNE_TUNED_MAX    5        /* ADR-0067: tuned ones under one profile */
#define SH_TUNE_TUNED_NTH    16 /* request b = place + this * which (1..5, 0 = the current one) */
#define SH_TUNE_RUN_TEXT_CAP 160
#define SH_TUNE_TOL_MIN      5 /* = SH_CT_TOL_MIN / MAX */
#define SH_TUNE_TOL_MAX      15
#define SH_TUNE_TOL_HOLD     100 /* = SH_CT_HOLD, "chiptune-start-hold" */
#define SH_TUNE_TOL_MORE     101 /* = SH_CT_MORE, "chiptune-start-more" */
#define SH_TUNE_TOL_MORE_N   200 /* = SH_CT_MORE_N, + 1..10: "chiptune-start-more-<W>" (ADR-0094) */
#define SH_TUNE_MORE_MAX     10  /* = SH_CT_ADD_MAX */
typedef struct sh_tune_run {
    /* two halves of what was one int until 0.8.49: the kept state of a chip tuning has this in it */
    int16_t valid;
    int16_t rail; /* ADR-0064: mV off runs with; read: volt_mv when the text has none; 0 = volt_mv */
    int     set, slot, on, volt_mv, base_mhz;
    int16_t parent[SH_TUNE_CHIPS], off[SH_TUNE_CHIPS];
} sh_tune_run;
int sh_tune_run_format(const sh_tune_run *r, char *buf, size_t cap);
int sh_tune_run_parse(const char *text, sh_tune_run *r); /* 0 ok (valid or "none"), -1 garbage */
/* 1: the same profile (place, rail, PLL and chips as stored) */
int sh_tune_run_same(const sh_tune_run *a, const sh_tune_run *b);

/* power limit while tuning: 150 W (pd_limit_w kept for the log only) */
int sh_tune_pout_limit(int pd_limit_w);
/* "TUNE[off]" or "TUNE[volt 3400 freq 382 off 1:+20 5:-20]" */
int sh_tune_describe_state(const sh_tune_state *st, char *buf, size_t cap);

#endif /* SH_TUNE_H */
