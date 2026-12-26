// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the status light in mm_miner (0.8.14,
 * ADR-0047). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Kreslí stavové světlo do LED z vlákna LED Canaanu: stav od core_miner, odpočet 155 W hned,
 *     zhasnutí v nastaveném čase, žlutý pás při nahrávání firmwaru; v Tmě nic, nic se neukládá.
 */
#include "ctrl_plugin_cmds.h"
#include "sh_light.h"
#include "sh_sound.h"

#include "osif.h"

#include <stdatomic.h>
#include <stdio.h>
#include <time.h>

#define SH_LIGHT_READ_MS 500 /* SH_LIGHT_FILE read at most this often (the LED thread: 20 ms) */

/* the LED thread is the only caller: no lock */
static uint64_t g_read_at;
static int      g_state, g_on = 1, g_dark, g_exc;

static void read_state(void)
{
    char      line[96] = "";
    int       st = 0, on = 1, dark = 0, exc = 0;
    long long t = 0;
    FILE     *f = fopen(SH_LIGHT_FILE, "re");
    if (f) {
        if (!fgets(line, sizeof line, f))
            line[0] = '\0';
        fclose(f);
    }
    long long now = (long long)time(NULL);
    if (sh_light_parse(line, &st, &on, &dark, &exc, &t) != 0)
        st = 0, on = 1, dark = 0, exc = 0; /* no state yet: the 155 W countdown still shows */
    else if (t > now + SH_LIGHT_STALE_S || now - t > SH_LIGHT_STALE_S)
        st = 0; /* core_miner does not write it any more: its state is not true now */
    g_state = st;
    g_on    = on;
    g_dark  = dark;
    g_exc   = exc;
}

/* 0.8.15: the firmware upload (mm_ota.c thread) -> the LED thread */
static _Atomic int      g_ota_pct = -1;
static _Atomic uint64_t g_ota_at;

void sh_light_ota(int percent)
{
    atomic_store(&g_ota_at, osif_now_ms());
    atomic_store(&g_ota_pct, percent < 0 ? -1 : percent > 100 ? 100 : percent);
}

int sh_light_frame(uint64_t now_ms, uint8_t ledmode, uint32_t *frame, int n)
{
    sh_sound_step(now_ms, sh_pover_active()); /* krok 91: the sounds ride on the LED thread */
    int ota = atomic_load(&g_ota_pct);
    if (ota >= 0 && ota < 100 && now_ms - atomic_load(&g_ota_at) > SH_LIGHT_OTA_STALE_MS)
        atomic_store(&g_ota_pct, ota = -1); /* the upload stopped without an end */
    if (ota >= 0 && !ledmode) /* over every state and the dark hours; Tma stays dark */
        return sh_light_ota_frame(ota, now_ms, frame, n);
    if (!g_read_at || now_ms - g_read_at >= SH_LIGHT_READ_MS || now_ms < g_read_at) {
        g_read_at = now_ms ? now_ms : 1;
        read_state();
    }
    if (ledmode) /* dark mode is dark (Libor 18. 12.) */
        return 0;
    return sh_light_draw(g_state, g_on, g_dark, g_exc, sh_pover_active(), now_ms, frame, n);
}

/* called on every V/F tick: it only makes the linker take this file into mm_miner (the hook in
 * mm_led.c is weak and would not pull it from the plugin library by itself) */
void sh_light_tick(void)
{
}

/* back to a fresh start (host tests) */
void sh_light_mm_reset(void)
{
    g_read_at = 0;
    g_state   = 0;
    g_on      = 1;
    g_dark    = 0;
    g_exc     = 0;
    atomic_store(&g_ota_pct, -1);
}
