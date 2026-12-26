/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – change of the Wi-Fi from the web with the
 * way back (0.8.18, krok 92, ADR-0050). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Změna Wi-Fi z webu: Nano se zkusí připojit k nové síti; když se do 45 s nepřipojí, nebo
 *     ji do 2 min nepotvrdíte z nové adresy, vrátí se samo na předchozí síť. Uloží až potvrzení.
 *
 * The plan of 11. 12. (0.8.4, later 0.8.14 / 0.8.18): change the Wi-Fi from the web, back to the
 * network before within 2 min. Canaan sets the Wi-Fi only over Bluetooth (wifi_mgr.c); the
 * supplicant keeps the saved network in wpa_supplicant.conf, written only by "save_config".
 * core_miner talks to wpa_supplicant (wpa_cli, argv, no shell) itself:
 *   join: add_network, ssid (hex), psk or open, select_network – nothing saved; the DHCP comes
 *         from Canaan's wpa_action.sh on CONNECTED
 *   connected with an address within SH_WNET_JOIN_MS -> wait for "keep" SH_WNET_KEEP_MS
 *   keep: the other networks removed, save_config (the new one survives a restart)
 *   no address in time, no keep in time, or "back": reconfigure (the saved file = the network
 *         before) – the old network comes back by itself
 *   ascset 0,sh-wnet                          read (also port 4028)
 *   ascset 0,sh-wnet,join-<hex ssid>-<hex passphrase | empty for an open network>
 *   ascset 0,sh-wnet,keep | back
 * The read: WNET[idle] | WNET[join <s>] | WNET[keep <s> <ip>] | WNET[kept] |
 *           WNET[back <fail|time|user>]   (the SSID is not in the read nor in the log)
 */
#ifndef SH_WNET_H
#define SH_WNET_H

#include <stddef.h>
#include <stdint.h>

#define SH_WNET_JOIN_MS  45000  /* the new network connected with an address within ... */
#define SH_WNET_KEEP_MS  120000 /* ... then "keep" within (Libor: "do 2 min") */
#define SH_WNET_SSID_MAX 32     /* bytes */
#define SH_WNET_PSK_MIN  8      /* WPA passphrase, bytes */
#define SH_WNET_PSK_MAX  63

enum { SH_WNET_IDLE = 0, SH_WNET_JOIN, SH_WNET_WAIT, SH_WNET_KEPT, SH_WNET_BACK };
enum { SH_WNET_WHY_NONE = 0, SH_WNET_WHY_FAIL, SH_WNET_WHY_TIME, SH_WNET_WHY_USER };
enum { SH_WNET_OP_READ = 0, SH_WNET_OP_JOIN, SH_WNET_OP_KEEP, SH_WNET_OP_BACK };

typedef struct sh_wnet_st {
    int      state;
    int      why;      /* of SH_WNET_BACK */
    uint64_t until_ms; /* deadline of JOIN / WAIT */
    char     ip[16];   /* the address on the new network */
} sh_wnet_st;

/* what the timer does now */
enum { SH_WNET_ACT_NONE = 0, SH_WNET_ACT_WAIT = 1, SH_WNET_ACT_REVERT = 2 };

/* the command; join gives ssid (raw bytes, NUL ended) and psk ("" = open); -1 refused */
int sh_wnet_args(const char *args, char *ssid, size_t ssid_cap, char *psk, size_t psk_cap);
/* one look of the timer: connected = COMPLETED with an address (ip) */
int sh_wnet_step(sh_wnet_st *st, uint64_t now_ms, int connected, const char *ip);
int sh_wnet_describe(const sh_wnet_st *st, uint64_t now_ms, char *buf, size_t cap);

#endif /* SH_WNET_H */
