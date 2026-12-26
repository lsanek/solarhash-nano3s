/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ovládání z aplikace v telefonu: přepínač a seznam příkazů, které smí po domácí síti.
 *
 * ADR-0061. The factory firmware takes "ascset" on TCP 4028 without a password and the phone app
 * (and Home Assistant) steers the miner that way; the Canaan SDK made 4028 read-only ("the app
 * cannot manage the miner", docs/HOWTO-NANO3S.md). Switched on by the user on the page (login),
 * 4028 takes again the few everyday settings below. Never the pools, the Boost, the profiles or
 * anything else of sh-*.
 *   ascset 0,sh-app            APP[on|off] SEEN[<name> ...]   what 4028 refused, newest last
 *                              PW[factory] between them: the web still has the factory password
 *                              (only for the page after a login, ADR-0076)
 *   ascset 0,sh-app,on | off
 *   ascset 0,sh-app,restore-activation   the activation from the backup of this Nano (ADR-0066);
 *                                        only after login, never on 4028
 */
#ifndef SH_APP_H
#define SH_APP_H

#include <stddef.h>

#ifndef SH_APP_FILE
#define SH_APP_FILE "/data/userconfig/sh_app.on"
#endif
/* the factory password of the web as systemcfg.ini keeps it: SHA-256 of "admin" */
#define SH_APP_FACTORY_PASS "8c6976e5b5410415bde908bd4dee15dfb167a9c873fc4bb8a81f6f2ab448a918"
#define SH_APP_TRY_MAX      5      /* wrong passwords on 4028 (ADR-0076), as on the web */
#define SH_APP_TRY_MS       60000u /* counted within, and then refused for */
#define SH_APP_SEEN         6
#define SH_APP_NAME_CAP     16

/* a setting that 4028 would refuse (mc_api_setter.c); 1 = take it */
int sh_app_allows(const char *subcmd);
/* what became of a setting; counts the wrong passwords that came over 4028 */
void sh_app_result(const char *subcmd, int result);

#endif /* SH_APP_H */
