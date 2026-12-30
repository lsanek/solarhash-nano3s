// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – Wi-Fi dongle watchdog in mm_miner
 * (0.6.5, ADR-0014). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Hlídač Wi-Fi v mm_miner: každé 2 s kontrola wlan0, spínání IO26, reset přes USB, restart.
 *
 *   sh_wifi_rule()   mm control rule every 2 s (CTRL_PLUGIN_MM_RULES, runs also without
 *                    mining): wlan0 present? -> sh_wifi_step() -> USB_PWREN / reboot
 *   sh_wifi_route()  control op "sh-wifi usb-reset": one power cycle of the dongle now
 *   link_thread()    0.8.51 (ADR-0065): every 5 s carrier, address, router -> sh_wlink_step();
 *                    its own thread, wpa_cli may take a while and the chip safeties must not wait
 * The SDK's wifi_mgr starts wpa_supplicant / udhcpc again when wlan0 reappears (hot plug).
 * 0.7.2 (ADR-0017): at power on also a USB re-authorize of the dongle when the power cut did not
 * take or the dongle is on USB without wlan0 (sh_wifi.h).
 */
#include "ctrl_cmds.h"
#include "sh_health.h"
#include "sh_wifi.h"

#include "ble_prov.h"
#include "net_state.h"
#include "wifi_mgr.h"

#include "gpio_dev.h"
#include "mc_api_bootby.h"
#include "mm_cfgstore.h"
#include "mm_system.h"
#include "osif.h"

#include <arpa/inet.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

#define SH_WIFI_SECT "solarhash"

static pthread_mutex_t g_wl = PTHREAD_MUTEX_INITIALIZER;
static sh_wifi_st      g_st;
static int             g_loaded, g_gpio_bad;
static int             g_link_reboot; /* asked by the link thread, done by the rule */

__attribute__((weak)) int sh_wifi_present(void)
{
    return access("/sys/class/net/wlan0", F_OK) == 0;
}

static void mark_store(const char *key, int on)
{
    const char *k[1] = { key }, *v[1] = { on ? "1" : "0" };
    if (mm_cfgstore_commit(SH_WIFI_SECT, k, v, 1) != 0)
        osif_log(OSIF_LOG_ERR, "SolarHash Wi-Fi: %s not saved", key);
}

static int usb_power(int on)
{
    if (gpio_set_direction_checked(SH_WIFI_USB_GPIO, on ? GPIO_OUT_HIGH : GPIO_OUT_LOW) != 0 ||
            gpio_set_value_checked(SH_WIFI_USB_GPIO, on ? GPIO_HIGH : GPIO_LOW) != 0) {
        if (!g_gpio_bad)
            osif_log(OSIF_LOG_ERR, "SolarHash Wi-Fi: dongle power switch (GPIO %d) not usable",
                    SH_WIFI_USB_GPIO);
        g_gpio_bad = 1;
        return -1;
    }
    return 0;
}

__attribute__((weak)) void sh_wifi_sleep_ms(unsigned ms)
{
    usleep(ms * 1000u);
}

/* 0.7.2: drivers off and on again over USB; why: the text for the log */
static void usb_reauth(const char *why)
{
    char dev[64];
    if (sh_wifi_usb_find(SH_WIFI_USB_DEVICES, dev, sizeof dev) != 0) {
        osif_log(OSIF_LOG_WARN, "SolarHash Wi-Fi: %s – dongle %s:%s not on USB", why,
                SH_WIFI_USB_VENDOR, SH_WIFI_USB_PRODUCT);
        return;
    }
    if (sh_wifi_usb_authorize(SH_WIFI_USB_DEVICES, dev, 0) != 0) {
        osif_log(OSIF_LOG_ERR, "SolarHash Wi-Fi: %s – USB %s could not be reset", why, dev);
        return;
    }
    sh_wifi_sleep_ms(SH_WIFI_DEAUTH_MS);
    if (sh_wifi_usb_authorize(SH_WIFI_USB_DEVICES, dev, 1) != 0)
        osif_log(OSIF_LOG_ERR, "SolarHash Wi-Fi: USB %s not authorized again", dev);
    else
        osif_log(OSIF_LOG_OP,
                "SolarHash Wi-Fi: %s – USB %s reset in software (drivers off %d ms, on), "
                "waiting for wlan0",
                why, dev, SH_WIFI_DEAUTH_MS);
}

/* 1.0.0: as pulling the dongle out for 10 s: the USB host lets go (no signals either, a hung chip lives on
 * from them), 5 V away, back, the host again. In a thread: the driver may take its time and the rules of
 * mm_miner guard the chips meanwhile */
static int   g_hard_busy; /* under g_wl */
static void *hard_thread(void *arg)
{
    /* kept: a host that would not come back is no longer in the folder, but is tried again */
    static char h[SH_WIFI_HOSTS][SH_WIFI_HOST_CAP];
    static int  n;
    if (!n)
        n = sh_wifi_hosts(SH_WIFI_HOST_DRIVER, h, SH_WIFI_HOSTS);
    int bad = !n;
    (void)arg;
    for (int i = 0; i < n; i++)
        bad |= sh_wifi_host_set(SH_WIFI_HOST_DRIVER, h[i], 0) != 0;
    int cut = usb_power(0) == 0;
    sh_wifi_sleep_ms(SH_WIFI_HARD_MS);
    if (cut)
        usb_power(1);
    sh_wifi_sleep_ms(500);
    for (int i = 0; i < n; i++)
        for (int t = 0; t < 3 && sh_wifi_host_set(SH_WIFI_HOST_DRIVER, h[i], 1) != 0; t++) {
            bad |= t == 2;
            sh_wifi_sleep_ms(1000);
        }
    osif_log(bad ? OSIF_LOG_ERR : OSIF_LOG_OP,
            "SolarHash Wi-Fi: the whole USB reset (%d host, power %s, %d s)%s", n,
            cut ? "off" : "NOT switched", SH_WIFI_HARD_MS / 1000, bad ? " – NOT complete" : "");
    pthread_mutex_lock(&g_wl);
    g_hard_busy = 0;
    pthread_mutex_unlock(&g_wl);
    return NULL;
}

static void hard_reset(void)
{
    pthread_t t;
    pthread_mutex_lock(&g_wl);
    int go = !g_hard_busy;
    g_hard_busy |= go;
    pthread_mutex_unlock(&g_wl);
    if (!go) {
        osif_log(OSIF_LOG_ERR, "SolarHash Wi-Fi: the USB reset before is still running");
        return;
    }
    if (pthread_create(&t, NULL, hard_thread, NULL) == 0) {
        pthread_detach(t);
        return;
    }
    pthread_mutex_lock(&g_wl);
    g_hard_busy = 0;
    pthread_mutex_unlock(&g_wl);
}

/* ---- the connection (0.8.51, ADR-0065) ------------------------------------------------------ */
static void read_all(FILE *f, char *buf, size_t cap)
{
    size_t n = f ? fread(buf, 1, cap - 1, f) : 0;
    buf[n]   = '\0';
}

static void read_file(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "re");
    read_all(f, buf, cap);
    if (f)
        fclose(f);
}

static void read_cli(const char *cmd, char *buf, size_t cap)
{
    FILE *f = popen(cmd, "re"); /* fixed texts only */
    read_all(f, buf, cap);
    if (f)
        pclose(f);
}

/* one byte to the discard port: the kernel has to ask for the router's address again */
static void poke(uint32_t gw)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(9), .sin_addr.s_addr = gw };
    int                s = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (s < 0)
        return;
    (void)!sendto(s, "", 1, 0, (struct sockaddr *)&a, sizeof a);
    close(s);
}

static int link_state(uint64_t now_ms)
{
    static uint64_t poked;
    char            ip[INET_ADDRSTRLEN], text[4096];
    if (!wifi_carrier_up())
        return SH_WLINK_NO_CARRIER;
    if (net_iface_ipv4(WIFI_DEV_STA_NAME, ip, sizeof ip) != 0)
        return SH_WLINK_NO_ADDR;
    read_file("/proc/net/route", text, sizeof text);
    uint32_t gw = sh_wlink_gateway(text, WIFI_DEV_STA_NAME);
    if (!gw)
        return SH_WLINK_OK;
    if (now_ms - poked >= SH_WLINK_PROBE_MS) {
        poked = now_ms;
        poke(gw);
    }
    read_file("/proc/net/arp", text, sizeof text);
    return sh_wlink_arp_ok(text, gw, WIFI_DEV_STA_NAME) ? SH_WLINK_OK : SH_WLINK_NO_ROUTER;
}

static void link_tick(sh_wlink_st *st, uint64_t now_ms)
{
    static char     scan[8192], nets[1024];
    char            why[96];
    static uint64_t bad; /* no connection since, also while it is left alone */
    int             watch = sh_wifi_present() && wifi_has_ssid();
    int             state = watch ? link_state(now_ms) : SH_WLINK_OK, air = SH_WLINK_AIR_NONE;
    if (watch && state == SH_WLINK_OK)
        bad = 0;
    else if (!bad)
        bad = now_ms ? now_ms : 1;
    /* Bluetooth is on the same dongle: a setup from the phone gets its time. Once started it runs until
     * the next start of the Nano, so it cannot switch the watching off for good */
    if (ble_dev_is_run() && bad && now_ms - bad < SH_WLINK_SETUP_MS)
        watch = 0;
    if (sh_wlink_due(st, now_ms, watch, state)) {
        read_cli("wpa_cli -i " WIFI_DEV_STA_NAME " scan_results 2>/dev/null", scan, sizeof scan);
        read_cli("wpa_cli -i " WIFI_DEV_STA_NAME " list_networks 2>/dev/null", nets, sizeof nets);
        air = sh_wlink_air(scan, nets);
    }
    long down = st->down_ms ? (long)((now_ms - st->down_ms) / 1000) : 0;
    int  act  = sh_wlink_step(st, now_ms, watch, state, air);
    if (act == SH_WLINK_NONE)
        return;
    snprintf(why, sizeof why, "%s for %ld s%s", sh_wlink_text(state), down,
            air == SH_WLINK_AIR_OTHERS       ? ", only other networks seen" :
                    air == SH_WLINK_AIR_OURS ? ", our network seen" :
                                               ", no network seen");
    char ev[160];
    switch (act) {
    case SH_WLINK_JOIN:
        snprintf(ev, sizeof ev, "%s - joining again", why);
        sh_health_event(SH_H_WIFI, ev);
        osif_log(OSIF_LOG_WARN, "SolarHash Wi-Fi: %s", ev);
        read_cli("wpa_cli -i " WIFI_DEV_STA_NAME " reconfigure 2>/dev/null", nets, sizeof nets);
        break;
    case SH_WLINK_RESET:
        osif_log(OSIF_LOG_WARN, "SolarHash Wi-Fi: %s - dongle reset %d", why, st->resets);
        pthread_mutex_lock(&g_wl);
        if (!g_st.off_until)
            g_st.manual = 1; /* the rule does it and writes the health event */
        pthread_mutex_unlock(&g_wl);
        break;
    case SH_WLINK_REBOOT:
        snprintf(ev, sizeof ev, "%s, %d dongle resets - reboot", why, SH_WLINK_RESETS);
        osif_log(OSIF_LOG_WARN, "SolarHash Wi-Fi: %s (once)", ev);
        mark_store(SH_WLINK_KEY_REBOOTED, 1);
        sh_health_event(SH_H_WIFI_BOOT, ev);
        pthread_mutex_lock(&g_wl);
        g_link_reboot = 1;
        pthread_mutex_unlock(&g_wl);
        break;
    case SH_WLINK_BACK:
        osif_log(OSIF_LOG_OP, "SolarHash Wi-Fi: connected again after %ld s", down);
        mark_store(SH_WLINK_KEY_REBOOTED, 0);
        break;
    default:
        break;
    }
}

static void *link_thread(void *arg)
{
    static sh_wlink_st st;
    char               buf[8];
    (void)arg;
    st.rebooted = mm_cfgstore_get(SH_WIFI_SECT, SH_WLINK_KEY_REBOOTED, buf, sizeof buf) == 0 &&
            buf[0] == '1';
    for (;;) {
        link_tick(&st, osif_now_ms());
        usleep(SH_WLINK_TICK_MS * 1000u);
    }
    return NULL;
}

static void link_start(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, link_thread, NULL) != 0)
        osif_log(OSIF_LOG_ERR, "SolarHash Wi-Fi: the connection is not watched (no thread)");
    else
        pthread_detach(t);
}

void sh_wifi_rule(void *ctx, uint64_t now_ms)
{
    char buf[8];
    int  act;

    (void)ctx;
    pthread_mutex_lock(&g_wl);
    if (!g_loaded) {
        g_st.rebooted = mm_cfgstore_get(SH_WIFI_SECT, SH_WIFI_KEY_REBOOTED, buf, sizeof buf) == 0 &&
                buf[0] == '1';
        g_loaded = 1;
        link_start();
    }
    int reboot    = g_link_reboot;
    g_link_reboot = 0;
    int present   = sh_wifi_present();
    act           = sh_wifi_step(&g_st, now_ms, present);
    int cycles = g_st.cycles, hard = g_st.hard;
    pthread_mutex_unlock(&g_wl);

    if (reboot) {
        (void)mm_system_reboot(MC_BOOTBY_NETDEV_OUT, 0);
        return;
    }
    switch (act) {
    case SH_WIFI_POWER_OFF:
        osif_log(OSIF_LOG_OP, "SolarHash Wi-Fi: %s – dongle power off for %d s (cycle %d)",
                present ? "usb-reset requested" : "no wlan0",
                (hard ? SH_WIFI_HARD_MS : SH_WIFI_OFF_MS) / 1000, cycles);
        sh_health_event(SH_H_WIFI, present ? "dongle reset requested" : "no wlan0 – dongle reset");
        if (hard) {
            hard_reset();
            break;
        }
        if (usb_power(0) != 0) {
            usb_reauth("no power switch"); /* 0.7.2: at least the software reset */
            pthread_mutex_lock(&g_wl);
            g_st.off_until = 0; /* no switch: the reset of the whole USB is next */
            g_st.next_ms   = now_ms + SH_WIFI_SETTLE_MS;
            pthread_mutex_unlock(&g_wl);
        }
        break;
    case SH_WIFI_POWER_ON: {
        char dev[64];
        if (hard) /* its thread does it */
            break;
        if (usb_power(1) == 0)
            osif_log(OSIF_LOG_OP, "SolarHash Wi-Fi: dongle power on, waiting for wlan0");
        if (present)
            usb_reauth("wlan0 stayed during the power cut");
        else if (sh_wifi_usb_find(SH_WIFI_USB_DEVICES, dev, sizeof dev) == 0)
            usb_reauth("dongle on USB without wlan0");
        break;
    }
    case SH_WIFI_BACK:
        osif_log(OSIF_LOG_OP, "SolarHash Wi-Fi: wlan0 back after %d power cycle(s)",
                cycles ? cycles : 1);
        mark_store(SH_WIFI_KEY_REBOOTED, 0);
        break;
    case SH_WIFI_REBOOT:
        osif_log(OSIF_LOG_WARN, "SolarHash Wi-Fi: no wlan0 after %d resets of the dongle – reboot",
                cycles);
        mark_store(SH_WIFI_KEY_REBOOTED, 1);
        sh_health_event(SH_H_WIFI_BOOT, "no wlan0 after the dongle power cycles – reboot");
        (void)mm_system_reboot(MC_BOOTBY_NETDEV_OUT, 0);
        break;
    default:
        break;
    }
}

mc_set_result sh_wifi_route(uint16_t op, const struct mc_ctrl_cmd *c)
{
    (void)op;
    if (c->v.sh_wifi.kind != SH_WIFI_USB_RESET)
        return MC_SET_ERR_ARG;
    pthread_mutex_lock(&g_wl);
    int busy = g_st.off_until != 0;
    if (!busy)
        g_st.manual = 1;
    pthread_mutex_unlock(&g_wl);
    return busy ? MC_SET_ERR_STATE : MC_SET_OK;
}
