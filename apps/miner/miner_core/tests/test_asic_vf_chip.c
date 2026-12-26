// SPDX-License-Identifier: MIT
/*
 * Copyright (c) 2026, Canaan Creative Co., Ltd. (harness); SolarHash test, Libor Šaněk
 *
 * For the licensing terms, see the LICENSE file (MIT License).
 *
 * NO WARRANTY. The Software is provided "AS IS", without warranty of any kind, express or
 * implied, including but not limited to the warranties of merchantability, fitness for a
 * particular purpose and non-infringement. In no event shall the authors or copyright
 * holders be liable for any claim, damages or other liability arising from, out of or in
 * connection with the Software or the use or other dealings in the Software.
 */

#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "osif.h"
#include "boardconf.h"
#include "miner_ipc.h"

#include "../../tests/include/tst_check.h"

extern int stub_pll_freq_n, stub_pll_commit_n; /* Stub a3197s_set_freq() calls and PLL commits */
/* correct_freq() of the base point at the last set_freq, the first commit and the last commit */
extern uint32_t stub_pll_last_base, stub_pll_commit_base_first, stub_pll_commit_base_last;
extern int      stub_pll_commit_by_board[]; /* Stub PLL commits per board */
extern int      stub_seq_n;                 /* Stub PLL commits, including those not logged */
extern uint16_t stub_seq_chip[];            /* Chip address of each logged stub PLL commit */
extern uint32_t stub_seq_base[];            /* Base frequency of each logged stub PLL commit */

static uint64_t tst_now_ms; /* Simulated clock returned by osif_now_ms(), ms */

static uint64_t tst_slept_ms; /* Total time slept, ms */

int fan_dev_get_rpm(int fan)
{
    (void)fan;
    return 0;
}

osif_status_t osif_ipc_init(osif_ipc_t **h, osif_ipc_recv_cb cb, const char *path, int is_server)
{
    (void)cb;
    (void)path;
    (void)is_server;
    if (h)
        *h = NULL;
    return OSIF_OK;
}
void osif_ipc_deinit(osif_ipc_t *h)
{
    (void)h;
}
osif_status_t osif_ipc_send(osif_ipc_t *h, uint32_t type, const void *data, int len)
{
    (void)h;
    (void)type;
    (void)data;
    (void)len;
    return OSIF_OK;
}
osif_status_t osif_lock_create(osif_lock_t **l)
{
    if (l)
        *l = NULL;
    return OSIF_OK;
}
void osif_lock_acquire(osif_lock_t *l)
{
    (void)l;
}
void osif_lock_release(osif_lock_t *l)
{
    (void)l;
}
uint64_t osif_now_ms(void)
{
    return tst_now_ms;
}
void osif_sleep_ms(uint32_t ms)
{
    tst_slept_ms += ms;
}
void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}

#define main asic_miner_main_unused
#include "asic_miner_tu.h"
#undef main


/*
 * SolarHash (ADR-0012): MSG_ASIC_VF_CHIP gives single chips their own PLL points.
 * Checks: stock behaviour without offsets (one broadcast commit), one commit per chip
 * with an offset after the broadcast, offsets clamped, reprogram on a change of the
 * offsets alone, back to broadcast when all are 0, offsets survive a new base frequency.
 */
static void reset_counters(void)
{
    stub_pll_freq_n = stub_pll_commit_n = stub_seq_n = 0;
    stub_pll_last_base = stub_pll_commit_base_first = stub_pll_commit_base_last = 0;
    for (int b = 0; b < HBOARD_COUNT; b++)
        stub_pll_commit_by_board[b] = 0;
}

static void arm(uint16_t base)
{
    for (int b = 0; b < HBOARD_COUNT; b++) {
        g_bd[b].chips_n = (int)MINER_MAX_CHIPS;
        memset(g_bd[b].cmd_pts, 0, sizeof g_bd[b].cmd_pts);
        memset(g_bd[b].cmd_off, 0, sizeof g_bd[b].cmd_off);
        memset(g_bd[b].chip_off, 0, sizeof g_bd[b].chip_off);
        g_bd[b].ri_sta = 1;
    }
    for (int i = 0; i < ASIC_PLL_POINTS; i++)
        g_pll_freq[i] = (uint16_t)(base + 20 * i);
    g_bd[0].pll_pending = 1;
    set_asic_freq(0);
    reset_counters();
}

static void send_off(const int16_t *off)
{
    mc_asic_vf_chip v;
    memset(&v, 0, sizeof v);
    v.board = 0;
    for (int i = 0; i < MINER_MAX_CHIPS; i++)
        v.off_mhz[i] = off ? off[i] : 0;
    ipc_cb(MSG_ASIC_VF_CHIP, &v, (int)sizeof v);
}

int main(void)
{
    const uint16_t base = 402;
    int16_t        off[MINER_MAX_CHIPS];

    printf("descriptor %s: %d chip(s)/board\n", BOARDCONF_SECTION, (int)MINER_MAX_CHIPS);

    arm(base);
    g_bd[0].pll_pending = 1;
    CHECK(!set_asic_freq(0) && stub_seq_n == 0,
            "no offsets: the same points cost no write (stock behaviour, %d commits)", stub_seq_n);

    memset(off, 0, sizeof off);
    off[0] = 20;
    off[4] = -20;
    send_off(off);
    CHECK(set_asic_freq(0) && stub_seq_n == 3 && stub_seq_chip[0] == A3197S_CHIP_BROADCAST,
            "offsets on chips 1 and 5: broadcast first, then 2 single commits (%d commits)",
            stub_seq_n);
    CHECK(stub_seq_chip[1] == 0 && stub_seq_base[1] == correct_freq(base + 20) &&
                    stub_seq_chip[2] == 4 && stub_seq_base[2] == correct_freq(base - 20),
            "chip 1 at %u MHz (+20), chip 5 at %u MHz (-20)", stub_seq_base[1], stub_seq_base[2]);
    CHECK(stub_pll_last_base == correct_freq(base),
            "the broadcast points are left as the default afterwards (%u MHz)", stub_pll_last_base);

    reset_counters();
    CHECK(!set_asic_freq(0) && stub_seq_n == 0, "nothing changed: no further write");

    off[4] = -40;
    send_off(off);
    reset_counters();
    CHECK(set_asic_freq(0) && stub_seq_n == 3 && stub_seq_base[2] == correct_freq(base - 40),
            "only an offset changed: the chain is reprogrammed (chip 5 now %u MHz)",
            stub_seq_base[2]);

    for (int i = 0; i < MINER_MAX_CHIPS; i++)
        off[i] = 0;
    off[1] = 500;
    off[2] = -500;
    send_off(off);
    CHECK(g_bd[0].chip_off[1] == MC_VF_CHIP_OFF_MAX && g_bd[0].chip_off[2] == -MC_VF_CHIP_OFF_MAX,
            "offsets clamped to +-%d MHz (%d, %d)", MC_VF_CHIP_OFF_MAX, g_bd[0].chip_off[1],
            g_bd[0].chip_off[2]);

    {
        mc_asic_vf_chip bad;
        memset(&bad, 0, sizeof bad);
        bad.board      = HBOARD_COUNT;
        bad.off_mhz[0] = 60;
        int16_t keep   = g_bd[0].chip_off[0];
        ipc_cb(MSG_ASIC_VF_CHIP, &bad, (int)sizeof bad);
        ipc_cb(MSG_ASIC_VF_CHIP, &bad, (int)sizeof bad - 1);
        CHECK(g_bd[0].chip_off[0] == keep, "a bad board index or length changes nothing");
    }

    send_off(NULL);
    reset_counters();
    CHECK(set_asic_freq(0) && stub_seq_n == 1 && stub_seq_chip[0] == A3197S_CHIP_BROADCAST,
            "all offsets 0: one broadcast commit, every chip back on the common points");
    reset_counters();
    CHECK(!set_asic_freq(0) && stub_seq_n == 0, "...and no further write");

    memset(off, 0, sizeof off);
    off[MINER_MAX_CHIPS - 1] = 20;
    send_off(off);
    set_asic_freq(0);
    for (int i = 0; i < ASIC_PLL_POINTS; i++)
        g_pll_freq[i] = (uint16_t)(base + 40 + 20 * i);
    g_bd[0].pll_pending = 1;
    reset_counters();
    CHECK(set_asic_freq(0) && stub_seq_n == 2 &&
                    stub_seq_base[1] == correct_freq(base + 40 + 20) &&
                    stub_seq_chip[1] == MINER_MAX_CHIPS - 1,
            "new base from mm: the last chip keeps its +20 on top of it (%u MHz)",
            stub_seq_base[1]);

    return tst_done();
}
