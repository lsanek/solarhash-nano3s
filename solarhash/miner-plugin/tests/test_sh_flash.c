// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – unit test of sh-flash (krok 240, ADR-0102).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test čtení opotřebení paměti z napodobené složky jádra.
 */
#include "api_plugin_cmds.h"
#include "sh_flash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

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

static void put(const char *dev, const char *name, const char *text)
{
    char p[512];
    mkdir(SH_FLASH_SYS, 0755);
    snprintf(p, sizeof p, "%s/%s", SH_FLASH_SYS, dev);
    mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/%s/%s", SH_FLASH_SYS, dev, name);
    FILE *f = fopen(p, "w");
    if (!f) {
        perror(p);
        exit(2);
    }
    fputs(text, f);
    fclose(f);
}

static const char *ask(const char *args, mc_set_result want)
{
    static char   msg[112];
    mc_set_result r = sh_flash_setter(0, args, NULL, msg, sizeof msg, NULL);
    return r == want ? msg : "wrong result";
}

int main(void)
{
    printf("== sh-flash\n");
    CHECK(!strcmp(ask(NULL, MC_SET_INFO), "FLASH[-]"), "no counters of the kernel: not known");
    put("ubi0", "max_ec", "7\n");
    put("ubi0", "bad_peb_count", "0\n");
    put("ubi0", "ro_mode", "0\n");
    put("ubi1", "max_ec", "5\n");
    put("ubi1", "bad_peb_count", "1\n");
    put("ubi2", "max_ec", "431\n");
    put("ubi2", "bad_peb_count", "2\n");
    put("ubi2_0", "max_ec", "99999\n");
    put("ubi2_0", "bad_peb_count", "50\n");
    CHECK(!strcmp(ask("", MC_SET_INFO), "FLASH[ec 431 life 60000 bad 3 ro 0]"),
            "the most used block of all partitions, all bad blocks, no volumes: %s",
            ask("", MC_SET_INFO));
    put("ubi2", "ro_mode", "1\n");
    CHECK(strstr(ask("", MC_SET_INFO), " ro 1]"), "the kernel stopped writing");
    put("ubi2", "max_ec", "rubbish\n");
    CHECK(!strncmp(ask("", MC_SET_INFO), "FLASH[ec 7 ", 11), "an unreadable counter is left out");
    CHECK(strstr(ask("clear", MC_SET_ERR_ARG), "only reads"), "nothing can be set");
    printf("test_sh_flash: %d FAIL\n", g_fail);
    return g_fail != 0;
}
