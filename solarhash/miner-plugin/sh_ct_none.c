// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Náhrada za ladění čipů ve veřejných zdrojácích: nikdy nic neladí (ADR-0077).
 */
#include "sh_ct.h"

int sh_ct_run(const struct sh_auto_io *io, int resume, int tol)
{
    (void)io;
    (void)resume;
    (void)tol;
    return SH_CT_END_NOPROFILE;
}

int sh_ct_pending(void)
{
    return 0;
}
