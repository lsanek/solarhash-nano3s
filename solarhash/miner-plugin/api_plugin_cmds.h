/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Naše příkazy API v core_miner (sh-power, sh-fan, sh-net, sh-tune, sh-wifi, sh-health,
 *     sh-pools, sh-light, sh-pname, sh-bbox, sh-sound, sh-wnet, sh-lic)
 *     a háček, který po startu spustí hlídač čipů, historii výkonu (0.8.7) a světlo (0.8.14).
 *
 * ascset settings added to core_miner.
 *   sh-power  only reads, so it also answers on the read-only API port 4028
 *   sh-fan    reads without an argument (port 4028 too); with an argument it
 *             is a write and needs the logged-in REST API (Změna B, ADR-0006)
 *   sh-net    Wi-Fi link quality and power saving, only reads (0.4.0)
 */
#ifndef API_PLUGIN_CMDS_H
#define API_PLUGIN_CMDS_H

#include <stddef.h>
#include <stdint.h>

#include "ctrl_cmds.h"
#include "mc_api_setter.h"

/* "ascset|0,sh-power": board input power in mW, input voltage in mV */
mc_set_result sh_power_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_power_reads(const char *args);

/* "ascset|0,sh-fan[,<args>]": fan target per work mode, fixed duty (sh_fan.h) */
mc_set_result sh_fan_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_fan_reads(const char *args);

/* "ascset|0,sh-net": Wi-Fi link of the Nano (sh_net.c) */
typedef struct sh_net_link {
    int           qual, level, noise;                     /* link quality, dBm, dBm */
    unsigned long nwid, crypt, frag, retry, misc, beacon; /* /proc/net/wireless counters */
} sh_net_link;
int           sh_net_parse_wireless(const char *text, const char *ifname, sh_net_link *out);
int           sh_net_parse_ps(const char *text); /* 1 on, 0 off, -1 unknown */
mc_set_result sh_net_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_net_reads(const char *args);

/* "ascset|0,sh-tune,<args>": voltage / frequency tuning (sh_tune.h), write only */
mc_set_result sh_tune_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_tune_reads(const char *args);
/* 0.7.0 Boost autotest in core_miner (sh_auto_core.c) */
struct sh_tune_req;
mc_set_result sh_auto_core(const struct sh_tune_req *r, const mc_api_stats *s, char *msg,
        size_t cap);
mc_set_result sh_auto_core_manual(const struct sh_tune_req *r, char *msg, size_t cap);
void          sh_auto_core_state(char *buf, size_t cap);
int           sh_auto_core_busy(void); /* 1 a test or "Použít", 2 the chip tuning */
int           sh_auto_core_has_point(int mhz, int mv, int fan); /* ADR-0054: in the results */

/* 0.7.2 (ADR-0018): watchdog of the hash chips in core_miner (sh_chip.h, sh_chip_core.c),
 * started once by core_miner's main; its state " CHIPS[..]" goes with the sh-tune read */
void sh_chip_core_start(void);
void sh_chip_core_tick(uint64_t now_ms);
void sh_chip_core_state(char *buf, size_t cap);
void sh_chip_core_reset(void);
/* 0.8.7 (ADR-0035): hashrate history by the hour and the pool's statistics (sh_stat.h) */
void sh_stat_core_start(void);
/* ADR-0051: a chip tuning cut by a restart goes on (sh_auto_core.c) */
void sh_ct_core_start(void);
/* ADR-0059: what the Nano learns about its chips (sh_learn_core.c) */
void sh_learn_core_start(void);
void sh_learn_core_tick(void);
void sh_learn_core_reset(void);
/* ADR-0071: what each profile really does, run by the thread of sh_learn (sh_pstat_core.c) */
void sh_pstat_core_tick(void);
void sh_pstat_core_reset(void);
/* 0.8.14 (ADR-0047): the status light – the alerts every 2 s, the block (sh_light.h) */
void sh_light_core_start(void);
void sh_light_core_tick(uint64_t now_ms);
void sh_light_core_reset(void);
#define API_PLUGIN_CORE_START() \
    do { \
        sh_chip_core_start(); \
        sh_stat_core_start(); \
        sh_light_core_start(); \
        sh_ct_core_start(); \
        sh_learn_core_start(); \
        sh_lic_core_start(); \
    } while (0)

/* "ascset|0,sh-wifi,usb-reset": power cycle of the Wi-Fi dongle (sh_wifi.h), write only */
mc_set_result sh_wifi_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_wifi_reads(const char *args);

/* 0.7.3 "ascset|0,sh-health[,clear]": the health record (sh_health.h, ADR-0021) */
mc_set_result sh_health_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_health_reads(const char *args);

/* 0.8.9 "ascset|0,sh-pools[,set-..|del-..]": the list of pools kept in the Nano (sh_pools.h,
 * ADR-0036) */
mc_set_result sh_pools_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_pools_reads(const char *args);

/* 0.8.14 "ascset|0,sh-light[,ack-w|ack-c|on|off]": the status light (sh_light.h, ADR-0047) */
mc_set_result sh_light_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_light_reads(const char *args);

/* 0.8.14 krok 76 "ascset|0,sh-pname[,set-..|del-..]": long profile names (sh_pname.h) */
mc_set_result sh_pname_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_pname_reads(const char *args);

/* 0.8.16 krok 84 "ascset|0,sh-bbox": the black box, only reads (sh_bbox.h) */
mc_set_result sh_bbox_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_bbox_reads(const char *args);

/* 0.8.18 krok 91 "ascset|0,sh-sound[,..]": sounds (sh_sound.h; in sh_light_core.c) */
mc_set_result sh_sound_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_sound_reads(const char *args);

/* 0.8.32 "ascset|0,sh-lic[,buy-<sats>|cancel]": the paid mode (sh_lic.h, ADR-0054) */
mc_set_result sh_lic_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_lic_reads(const char *args);
void          sh_lic_core_start(void);

/* 0.8.18 krok 92 "ascset|0,sh-wnet[,join-..|keep|back]": change of the Wi-Fi (sh_wnet.h) */
mc_set_result sh_wnet_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_wnet_reads(const char *args);

/* 0.8.47 krok 159 "ascset|0,sh-app[,on|off]": control from the phone app (sh_app.h, ADR-0061) */
mc_set_result sh_app_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_app_reads(const char *args);

/* 0.9.0 "ascset|0,sh-split[,..]": the work split among pools (sh_split.h, ADR-0068) */
mc_set_result sh_split_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_split_reads(const char *args);

/* 0.10.0 "ascset|0,sh-sv2": the Stratum V2 pools, only reads (sh_sv2.h, ADR-0072) */
mc_set_result sh_sv2_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_sv2_reads(const char *args);

/* krok 240 "ascset|0,sh-flash": the wear of the flash, only reads (sh_flash.h, ADR-0102) */
mc_set_result sh_flash_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_flash_reads(const char *args);

/* krok 242 "ascset|0,sh-signal[,..]": messages to Signal (sh_signal.h, ADR-0103) */
mc_set_result sh_signal_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx);
int           sh_signal_reads(const char *args);

/* MC_API_SETTER_SECRET: the arguments hold a password (Wi-Fi, pool) or a key (Signal) and never
 * go to the log */
#define API_PLUGIN_SETTERS(X) \
    X("sh-power", sh_power_setter, CTRL_OP_NONE, 0, NULL, sh_power_reads) \
    X("sh-fan", sh_fan_setter, CTRL_OP_SH_FAN, 0, NULL, sh_fan_reads) \
    X("sh-net", sh_net_setter, CTRL_OP_NONE, 0, NULL, sh_net_reads) \
    X("sh-tune", sh_tune_setter, CTRL_OP_SH_TUNE, 0, NULL, sh_tune_reads) \
    X("sh-wifi", sh_wifi_setter, CTRL_OP_SH_WIFI, 0, NULL, sh_wifi_reads) \
    X("sh-health", sh_health_setter, CTRL_OP_NONE, 0, NULL, sh_health_reads) \
    X("sh-pools", sh_pools_setter, CTRL_OP_NONE, MC_API_SETTER_SECRET, NULL, sh_pools_reads) \
    X("sh-light", sh_light_setter, CTRL_OP_NONE, 0, NULL, sh_light_reads) \
    X("sh-pname", sh_pname_setter, CTRL_OP_NONE, 0, NULL, sh_pname_reads) \
    X("sh-bbox", sh_bbox_setter, CTRL_OP_NONE, 0, NULL, sh_bbox_reads) \
    X("sh-sound", sh_sound_setter, CTRL_OP_NONE, 0, NULL, sh_sound_reads) \
    X("sh-wnet", sh_wnet_setter, CTRL_OP_NONE, MC_API_SETTER_SECRET, NULL, sh_wnet_reads) \
    X("sh-lic", sh_lic_setter, CTRL_OP_NONE, 0, NULL, sh_lic_reads) \
    X("sh-app", sh_app_setter, CTRL_OP_NONE, 0, NULL, sh_app_reads) \
    X("sh-split", sh_split_setter, CTRL_OP_NONE, 0, NULL, sh_split_reads) \
    X("sh-sv2", sh_sv2_setter, CTRL_OP_NONE, 0, NULL, sh_sv2_reads) \
    X("sh-flash", sh_flash_setter, CTRL_OP_NONE, 0, NULL, sh_flash_reads) \
    X("sh-signal", sh_signal_setter, CTRL_OP_NONE, MC_API_SETTER_SECRET, NULL, sh_signal_reads)

#endif /* API_PLUGIN_CMDS_H */
