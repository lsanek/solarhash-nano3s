// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – test of the Stratum V2 logic (ADR-0072).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test adres V2, nastavení programu sh-sv2 a čtení skutečných řádků jeho hlášení.
 */
#include "sh_sv2.h"

#include <stdio.h>
#include <string.h>

static int g_fail;
#define CHECK(c, ...) \
    do { \
        int ok_ = (c); \
        g_fail += !ok_; \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

#define KEY "9anrRNhBh7869XtNnFcCuGBRZP51E635qGbu457J5kHdszhfRc3"

static int bad(const char *url)
{
    sh_sv2_addr a;
    return sh_sv2_url(url, &a) == -1;
}

static int line(const char *text, sh_sv2_line *l)
{
    return sh_sv2_read(text, l);
}

int main(void)
{
    sh_sv2_addr a;
    sh_sv2_line l;
    char        c[SH_SV2_CONF_CAP], big[400];

    CHECK(sh_sv2_url("stratum2+tcp://stratum.ckpool.org:3336/" KEY, &a) == 1 &&
                    !strcmp(a.host, "stratum.ckpool.org") && a.port == 3336 && !strcmp(a.key, KEY),
            "ckpool: %s %d %s", a.host, a.port, a.key);
    CHECK(sh_sv2_url("stratum2+tcp://v2.example.com/" KEY "/#xnsub", &a) == 1 && a.port == 3336 &&
                    !strcmp(a.key, KEY),
            "without a port it is 3336, a / or #.. at the end is fine");
    CHECK(sh_sv2_url("stratum+tcp://stratum.ckpool.org:3333", &a) == 0 && sh_sv2_url("", &a) == 0 &&
                    sh_sv2_url(NULL, &a) == 0 && sh_sv2_url("stratum2+tcp", &a) == 0,
            "V1 is not our business");
    CHECK(bad("stratum2+tcp://stratum.ckpool.org:3336") &&
                    bad("stratum2+tcp://stratum.ckpool.org:3336/") && bad("stratum2+tcp:///" KEY) &&
                    bad("stratum2+tcp://a:0/" KEY) && bad("stratum2+tcp://a:70000/" KEY) &&
                    bad("stratum2+tcp://a:/" KEY) && bad("stratum2+tcp://a:33x/" KEY) &&
                    bad("stratum2+tcp://a:-1/" KEY),
            "no key, no name, a wrong port: refused");
    CHECK(bad("stratum2+tcp://a:1/" KEY "0") && bad("stratum2+tcp://a:1/short") &&
                    bad("stratum2+tcp://a:1/" KEY KEY) && bad("stratum2+tcp://a\":1/" KEY) &&
                    bad("stratum2+tcp://a:1/" KEY " x"),
            "a key with 0, too short, too long, quotes, a space: refused");
    memset(big, 'a', sizeof big);
    memcpy(big, SH_SV2_SCHEME, strlen(SH_SV2_SCHEME));
    snprintf(big + 300, 100, ":1/%s", KEY);
    CHECK(bad(big), "a name of 285 characters: refused");

    sh_sv2_url("stratum2+tcp://stratum.ckpool.org:3336/" KEY, &a);
    CHECK(sh_sv2_conf(&a, "bc1qabc.NanoDoma_2", 34256, c, sizeof c) == 0 &&
                    strstr(c, "downstream_address = \"127.0.0.1\"\ndownstream_port = 34256\n") &&
                    strstr(c, "address = \"stratum.ckpool.org\"\nport = 3336\n") &&
                    strstr(c,
                            "authority_pubkey = \"" KEY "\"\nuser_identity = "
                            "\"bc1qabc.NanoDoma_2\"\n") &&
                    strstr(c, "enable_vardiff = false"),
            "the settings of the program");
    CHECK(sh_sv2_conf(&a, "a\"\nx = 1", 1, c, sizeof c) && sh_sv2_conf(&a, "a\\", 1, c, sizeof c) &&
                    sh_sv2_conf(&a, "", 1, c, sizeof c) && sh_sv2_conf(&a, NULL, 1, c, sizeof c) &&
                    sh_sv2_conf(&a, "a b", 1, c, sizeof c) && sh_sv2_conf(&a, "x", 1, c, 100),
            "a worker that would break the settings: refused");

    /* lines of the real program */
    CHECK(line("2026-12-24T10:29:36.697724Z  INFO translator_sv2::sv1::sv1_server: Translator "
               "Proxy: listening on 127.0.0.1:34255",
                  &l) == SH_SV2_L_READY,
            "ready");
    CHECK(line("2026-12-24T10:43:36.161490Z  INFO translator_sv2::sv2::channel_manager: "
               "SubmitSharesExtended: valid share, forwarding it to upstream | channel_id: 2, "
               "sequence_number: 1 ☑️",
                  &l) == SH_SV2_L_SENT,
            "a share sent");
    CHECK(line("2026-12-24T10:43:37.914618Z  INFO translator_sv2::sv2::channel_manager::"
               "mining_message_handler: Received: SubmitSharesSuccess(channel_id=2, "
               "last_sequence_number=1, new_submits_accepted_count=12, new_shares_sum=1) ✅",
                  &l) == SH_SV2_L_ACCEPT &&
                    l.n == 12,
            "12 accepted");
    CHECK(line("WARN Received: SubmitSharesError(channel_id=2, sequence_number=7, "
               "error_code=stale-share) ❌",
                  &l) == SH_SV2_L_REFUSE &&
                    !strcmp(l.code, "stale-share"),
            "one refused: %s", l.code);
    CHECK(line("2026-12-24T10:58:58.550487Z  WARN translator_sv2::sv2::channel_manager::"
               "mining_message_handler: Received: OpenMiningChannelError(request_id: 1, "
               "error_code: invalid-username)",
                  &l) == SH_SV2_L_FAIL &&
                    l.why == SH_SV2_REFUSED && !strcmp(l.code, "invalid-username"),
            "the worker refused: %s", l.code);
    CHECK(line("ERROR Received: SetupConnectionError(flags: 0x00000000, error_code: "
               "\"protocol-version-mismatch\")",
                  &l) == SH_SV2_L_FAIL &&
                    l.why == SH_SV2_REFUSED && !strcmp(l.code, "protocol-version-mismatch"),
            "the connection refused: %s", l.code);
    CHECK(line("2026-12-24T10:29:38.726214Z  INFO translator_sv2::sv2::channel_manager::"
               "mining_message_handler: Received: NewExtendedMiningJob(channel_id: 2, job_id: 1",
                  &l) == SH_SV2_L_HEARD,
            "a job");
    CHECK(line("2026-12-24T10:29:38.725669Z  INFO translator_sv2::sv1::sv1_server::"
               "downstream_message_handler: Received mining.configure from SV1 downstream",
                  &l) == SH_SV2_L_NONE &&
                    line("", &l) == SH_SV2_L_NONE,
            "what our miner says is not the pool");
#define FAILED \
    "WARN translator_sv2::translator_runtime: Attempt 1/3 failed for a:1: TproxyError { kind: "
    CHECK(line(FAILED "NetworkHelpersError(CodecError(NoiseSv2Error(InvalidCertificate(Signature",
                  &l) == SH_SV2_L_FAIL &&
                    l.why == SH_SV2_BAD_KEY,
            "another key");
    CHECK(line(FAILED "NetworkHelpersError(DnsResolutionFailed(\"DNS resolution failed", &l) ==
                            SH_SV2_L_FAIL &&
                    l.why == SH_SV2_NO_NAME,
            "an unknown name");
    CHECK(line(FAILED "Io(Os { code: 111, kind: ConnectionRefused", &l) == SH_SV2_L_FAIL &&
                    l.why == SH_SV2_NO_CONN && line(FAILED "Timeout(Elapsed(()))", &l) &&
                    l.why == SH_SV2_NO_CONN,
            "nobody answers");
    CHECK(line(FAILED "NetworkHelpersError(HandshakeTimeout)", &l) == SH_SV2_L_FAIL &&
                    l.why == SH_SV2_NOT_V2,
            "a V1 port");
    CHECK(line("Translator proxy config error: Bad `config` TOML deserialize: `Base58 code error: "
               "invalid checksum",
                  &l) == SH_SV2_L_FAIL &&
                    l.why == SH_SV2_BAD_ADDR,
            "a mistyped key");
    CHECK(line("2026-12-24T10:59:10.821008Z ERROR translator_sv2::io_task: Reader error "
               "error=SocketClosed",
                  &l) == SH_SV2_L_FAIL &&
                    l.why == SH_SV2_ENDED,
            "the pool closed the connection");
    printf("test_sh_sv2: %d FAIL\n", g_fail);
    return g_fail != 0;
}
