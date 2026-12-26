/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – health record (0.7.3, ADR-0021).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Záznam o zdraví Nana na flash: starty, nečekané konce, opravy čipů a Wi-Fi, pojistky –
 *     počty dnes a celkem, poslední čas a důvod. Zapisuje se jen při události.
 *
 * Libor 4. 12. 13:37: "potřebuji informace o stavu mineru, aby se sám mohl opravit, když na
 * něco narazí". The repairs (chip watchdog, Wi-Fi watchdog, safeties) worked on live values
 * only and forgot everything at a restart: a chip that three restarts did not bring back got
 * three more after every reboot, nobody saw how often the dongle was reset.
 *
 * One small text file on the data partition, rewritten (tmp + fsync + rename) only when an
 * event happens – a few times a day, never on a timer. mm_miner (Wi-Fi, safeties, start) and
 * core_miner (chips, the page) both write it: an flock on a lock file in RAM keeps them apart.
 * The repairs read it back: the chip watchdog stops after SH_HEALTH_CHIP_DAY restarts a day,
 * also across restarts of the Nano (sh_chip_core.c); "sh-health clear" (page) starts anew.
 */
#ifndef SH_HEALTH_H
#define SH_HEALTH_H

#include <stddef.h>
#include <time.h>

#ifndef SH_HEALTH_FILE
#define SH_HEALTH_FILE "/data/userconfig/sh_health.txt"
#endif
#ifndef SH_HEALTH_LOCK
#define SH_HEALTH_LOCK "/tmp/sh_health.lock" /* RAM: the lock never wears the flash */
#endif
/* exists while mm_miner runs; removed by avalon-miner.init stop (also on reboot, rc 0/6) –
 * found at the start: the last run ended without a stop (power cut, crash, hard reset) */
#ifndef SH_HEALTH_RUNNING
#define SH_HEALTH_RUNNING "/data/userconfig/sh_running"
#endif
/* ADR-0045: written before the 155 W restart, removed at the start: that start was planned */
#ifndef SH_HEALTH_POVER_MARK
#define SH_HEALTH_POVER_MARK "/data/userconfig/sh_pover_boot"
#endif
#define SH_HEALTH_CHIP_DAY 12 /* chip restarts a day, at most (4 series of the watchdog) */
#define SH_HEALTH_DETAIL   80 /* bytes of the last reason kept */

enum sh_health_kind {
    SH_H_START = 0, /* mm_miner started */
    SH_H_UNCLEAN,   /* ... and the run before it ended without a stop */
    SH_H_CHIP,      /* the chip watchdog restarted the mining */
    SH_H_CHIP_GAVE, /* ... and gave up */
    SH_H_WIFI,      /* the Wi-Fi watchdog power-cycled / reset the dongle */
    SH_H_WIFI_BOOT, /* ... and rebooted the Nano */
    SH_H_SAFETY,    /* a power or temperature safety gave the factory behaviour back */
    SH_H_KINDS
};

typedef struct sh_health_ent {
    long total;
    long day;   /* local date of "today", YYYYMMDD, 0 none */
    long today; /* events on that date */
    long last;  /* unix time of the last one, 0 none */
    char detail[SH_HEALTH_DETAIL];
} sh_health_ent;

typedef struct sh_health {
    sh_health_ent e[SH_H_KINDS];
} sh_health;

const char *sh_health_kind_name(int kind); /* "start", "unclean", "chip", ... */

/* ---- pure (host tests) ---- */
long sh_health_date(time_t t); /* local YYYYMMDD */
void sh_health_parse(const char *text, sh_health *h);
int  sh_health_format(const sh_health *h, char *buf, size_t cap); /* 0, -1 too small */
void sh_health_add(sh_health *h, int kind, const char *detail, time_t now);
long sh_health_today(const sh_health *h, int kind, time_t now);
/* " HEALTH[start 5 unclean 1 chip 0/3 gave 0/0 wifi 2/7 boot 0/0 safety 0/1] LAST[chip <unix>
 * <detail>|-]..." – today / total per kind, then the last event of each kind that had one */
int sh_health_describe(const sh_health *h, time_t now, char *buf, size_t cap);
/* 0.8.1 (ADR-0030): what the setter answer really carries. mc_api_setter.c finish() puts
 * "ASC 0 set info: " (16 bytes) before the reason and the whole Msg has 128 bytes
 * (MC_API_SET_REASON_CAP): 127 - 16 = 111 characters + the end. 0.7.5 counted 128 for the
 * reason alone and the last " LAST[..]" lost its "]" (OTA 0.8.0, 11. 12.). */
#define SH_HEALTH_REPLY_CAP (128 - 16)

/* ---- the file (both processes) ---- */
int  sh_health_load(sh_health *h);                  /* 0, -1 (then *h empty) */
int  sh_health_event(int kind, const char *detail); /* add one and write; 0 written */
long sh_health_count_today(int kind);               /* -1 unreadable */
int  sh_health_clear(void);                         /* every count back to 0; 0 written */
/* mm_miner start: SH_H_UNCLEAN when SH_HEALTH_RUNNING is still there, SH_H_START, then the
 * running mark; once per process. 0.7.4: the Nano has no clock of its own, it starts at
 * 1. 1. 1970 until the network time arrives – the two lines wait for a clock after
 * SH_HEALTH_CLOCK_OK (4. 12.: the start of the 0.7.3 OTA was written as 1970 and did not count
 * as today). The running mark is set at once; with no network time within
 * SH_HEALTH_CLOCK_WAIT_S the lines are written with the clock there is. */
#define SH_HEALTH_CLOCK_OK     1767225600L /* 1. 1. 2026 00:00 UTC */
#define SH_HEALTH_CLOCK_WAIT_S 900L        /* 15 min after the first call */
void sh_health_boot(void);
/* 0.8.4 (ADR-0033): the boot reason of mm_miner (g_bootby_reason, MC_BOOTBY_*). A restart the
 * firmware itself did – web or API reboot, firmware update – ends the run without the init stop
 * (mm_system_reboot calls reboot() directly), so the running mark is still there; it is then
 * recorded as a start with its reason, not as an end without a stop (11. 12.: every OTA counted
 * as "unclean"). Values as mc_api_bootby.h; set before the first sh_health_boot(). */
#define SH_BOOTBY_WEB     0x02
#define SH_BOOTBY_API     0x03
#define SH_BOOTBY_UPGRADE 0x0D
void sh_health_boot_reason(unsigned reason);
/* the same with the clocks given (host tests): now = wall clock, mono_s = seconds on a clock
 * that runs from the start of the process; returns 1 once the lines are written */
int sh_health_boot_at(time_t now, long mono_s);

#endif /* SH_HEALTH_H */
