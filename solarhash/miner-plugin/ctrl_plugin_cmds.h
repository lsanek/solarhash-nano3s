/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Naše řídicí příkazy mezi core_miner a mm_miner a háčky, které mm_miner volá každý takt.
 *
 * Control ops and V/F hooks of the plugin (common/proto/ctrl_plugin.h).
 *   SH_FAN  "sh-fan"  fan target per work mode, fixed duty (Změna B, ADR-0006)
 *   SH_TUNE "sh-tune" rail voltage, PLL base, per-chip offsets (Změna I, ADR-0012)
 *   SH_WIFI "sh-wifi" usb-reset: power cycle of the Wi-Fi dongle (0.6.5, ADR-0014)
 * V/F hooks: fan control and tuning safety on every tick.
 * mm rule (0.6.5): Wi-Fi dongle watchdog every 2 s, also while not mining; 0.7.3 (ADR-0021):
 * the same rule records the start in the health record once (no rule slot of its own: mm_miner
 * has 15 of CTL_MAX_RULES 16).
 */
#ifndef CTRL_PLUGIN_CMDS_H
#define CTRL_PLUGIN_CMDS_H

#include <stddef.h>
#include <stdint.h>

#include "mc_set_result.h"
#include "sh_fan.h"
#include "sh_tune.h"
#include "sh_wifi.h"

#define CTRL_PLUGIN_CMDS(X) \
    X(SH_FAN, "sh-fan", sh_fan, 1) \
    X(SH_TUNE, "sh-tune", sh_tune, 1) \
    X(SH_WIFI, "sh-wifi", sh_wifi, 1)
#define CTRL_PLUGIN_PAYLOAD \
    sh_fan_req  sh_fan; \
    sh_tune_req sh_tune; \
    sh_wifi_req sh_wifi;
#define CTRL_PLUGIN_BOARD_OPS             CTRL_OP_SH_FAN, CTRL_OP_SH_TUNE, CTRL_OP_SH_WIFI
#define CTRL_PLUGIN_PARSE(op, args, out)  sh_plugin_parse((op), (args), (out))
#define CTRL_PLUGIN_DESCRIBE(c, buf, cap) sh_plugin_describe((c), (buf), (cap))
#define CTRL_ROUTE_SH_FAN                 sh_fan_route
#define CTRL_ROUTE_SH_TUNE                sh_tune_route
#define CTRL_ROUTE_SH_WIFI                sh_wifi_route
#define CTRL_PLUGIN_MM_RULES \
    { .name = "sh_wifi", .cadence_ms = 2000, .evaluate = sh_plugin_rule, .ctx = NULL },
#define CTRL_PLUGIN_VF_TICK()    sh_plugin_tick()
#define CTRL_PLUGIN_VF_RESPAWN() sh_plugin_respawn()

struct mc_ctrl_cmd;

int           sh_fan_parse(uint16_t op, const char *args, struct mc_ctrl_cmd *out);
int           sh_fan_describe(const struct mc_ctrl_cmd *c, char *buf, size_t cap);
mc_set_result sh_fan_route(uint16_t op, const struct mc_ctrl_cmd *c);
void          sh_fan_tick(void);
void          sh_fan_respawn(void);
/* ADR-0046: the fan of a work mode as it runs now (a running profile's fan, else the stored
 * settings) for a profile being stored; a running profile's fan for its work mode (RAM only;
 * on 0 = the stored settings again; a change on the Teploty page ends it too) */
void          sh_fan_profile_get(uint8_t mode, int *fixed, int *target);
void          sh_fan_profile_set(int on, uint8_t mode, int fixed, int target);
int           sh_fan_local_hour(void); /* local hour or -1 (clock not set) */
mc_set_result sh_tune_route(uint16_t op, const struct mc_ctrl_cmd *c);
void          sh_tune_tick(void);
void          sh_tune_respawn(void);
void          sh_pover_tick(void);   /* ADR-0045: 155 W for 30 s -> Nano restart */
int           sh_pover_active(void); /* ADR-0047: the 155 W countdown runs */
void          sh_light_tick(void);   /* ADR-0047: the status light (sh_light_mm.c) */
void          sh_light_mm_reset(void);
int           sh_plugin_parse(uint16_t op, const char *args, struct mc_ctrl_cmd *out);
int           sh_plugin_describe(const struct mc_ctrl_cmd *c, char *buf, size_t cap);
void          sh_plugin_tick(void);
void          sh_plugin_respawn(void);
mc_set_result sh_wifi_route(uint16_t op, const struct mc_ctrl_cmd *c);
void          sh_wifi_rule(void *ctx, uint64_t now_ms);
void          sh_plugin_rule(void *ctx, uint64_t now_ms); /* health start once, then Wi-Fi */

#endif /* CTRL_PLUGIN_CMDS_H */
