/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – wear of the flash (krok 240, ADR-0102).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Opotřebení paměti Nana z počítadel jádra.
 */
#ifndef SH_FLASH_H
#define SH_FLASH_H

#ifndef SH_FLASH_SYS
#define SH_FLASH_SYS "/sys/class/ubi"
#endif
/* Erases one block is made for. The kernel patches of the SDK name the Winbond W25N02KW: its
 * datasheet says 100 000, a distributor 60 000; the lower one shows rather more wear than less. */
#define SH_FLASH_LIFE 60000

typedef struct sh_flash {
    long ec;  /* erases of the most used block of all partitions, -1 not known */
    long bad; /* bad blocks; a few from the factory are normal */
    int  ro;  /* 1: the kernel stopped writing after an error */
} sh_flash;

int sh_flash_read(const char *dir, sh_flash *out); /* 0, -1 not known */

#endif /* SH_FLASH_H */
