// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: sh-power: příkon Nana v mW (bez zaokrouhlení na celé W) pro výpočet J/TH.
 *
 * sh-power: the board input power without the whole-watt rounding of
 * estats PS[6]. The INA226 input meter resolves 1.25 mV and 0.37 mA; the
 * SDK keeps the voltage in mV and the current in mA and rounds only the
 * published watts. Efficiency work (J/TH per setting) needs the mW.
 *
 * Reply Msg: "PMW[<mW>] VIN[<mV>] GHSspd[<GH/s>] JTH[<J/TH>] POVER[<s>]"
 *   PMW    input power, mW; 0 when no fresh reading
 *   VIN    input voltage, mV; 0 when no fresh reading
 *   GHSspd speed-log hashrate of the chips, GH/s
 *   JTH    PMW / GHSspd in J/TH, 0.000 when either is 0
 *   POVER  ADR-0045: seconds to the 155 W restart (sh_pover_mm.c, SH_POVER_FILE), 0 none
 *   PLAST  ADR-0045: the last 155 W restart "<unix s> <W>" (SH_POVER_LAST_FILE), only when one was
 */
#include "api_plugin_cmds.h"
#include "sh_quiet.h"
#include "sh_tune.h"

#include <stdio.h>
#include <time.h>

/* ADR-0045: the last 155 W restart -> " PLAST[<unix s> <W>]", "" none */
static void pover_last(char *out, size_t cap)
{
    out[0]  = '\0';
    FILE *f = fopen(SH_POVER_LAST_FILE, "re");
    if (!f)
        return;
    long long t = 0;
    int       w = 0;
    if (fscanf(f, "%lld %d", &t, &w) == 2 && t > 0 && w > 0)
        snprintf(out, cap, " PLAST[%lld %d]", t, w);
    fclose(f);
}

/* ADR-0045: seconds to the 155 W restart that mm_miner counts down, 0 none */
static int pover_left(void)
{
    FILE *f = fopen(SH_POVER_FILE, "re");
    if (!f)
        return 0;
    long long deadline = 0;
    if (fscanf(f, "%lld", &deadline) != 1)
        deadline = 0;
    fclose(f);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return sh_pover_left(deadline, (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000);
}

int sh_power_reads(const char *args)
{
    (void)args;
    return 1;
}

mc_set_result sh_power_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    (void)args;
    (void)ctx;
    if (!s || !msg || !msgcap)
        return MC_SET_ERR_ARG;

    int    pmw = s->telem.pin_mw > 0 ? s->telem.pin_mw : 0;
    int    vin = pmw ? s->telem.ps[2] : 0;
    double ghs = s->telem.ghs_spd_chip > 0.0 ? s->telem.ghs_spd_chip : 0.0;
    /* W / (TH/s) = (mW / 1000) / (GH/s / 1000) = mW / GH/s */
    double jth = (pmw && ghs > 0.0) ? (double)pmw / ghs : 0.0;

    char last[40];
    pover_last(last, sizeof last);
    snprintf(msg, msgcap, "PMW[%d] VIN[%d] GHSspd[%.2f] JTH[%.3f] POVER[%d]%s", pmw, vin, ghs, jth,
            pover_left(), last);
    sh_read_quiet(); /* 0.7.3: a read, not an operator event */
    return MC_SET_INFO;
}
