// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – "sh-flash" (krok 240, ADR-0102).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Opotřebení paměti Nana (jen čte): kolikrát byl smazán nejpoužívanější blok a kolik je vadných.
 *
 * Linux counts the erases of every block of the SPI NAND itself (UBI) and shows the highest one
 * in sysfs. Nothing is written, not even a counter of ours.
 *
 *   ascset 0,sh-flash    "FLASH[ec <n> life <n> bad <n> ro <0|1>]", "FLASH[-]" not known
 */
#include "sh_flash.h"
#include "api_plugin_cmds.h"
#include "sh_quiet.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>

/* one number of a sysfs file, -1 none */
static long num(const char *dir, const char *dev, const char *name)
{
    char path[256];
    long v = -1;
    if ((size_t)snprintf(path, sizeof path, "%s/%s/%s", dir, dev, name) >= sizeof path)
        return -1;
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    if (fscanf(f, "%ld", &v) != 1 || v < 0)
        v = -1;
    fclose(f);
    return v;
}

int sh_flash_read(const char *dir, sh_flash *out)
{
    memset(out, 0, sizeof *out);
    out->ec = -1;
    DIR *d  = opendir(dir);
    if (!d)
        return -1;
    struct dirent *e;
    while ((e = readdir(d))) {
        unsigned n;
        char     rest;
        /* "ubi0" is a device, "ubi0_0" its volume */
        if (sscanf(e->d_name, "ubi%u%c", &n, &rest) != 1)
            continue;
        long ec = num(dir, e->d_name, "max_ec"), bad = num(dir, e->d_name, "bad_peb_count");
        if (ec > out->ec)
            out->ec = ec;
        if (bad > 0)
            out->bad += bad;
        if (num(dir, e->d_name, "ro_mode") > 0)
            out->ro = 1;
    }
    closedir(d);
    return out->ec < 0 ? -1 : 0;
}

int sh_flash_reads(const char *args)
{
    return !args || !*args;
}

mc_set_result sh_flash_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    if (!sh_flash_reads(args)) {
        snprintf(msg, msgcap, "sh-flash: only reads");
        return MC_SET_ERR_ARG;
    }
    sh_flash f;
    if (sh_flash_read(SH_FLASH_SYS, &f) != 0)
        snprintf(msg, msgcap, "FLASH[-]");
    else
        snprintf(msg, msgcap, "FLASH[ec %ld life %d bad %ld ro %d]", f.ec, SH_FLASH_LIFE, f.bad,
                f.ro);
    sh_read_quiet(); /* a read, not an operator event */
    return MC_SET_INFO;
}
