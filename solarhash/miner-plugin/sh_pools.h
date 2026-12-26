/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the list of pools kept in the Nano (0.8.9,
 * ADR-0036). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Seznam poolů v Nanu (až 8): stránka z něj vybere hlavní a dva záložní pro Canaan
 *     (pool1..3); tady je jen čistá logika – příkaz, kontrola polí, soubor JSON.
 *
 * The Canaan firmware keeps 3 pools (main + 2 backups, POST /api/v1/pools). Libor wants more to
 * choose from (11. 12. 2026), so the list lives in SH_POOLS_FILE, written by core_miner on
 *   ascset 0,sh-pools,set-<1..8>-<hex url>-<hex worker>-<hex password>
 *   ascset 0,sh-pools,del-<1..8>
 *   ascset 0,sh-pools                read: POOLS[<entries>]
 * and handed to the page as "sh-pools.json" (POST /runlog, login). Fields travel as hex of their
 * bytes; the same rules as the Canaan pool form: stratum+tcp:// (0.10.0: or V2), no , ' " < > \ nor spaces.
 */
#ifndef SH_POOLS_H
#define SH_POOLS_H

#include <stddef.h>

#define SH_POOLS_MAX      8
#define SH_POOLS_URL_MAX  256
#define SH_POOLS_USER_MAX 128
#define SH_POOLS_PASS_MAX 128
#define SH_POOLS_JSON_CAP 4800

#ifndef SH_POOLS_FILE
#define SH_POOLS_FILE "/data/userconfig/sh_pools.json"
#endif

typedef struct sh_pool_ent {
    char url[SH_POOLS_URL_MAX + 1]; /* "" = empty place */
    char user[SH_POOLS_USER_MAX + 1];
    char pass[SH_POOLS_PASS_MAX + 1];
} sh_pool_ent;

enum { SH_POOLS_READ = 0, SH_POOLS_SET = 1, SH_POOLS_DEL = 2 };

/* a field: 1..max printable ASCII characters, none of , ' " < > \ and no space */
int sh_pools_field_ok(const char *s, size_t max);
/* the whole entry: stratum+tcp:// address or a Stratum V2 one (sh_sv2.h), worker, password */
int sh_pools_ent_ok(const sh_pool_ent *e);
/* args -> *op, *idx (1..SH_POOLS_MAX), *e (for set); 0 ok, -1 refused */
int sh_pools_parse_args(const char *args, int *op, int *idx, sh_pool_ent *e);
/* {"v":1,"p":[{"url":"..","user":"..","pass":".."}|null x8]}\n; 0 ok */
int sh_pools_json(const sh_pool_ent *list, char *buf, size_t cap);
/* the inverse (missing / garbage: every place empty); 0 ok, -1 garbage */
int sh_pools_parse(const char *text, sh_pool_ent *list);
/* entries in use */
int sh_pools_count(const sh_pool_ent *list);

#endif /* SH_POOLS_H */
