// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test ovládání z aplikace: co port 4028 přijme zapnutý a vypnutý, proti skutečnému kódu API.
 */
#include "api_plugin_cmds.h"
#include "sh_app.h"

#include "mc_api_cmds.h"
#include "mc_api_qrlogin.h"
#include "osif.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define SYSTEMCFG SH_APP_FILE ".ini"

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        int ok_ = !!(cond); \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        if (!ok_) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

static char g_log[1024]; /* everything written, the detailed lines too */
void        osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    char    line[300];
    va_list ap;
    (void)lvl;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    size_t n = strlen(g_log);
    snprintf(g_log + n, sizeof g_log - n, "%s\n", line);
}

static uint64_t g_now = 1000;
uint64_t        osif_now_ms(void)
{
    return g_now;
}

static mc_set_result taken(uint16_t op, const char *args, const mc_api_stats *s, char *msg,
        size_t msgcap, void *ctx)
{
    (void)op;
    (void)args;
    (void)s;
    (void)ctx;
    snprintf(msg, msgcap, "ok");
    return MC_SET_OK;
}

static unsigned flags_of(const char *name)
{
    unsigned f = 0;
#define FLAGS_OF(n, fn, op, flags, before, reads) \
    if (!strcmp(name, n)) \
        f = (flags);
    API_PLUGIN_SETTERS(FLAGS_OF)
    return f;
}

static void ini_write(const char *pass)
{
    FILE *f = fopen(SYSTEMCFG, "w");
    if (f) {
        fprintf(f, "[syscfg]\nwebuser = admin\nwebpass = %s\n", pass);
        fclose(f);
    }
}

/* mm_miner writes activation.ini */
static int g_act_calls, g_act_rc;
int        cfgwr_write_activation(const char *path)
{
    g_act_calls += !strcmp(path, "/data/userconfig/activation.ini");
    return g_act_rc;
}

/* 1: the server on 4028 answers "Access denied" (mc_api_server.c asks exactly this) */
static int denied(const char *req)
{
    return mc_api_cmd_writes(req, "ascset");
}

int main(void)
{
    static const char *const app[]   = { "ascset|0,workmode,set,1",
          "ascset|0,ledset,1-100-100-255-50-50", "ascset|0,softoff,1:1766500000",
          "ascset|0,softon,1:1766500000", "ascset|0,reboot,0",
          "{\"command\":\"ascset\",\"parameter\":\"0,workmode,set,2\"}" };
    static const char *const never[] = { "ascset|0,sh-tune,boost-on", "ascset|0,sh-app,on",
        "ascset|0,sh-app,restore-activation", "ascset|0,sh-lic,cancel", "ascset|0,sh-signal,test",
        "ascset|0,sh-wnet,keep", "ascset|0,wallpaper,none", "ascset|0,reboot_web,0",
        "ascset|0,fan-spd,50", "ascset|0,xx\"]|y,1" };
    char                     msg[128];
    int                      bad = 0;

    unlink(SH_APP_FILE);
    for (size_t i = 0; i < sizeof app / sizeof app[0]; i++)
        bad += !denied(app[i]);
    CHECK(!bad, "off (as delivered): 4028 only reads");
    CHECK(!denied("ascset|0,help"), "help is a read");
    CHECK(sh_app_setter(0, "", NULL, msg, sizeof msg, NULL) == MC_SET_INFO &&
                    !strcmp(msg, "APP[off] SEEN[workmode ledset softoff softon reboot]"),
            "what was refused is told once: %s", msg);
    CHECK(sh_app_setter(0, "on", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                    access(SH_APP_FILE, F_OK) == 0,
            "on, stored: %s", msg);
    bad = 0;
    for (size_t i = 0; i < sizeof app / sizeof app[0]; i++)
        bad += denied(app[i]);
    CHECK(!bad, "on: mode, light, standby and restart are taken");
    bad = 0;
    for (size_t i = 0; i < sizeof never / sizeof never[0]; i++)
        bad += !denied(never[i]);
    CHECK(!bad, "on: nothing of sh-*, no wallpaper, no unknown setting");
    sh_app_setter(0, NULL, NULL, msg, sizeof msg, NULL);
    CHECK(strstr(msg, "APP[on] SEEN[") && strlen(msg) < 112 && !strpbrk(msg, "\"|\\") &&
                    strstr(msg, "fan-spd"),
            "the newest names, plain, and it fits: %s", msg);
    CHECK(sh_app_setter(0, "yes", NULL, msg, sizeof msg, NULL) == MC_SET_ERR_ARG, "nonsense: %s",
            msg);
    CHECK(sh_app_setter(0, "off", NULL, msg, sizeof msg, NULL) == MC_SET_OK &&
                    access(SH_APP_FILE, F_OK) != 0 && denied(app[0]),
            "off again: refused");
    {
        mc_api_stats st;
        memset(&st, 0, sizeof st);
        CHECK(sh_app_setter(0, "restore-activation", &st, msg, sizeof msg, NULL) == MC_SET_OK &&
                        g_act_calls == 1 && access(SH_APP_FILE, F_OK) != 0,
                "ADR-0066: the activation from the backup is written, the switch stays: %s", msg);
        st.activation = 1;
        CHECK(sh_app_setter(0, "restore-activation", &st, msg, sizeof msg, NULL) == MC_SET_OK &&
                        g_act_calls == 1,
                "activated already: nothing written: %s", msg);
        st.activation = 0;
        g_act_rc      = -1;
        CHECK(sh_app_setter(0, "restore-activation", &st, msg, sizeof msg, NULL) == MC_SET_ERR_HW,
                "a failed write is said: %s", msg);
    }

    printf("== ADR-0076: guesses of the password on 4028, the factory password, the log\n");
    {
        static const char pw[] = "ascset|0,password,guess,new";
        int               n    = 0;
        sh_app_setter(0, "on", NULL, msg, sizeof msg, NULL);
        for (; n < 20 && !denied(pw); n++)
            sh_app_result("password", MC_SET_ERR_ARG);
        CHECK(n == 5, "closed after %d wrong passwords", n);
        CHECK(denied("ascset|0,qr_auth,a,b") && denied("ascset|0,PASSWORD,a,b") &&
                        !denied(app[0]) && !denied(app[2]),
                "every way to guess is closed, the mode and the standby are not");
        g_now += SH_APP_TRY_MS - 1;
        CHECK(denied(pw), "still closed at the end of the minute");
        g_now += 1;
        CHECK(!denied(pw), "open again after a minute");
        for (int i = 0; i < 4; i++)
            sh_app_result("password", MC_SET_ERR_ARG);
        g_now += SH_APP_TRY_MS;
        sh_app_result("password", MC_SET_ERR_ARG);
        CHECK(!denied(pw), "wrong ones over more than a minute do not add up");
        for (int i = 0; i < 3; i++)
            sh_app_result("password", MC_SET_ERR_ARG);
        sh_app_result("password", MC_SET_INFO); /* the SDK's answer to a right one */
        sh_app_result("password", MC_SET_ERR_ARG);
        CHECK(!denied(pw), "a right password starts the count again");
        mc_api_set_peer_trusted(1);
        for (int i = 0; i < 20; i++)
            sh_app_result("password", MC_SET_ERR_ARG);
        mc_api_set_peer_trusted(0);
        CHECK(!denied(pw), "the web has its own guard and does not close 4028");
        for (int i = 0; i < 20; i++)
            sh_app_result("workmode", MC_SET_ERR_ARG);
        CHECK(!denied(pw), "other refused settings do not count");

        ini_write(SH_APP_FACTORY_PASS);
        sh_app_setter(0, NULL, NULL, msg, sizeof msg, (void *)SYSTEMCFG);
        CHECK(!strstr(msg, "PW["), "4028 is not told about the factory password: %s", msg);
        mc_api_set_peer_trusted(1);
        sh_app_setter(0, NULL, NULL, msg, sizeof msg, (void *)SYSTEMCFG);
        CHECK(strstr(msg, "APP[on] PW[factory] SEEN[") == msg, "the page is: %s", msg);
        ini_write("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
        sh_app_setter(0, NULL, NULL, msg, sizeof msg, (void *)SYSTEMCFG);
        CHECK(strstr(msg, "APP[on] SEEN[") == msg, "an own password: nothing said: %s", msg);
        unlink(SYSTEMCFG);
        sh_app_setter(0, NULL, NULL, msg, sizeof msg, (void *)SYSTEMCFG);
        CHECK(strstr(msg, "APP[on] SEEN[") == msg, "no file: nothing said");
        mc_api_set_peer_trusted(0);

        mc_api_stats st;
        memset(&st, 0, sizeof st);
        mc_api_setter_reset();
        mc_api_setter_declare("sh-wnet", flags_of("sh-wnet"), NULL, NULL);
        mc_api_setter_declare("sh-pools", flags_of("sh-pools"), NULL, NULL);
        mc_api_setter_register("sh-wnet", 0, taken, NULL);
        mc_api_setter_register("sh-pools", 0, taken, NULL);
        g_log[0] = '\0';
        mc_api_setter_run("ascset|0,sh-wnet,join-446f6d61-54616a6e65", &st, msg, sizeof msg);
        mc_api_setter_run("ascset|0,sh-pools,set-1-54616a6e65", &st, msg, sizeof msg);
        CHECK(strstr(g_log, "sh-wnet") && strstr(g_log, "sh-pools") && !strstr(g_log, "54616a6e65"),
                "the passwords of the Wi-Fi and of a pool never reach the log, not even the "
                "detailed one");
    }

    printf("test_sh_app: %d FAIL\n", g_fail);
    return g_fail ? 1 : 0;
}
