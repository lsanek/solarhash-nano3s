// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ventilátor v core_miner: čtení uloženého nastavení, kontrola a předání příkazu do mm_miner.
 *
 * Změna B – the core_miner side of sh-fan (ascset setting).
 *   no argument   -> reads systemcfg.ini [solarhash] and replies with the stored
 *                    settings; allowed on the read-only API port 4028
 *   an argument   -> checked, then forwarded to mm_miner as control op SH_FAN;
 *                    a write, so only through the logged-in REST API
 * Reply Msg of a read: "FIXED[auto|<pct>] TARGET[0:<def|degC> 1:.. 2:..] NIGHT[off|<cap> <from>-<to>]
 *                      NMODE[..] CLOCK[HH:MM|?]"   (< 128 bytes: API reason cap)
 */
#include "api_plugin_cmds.h"
#include "core_ascset_internal.h"
#include "ini.h"
#include "sh_fan.h"
#include "sh_quiet.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *ini_text(void *ctx, const char *key, char *buf, size_t cap)
{
    (void)buf;
    (void)cap;
    return ini_get((ini_t *)ctx, SH_FAN_SECT, key);
}

int sh_fan_reads(const char *args)
{
    return !args || !*args;
}

mc_set_result sh_fan_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    (void)s;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;

    if (!args || !*args) {
        sh_fan_cfg cfg;
        ini_t     *ini = ctx ? ini_load((const char *)ctx) : NULL;
        sh_fan_cfg_load(&cfg, ini ? ini_text : NULL, ini);
        if (ini)
            ini_free(ini);
        sh_fan_cfg_describe(&cfg, msg, msgcap);
        /* krok 78: the fan used now in a work mode (Použít / a profile's), RAM */
        size_t len = strlen(msg);
        FILE  *uf  = fopen(SH_FAN_USE_FILE, "re");
        if (uf) {
            int on = 0, um = 0, ud = 0, ut = 0;
            if (fscanf(uf, "on=%d mode=%d fixed=%d target=%d", &on, &um, &ud, &ut) == 4 && on &&
                    um >= 0 && um < SH_FAN_MODES) {
                char d[8], t[8];
                snprintf(d, sizeof d, ud ? "%d" : "a", ud);
                snprintf(t, sizeof t, ut ? "%d" : "def", ut);
                snprintf(msg + len, msgcap - len, " USE[%d:%s-%s]", um, d, t);
                len = strlen(msg);
            }
            fclose(uf);
        }
        /* the Nano's local time: the page checks the night window against it */
        tzset(); /* mm_miner may have changed /etc/localtime (settz) since we started */
        time_t    now = time(NULL);
        struct tm tm;
        if (now != (time_t)-1 && localtime_r(&now, &tm) && tm.tm_year + 1900 >= 2024)
            snprintf(msg + len, msgcap - len, " CLOCK[%02d:%02d]", tm.tm_hour, tm.tm_min);
        else
            snprintf(msg + len, msgcap - len, " CLOCK[?]");
        sh_read_quiet(); /* 0.7.3: a read, not an operator event */
        return MC_SET_INFO;
    }

    sh_fan_req r;
    if (sh_fan_parse_args(args, &r) != 0) {
        snprintf(msg, msgcap,
                "sh-fan: use target-<0|1|2|all>-<0|%d..%d>, fixed-<%d..%d>, fixed-auto, "
                "night-<%d..%d>-<from 0..23>-<to 0..23>, night-off, test-<degC>, test-off, "
                "testfix-<%%> or testfix-off",
                SH_FAN_T_MIN, SH_FAN_T_MAX, SH_FAN_DUTY_MIN, SH_FAN_DUTY_MAX, SH_FAN_DUTY_MIN,
                SH_FAN_DUTY_MAX);
        return MC_SET_ERR_ARG;
    }
    /* 0.6.5: core forwards to mm without waiting for its answer, so a refusal must be
     * here – the quiet night fan is gone since 0.6.4 (night-off is still accepted) */
    if (r.kind == SH_FAN_NIGHT && r.value != SH_FAN_NIGHT_OFF) {
        snprintf(msg, msgcap, "sh-fan: quiet night removed in 0.6.4 – use the night power mode");
        return MC_SET_ERR_ARG;
    }
    return core_ascset_forward(CTRL_OP_SH_FAN, args, msg, msgcap, "sh-fan");
}
