/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – Wi-Fi dongle watchdog (0.6.5, ADR-0014).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Hlídač Wi-Fi donglu: bez wlan0 vypnout a zapnout napájení donglu (IO26), reset přes USB,
 *     nejvýš jeden restart Nana. 0.8.51: hlídá i spojení (adresa, router), nejen dongle.
 *
 * 28. 11. 08:27 an upgrade reboot came up without the USB Wi-Fi dongle (MAC 00:00:00:00:00:00,
 * no wlan0) and the Nano stayed off the network for 17 min until it was switched off and on.
 * The board switches the dongle's 5 V with USB_PWREN (IO26, u-boot repower_wifi() pulses it
 * for 100 ms at boot). Libor 09:04: "nešlo by restartnout jen wifi?"
 *
 * Rule: 2 min after start without wlan0 -> dongle power off 2 s, on, wait 60 s; up to 3
 * times; still nothing -> one reboot (reason NetdevOut), remembered in systemcfg.ini so it
 * never loops; after that a power cycle every 10 min. Manual: "ascset 0,sh-wifi,usb-reset".
 * 0.7.2 (ADR-0017): 3. 12. 23:09 the Nano wrote IO26 low for 2 s without an error, but the dongle
 * kept running (wlan0 stayed): on this board the pin does not cut the dongle, or the GPIO driver
 * drops the write. So at power on the dongle is also reset in software when the power cut did
 * not take (wlan0 still there) or when the dongle is on USB without wlan0 (driver failed):
 * its USB "authorized" set to 0 (every driver let go, wlan0 gone) and back to 1 (the drivers
 * probe again), the way the kernel offers it (drivers/usb/core/sysfs.c authorized_store,
 * Linux 6.6). The dongle is found by its USB ID 0bda:d723 (RTL8723DU), as Canaan's own
 * rtl8723d-bt-reprobe does for Bluetooth.
 * 1.0.0 (Libor 24. 12. 19:55): the chip of the dongle hung after an upgrade, the one reboot (5 V away for
 * 100 ms) made it worse: not on USB at all, and nothing more was allowed. So from the second cycle
 * the whole USB of the Nano is reset (its host controller let go, no 5 V for 10 s, taken again) and
 * without wlan0 the Nano reboots again and again, about every 35 min: off the network it mines nothing.
 * Pure logic here (host tests); sysfs, GPIO and reboot in sh_wifi_mm.c.
 */
#ifndef SH_WIFI_H
#define SH_WIFI_H

#include <stddef.h>
#include <stdint.h>

#define SH_WIFI_USB_GPIO     26     /* USB_PWREN, IO26 (sysfs number = pad number on the K230) */
#define SH_WIFI_GRACE_MS     120000 /* after mm_miner start before the first cycle */
#define SH_WIFI_OFF_MS       2000   /* dongle without power */
#define SH_WIFI_HARD_MS      10000 /* the same with the USB host off: the chip loses all its power */
#define SH_WIFI_SETTLE_MS    60000             /* after power on: USB enumeration, driver, wlan0 */
#define SH_WIFI_CYCLES       3                 /* power cycles before the reboot */
#define SH_WIFI_AGAIN        5                 /* cycles after a reboot before the next one */
#define SH_WIFI_LATE_MS      600000            /* after the reboot was used: a cycle every 10 min */
#define SH_WIFI_KEY_REBOOTED "wifi_usb_reboot" /* [solarhash] "1" while a reboot was used */
#define SH_WIFI_USB_VENDOR   "0bda"            /* Realtek */
#define SH_WIFI_USB_PRODUCT  "d723"            /* RTL8723DU */
#ifndef SH_WIFI_USB_DEVICES
#define SH_WIFI_USB_DEVICES "/sys/bus/usb/devices"
#endif
#ifndef SH_WIFI_HOST_DRIVER
#define SH_WIFI_HOST_DRIVER "/sys/bus/platform/drivers/dwc2"
#endif
#define SH_WIFI_HOSTS     2
#define SH_WIFI_DEAUTH_MS 1000 /* drivers let go this long before they probe again */

enum sh_wifi_act {
    SH_WIFI_NONE      = 0,
    SH_WIFI_POWER_OFF = 1,
    SH_WIFI_POWER_ON  = 2,
    SH_WIFI_REBOOT    = 3,
    SH_WIFI_BACK      = 4, /* wlan0 is back after cycles: log, clear the reboot mark */
};

typedef struct sh_wifi_st {
    uint64_t start_ms;  /* first step */
    uint64_t off_until; /* power is off until; 0 = on */
    uint64_t next_ms;   /* earliest next cycle */
    int      cycles;    /* power cycles since wlan0 went missing */
    int      rebooted;  /* a reboot was used (stored mark) */
    int      manual;    /* usb-reset requested */
    int      hard;      /* the cycle under way resets the USB host too */
    int      was_missing;
} sh_wifi_st;

/* one decision every rule period; present = /sys/class/net/wlan0 exists */
int sh_wifi_step(sh_wifi_st *st, uint64_t now_ms, int present);

/* control op payload (mc_ctrl_cmd.v.sh_wifi) */
enum sh_wifi_kind { SH_WIFI_USB_RESET = 1 };
typedef struct sh_wifi_req {
    uint8_t kind;
} sh_wifi_req;
int sh_wifi_parse_args(const char *args, sh_wifi_req *out); /* "usb-reset" */
int sh_wifi_format(const sh_wifi_req *r, char *buf, size_t cap);

/* 0.7.2: the dongle's USB device under base ("1-1"): 0 found (name in dev), -1 not on USB */
int sh_wifi_usb_find(const char *base, char *dev, size_t cap);
/* 1.0.0: the USB host controllers bound to the driver at dir ("91500000.usb"), at most max; -> how many */
#define SH_WIFI_HOST_CAP 32
int sh_wifi_hosts(const char *dir, char out[][SH_WIFI_HOST_CAP], int max);
/* write the name to <dir>/bind or <dir>/unbind; 0 done, -1 not written */
int sh_wifi_host_set(const char *dir, const char *name, int on);
/* 0.7.2: write "0" or "1" to <base>/<dev>/authorized; 0 done, -1 not written */
int sh_wifi_usb_authorize(const char *base, const char *dev, int on);

/* ---- the connection, not only the dongle (0.8.51, ADR-0065) ----------------------------------
 * 23. 12. 23:27 the Nano mined for 6 min off the network with nobody doing anything: only wlan0 was
 * watched. Now: no carrier, no address or a silent router for 2 min -> join the saved network
 * again, then the dongle, then one reboot. Other networks seen but not ours = the router is off:
 * only joining, every 10 min. */
#define SH_WLINK_TICK_MS      5000
#define SH_WLINK_DOWN_MS      120000 /* without a connection before the first step */
#define SH_WLINK_JOIN_MS      60000  /* after joining again */
#define SH_WLINK_RESET_MS     90000  /* after a dongle reset: USB, driver, join, DHCP */
#define SH_WLINK_RESETS       3
#define SH_WLINK_LATE_MS      600000 /* router off, or the reboot was used */
#define SH_WLINK_SETUP_MS     900000 /* the setup from the phone may run: left alone this long */
#define SH_WLINK_PROBE_MS     10000  /* one byte to the router, so the kernel asks for it (ARP) */
#define SH_WLINK_KEY_REBOOTED "wifi_link_reboot"

enum sh_wlink_state {
    SH_WLINK_OK = 0,
    SH_WLINK_NO_CARRIER, /* not joined */
    SH_WLINK_NO_ADDR,
    SH_WLINK_NO_ROUTER, /* the default gateway does not answer */
};
enum sh_wlink_air { /* what the dongle sees */
    SH_WLINK_AIR_NONE = 0,
    SH_WLINK_AIR_OTHERS,
    SH_WLINK_AIR_OURS,
};
enum sh_wlink_act {
    SH_WLINK_NONE = 0,
    SH_WLINK_JOIN,
    SH_WLINK_RESET,
    SH_WLINK_REBOOT,
    SH_WLINK_BACK, /* connected again after a step, or with the reboot mark set */
};
typedef struct sh_wlink_st {
    uint64_t down_ms; /* since when, 0 = connected */
    uint64_t next_ms; /* earliest next step */
    int      joined, resets, steps, rebooted;
} sh_wlink_st;

/* watch 0: leave it alone (no wlan0, no saved network, Bluetooth setup runs). air is asked for
 * only when 1 is returned by sh_wlink_due() */
int         sh_wlink_due(const sh_wlink_st *st, uint64_t now_ms, int watch, int state);
int         sh_wlink_step(sh_wlink_st *st, uint64_t now_ms, int watch, int state, int air);
const char *sh_wlink_text(int state);
/* "wpa_cli scan_results" and "wpa_cli list_networks" -> SH_WLINK_AIR_* */
int sh_wlink_air(const char *scan, const char *nets);
/* /proc/net/route: the default gateway of ifname as the kernel has it (network order); 0 none */
uint32_t sh_wlink_gateway(const char *route, const char *ifname);
/* /proc/net/arp: 1 the address answered */
int sh_wlink_arp_ok(const char *arp, uint32_t addr, const char *ifname);

#endif /* SH_WIFI_H */
