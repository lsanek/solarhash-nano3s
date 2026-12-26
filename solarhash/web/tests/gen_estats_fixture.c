// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware for the Avalon Nano 3S.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Vyrobí skutečnou odpověď estats z kódu SDK s daty Liborova Nana pro testy stránek.
 *
 * Writes a real `estats|all` JSON reply, produced by the SDK's own
 * mc_api_stats_(), for the web page tests. Chip values are Libor's Nano 3S
 * baseline of 15.–21. 11. 2026 (hashrate, temperature, voltage, error rate
 * per chip), board power 133.75 W, rail 3450 mV.
 */
#include <stdio.h>
#include <string.h>

#include "mc_api_estats.h"
#include "mc_api_types.h"

static const int    GHS[12]    = { 560, 549, 539, 538, 531, 551, 554, 551, 557, 532, 540, 551 };
static const int    TEMP[12]   = { 80, 87, 94, 92, 99, 95, 80, 77, 100, 95, 94, 81 };
static const int    MV[12]     = { 296, 289, 283, 283, 279, 286, 297, 293, 279, 282, 290, 295 };
static const double ERR[12]    = { 1.89, 1.96, 2.05, 3.61, 2.76, 2.04, 2.10, 2.69, 3.34, 2.30, 3.37,
       2.23 };
static const int    CF[4]      = { 396, 415, 435, 456 };
static const int    PLL[12][4] = { { 2, 10, 40, 100 }, { 4, 14, 44, 90 }, { 6, 18, 48, 80 },
       { 6, 18, 48, 80 }, { 8, 22, 52, 70 }, { 4, 14, 44, 90 }, { 2, 10, 40, 100 }, { 4, 12, 42, 94 },
       { 8, 22, 52, 70 }, { 6, 18, 48, 80 }, { 4, 14, 44, 90 }, { 2, 10, 40, 100 } };

static mc_api_stats g_s;
static char         g_buf[MC_API_REPLY_CAP];

int main(void)
{
    mc_api_telem *t   = &g_s.telem;
    double        sum = 0;

    memset(&g_s, 0, sizeof g_s);
    g_s.model       = "Nano3s";
    g_s.version     = "26112201_0759_ed715d95";
    g_s.elapsed     = 360000;
    g_s.workmode    = 2;
    g_s.max_pout    = 133;
    g_s.target_temp = 90;
    t->valid        = 1;
    t->in_work      = 1;
    t->board_n      = 1;
    t->chip_n[0]    = 12;
    t->hb_count     = 1;
    t->temp_max     = 100;
    t->temp_avg     = 90;
    t->fan_pct      = 30;
    t->ps[2]        = 27440; /* Vin mV */
    t->ps[3]        = 5;
    t->ps[5]        = 3450; /* rail mV */
    t->ps[6]        = 134;
    t->pin_mw       = 133750;
    for (int c = 0; c < 12; c++) {
        double pass = GHS[c] * 1000.0 / 0.256, fail = pass * ERR[c] / (100.0 - ERR[c]);
        t->chip_pvt_t[0][c] = (int16_t)TEMP[c];
        t->chip_pvt_v[0][c] = (uint16_t)MV[c];
        t->chip_pass[0][c]  = (uint32_t)(pass + 0.5);
        t->chip_fail[0][c]  = (uint32_t)(fail + 0.5);
        t->chip_mw[0][c]    = 100000u + (uint64_t)c * 1000u;
        for (int l = 0; l < 4; l++) {
            t->chip_cf[0][c][l]     = (uint16_t)CF[l];
            t->chip_pllcnt[0][c][l] = (uint8_t)PLL[c][l];
        }
        sum += GHS[c];
    }
    t->ghs_spd_chip = sum;
    t->ghs_mm       = sum * 1.02;
    size_t n        = mc_api_stats_(&g_s, g_buf, sizeof g_buf, 1, 0);
    fwrite(g_buf, 1, n, stdout);
    return 0;
}
