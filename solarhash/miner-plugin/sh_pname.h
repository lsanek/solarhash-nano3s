/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – long profile names (0.8.14, krok 76).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Dlouhá jména profilů (až 60 znaků) v souboru, který píše core_miner; profil v mm_miner
 *     si nechá krátké jméno do 32 bajtů (pevná zpráva Canaanu core → mm má 48 bajtů).
 *
 * Libor 18. 12. 20:03: "delší písmo v uložení profilu, je tam omezení na několik znaků a nestačí
 * mi popsat celý profil" -> up to 60 characters. The name of a profile travels from core_miner to
 * mm_miner inside Canaan's fixed 48-byte control message (sh_tune_req, 32 bytes of name), so the
 * long name lives beside it, kept by core_miner like the pool list (ADR-0036):
 *   ascset 0,sh-pname,set-<l|m|h|b><1..5>-<hex UTF-8>   the long name of a place
 *   ascset 0,sh-pname,del-<l|m|h|b><1..5>               no long name (the short one shows)
 *   ascset 0,sh-pname                                   read: PNAMES[<count>]
 * ADR-0067 (krok 176): a tuned one under a profile has a name of its own:
 *   ascset 0,sh-pname,set-<l|m|h|b><1..5>t<1..5>-<hex>  the name of a tuned one
 *   ascset 0,sh-pname,del-<l|m|h|b><1..5>t<1..5>        no name ("Laděný" shows)
 *   ascset 0,sh-pname,del-<l|m|h|b><1..5>t              none of the tuned ones of the place
 * The page reads SH_PNAME_FILE as "sh-pnames.json": {"v":1,"n":{"b2":"…","l1":"…","b2t1":"…"}}.
 */
#ifndef SH_PNAME_H
#define SH_PNAME_H

#include <stddef.h>

#ifndef SH_PNAME_FILE
#define SH_PNAME_FILE "/data/userconfig/sh_pnames.json"
#endif
#define SH_PNAME_CHARS    60
#define SH_PNAME_BYTES    (SH_PNAME_CHARS * 4) /* UTF-8, at most 4 bytes a character */
#define SH_PNAME_SETS     4                    /* l, m, h, b = ADR-0046 sets 0..3 */
#define SH_PNAME_SLOTS    5
#define SH_PNAME_TUNED    5 /* = SH_TUNE_TUNED_MAX */
#define SH_PNAME_PLACES   (SH_PNAME_SETS * SH_PNAME_SLOTS)
#define SH_PNAME_N        (SH_PNAME_PLACES * (1 + SH_PNAME_TUNED)) /* the places, then their tuned ones */
#define SH_PNAME_JSON_CAP (32 + SH_PNAME_N * (10 + 2 * SH_PNAME_BYTES))

typedef struct sh_pname_list {
    char n[SH_PNAME_N][SH_PNAME_BYTES + 1]; /* "" none */
} sh_pname_list;

enum { SH_PNAME_READ = 0, SH_PNAME_SET = 1, SH_PNAME_DEL = 2, SH_PNAME_DELT = 3 };
/* -> SH_PNAME_..; *idx = place = set * 5 + slot - 1; a tuned one 20 + place * 5 + its number - 1;
 * DELT: the first tuned one of the place; name decoded and checked; -1 refused */
int sh_pname_args(const char *args, int *idx, char *name, size_t cap);
/* valid UTF-8, 1..60 characters, no control character */
int  sh_pname_ok(const char *name);
void sh_pname_id(int idx, char *out, size_t cap); /* "b2", "b2t1" */
int  sh_pname_json(const sh_pname_list *l, char *buf, size_t cap);
int  sh_pname_parse(const char *json, sh_pname_list *l); /* 0 ok, -1 junk (list empty) */
int  sh_pname_count(const sh_pname_list *l);

#endif /* SH_PNAME_H */
