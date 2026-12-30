// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ochrana 155 W (ADR-0045): nad 155 W web varuje a odpočítává 30 s; když příkon neklesne,
 *     Nano se restartuje se stejným nastavením. Nad 175 W 3× za sebou vypne čipy Canaan hned.
 *
 * mm_miner side of the 155 W protection, every V/F tick (sh_plugin_tick):
 *   over SH_POVER_LIMIT_W -> SH_POVER_FILE gets the monotonic ms of the restart (core_miner
 *   shows the seconds left in the sh-power read), back under -> "0";
 *   over for SH_POVER_HOLD_MS -> health record (safety), SH_POVER_LAST_FILE (the page asks for a
 *   change after the restart) and SH_HEALTH_POVER_MARK (the next start is a planned one, not
 *   "unclean") on the flash, mm_system_reboot().
 * The pure logic is sh_pover_step() / sh_pover_left() in sh_tune.c (test_sh_tune.c).
 */
#include "ctrl_cmds.h"
#include "sh_health.h"
#include "sh_tune.h"

#include "mc_api_bootby.h"
#include "mm_system.h"
#include "mm_telem.h"
#include "osif.h"

#include <fcntl.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

#define SH_POVER_BOOT_SUB 0x155u /* MC_BOOTBY_SYS sub-reason in Canaan's log */

static sh_pover_state g_po;
static long long      g_written = -1; /* restart time in SH_POVER_FILE, 0 none, -1 not yet */

static long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static void file_write(long long deadline)
{
    if (deadline == g_written)
        return;
    FILE *f  = fopen(SH_POVER_FILE ".tmp", "we");
    int   ok = f && fprintf(f, "%lld\n", deadline) > 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(SH_POVER_FILE ".tmp", SH_POVER_FILE) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash power: %s not written", SH_POVER_FILE);
    else
        g_written = deadline;
}

/* on the flash before the reboot: the restart for the page, the planned start for the health */
static void flash_write(const char *path, int pout_w)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return;
    char line[40];
    int  n = snprintf(line, sizeof line, "%lld %d\n", (long long)time(NULL), pout_w);
    if (n > 0)
        (void)write(fd, line, (size_t)n);
    (void)fsync(fd);
    close(fd);
}

/* ADR-0047: the 155 W countdown runs (for the status light) */
int sh_pover_active(void)
{
    return g_written > 0;
}

/* ADR-0080 (Libor 25. 12.: "v továrním nastavení mělo zůstat") */
int sh_pout_limit(void)
{
    static long long paid_at;
    static int       seen;
    long long        now = mono_ms();
    if (sh_tune_paid()) {
        paid_at = now;
        seen    = 1;
        return SH_POUT_PAID_W;
    }
    return seen && now - paid_at < SH_POUT_GRACE_MS ? SH_POUT_PAID_W : SH_POUT_FACTORY_W;
}

void sh_pover_tick(void)
{
    mm_telem_t t;
    mm_telem_get(&t);
    long long now  = mono_ms();
    int       left = sh_pover_step(&g_po,
            sh_tune_only_temp() || sh_pout_limit() == SH_POUT_FACTORY_W ? 0 : t.pout_w,
                  (uint64_t)now); /* without the paid mode Canaan's own protection acts */
    if (left > 0) {
        if (g_written <= 0) {
            osif_log(OSIF_LOG_WARN,
                    "SolarHash power: %d W over the %d W limit – Nano restart in %d s unless it "
                    "drops",
                    t.pout_w, SH_POVER_LIMIT_W, SH_POVER_HOLD_MS / 1000);
            file_write((long long)g_po.since_ms + SH_POVER_HOLD_MS);
        }
        return;
    }
    if (left == 0) {
        if (g_written > 0)
            osif_log(OSIF_LOG_OP, "SolarHash power: back under %d W (%d W), no restart",
                    SH_POVER_LIMIT_W, t.pout_w);
        file_write(0);
        return;
    }
    char why[80];
    snprintf(why, sizeof why, "power above %d W for %d s (%d W) - restart, same settings",
            SH_POVER_LIMIT_W, SH_POVER_HOLD_MS / 1000, t.pout_w);
    osif_log(OSIF_LOG_OP, "SolarHash power: %s", why);
    sh_health_event(SH_H_SAFETY, why);
    flash_write(SH_POVER_LAST_FILE, t.pout_w);
    flash_write(SH_HEALTH_POVER_MARK, t.pout_w);
    if (mm_system_reboot(MC_BOOTBY_SYS, SH_POVER_BOOT_SUB) != 0) {
        unlink(SH_HEALTH_POVER_MARK);
        osif_log(OSIF_LOG_ERR, "SolarHash power: restart failed – next try in %d s",
                SH_POVER_HOLD_MS / 1000);
    }
}
