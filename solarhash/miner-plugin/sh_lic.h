/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the paid mode (0.8.32, ADR-0054).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Placený režim: cena, čtení faktury z Lightning, ověření platby a které povely jsou placené.
 *
 * The license server on solarhash.cz (license-server/nano-license.cjs) asks the author's
 * lightning address for an invoice for this chip, the page shows it as a QR code and the Nano
 * polls the verify link of the invoice (LUD-21) over TLS. Once paid, the server signs a license
 * for this chip number (Ed25519); only a license with the server's signature unlocks for good.
 * While the server cannot be reached, a paid invoice unlocks for SH_LIC_TEMP_S. It keeps
 * ordinary users out, not somebody who builds a firmware of their own.
 */
#ifndef SH_LIC_H
#define SH_LIC_H

#include <stddef.h>
#include <stdint.h>

#include "sh_tune.h"

#define SH_LIC_MIN_SATS 5000u
#define SH_LIC_MAX_SATS 1000000u       /* a typing error must not ask for a fortune */
#define SH_LIC_HOST     "coinos.io"    /* where an invoice is checked */
#define SH_LIC_SERVER   "solarhash.cz" /* invoices and signed licenses */
#define SH_LIC_BASE     "/nano-license/v1"
#define SH_LIC_TEMP_S   86400 /* paid, no license yet: unlocked this long, once per payment */
#define SH_LIC_PR_CAP   1200  /* a bolt11 invoice */
#define SH_LIC_PATH_CAP 192   /* a path on SH_LIC_HOST */

/* what was paid: kept on the flash, survives an OTA */
#ifndef SH_LIC_PAID_FILE
#define SH_LIC_PAID_FILE "/data/userconfig/sh_lic_paid"
#endif
/* the invoices waiting for their payment, newest first, "<sats> <verify path> <bolt11>" */
#ifndef SH_LIC_PENDING_FILE
#define SH_LIC_PENDING_FILE "/data/userconfig/sh_lic_pending"
#endif
/* what the page shows (POST /runlog "sh-lic.json") */
#ifndef SH_LIC_FILE
#define SH_LIC_FILE "/tmp/sh_lic.json"
#endif

#define SH_LIC_KEEP 4 /* invoices remembered: a code paid late still counts */

typedef struct sh_lic_invoice {
    uint8_t  hash[32]; /* payment hash */
    uint64_t msat;     /* amount */
    uint32_t created;  /* unix time */
    uint32_t expiry;   /* seconds from created */
} sh_lic_invoice;

/* a mainnet bolt11 invoice with an amount; 0 ok, -1 not one (checksum included) */
int sh_lic_bolt11(const char *pr, sh_lic_invoice *out);

void sh_lic_sha256(const void *data, size_t n, uint8_t out[32]);
/* 1 when the hex preimage hashes to the payment hash */
int sh_lic_preimage_ok(const char *hex, const uint8_t hash[32]);

/* a member of the top object of a JSON text: 0 ok, -1 missing, another type or too long */
int sh_lic_json_str(const char *json, const char *key, char *out, size_t cap);
int sh_lic_json_bool(const char *json, const char *key); /* 1, 0, -1 none */

/* "https://coinos.io/<path>" -> "/<path>"; -1 for any other host or an odd character */
int sh_lic_url_path(const char *url, char *path, size_t cap);

enum {
    SH_LIC_ARG_BAD  = -1,
    SH_LIC_ARG_READ = 0,
    SH_LIC_ARG_BUY,
    SH_LIC_ARG_CANCEL,
    SH_LIC_ARG_RESTORE
};
/* "" read, "buy-<sats>" SH_LIC_MIN_SATS..SH_LIC_MAX_SATS, "cancel", "restore" */
int sh_lic_args(const char *args, uint32_t *sats);

/* 1: this sh-tune command needs the paid mode (manual tuning and tuning chip by chip). Going
 * back, stopping, the Boost search and what was stored before stay free. */
int sh_lic_paid_cmd(const sh_tune_req *r);

/* core_miner (sh_lic_core.c) */
int  sh_lic_unlocked(void);
void sh_lic_core_start(void);

#endif /* SH_LIC_H */
