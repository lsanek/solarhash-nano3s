// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for miner_web – integration test with the SDK router.
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test rozšíření webu se skutečným routerem SDK (přihlášení, cookie, token).
 *
 * Reuses the fixtures of the SDK's own router test (apps/miner-web/tests/test_router.c,
 * MIT, Canaan) – its main() is renamed and not run – and drives web_route() with
 * the SolarHash plugin linked in place of the stub.
 */
#define main sdk_test_router_main
#include "test_router.c"
#undef main

int  sh_web_cookie_revoked(const char *cookie);
void sh_web_cookie_reset(void);
void sh_web_cookie_login(const char *cookie);

static int g_sh_fail;
#define SH_CHECK(cond, ...) \
    do { \
        if (cond) { \
            printf("  ok: "); \
        } else { \
            printf("  FAIL: "); \
            g_sh_fail++; \
        } \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

int main(void)
{
    char         out[2048];
    web_response r;
    size_t       n = 0;

    strcpy(cred.user, "admin");
    strcpy(cred.pass, CRED_PASS);
    cred.loaded   = 1;
    tele.hwtype   = "Avalon Nano3s";
    tele.version  = "0.2.0";
    ctx.creds     = &cred;
    ctx.telemetry = &tele;
    ctx.activated = 1;
    mkdir("router_weblog", 0755);
    mkdir("router_log", 0755);
    unlink(SH_WEB_SESSIONS_PATH);
    sh_web_cookie_login(COOKIE); /* krok 119: the session of all tests below */

    printf("== SolarHash web plugin with the SDK router\n");
    const web_rest_resource *t = web_plugin_rest(&n);
    SH_CHECK(n == 1 && t && !strcmp(t[0].path, "solarhash") && t[0].top == NULL && t[0].ascset &&
                    !strcmp(t[0].ascset[0], "sh-power") && t[0].ascset[1] &&
                    !strcmp(t[0].ascset[1], "sh-fan") && t[0].ascset[2] &&
                    !strcmp(t[0].ascset[2], "sh-tune") && !strcmp(t[0].ascset[3], "sh-wifi") &&
                    !strcmp(t[0].ascset[4], "sh-health") && t[0].ascset[5] &&
                    !strcmp(t[0].ascset[5], "sh-net") && t[0].ascset[6] &&
                    !strcmp(t[0].ascset[6], "sh-pools") && t[0].ascset[7] &&
                    !strcmp(t[0].ascset[7], "sh-light") && t[0].ascset[8] &&
                    !strcmp(t[0].ascset[8], "sh-pname") && t[0].ascset[9] &&
                    !strcmp(t[0].ascset[9], "sh-bbox") && t[0].ascset[10] &&
                    !strcmp(t[0].ascset[10], "sh-sound") && t[0].ascset[11] &&
                    !strcmp(t[0].ascset[11], "sh-wnet") && t[0].ascset[12] &&
                    !strcmp(t[0].ascset[12], "sh-lic") && t[0].ascset[13] &&
                    !strcmp(t[0].ascset[13], "sh-app") && !strcmp(t[0].ascset[14], "sh-split") &&
                    !strcmp(t[0].ascset[15], "sh-sv2") && !strcmp(t[0].ascset[16], "sh-flash") &&
                    !strcmp(t[0].ascset[17], "sh-signal") && t[0].ascset[18] == NULL,
            "one resource: solarhash, ascset sh-power, sh-fan, sh-tune, sh-wifi, sh-health, "
            "sh-net, sh-pools, sh-light, sh-pname, sh-bbox, sh-sound, sh-wnet, sh-lic, sh-app, "
            "sh-split, sh-sv2, sh-flash and sh-signal only");

    g_core_reply = "{\"STATUS\":[{\"STATUS\":\"I\",\"Code\":119,"
                   "\"Msg\":\"PMW[133750] VIN[27440] GHSspd[6553.00] JTH[20.411]\"}],\"id\":1}";
    rest(WEB_POST, "/api/v1/solarhash", "application/json", "{\"command\":\"sh-power\"}", NULL, 1,
            out, sizeof out, &r);
    SH_CHECK(r.status == 200 && g_core_calls == 1 && !strcmp(g_core_cmd, "ascset") &&
                    !strcmp(g_core_param, "0,sh-power") && strstr(out, "PMW[133750]"),
            "POST sh-power logged in -> core_miner ascset 0,sh-power, reply passed through "
            "(HTTP %d, %s %s)",
            r.status, g_core_cmd, g_core_param);

    g_core_reply = "{\"STATUS\":[{\"STATUS\":\"I\",\"Code\":119,"
                   "\"Msg\":\"FIXED[auto] TARGET[0:def 1:def 2:def] RANGE[70-95] "
                   "DUTY[25-100]\"}],\"id\":1}";
    rest(WEB_POST, "/api/v1/solarhash", "application/json", "{\"command\":\"sh-fan\"}", NULL, 1,
            out, sizeof out, &r);
    SH_CHECK(r.status == 200 && g_core_calls == 1 && !strcmp(g_core_param, "0,sh-fan") &&
                    strstr(out, "FIXED[auto]"),
            "POST sh-fan (read) -> ascset %s, reply passed through", g_core_param);

    g_core_reply = "{\"STATUS\":[{\"STATUS\":\"S\",\"Code\":118,\"Msg\":\"ok\"}],\"id\":1}";
    rest(WEB_POST, "/api/v1/solarhash", "application/json",
            "{\"command\":\"sh-fan\",\"parameter\":\"target-all-85\"}", NULL, 1, out, sizeof out,
            &r);
    SH_CHECK(g_core_calls == 1 && !strcmp(g_core_param, "0,sh-fan,target-all-85"),
            "POST sh-fan with parameter -> ascset %s", g_core_param);

    {
        const char *args[] = { "fixed-auto", "fixed-100", "fixed-25", "fixed-60", "target-2-95",
            "target-all-0", "night-35-22-7", "night-100-23-22", "night-off" };
        for (size_t i = 0; i < sizeof args / sizeof args[0]; i++) {
            char body[128];
            snprintf(body, sizeof body, "{\"command\":\"sh-fan\",\"parameter\":\"%s\"}", args[i]);
            char want[64];
            snprintf(want, sizeof want, "0,sh-fan,%s", args[i]);
            rest(WEB_POST, "/api/v1/solarhash", "application/json", body, NULL, 1, out, sizeof out,
                    &r);
            SH_CHECK(r.status == 200 && g_core_calls == 1 && !strcmp(g_core_param, want),
                    "POST sh-fan %s -> HTTP %d, ascset %s", args[i], r.status, g_core_param);
        }
    }

    rest(WEB_POST, "/api/v1/solarhash", "application/json",
            "{\"command\":\"sh-fan\",\"parameter\":\"fixed-50\"}", NULL, 0, out, sizeof out, &r);
    SH_CHECK(r.status == 401 && g_core_calls == 0,
            "sh-fan write not logged in -> 401, core not called");

    rest(WEB_POST, "/api/v1/solarhash", "application/json", "{\"command\":\"sh-power\"}", NULL, 0,
            out, sizeof out, &r);
    SH_CHECK(r.status == 401 && g_core_calls == 0, "not logged in -> 401, core_miner not called");

    rest(WEB_POST, "/api/v1/solarhash", "application/json", "{\"command\":\"reboot\"}", NULL, 1,
            out, sizeof out, &r);
    SH_CHECK(r.status == 400 && g_core_calls == 0,
            "any other command on /solarhash -> 400, core_miner not called");

    rest(WEB_POST, "/api/v1/solarhash", "application/json",
            "{\"command\":\"sh-power\",\"parameter\":\"x;reboot\"}", NULL, 1, out, sizeof out, &r);
    SH_CHECK(g_core_calls <= 1 && strncmp(g_core_param, "0,sh-power", 10) == 0 &&
                    strstr(g_core_param, "0,reboot") == NULL,
            "parameter stays an argument of sh-power (\"%s\")", g_core_param);

    rest(WEB_GET, "/api/v1/solarhash", NULL, NULL, NULL, 1, out, sizeof out, &r);
    SH_CHECK(g_core_calls == 0 && r.status != 200, "GET /solarhash is not a read -> refused (%d)",
            r.status);

    rest(WEB_POST, "/api/v1/led", "application/json",
            "{\"command\":\"ledmode\",\"parameter\":\"1\"}", NULL, 1, out, sizeof out, &r);
    SH_CHECK(g_core_calls == 1 && !strcmp(g_core_param, "0,ledmode,1"),
            "SDK resources unchanged with the plugin (led -> %s)", g_core_param);

    char path[256];
    int  concat = 0;
    SH_CHECK(web_plugin_file("miner.log", path, sizeof path, &concat) == -1,
            "plugin does not take over the SDK logs");
    concat = 1;
    SH_CHECK(web_plugin_file("sh-boost.json", path, sizeof path, &concat) == 0 &&
                    !strcmp(path, SH_BOOST_PATH) && concat == 0,
            "0.7.0: sh-boost.json = the autotest results file");
    SH_CHECK(web_plugin_file("sh-boost.json", path, 8, &concat) == -1 &&
                    web_plugin_file("../sh_boost.json", path, sizeof path, &concat) == -1,
            "short buffer / other names refused");
    concat = 1;
    SH_CHECK(web_plugin_file("sh-profiles.json", path, sizeof path, &concat) == 0 &&
                    !strcmp(path, SH_PROFILES_PATH) && concat == 0,
            "0.8.5: sh-profiles.json = the Boost profiles of mm_miner");
    SH_CHECK(web_plugin_file("sh-profiles.json", path, 8, &concat) == -1 &&
                    web_plugin_file("sh_profiles.json", path, sizeof path, &concat) == -1 &&
                    web_plugin_file(NULL, path, sizeof path, &concat) == -1,
            "0.8.5: short buffer, the file name itself and no name refused");
    SH_CHECK(web_plugin_file("sh-hist.json", path, sizeof path, &concat) == 0 &&
                    !strcmp(path, "/tmp/sh_hist.json") &&
                    web_plugin_file("sh-pool.json", path, sizeof path, &concat) == 0 &&
                    !strcmp(path, "/tmp/sh_pool.json"),
            "0.8.7: sh-hist.json and sh-pool.json = core_miner's files in RAM");
    SH_CHECK(web_plugin_file("sh-source.json", path, sizeof path, &concat) == 0 &&
                    !strcmp(path, "/tmp/sh_source.json"),
            "ADR-0056: sh-source.json = the state of the supply test in RAM");
    SH_CHECK(web_plugin_file("sh-pools.json", path, sizeof path, &concat) == 0 &&
                    !strcmp(path, "/data/userconfig/sh_pools.json"),
            "0.8.9: sh-pools.json = the list of pools on the flash");
    SH_CHECK(web_plugin_file("sh-pnames.json", path, sizeof path, &concat) == 0 &&
                    !strcmp(path, "/data/userconfig/sh_pnames.json"),
            "0.8.14: sh-pnames.json = the long profile names on the flash");
    SH_CHECK(web_plugin_file("sh-bbox.csv", path, sizeof path, &concat) == 0 &&
                    !strcmp(path, "/data/userconfig/sh_bbox.csv") &&
                    web_plugin_file("sh-learn.json", path, sizeof path, &concat) == 0 &&
                    web_plugin_file("sh-bbox-prev.csv", path, sizeof path, &concat) == 0 &&
                    !strcmp(path, "/data/userconfig/sh_bbox_prev.csv") &&
                    web_plugin_file("sh-bbox-x.csv", path, sizeof path, &concat) != 0,
            "0.8.16: the black box traces on the flash, nothing else");
    SH_CHECK(web_plugin_file("sh-crash-1766436000.csv", path, sizeof path, &concat) == 0 &&
                    concat == 0 && !strcmp(path, "/data/userconfig/sh_crash_1766436000.csv") &&
                    web_plugin_file("sh-diary-37.csv", path, sizeof path, &concat) == 0 &&
                    !strcmp(path, "/data/userconfig/sh_diary_37.csv") &&
                    web_plugin_file("sh-diary-x.csv", path, sizeof path, &concat) != 0 &&
                    web_plugin_file("sh-crash-.csv", path, sizeof path, &concat) != 0 &&
                    web_plugin_file("sh-crash-1234567890123.csv", path, sizeof path, &concat) !=
                            0 &&
                    web_plugin_file("sh-crash-1/../2.csv", path, sizeof path, &concat) != 0 &&
                    web_plugin_file("sh-crash-12.csv.x", path, sizeof path, &concat) != 0 &&
                    web_plugin_file("sh-crash-12.csv", path, 20, &concat) != 0,
            "krok 210: the records before a crash by their number, nothing else");
    SH_CHECK(web_plugin_file("sh-chiptune.csv", path, sizeof path, &concat) == 0 && concat == 1 &&
                    !strcmp(path, "/data/userconfig/sh_chiptune.csv") &&
                    web_plugin_file("sh-ct-prev.csv", path, sizeof path, &concat) == 0 &&
                    concat == 0 && !strcmp(path, "/data/userconfig/sh_chiptune.csv.prev") &&
                    web_plugin_file("sh_chiptune.csv", path, sizeof path, &concat) != 0,
            "krok 191: the journal of the tuning, its older part first, and the one before");

    printf("== 0.7.1: the Boost table through the router (0.7.0 answered 401 to the page)\n");
    {
        web_request q = { .method = WEB_POST,
            .path                 = "/runlog",
            .body                 = "sh-boost.json",
            .tls                  = 1,
            .auth_cookie          = COOKIE };
        unlink(SH_BOOST_PATH);
        web_route(&q, &ctx, out, sizeof out, &r);
        SH_CHECK(r.status == 404, "page logged in, no measurement yet -> 404 (HTTP %d)", r.status);
        FILE *bf = fopen(SH_BOOST_PATH, "w");
        if (bf) {
            fputs("{\"state\":\"done\",\"points\":[]}", bf);
            fclose(bf);
        }
        web_route(&q, &ctx, out, sizeof out, &r);
        SH_CHECK(r.status == 200 && r.serve_file && !strcmp(r.serve_file, SH_BOOST_PATH) &&
                        !r.serve_concat,
                "page logged in by the cookie, sh-boost.json -> 200, that file (0.7.0: 401) (HTTP "
                "%d)",
                r.status);
        q.auth_cookie = NULL;
        web_route(&q, &ctx, out, sizeof out, &r);
        SH_CHECK(r.status == 401 && r.serve_file == NULL, "not logged in -> 401");
        q.auth_cookie = "0123456789abcdef0123456789abcdef";
        web_route(&q, &ctx, out, sizeof out, &r);
        SH_CHECK(r.status == 401 && r.serve_file == NULL, "wrong cookie -> 401");
        q.auth_cookie = COOKIE;
        q.body        = "miner.log";
        web_route(&q, &ctx, out, sizeof out, &r);
        SH_CHECK(r.status == 401 && r.serve_file == NULL,
                "the logs stay token only: cookie + miner.log -> 401");
        q.body = "../sh_boost.json";
        web_route(&q, &ctx, out, sizeof out, &r);
        SH_CHECK(r.status == 401 && r.serve_file == NULL, "cookie + other name -> 401");
        q.body = "sh-boost.json";
        q.tls  = 0;
        web_route(&q, &ctx, out, sizeof out, &r);
        SH_CHECK(r.status == 403, "over plain HTTP -> 403");
        unlink(SH_BOOST_PATH);
    }

    printf("== 0.8.19 krok 98: ODHLÁSIT ends the session (Canaan's cookie stayed valid)\n");
    {
        unlink(SH_WEB_SESSIONS_PATH);
        sh_web_cookie_reset();
        sh_web_cookie_login(COOKIE);
        g_core_reply = "{\"STATUS\":[{\"STATUS\":\"I\",\"Code\":119,\"Msg\":\"PMW[1]\"}],\"id\":1}";
        rest(WEB_POST, "/api/v1/solarhash", "application/json", "{\"command\":\"sh-power\"}", NULL,
                1, out, sizeof out, &r);
        SH_CHECK(r.status == 200, "logged in by the cookie: 200");
        rest(WEB_DELETE, "/api/v1/session", NULL, NULL, NULL, 1, out, sizeof out, &r);
        SH_CHECK(r.status == 200 && strstr(r.extra_headers, "Max-Age=0"),
                "ODHLÁSIT: 200, cookie cleared");
        rest(WEB_POST, "/api/v1/solarhash", "application/json", "{\"command\":\"sh-power\"}", NULL,
                1, out, sizeof out, &r);
        SH_CHECK(r.status == 401 && g_core_calls == 0,
                "the same cookie after ODHLÁSIT: 401 (HTTP %d), core_miner not called", r.status);
        sh_web_cookie_reset(); /* a restart of miner_web: read again from the flash */
        SH_CHECK(sh_web_cookie_revoked(COOKIE),
                "still refused after a restart (kept on the flash)");
        web_request lq = { .method = WEB_POST,
            .path                  = "/api/v1/session",
            .body                  = "passwd=" COOKIE,
            .content_type          = "application/x-www-form-urlencoded",
            .remote_addr           = "192.168.0.50",
            .tls                   = 1 };
        web_route(&lq, &ctx, out, sizeof out, &r);
        SH_CHECK(r.status == 200, "a new login with the password: 200 (HTTP %d)", r.status);
        rest(WEB_POST, "/api/v1/solarhash", "application/json", "{\"command\":\"sh-power\"}", NULL,
                1, out, sizeof out, &r);
        SH_CHECK(r.status == 200, "after the new login the cookie is valid again (HTTP %d)",
                r.status);
        char other[40];
        snprintf(other, sizeof other, "%s", COOKIE);
        memcpy(other, "0badcafe", 8);
        SH_CHECK(sh_web_cookie_revoked(other) && sh_web_cookie_revoked("xyz") &&
                        !sh_web_cookie_revoked(NULL),
                "krok 119: the same password proof with another nonce: refused, junk too");
        sh_web_cookie_reset();
        SH_CHECK(!sh_web_cookie_revoked(COOKIE), "a restart logs nobody out");
        for (int i = 0; i < 70; i++) {
            snprintf(other, sizeof other, "%08x", i);
            sh_web_cookie_login(other);
        }
        SH_CHECK(sh_web_cookie_revoked("00000005") && !sh_web_cookie_revoked("00000006") &&
                        !sh_web_cookie_revoked("00000045"),
                "64 sessions, the oldest goes");
        g_rebooted = 0;
        sh_web_cookie_login(COOKIE);
        g_reboot_ok = 1;
        ctx.reboot  = rb_stub;
        rest(WEB_POST, "/api/v1/system/reboot", NULL, NULL, NULL, 1, out, sizeof out, &r);
        SH_CHECK(r.status == 200 && g_rebooted == 1,
                "krok 120: RESTART NANA as the page sends it: HTTP %d", r.status);
        rest(WEB_POST, "/api/v1/system/reboot", "application/json", NULL, NULL, 1, out, sizeof out,
                &r);
        SH_CHECK(r.status == 400 && g_rebooted == 1,
                "...a JSON type without a body is what was refused (HTTP %d)", r.status);
        unlink(SH_WEB_SESSIONS_PATH);
    }

    printf("test_sh_web: %d FAIL\n", g_sh_fail);
    return g_sh_fail ? 1 : 0;
}
