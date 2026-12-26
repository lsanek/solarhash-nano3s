// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – every plugin command can be declared and read on the open API.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test, že se do tabulky SDK vejdou všechny naše příkazy a jdou číst i bez hesla (port 4028).
 */
#include "api_plugin_cmds.h"
#include "mc_api_setter.h"

#include "osif.h"

#include <stdio.h>

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        int ok_ = !!(cond); \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        if (!ok_) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}

/* the declarations the SDK makes itself on the Nano 3S (app/core_ascset.c) */
static const char *const g_sdk[] = { "workmode", "worklevel", "work_mode_lvl", "loop" };

static void one(const char *name, unsigned flags, const char *help_before)
{
    char req[96];
    snprintf(req, sizeof req, "{\"command\":\"ascset\",\"parameter\":\"0,%s\"}", name);
    CHECK(mc_api_setter_declare(name, flags, help_before, mc_api_setter_always_reads) == 0,
            "%s: fits the table of declarations", name);
    CHECK(mc_api_setter_reads(req), "%s: read without a password", name);
}

#define ONE(name, fn, need_op, flags, help_before, reads) one(name, flags, help_before);

int main(void)
{
    for (size_t i = 0; i < sizeof g_sdk / sizeof g_sdk[0]; i++)
        one(g_sdk[i], 0, NULL);
    API_PLUGIN_SETTERS(ONE)
    printf("test_sh_reads: %d FAIL\n", g_fail);
    return g_fail != 0;
}
