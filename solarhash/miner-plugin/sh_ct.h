/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Rozhraní ladění čipů ve veřejných zdrojácích; samotné ladění zveřejněné není (ADR-0077).
 *
 * The interface of the tuning chip by chip in the public source. The tuning itself is not public:
 * sh_ct_none.c stands for it, and a firmware built from the public source does not offer it.
 * What the real one does to the Nano, it does through sh_auto_io (sh_auto_run.h) like the search
 * of the Boost: it sets the MHz of the chips and the voltage, and all the safeties of mm_miner
 * (sh_tune_mm.c) stay over it. It opens no connection and reads nothing but the miner's telemetry.
 */
#ifndef SH_CT_H
#define SH_CT_H

struct sh_auto_io;

#ifndef SH_CT_FILE
#define SH_CT_FILE "/tmp/sh_chiptune.json" /* the status for the page */
#endif
#ifndef SH_CT_LOG
#define SH_CT_LOG "/data/userconfig/sh_chiptune.csv" /* one line per window (+ one older file) */
#endif
enum { SH_CT_END_DONE = 0, SH_CT_END_STOP, SH_CT_END_NOPROFILE };

/* tunes the profile that runs; blocks until done or io->stop(); returns SH_CT_END_* */
int sh_ct_run(const struct sh_auto_io *io, int resume, int tol);
/* 1: a tuning was cut (restart, power) and is to go on */
int sh_ct_pending(void);

#endif /* SH_CT_H */
