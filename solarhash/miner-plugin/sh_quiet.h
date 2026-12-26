/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – reads are not operator events.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Čtení stavu (sh-power, sh-tune, sh-fan, sh-net bez argumentu) se nezapisuje do logu
 *     operátora na flash – stránka čte každé 3 s (ADR-0020).
 *
 * 4. 12.: 80 % of all lines of miner.log were "API setting sh-power accepted (...)" – the chip
 * page reading the state every 3 s, logged as an operator event and written to the flash
 * twice (miner.log and miner_op.log). Canaan's setter table has a way to leave a call out of
 * the operator log: mc_api_setter_mark_noop() (mc_api_setter.c). A weak reference, so the host
 * tests that link a setter without core_miner link too (the call is then nothing).
 */
#ifndef SH_QUIET_H
#define SH_QUIET_H

void mc_api_setter_mark_noop(void) __attribute__((weak));

/* this setter call only read: not an operator event */
static inline void sh_read_quiet(void)
{
    if (mc_api_setter_mark_noop)
        mc_api_setter_mark_noop();
}

#endif /* SH_QUIET_H */
