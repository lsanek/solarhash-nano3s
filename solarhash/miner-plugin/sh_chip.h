/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – watchdog of the hash chips (0.7.2,
 * ADR-0018). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Hlídač čipů: čip bez výsledků nebo méně než 12 čipů → restart těžby (Pohotovost a zpět),
 *     nejvýš 3× po 10 min, pak výzva odpojit Nano.
 *
 * 4. 12. 07:06 Libor: "nejede mi jeden čip. Pokud se tak stane, musí se sám restartovat."
 * estats 07:08: 12 chips enumerated, chip 12 MW 0, PASS 0, FAIL 0 (no nonce for 8 h), 79 degC
 * while the others ran 75-98 degC; miner.log at the start after the OTA (22:47): "CRC m:0 a:11
 * check_fail:16" and "ri error m:0 a:011" – chip 12 never got going. Canaan keeps mining with
 * what it has and never tries again (asic_miner_main.c accepts any 1..12 chips).
 *
 * Rule (every 10 s in core_miner, while mining):
 *   - a chip without one valid nonce (MW) while the median of the others got
 *     SH_CHIP_GAIN_MIN of them (a working chip: 0 then has a chance below 1e-6), or fewer
 *     chips than the board has (12) for SH_CHIP_SHORT_MS -> restart of the mining exactly
 *     like the user's Standby and back: soft-off (asic_miner stops, hashboard rail off),
 *     SH_CHIP_OFF_MS, soft-on (rail on, asic_miner enumerates and sets up every chip again);
 *   - at most SH_CHIP_TRIES restarts, SH_CHIP_GAP_MS apart; still bad -> no more restarts,
 *     the page asks to unplug the Nano (a reboot of the K230 would not power the hashboard
 *     any more off than the soft-off does);
 *   - a full window with every chip working again -> the series is over ("back").
 * Not while a Boost test or "Použít" runs, not in standby (no mining = nothing judged).
 */
#ifndef SH_CHIP_H
#define SH_CHIP_H

#include <stddef.h>
#include <stdint.h>

#define SH_CHIP_MAX      12 /* chips of the Nano 3S hashboard (boardconf MAX_ASIC 12) */
#define SH_CHIP_GAIN_MIN 15 /* nonces the median chip gets in a window */
/* fewer chips than SH_CHIP_MAX this long; 0.8.17 krok 90 (Libor 19. 12.: "čip 12 po startu"):
 * 30 s instead of 3 min – the count is fixed once asic_miner enumerated the chips, 3 looks are
 * enough against a single odd read (19. 12. 15:47 eleven chips mined 3.5 min at 1.96 TH/s) */
#define SH_CHIP_SHORT_MS  30000
#define SH_CHIP_TRIES     3
#define SH_CHIP_GAP_MS    600000 /* between two restarts (and after one, before judging) */
#define SH_CHIP_OFF_MS    30000  /* soft-off before soft-on */
#define SH_CHIP_PERIOD_MS 10000

enum sh_chip_act {
    SH_CHIP_NONE    = 0,
    SH_CHIP_RESTART = 1, /* soft-off, wait, soft-on */
    SH_CHIP_GIVE_UP = 2, /* SH_CHIP_TRIES did not help: tell the user */
    SH_CHIP_BACK    = 3, /* every chip works again after a series */
};

typedef struct sh_chip_st {
    int      n;                 /* chips of the window, 0 = no window */
    uint64_t base[SH_CHIP_MAX]; /* MW at the start of the window */
    uint64_t short_since;       /* fewer chips since, 0 = not */
    uint64_t next_ms;           /* no restart before */
    int      restarts;          /* in this series */
    int      gave_up;
    int      bad_chip; /* last chip judged dead, 1..12, 0 = fewer chips */
} sh_chip_st;

/* one look; mw = valid nonces per chip (estats MW0), chips = enumerated chips */
int sh_chip_step(sh_chip_st *st, uint64_t now_ms, int in_work, int chips, const uint64_t *mw);
/* " CHIPS[ok]" | " CHIPS[restart <n> chip <c>]" | " CHIPS[gave-up chip <c>]" (chip 0 = fewer chips) */
int sh_chip_describe(const sh_chip_st *st, char *buf, size_t cap);

/* 0.8.19 krok 95 (Libor 19. 12.: "příčina čipu 12"): what asic_miner logged about the chips since
 * its last enumeration, from the tail of miner.log: " | enum <n>[ try <k>] | crc c<chip>x<count>
 * | ri c<chip>" (chips 1..12, the worst CRC chip only); "" when the log says nothing */
int sh_chip_log_facts(const char *log, char *out, size_t cap);

#endif /* SH_CHIP_H */
