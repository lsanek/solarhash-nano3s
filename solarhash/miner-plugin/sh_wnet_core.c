// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – change of the Wi-Fi from the web, in
 * core_miner (0.8.18, krok 92, ADR-0050). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Příkaz sh-wnet: nová síť přes wpa_cli bez uložení, časovač 45 s / 2 min, potvrzení uloží,
 *     jinak se vrátí uložená (předchozí) síť; SSID ani heslo se nikde nezapisují do logu.
 */
#include "api_plugin_cmds.h"
#include "sh_quiet.h"
#include "sh_wnet.h"

#include "osif.h"

#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

#define SH_WNET_IF      "wlan0"
#define SH_WNET_TICK_MS 1000

static pthread_mutex_t g_wn = PTHREAD_MUTEX_INITIALIZER; /* guards g_st, g_id, g_thread */
static sh_wnet_st      g_st;
static int             g_id = -1; /* the new network in wpa_supplicant */
static int             g_thread;

/* wpa_cli with argv (no shell); its output in out; 0 = it ran and exited 0. Weak: host tests */
__attribute__((weak)) int sh_wnet_cli(const char *const argv[], char *out, size_t cap)
{
    int fd[2];
    if (out && cap)
        out[0] = '\0';
    if (pipe(fd) != 0)
        return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(fd[0]);
        close(fd[1]);
        return -1;
    }
    if (pid == 0) {
        dup2(fd[1], 1);
        close(fd[0]);
        close(fd[1]);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(fd[1]);
    size_t  n = 0;
    ssize_t r;
    char    sink[256];
    while ((r = read(fd[0], out && n + 1 < cap ? out + n : sink,
                    out && n + 1 < cap ? cap - n - 1 : sizeof sink)) > 0)
        if (out && n + 1 < cap)
            n += (size_t)r;
    close(fd[0]);
    if (out && cap)
        out[n < cap ? n : cap - 1] = '\0';
    int st = 0;
    if (waitpid(pid, &st, 0) < 0)
        return -1;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}

__attribute__((weak)) void sh_wnet_sleep_ms(unsigned ms)
{
    usleep(ms * 1000u);
}

static int cli(const char *a1, const char *a2, const char *a3, const char *a4, char *out,
        size_t cap)
{
    const char *argv[] = { "wpa_cli", "-i", SH_WNET_IF, a1, a2, a3, a4, NULL };
    char        tmp[256];
    if (!out)
        out = tmp, cap = sizeof tmp;
    if (sh_wnet_cli(argv, out, cap) != 0)
        return -1;
    return strncmp(out, "FAIL", 4) ? 0 : -1;
}

/* COMPLETED with an address: 1 and the address in ip */
static int connected(char *ip, size_t cap)
{
    char out[1024];
    ip[0] = '\0';
    if (cli("status", NULL, NULL, NULL, out, sizeof out) != 0)
        return 0;
    const char *a = strstr(out, "\nip_address="), *w = strstr(out, "wpa_state=COMPLETED");
    if (a) {
        a += 12;
        size_t n = strcspn(a, "\r\n");
        if (n >= cap)
            n = cap - 1;
        memcpy(ip, a, n);
        ip[n] = '\0';
    }
    return w && ip[0];
}

static void revert_locked(int why) /* g_wn held */
{
    g_st.state = SH_WNET_BACK;
    g_st.why   = why;
    g_id       = -1;
    if (cli("reconfigure", NULL, NULL, NULL, NULL, 0) != 0)
        osif_log(OSIF_LOG_ERR,
                "SolarHash Wi-Fi change: reconfigure refused – the saved network "
                "comes back at the next start");
    osif_log(OSIF_LOG_OP, "SolarHash Wi-Fi change: back to the saved network (%s)",
            why == SH_WNET_WHY_FAIL           ? "the new one did not connect"
                    : why == SH_WNET_WHY_TIME ? "not confirmed within 2 min"
                                              : "by the user");
}

void sh_wnet_tick(uint64_t now_ms)
{
    char ip[16];
    pthread_mutex_lock(&g_wn);
    int busy = g_st.state == SH_WNET_JOIN || g_st.state == SH_WNET_WAIT;
    pthread_mutex_unlock(&g_wn);
    if (!busy)
        return;
    int c = connected(ip, sizeof ip); /* outside the lock: wpa_cli may take a while */
    pthread_mutex_lock(&g_wn);
    int act = sh_wnet_step(&g_st, now_ms, c, ip);
    if (act == SH_WNET_ACT_WAIT)
        osif_log(OSIF_LOG_OP,
                "SolarHash Wi-Fi change: the new network connected (%s), waiting "
                "2 min for the confirmation",
                ip);
    if (act == SH_WNET_ACT_REVERT)
        revert_locked(g_st.why);
    pthread_mutex_unlock(&g_wn);
}

static void *run(void *arg)
{
    (void)arg;
    for (;;) {
        sh_wnet_tick(osif_now_ms());
        sh_wnet_sleep_ms(SH_WNET_TICK_MS);
        pthread_mutex_lock(&g_wn);
        int busy = g_st.state == SH_WNET_JOIN || g_st.state == SH_WNET_WAIT;
        if (!busy)
            g_thread = 0;
        pthread_mutex_unlock(&g_wn);
        if (!busy)
            return NULL;
    }
}

/* the timer thread; weak: the host tests tick by hand */
__attribute__((weak)) int sh_wnet_thread_start(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, run, NULL) != 0)
        return -1;
    pthread_detach(t);
    return 0;
}

static int join_locked(const char *ssid, const char *psk, uint64_t now_ms) /* g_wn held */
{
    char out[64], id[16], hex[2 * SH_WNET_SSID_MAX + 1], q[SH_WNET_PSK_MAX + 8];
    if (cli("add_network", NULL, NULL, NULL, out, sizeof out) != 0 || atoi(out) < 0 ||
            out[0] < '0' || out[0] > '9')
        return -1;
    g_id = atoi(out);
    snprintf(id, sizeof id, "%d", g_id);
    for (size_t i = 0; ssid[i]; i++)
        snprintf(hex + 2 * i, 3, "%02x", (unsigned char)ssid[i]);
    int bad = cli("set_network", id, "ssid", hex, NULL, 0); /* unquoted = hex */
    if (*psk) {
        snprintf(q, sizeof q, "\"%s\"", psk);
        bad |= cli("set_network", id, "key_mgmt", "WPA-PSK", NULL, 0);
        bad |= cli("set_network", id, "psk", q, NULL, 0);
        memset(q, 0, sizeof q);
    } else {
        bad |= cli("set_network", id, "key_mgmt", "NONE", NULL, 0);
    }
    bad |= cli("select_network", id, NULL, NULL, NULL, 0); /* the others off, nothing saved */
    if (bad) {
        cli("remove_network", id, NULL, NULL, NULL, 0);
        revert_locked(SH_WNET_WHY_FAIL);
        return -1;
    }
    memset(&g_st, 0, sizeof g_st);
    g_st.state    = SH_WNET_JOIN;
    g_st.until_ms = now_ms + SH_WNET_JOIN_MS;
    osif_log(OSIF_LOG_OP, "SolarHash Wi-Fi change: joining a new network (%s), %d s to connect",
            *psk ? "WPA" : "open", SH_WNET_JOIN_MS / 1000);
    return 0;
}

static int keep_locked(void) /* g_wn held */
{
    char out[1024], id[16];
    if (cli("list_networks", NULL, NULL, NULL, out, sizeof out) != 0)
        return -1;
    for (char *l = strchr(out, '\n'); l && l[1]; l = strchr(l + 1, '\n')) {
        int n = atoi(l + 1);
        if ((l[1] >= '0' && l[1] <= '9') && n != g_id) {
            snprintf(id, sizeof id, "%d", n);
            cli("remove_network", id, NULL, NULL, NULL, 0); /* the old one: the new one stays */
        }
    }
    if (cli("save_config", NULL, NULL, NULL, NULL, 0) != 0)
        return -1;
    g_st.state = SH_WNET_KEPT;
    osif_log(OSIF_LOG_OP, "SolarHash Wi-Fi change: the new network confirmed and saved");
    return 0;
}

int sh_wnet_reads(const char *args)
{
    return !args || !*args;
}

mc_set_result sh_wnet_setter(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    char ssid[SH_WNET_SSID_MAX + 2], psk[SH_WNET_PSK_MAX + 2];
    (void)op;
    (void)s;
    (void)ctx;
    if (!msg || !msgcap)
        return MC_SET_ERR_ARG;
    int a = sh_wnet_args(args, ssid, sizeof ssid, psk, sizeof psk);
    if (a < 0) {
        memset(psk, 0, sizeof psk);
        snprintf(msg, msgcap, "sh-wnet: use join-<hex SSID>-<hex password or nothing>, keep, back");
        return MC_SET_ERR_ARG;
    }
    uint64_t      now = osif_now_ms();
    mc_set_result res = MC_SET_OK;
    pthread_mutex_lock(&g_wn);
    int busy = g_st.state == SH_WNET_JOIN || g_st.state == SH_WNET_WAIT;
    if (a == SH_WNET_OP_JOIN) {
        if (busy)
            res = MC_SET_ERR_STATE; /* one change at a time */
        else if (join_locked(ssid, psk, now) != 0)
            res = MC_SET_ERR_HW;
        else if (!g_thread) {
            if (sh_wnet_thread_start() == 0) {
                g_thread = 1;
            } else {
                revert_locked(SH_WNET_WHY_FAIL); /* no timer = no way back: not at all */
                res = MC_SET_ERR_HW;
            }
        }
    } else if (a == SH_WNET_OP_KEEP) {
        if (g_st.state != SH_WNET_WAIT)
            res = MC_SET_ERR_STATE;
        else if (keep_locked() != 0)
            res = MC_SET_ERR_HW;
    } else if (a == SH_WNET_OP_BACK) {
        if (!busy)
            res = MC_SET_ERR_STATE;
        else
            revert_locked(SH_WNET_WHY_USER);
    }
    memset(psk, 0, sizeof psk);
    memset(ssid, 0, sizeof ssid);
    sh_wnet_describe(&g_st, now, msg, msgcap);
    pthread_mutex_unlock(&g_wn);
    if (a == SH_WNET_OP_READ) {
        sh_read_quiet();
        return MC_SET_INFO;
    }
    return res;
}

/* back to a fresh start (host tests) */
void sh_wnet_core_reset(void)
{
    pthread_mutex_lock(&g_wn);
    memset(&g_st, 0, sizeof g_st);
    g_id     = -1;
    g_thread = 0;
    pthread_mutex_unlock(&g_wn);
}
