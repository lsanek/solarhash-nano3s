/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – every message of the plugin is also kept in
 * the black box (krok 231, ADR-0097). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Každá hláška SolarHash (co se stalo, co Nano udělalo a proč) jde do logu a zároveň do černé
 *     skříňky. Stačí tenhle soubor vložit za ostatní hlavičky, volání osif_log se nemění.
 */
#ifndef SH_LOG_H
#define SH_LOG_H

#include "osif.h"

#include <stdarg.h>
#include <stdio.h>

/* sh_diary.c; weak: a host test without the diary only logs */
void sh_diary_note(const char *text) __attribute__((weak));

static inline __attribute__((format(printf, 2, 3))) void sh_log(osif_loglvl_t lvl, const char *fmt,
        ...)
{
    char    t[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    osif_log(lvl, "%s", t);
    if (sh_diary_note) /* krok 232: the debug ones too */
        sh_diary_note(t);
}

#define osif_log(...) sh_log(__VA_ARGS__)

#endif /* SH_LOG_H */
