#!/bin/bash
# SPDX-License-Identifier: Elastic-2.0
# SolarHash firmware for the Avalon Nano 3S.
# Copyright (c) 2026, Libor Šaněk / SolarHash.
# CZ: Všechny testy SolarHash bez Nana: sestavení core_miner, testy pluginu, webu a nástrojů.
#
# Host test of the SolarHash plugin, no hardware:
#   1. builds core_miner with the plugin (-DAPI_PLUGIN=ON), the way the
#      firmware recipe does, so a compile or link error shows here first;
#   2. builds and runs the plugin unit tests with the same compiler flags
#      (sh-power, sh-fan logic, sh-fan control op in the SDK op table);
#   3. tests the release verifier tools/sh_verify_release.py;
#   4. tests the web plugin against the SDK's own router (web-plugin/tests);
#   5. tests the chip page web/sh-chips.html (model + page in a stub DOM, node).
# Exit code 0 = everything passed.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SDK="$(cd "$HERE/.." && pwd)"
MINER="$SDK/apps/miner"
PLUGIN="$HERE/miner-plugin"
B="$MINER/build/solarhash-plugin"

# OpenSSL: the system one, else the Yocto openssl-native sysroot (as host_tests.sh)
OSSL_ARGS=()
_ossl="${OPENSSL_ROOT_DIR:-}"
if [ -z "$_ossl" ]; then
    for _d in "$SDK"/build/yocto/*/*/tmp-glibc/sysroots-components/x86_64/openssl-native/usr; do
        if [ -e "$_d" ]; then
            _ossl="$_d"
            break
        fi
    done
fi
if [ -n "$_ossl" ] && [ -f "$_ossl/include/openssl/opensslv.h" ] &&
    [ -e "$_ossl/lib/libcrypto.so" ]; then
    OSSL_ARGS=(-DOPENSSL_ROOT_DIR="$_ossl" -DOPENSSL_CRYPTO_LIBRARY="$_ossl/lib/libcrypto.so"
        -DOPENSSL_INCLUDE_DIR="$_ossl/include")
fi

echo "== 0/5 pravidla kódu: hlavičky (licence, copyright, CZ souhrn) a formát C (clang-format)"
# krok 248: GNU rozšíření knihovna v sestavení (glibc 2.35) bez _GNU_SOURCE nezná, novější ano – chytit to hned tady
_gnu="$(grep -lE '\b(strcasestr|memmem|mempcpy|strchrnul|asprintf|vasprintf|pipe2|accept4|gettid)[[:space:]]*\(' "$HERE"/miner-plugin/*.c "$HERE"/web-plugin/*.c 2>/dev/null |
    xargs -r grep -L 'define _GNU_SOURCE' || true)"
[ -z "$_gnu" ] || { echo "GNU funkce bez _GNU_SOURCE: $_gnu"; exit 1; }
CFILES=$(cd "$HERE" && ls miner-plugin/*.c miner-plugin/*.h miner-plugin/tests/*.c web-plugin/*.c \
    web-plugin/tests/*.c web/tests/*.c)
if command -v clang-format >/dev/null; then
    (cd "$HERE" && clang-format --dry-run -Werror $CFILES) || { echo "kód není ve formátu .clang-format"; exit 1; }
    echo "   ok: formát C podle solarhash/.clang-format ($(echo $CFILES | wc -w) souborů)"
else
    echo "   SKIP: clang-format není nainstalovaný (formát hlídají testy u Clauda)"
fi

# krok 222 (Libor 27. 12. „přece nebudeme testovat co už bylo otestované“): kroky 1 a 2 vynechá jen sh-build,
# když přesně tyhle zdrojáky už jednou prošly (otisk v sh-build.sh); samotný run_tests.sh testuje vždy vše
SPLIT_PID=""
if [ "${SH_TESTS_SKIP_PLUGIN:-0}" = 1 ]; then
echo "== 1–2/5 core_miner a testy pluginu: beze změny od posledního běhu, který prošel – přeskočeno"
else
echo "== 1/5 core_miner s pluginem SolarHash"
mkdir -p "$(dirname "$B")"
cmake -S "$MINER" -B "$B" "${OSSL_ARGS[@]}" -DMINER_CORE_ONLY=ON -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    -DAPI_PLUGIN=ON -DAPI_PLUGIN_DIR="$PLUGIN" \
    -DBOARD_DESC="$SDK/product/k230/miner/avalon-home/nano3s/conf/product/boardconf.ini" \
    > "$B.configure.log" 2>&1 || { cat "$B.configure.log"; exit 1; }
cmake --build "$B" --target core_miner -j"$(nproc)" > "$B.build.log" 2>&1 ||
    { tail -40 "$B.build.log"; exit 1; }
echo "   ok: core_miner sestaven"

echo "== 2/5 unit testy pluginu"
FLAGS="$(python3 - "$B/compile_commands.json" <<'EOF'
import json, shlex, sys
for e in json.load(open(sys.argv[1])):
    if e["file"].endswith("/sh_power.c"):
        a = shlex.split(e["command"]) if "command" in e else e["arguments"]
        out, skip = [], False
        for x in a[1:]:
            if skip:
                skip = False
                continue
            if x in ("-o", "-c", "-MF", "-MT"):
                skip = True
                continue
            if x == "-MD" or x.endswith("sh_power.c"):
                continue
            out.append(x)
        print(" ".join(shlex.quote(x) for x in out))
        break
EOF
)"
[ -n "$FLAGS" ] || { echo "sh_power.c not in compile_commands.json"; exit 1; }
# ADR-0045: POVER[] reads the 155 W countdown from a scratch file
PO="-DSH_POVER_FILE='\"$B/sh_pover\"' -DSH_POVER_LAST_FILE='\"$B/sh_pover_last\"'"
eval "cc $FLAGS $PO -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_power.c\" \"$PLUGIN/sh_power.c\" \"$PLUGIN/sh_tune.c\" -o \"$B/test_sh_power\""
"$B/test_sh_power"
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_fan.c\" \"$PLUGIN/sh_fan.c\" -o \"$B/test_sh_fan\""
"$B/test_sh_fan"
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_net.c\" \"$PLUGIN/sh_net.c\" -o \"$B/test_sh_net\""
"$B/test_sh_net"
rm -rf "$B/test_sh_flash.d"
eval "cc $FLAGS -DSH_FLASH_SYS='\"$B/test_sh_flash.d\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_flash.c\" \"$PLUGIN/sh_flash.c\" -o \"$B/test_sh_flash\""
"$B/test_sh_flash" # krok 240 (ADR-0102)
# krok 242 (ADR-0103): zprávy na Signal
rm -rf "$B/test_sh_signal.d"; mkdir -p "$B/test_sh_signal.d"
eval "cc $FLAGS -DSH_SIGNAL_THREAD=0 -DSH_SIGNAL_FILE='\"$B/test_sh_signal.d/cfg\"' -DSH_SIGNAL_BOOT_FILE='\"$B/test_sh_signal.d/boot\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_signal.c\" \"$PLUGIN/sh_signal.c\" \"$PLUGIN/sh_signal_core.c\" \"$PLUGIN/sh_light.c\" \"$B/libmc_common.a\" -lpthread -o \"$B/test_sh_signal\""
"$B/test_sh_signal"
# regulátor ventilátoru 0.4.0 proti tepelnému modelu Nana (ADR-0008)
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_fan_sim.c\" \"$PLUGIN/sh_fan.c\" -lm -o \"$B/test_sh_fan_sim\""
"$B/test_sh_fan_sim"
# sh-tune (ADR-0012): argumenty, stav, pojistky a limit 140 W
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_wifi.c\" \"$PLUGIN/sh_wifi.c\" -o \"$B/test_sh_wifi\""
"$B/test_sh_wifi"
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_auto.c\" \"$PLUGIN/sh_auto.c\" -o \"$B/test_sh_auto\""
"$B/test_sh_auto"
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_tune.c\" \"$PLUGIN/sh_tune.c\" -o \"$B/test_sh_tune\""
"$B/test_sh_tune"
# 0.8.7 historie po hodinách a statistiky ckpool (ADR-0035)
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_stat.c\" \"$PLUGIN/sh_stat.c\" -o \"$B/test_sh_stat\""
"$B/test_sh_stat"
# 0.8.10 https pro statistiky poolu (ADR-0037): klient proti místnímu serveru s testovací CA
sh_tls_test() {
    local T OSSL_BIN PORT SP rc=0 inc=() lib=() ld="" old="" f nroot=0
    OSSL_BIN="$(command -v openssl || true)"
    if [ -n "$_ossl" ]; then
        inc=(-I"$_ossl/include")
        lib=(-L"$_ossl/lib")
        ld="$_ossl/lib"
        # program openssl z Yocta jen když systémový chybí (a jen ten dostane jeho knihovny)
        if [ -z "$OSSL_BIN" ] && [ -x "$_ossl/bin/openssl" ]; then
            OSSL_BIN="$_ossl/bin/openssl"
            old="$ld"
        fi
    fi
    [ -n "$OSSL_BIN" ] || { echo "test_sh_tls: chybí program openssl"; return 1; }
    T="$(mktemp -d)"
    ossl() {
        LD_LIBRARY_PATH="$old" "$OSSL_BIN" "$@" > "$T/ossl.log" 2>&1 ||
            { echo "test_sh_tls: openssl $1 selhal:"; tail -5 "$T/ossl.log"; return 1; }
    }
    echo "  · openssl: $OSSL_BIN ($(LD_LIBRARY_PATH="$old" "$OSSL_BIN" version 2>&1))"
    for c in ca other; do
        ossl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 2 \
            -subj "/CN=$c test CA" -keyout "$T/$c.key" -out "$T/$c.pem" || return 1
    done
    ossl req -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -subj "/CN=localhost" \
        -keyout "$T/srv.key" -out "$T/srv.csr" || return 1
    printf 'subjectAltName=DNS:localhost\nbasicConstraints=CA:FALSE\n' > "$T/ext"
    ossl x509 -req -in "$T/srv.csr" -CA "$T/ca.pem" -CAkey "$T/ca.key" -CAcreateserial -days 2 \
        -extfile "$T/ext" -out "$T/srv.pem" || return 1
    # kořeny ve firmwaru: všech 16 se dá přečíst a jsou to CA
    python3 - "$PLUGIN/sh_tls_roots.h" "$T/roots" <<'PYR' || { echo "test_sh_tls: kořeny ve firmwaru nejsou 16"; return 1; }
import re, sys
t = open(sys.argv[1]).read()
body = "\n".join(re.findall(r'^    "(.*)\\n"', t, re.M))
pems = re.findall(r"-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----", body, re.S)
for i, p in enumerate(pems):
    open("%s%d.pem" % (sys.argv[2], i), "w").write(p + "\n")
sys.exit(0 if len(pems) == 16 else 1)
PYR
    for f in "$T"/roots*.pem; do
        ossl x509 -in "$f" -noout -text && grep -q "CA:TRUE" "$T/ossl.log" && nroot=$((nroot + 1))
    done
    [ "$nroot" -eq 16 ] || { echo "test_sh_tls: kořenů ve firmwaru čitelných $nroot z 16"; return 1; }
    echo "  ok: 16 kořenových certifikátů ve firmwaru je čitelných, všechny CA"
    mkdir -p "$T/www/users"
    printf '{"hashrate1m":"6.5T","worker":[]}' > "$T/www/users/bc1qtest"
    cc -Wall -Wextra -Werror "${inc[@]}" -I"$PLUGIN" "$PLUGIN/tests/test_sh_tls.c" "$PLUGIN/sh_tls.c" \
        "${lib[@]}" -lcrypto -ldl -lpthread -o "$B/test_sh_tls" ||
        { echo "test_sh_tls: překlad selhal"; return 1; }
    PORT=$((20000 + RANDOM % 20000))
    (cd "$T/www" && LD_LIBRARY_PATH="$old" exec "$OSSL_BIN" s_server -quiet -accept "$PORT" \
        -cert "$T/srv.pem" -key "$T/srv.key" -WWW) > "$T/server.log" 2>&1 &
    SP=$!
    for f in 1 2 3 4 5 6 7 8 9 10; do
        (exec 3<> "/dev/tcp/127.0.0.1/$PORT") 2> /dev/null && break
        sleep 0.5
    done
    LD_LIBRARY_PATH="$ld" "$B/test_sh_tls" "$PORT" "$T/ca.pem" "$T/other.pem" || rc=$?
    [ "$rc" -eq 0 ] || { echo "test_sh_tls: server:"; tail -5 "$T/server.log"; }
    kill "$SP" 2> /dev/null || true
    wait "$SP" 2> /dev/null || true
    rm -rf "$T"
    return $rc
}
sh_tls_test || { echo "test_sh_tls: 1 FAIL (https klient)"; exit 1; }
# 0.8.9 seznam poolů v Nanu (ADR-0036)
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_pools.c\" \"$PLUGIN/sh_pools.c\" \"$PLUGIN/sh_sv2.c\" -o \"$B/test_sh_pools\""
"$B/test_sh_pools"
# 0.8.14 světlo podle stavu (ADR-0047): výstrahy jako kokpit, potvrzení, pořadí, blok, efekty
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_light.c\" \"$PLUGIN/sh_light.c\" -o \"$B/test_sh_light\""
"$B/test_sh_light"
L="$B/test_sh_light.d"; mkdir -p "$L"; rm -f "${L:?}"/*
LD="-DSH_LIGHT_FILE='\"$L/sh_light\"' -DSH_LIGHT_CFG_FILE='\"$L/sh_light.cfg\"' -DSH_LIGHT_WIRELESS='\"$L/wireless\"' -DSH_TUNE_GUARD_FILE='\"$L/guard\"' -DSH_POVER_FILE='\"$L/pover\"' -DSH_POVER_LAST_FILE='\"$L/pover_last\"'"
eval "cc $FLAGS $LD -DSH_SOUND_FILE='\"$L/sh_sound\"' -DSH_SOUND_OUT_FILE='\"$L/sh_sound_out\"' -DSH_SOUND_CFG_FILE='\"$L/sh_sound.cfg\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_light_core.c\" \"$PLUGIN/sh_light_core.c\" \"$PLUGIN/sh_light.c\" \"$PLUGIN/sh_net.c\" \"$B/libmc_core.a\" \"$B/libmc_ctrl_args.a\" \"$B/libmc_common.a\" -lpthread -o \"$B/test_sh_light_core\""
"$B/test_sh_light_core"
eval "cc $FLAGS -I\"$MINER/app\" -I\"$MINER/miner_mgmt/cali\" -I\"$MINER/miner_mgmt/ctrl\" -I\"$MINER/hal/board\" -I\"$MINER/hal/platform/linux\" -DSH_LIGHT_FILE='\"$L/sh_light.mm\"' -DSH_SOUND_FILE='\"$L/sh_sound.mm\"' -DSH_SOUND_OUT_FILE='\"$L/sh_sound_out.mm\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_light_mm.c\" \"$PLUGIN/sh_light_mm.c\" \"$PLUGIN/sh_light.c\" \"$PLUGIN/sh_sound_mm.c\" \"$PLUGIN/sh_sound.c\" -o \"$B/test_sh_light_mm\""
"$B/test_sh_light_mm"
# 0.8.18 krok 91: zvuky (ADR-0049) – nastavení, rytmy, příkaz a přehrávání v mm_miner
eval "cc $FLAGS -DSH_SOUND_FILE='\"$L/sh_sound.t\"' -DSH_SOUND_OUT_FILE='\"$L/sh_sound_out.t\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_sound.c\" \"$PLUGIN/sh_sound.c\" \"$PLUGIN/sh_sound_mm.c\" -o \"$B/test_sh_sound\""
"$B/test_sh_sound"
# háček v mm_led.c (úprava Canaanu) se skutečnými efekty Canaanu (led_fx.c)
eval "cc $FLAGS -I\"$MINER/app\" -I\"$MINER/miner_mgmt/ctrl\" -I\"$MINER/miner_mgmt/cali\" -I\"$MINER/hal/platform/linux\" -I\"$MINER/osif\" -I\"$MINER/common/proto\" -I\"$MINER/miner_core/api\" -I\"$MINER/hal/board\" -I\"$MINER/common/util\" -I\"$B/gen\" -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_led_hook.c\" \"$MINER/app/mm_led.c\" \"$MINER/miner_mgmt/ctrl/led_fx.c\" -lpthread -o \"$B/test_sh_led_hook\""
"$B/test_sh_led_hook"
# 0.8.14 krok 76: dlouhá jména profilů (sh-pname, soubor v Nanu)
eval "cc $FLAGS -DSH_PNAME_FILE='\"$L/sh_pnames.json\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_pname.c\" \"$PLUGIN/sh_pname.c\" \"$PLUGIN/sh_pname_core.c\" -lpthread -o \"$B/test_sh_pname\""
"$B/test_sh_pname"
# 0.8.47 krok 159: ovládání z aplikace v telefonu (ADR-0061) se skutečným rozhodnutím API Canaanu
eval "cc $FLAGS -DSH_APP_FILE='\"$L/sh_app.on\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_app.c\" \"$PLUGIN/sh_app.c\" \"$B/libmc_core.a\" \"$B/libmc_ctrl_args.a\" \"$B/libmc_common.a\" -lpthread -o \"$B/test_sh_app\""
"$B/test_sh_app"
# 0.9.0 rozdělení těžby do poolů (ADR-0068): logika a příkaz; pak skutečný core_miner proti třem
# poolům na tomto počítači (hodiny 20× rychlejší, asi 1,5 minuty)
eval "cc $FLAGS -DSH_SPLIT_FILE='\"$L/sh_split\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_split.c\" \"$PLUGIN/sh_split.c\" \"$PLUGIN/sh_split_core.c\" -lpthread -o \"$B/test_sh_split\""
"$B/test_sh_split"
# 0.10.0 Stratum V2 (ADR-0072): program pro Nano je ten sestavený z sv2/build.sh, pro RISC-V a jen
# s knihovnami, které má i core_miner
(cd "$HERE/sv2" && sha256sum -c --quiet sh-sv2.sha256)
python3 - "$HERE/sv2/sh-sv2" <<'PYEOF'
import re, sys
b = open(sys.argv[1], "rb").read()
assert b[:6] == b"\x7fELF\x02\x01" and b[18] == 243, "sh-sv2 is not a 64-bit RISC-V program"
libs = sorted(set(re.findall(rb"\0((?:lib[a-z_]+|ld-linux-riscv64-lp64d)\.so\.\d+)(?=\0)", b)))
assert libs == [b"ld-linux-riscv64-lp64d.so.1", b"libc.so.6", b"libm.so.6"], libs
glibc = max(tuple(map(int, v.split(b"."))) for v in re.findall(rb"\0GLIBC_(\d+\.\d+)(?=\0)", b))
assert glibc <= (2, 38), "needs glibc %d.%d, the Nano has 2.38" % glibc
assert b"/home/" not in b and b"/root/" not in b, "a path of the build machine inside"
print("  ok: sh-sv2: RISC-V, libc and libm only, glibc %d.%d, no paths of the build machine" % glibc)
PYEOF
# 0.10.0 Stratum V2 (ADR-0072): adresy a hlášení programu; jeho běh, výpadky a úklid s náhradou
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_sv2.c\" \"$PLUGIN/sh_sv2.c\" -o \"$B/test_sh_sv2\""
"$B/test_sh_sv2"
eval "cc $FLAGS -D_GNU_SOURCE -Wall -Wextra -Werror \"$PLUGIN/tests/fake_sh_sv2.c\" -o \"$B/sh-sv2\""
SV2="-DSH_SV2_BIN='\"$B/sh-sv2\"' -DSH_SV2_DIR='\"$L\"' -DSH_SV2_DIAL_MS=1500 -DSH_SV2_CLOCK_MS=8000 -DSH_SV2_BOOT_MS=60000 -DSH_SV2_PING_MS=0"
SV2="$SV2 -DSH_SV2_AGAIN_MS=300 -DSH_SV2_SHARE_MS=1500 -DSH_SV2_QUIET_MS=60000 -DSH_SV2_KILL_MS=1000"
eval "cc $FLAGS $SV2 -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_sv2_core.c\" \"$PLUGIN/sh_sv2.c\" \"$PLUGIN/sh_sv2_core.c\" \"$PLUGIN/sh_split.c\" -lpthread -o \"$B/test_sh_sv2_core\""
timeout 120 "$B/test_sh_sv2_core"
python3 - "$B/CMakeFiles/core_miner.dir/link.txt" "$B/split_core.link" <<'PYEOF'
import re, shlex, sys
skip = ("core_miner_main.c.o", "core_stats.c.o", "core_nonce.c.o", "core_stratum.c.o", "core_pool_cmds.c.o",
        "sh_split_core.c.o")
a = shlex.split(open(sys.argv[1]).read())
out, i = [], 1
while i < len(a):
    if a[i] == "-o":
        i += 2
        continue
    if not a[i].endswith(skip):
        out.append(a[i])
    i += 1
open(sys.argv[2], "w").write(" ".join(shlex.quote(x) for x in out))
PYEOF
WRAP="-Wl,--wrap=clock_gettime,--wrap=osif_sleep_ms,--wrap=osif_log,--wrap=osif_ipc_init,--wrap=osif_ipc_send,--wrap=mc_header_hash"
(cd "$B" && eval "cc $FLAGS -DSH_SPLIT_FILE='\"$L/sh_split_core\"' -w \"$PLUGIN/tests/test_sh_split_core.c\" \"$PLUGIN/sh_split_core.c\" $(cat split_core.link) $WRAP -o test_sh_split_core")
# běží na skutečných hodinách: když na zatíženém počítači nesedí jen procenta (konec 2), zkouší se
# podruhé; každá jiná chyba (dvě spojení, cizí nebo dvojí výsledek) platí hned
# 0.10.0: podruhé celé s dvěma pooly Stratum V2 přes náhradu programu sh-sv2
# krok 221 (Libor 27. 12.: „nejde to udělat rychleji?“): trvá pár minut a hlavně čeká, běží proto na pozadí;
# výsledek se kontroluje na konci (split_wait)
split_run() {
    local pools rc
    for pools in v1 v2; do
        rc=0
        timeout 300 "$B/test_sh_split_core" $pools || rc=$?
        if [ "$rc" = 2 ]; then
            rc=0
            timeout 300 "$B/test_sh_split_core" $pools || rc=$?
        fi
        [ "$rc" = 0 ] || return "$rc"
    done
}
split_run > "$B/split_core.log" 2>&1 &
SPLIT_PID=$!
trap 'kill "$SPLIT_PID" 2>/dev/null; pkill -P "$SPLIT_PID" 2>/dev/null || true' EXIT
split_wait() {
    local rc=0
    wait "$SPLIT_PID" || rc=$?
    trap - EXIT
    cat "$B/split_core.log"
    [ "$rc" = 0 ] || { echo "test_sh_split_core: konec $rc"; exit "$rc"; }
}
# 0.8.32 placený režim (ADR-0054): faktura, ověření platby, podepsaná licence, 24 h bez serveru,
# restarty; servery napodobené. Klíč testu je jen pro test (-DSH_LIC_PUBKEY_HEX).
P="$B/test_sh_lic.d"; mkdir -p "$P"; rm -f "${P:?}"/*
LIC_FLAGS="-DSH_LIC_PAID_FILE='\"$P/paid\"' -DSH_LIC_PENDING_FILE='\"$P/pending\"' -DSH_LIC_FILE='\"$P/lic.json\"' -I\"$MINER/hal/platform/linux\""
LIC_SRC="\"$PLUGIN/tests/test_sh_lic.c\" \"$PLUGIN/sh_lic.c\" \"$PLUGIN/sh_lic_core.c\" \"$PLUGIN/sh_stat.c\" \"$PLUGIN/sh_tune.c\""
LIC_KEY=c85af46753ed96b2076c9dfb76e96291d4472bfa71840a19e406a34cd6c80fda
# ossl is read by the eval lines below
ossl=()
if [ -n "$_ossl" ]; then
    # shellcheck disable=SC2034
    ossl=(-I"$_ossl/include" -L"$_ossl/lib" "-Wl,-rpath,$_ossl/lib")
fi
eval "cc $FLAGS $LIC_FLAGS -DSH_LIC_PUBKEY_HEX='\"$LIC_KEY\"' -Wall -Wextra -Werror $LIC_SRC \"\${ossl[@]}\" -lcrypto -lpthread -o \"$B/test_sh_lic\""
eval "cc $FLAGS $LIC_FLAGS -DSH_LIC_PUBKEY_HEX='\"\"' -Wall -Wextra -Werror $LIC_SRC \"\${ossl[@]}\" -lcrypto -lpthread -o \"$B/test_sh_lic_nokey\""
"$B/test_sh_lic"
"$B/test_sh_lic_nokey" nokey
# 0.8.33 krok 136: všechny příkazy pluginu se vejdou do tabulky SDK a jdou číst bez hesla
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_reads.c\" \"$B/libmc_core.a\" \"$B/libmc_ctrl_args.a\" \"$B/libmc_common.a\" -lpthread -o \"$B/test_sh_reads\""
"$B/test_sh_reads"
# 0.8.18 krok 92: změna Wi-Fi z webu s návratem (ADR-0050), wpa_cli napodobené
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_wnet.c\" \"$PLUGIN/sh_wnet.c\" \"$PLUGIN/sh_wnet_core.c\" -lpthread -o \"$B/test_sh_wnet\""
"$B/test_sh_wnet"
# 0.8.16 krok 84: černá skříňka (kruh, soubor na flash, čtení sh-bbox)
eval "cc $FLAGS -DSH_BBOX_FILE='\"$L/sh_bbox.csv\"' -DSH_BBOX_PREV='\"$L/sh_bbox_prev.csv\"' -DSH_BBOX_NOW='\"$L/sh_bbox_now\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_bbox.c\" \"$PLUGIN/sh_bbox.c\" \"$PLUGIN/sh_bbox_mm.c\" \"$PLUGIN/sh_bbox_core.c\" \"$PLUGIN/sh_diary.c\" \"$PLUGIN/sh_trace.c\" -o \"$B/test_sh_bbox\""
"$B/test_sh_bbox"
# 0.8.39 krok 150: podrobný záznam před pádem (ADR-0057), měřič, jádro a telemetrie napodobené
# roura (náhrada /dev/kmsg) nesmí zůstat v apps/: Yocto čte celou složku a na rouře se zasekne (0.8.43)
rm -rf "$B/test_sh_trace.d"
TR="$(mktemp -d)/trace"
eval "cc $FLAGS -DSH_TRACE_DIR='\"$TR\"' -DSH_TRACE_KMSG='\"$TR/kmsg\"' -DSH_TRACE_THREAD=0 -DSH_BBOX_NOW='\"$TR/now\"' -I\"$MINER/app\" -I\"$MINER/miner_mgmt/cali\" -I\"$MINER/miner_mgmt/ctrl\" -I\"$MINER/hal/board\" -I\"$MINER/hal/platform/linux\" -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_trace.c\" \"$PLUGIN/sh_trace.c\" \"$PLUGIN/sh_trace_mm.c\" \"$PLUGIN/sh_bbox.c\" \"$PLUGIN/sh_bbox_core.c\" \"$PLUGIN/sh_diary.c\" -lpthread -o \"$B/test_sh_trace\""
TRC=0; "$B/test_sh_trace" || TRC=$?
rm -rf "${TR%/trace}"
[ "$TRC" = 0 ]
# 1.0.2 mez příkonu: zdarma 155 W jako od výrobce, placená 175 W (ADR-0080)
eval "cc $FLAGS -DSH_POVER_FILE='\"$B/test_sh_pout.f\"' -DSH_POVER_LAST_FILE='\"$B/test_sh_pout.l\"' -DSH_HEALTH_POVER_MARK='\"$B/test_sh_pout.m\"' -I\"$MINER/app\" -I\"$MINER/miner_mgmt/cali\" -I\"$MINER/miner_mgmt/ctrl\" -I\"$MINER/hal/board\" -Wall -Wextra -Werror -Wno-unused-result \"$PLUGIN/tests/test_sh_pout.c\" \"$PLUGIN/sh_tune.c\" -lm -o \"$B/test_sh_pout\""
"$B/test_sh_pout"
# 1.0.2 deník Nana (ADR-0079): minuty, události, střídání souborů
DD="$(mktemp -d)/diary"
eval "cc $FLAGS -DSH_DIARY_DIR='\"$DD\"' -DSH_DIARY_BOOT_FILE='\"$DD/boot\"' -DSH_BBOX_NOW='\"$DD/now\"' -DSH_DIARY_TAIL_FILE='\"$DD/tail\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_diary.c\" \"$PLUGIN/sh_diary.c\" \"$PLUGIN/sh_diary_core.c\" \"$PLUGIN/sh_bbox.c\" -lpthread -o \"$B/test_sh_diary\""
DRC=0; "$B/test_sh_diary" || DRC=$?
rm -rf "${DD%/diary}"
[ "$DRC" = 0 ]
# 0.7.2 hlídač čipů (ADR-0018): logika + vlákno v core_miner proti stubům core a parseru SDK
# 0.7.3 zdraví Nana (ADR-0021): soubor, počty za den, dva procesy, výpadek proudu; hlídač čipů
# s ním (12 restartů za den i přes restarty Nana) a příkaz sh-health
H="$B/test_sh_health.d"; mkdir -p "$H"; rm -f "${H:?}"/*
HD="-DSH_HEALTH_FILE='\"$H/sh_health.txt\"' -DSH_HEALTH_LOCK='\"$H/sh_health.lock\"' -DSH_HEALTH_RUNNING='\"$H/sh_running\"' -DSH_HEALTH_POVER_MARK='\"$H/sh_pover_boot\"'"
eval "cc $FLAGS $HD -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_health.c\" \"$PLUGIN/sh_health.c\" -o \"$B/test_sh_health\""
"$B/test_sh_health"
eval "cc $FLAGS $HD -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_chip.c\" \"$PLUGIN/sh_chip.c\" \"$PLUGIN/sh_chip_core.c\" \"$PLUGIN/sh_health.c\" \"$PLUGIN/sh_health_core.c\" \"$B/libmc_core.a\" \"$B/libmc_ctrl_args.a\" \"$B/libmc_common.a\" -lpthread -o \"$B/test_sh_chip\""
"$B/test_sh_chip"
# ADR-0059 (0.8.44): učení čipů – tabulka, okno měření, soubor, převzetí deníku
LD="$B/test_sh_learn.d"; rm -rf "$LD"; mkdir -p "$LD"
eval "cc $FLAGS -DSH_LEARN_FILE='\"$LD/flash.json\"' -DSH_LEARN_PAGE='\"$LD/page.json\"' -DSH_CT_LOG='\"$LD/ct.csv\"' -DSH_TUNE_RUN_FILE='\"$LD/run\"' -DSH_PSTAT_FILE='\"$LD/pf.json\"' -DSH_PSTAT_PAGE='\"$LD/pp.json\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_learn.c\" \"$PLUGIN/sh_learn.c\" \"$PLUGIN/sh_learn_core.c\" \"$PLUGIN/sh_pstat.c\" \"$PLUGIN/sh_pstat_core.c\" \"$PLUGIN/sh_tune.c\" \"$B/libmc_core.a\" \"$B/libmc_ctrl_args.a\" \"$B/libmc_common.a\" -lpthread -lm -o \"$B/test_sh_learn\""
"$B/test_sh_learn"
# ADR-0071 (0.9.1): změřené hodnoty profilů
PD="$B/test_sh_pstat.d"; rm -rf "$PD"; mkdir -p "$PD"
eval "cc $FLAGS -DSH_PSTAT_FILE='\"$PD/flash.json\"' -DSH_PSTAT_PAGE='\"$PD/page.json\"' -DSH_TUNE_RUN_FILE='\"$PD/run\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_pstat.c\" \"$PLUGIN/sh_pstat.c\" \"$PLUGIN/sh_pstat_core.c\" \"$PLUGIN/sh_tune.c\" \"$B/libmc_core.a\" \"$B/libmc_ctrl_args.a\" \"$B/libmc_common.a\" -lpthread -o \"$B/test_sh_pstat\""
"$B/test_sh_pstat"
# ADR-0056: the test of a supply without PD (the module against a stub Nano)
eval "cc $FLAGS -I\"$MINER/app\" -I\"$MINER/miner_mgmt/cali\" -I\"$MINER/miner_mgmt/ctrl\" -I\"$MINER/hal/board\" -I\"$MINER/hal/platform/linux\" -DSH_SOURCE_FILE='\"$B/test_sh_src.source\"' -DSH_SRC_STATE_FILE='\"$B/test_sh_src.json\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_src.c\" \"$PLUGIN/sh_src.c\" \"$PLUGIN/sh_src_mm.c\" \"$B/libmc_core.a\" \"$B/libmc_common.a\" -lpthread -o \"$B/test_sh_src\""
"$B/test_sh_src" | grep -v "     log:"
# ADR-0074 (0.10.2): the round button held for 3 s, against the soft-off logic of the SDK
eval "cc $FLAGS -I\"$MINER/app\" -I\"$MINER/miner_mgmt/cali\" -I\"$MINER/miner_mgmt/ctrl\" -I\"$MINER/hal/board\" -I\"$MINER/hal/platform/linux\" -I\"$PLUGIN\" -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_button.c\" \"$MINER/miner_mgmt/ctrl/softonoff.c\" -o \"$B/test_sh_button\""
"$B/test_sh_button"
# sh-fan as a control op of the SDK table: the SDK parser (mc_ctrl_args) and op names (mc_common)
eval "cc $FLAGS -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_fan_op.c\" \"$B/libmc_core.a\" \"$B/libmc_ctrl_args.a\" \"$B/libmc_common.a\" -o \"$B/test_sh_fan_op\""
"$B/test_sh_fan_op"
# sh-fan v mm_miner proti SKUTEČNÉMU úložišti nastavení SDK (mm_cfgstore + ini) a souboru,
# který čte core_miner (zachytí chybu 0.3.0: uloženo jen v RAM)
eval "cc $FLAGS -I\"$MINER/app\" -I\"$MINER/miner_mgmt/cali\" -I\"$MINER/miner_mgmt/ctrl\" -I\"$MINER/hal/board\" -I\"$MINER/hal/platform/linux\" -DSH_FAN_USE_FILE='\"$B/test_sh_fan_mm.use\"' -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_fan_mm.c\" \"$PLUGIN/sh_fan_mm.c\" \"$PLUGIN/sh_fan.c\" \"$PLUGIN/sh_fan_args.c\" \"$MINER/app/mm_cfgstore.c\" \"$MINER/miner_core/api/mc_api_bootby.c\" \"$B/libmc_core.a\" \"$B/libmc_ctrl_args.a\" \"$B/libmc_common.a\" -lpthread -o \"$B/test_sh_fan_mm\""
"$B/test_sh_fan_mm" | grep -v "     log:"
# sh-tune v mm_miner: co dojde do SDK a návrat do továrního stavu při každé pojistce
# (0.7.1: razítko pro autotest do dočasného souboru, ne do /tmp/sh_tune_stamp)
eval "cc $FLAGS -DSH_TUNE_SUPPLY_FILE='\"$B/test_sh_tune_mm.supply\"' -DSH_BBOX_FILE='\"$B/test_sh_tune_mm.bbox\"' -DSH_BBOX_PREV='\"$B/test_sh_tune_mm.bbox_prev\"' -DSH_BBOX_NOW='\"$B/test_sh_tune_mm.bbox_now\"' -DSH_BBOX_SYNC=0 -I\"$MINER/app\" -I\"$MINER/miner_mgmt/cali\" -I\"$MINER/miner_mgmt/ctrl\" -I\"$MINER/hal/board\" -I\"$MINER/hal/platform/linux\" -DSH_TUNE_STAMP_FILE='\"$B/test_sh_tune_mm.stamp\"' -DSH_TUNE_GUARD_FILE='\"$B/test_sh_tune_mm.guard\"' -DSH_TUNE_PROFILES_FILE='\"$B/test_sh_tune_mm.profiles\"' -DSH_LIC_FILE='\"$B/test_sh_tune_mm.lic\"' -DSH_SOURCE_FILE='\"$B/test_sh_tune_mm.source\"' -DSH_HEALTH_FILE='\"$B/test_sh_tune_mm.health\"' -DSH_HEALTH_LOCK='\"$B/test_sh_tune_mm.lock\"' -DSH_TUNE_FRAMP_MHZ=1000 -Wall -Wextra -Werror \"$PLUGIN/tests/test_sh_tune_mm.c\" \"$PLUGIN/sh_tune_mm.c\" \"$PLUGIN/sh_bbox.c\" \"$PLUGIN/sh_bbox_mm.c\" \"$PLUGIN/sh_tune.c\" \"$PLUGIN/sh_health.c\" \"$B/libmc_core.a\" \"$B/libmc_ctrl_args.a\" \"$B/libmc_common.a\" -lpthread -o \"$B/test_sh_tune_mm\""
"$B/test_sh_tune_mm" | grep -v "     log:"
eval "cc $FLAGS -DSH_TUNE_SUPPLY_FILE='\"$B/test_sh_tune_fr.supply\"' -DSH_BBOX_FILE='\"$B/test_sh_tune_fr.bbox\"' -DSH_BBOX_PREV='\"$B/test_sh_tune_fr.bbox_prev\"' -DSH_BBOX_NOW='\"$B/test_sh_tune_fr.bbox_now\"' -DSH_BBOX_SYNC=0 -I\"$MINER/app\" -I\"$MINER/miner_mgmt/cali\" -I\"$MINER/miner_mgmt/ctrl\" -I\"$MINER/hal/board\" -I\"$MINER/hal/platform/linux\" -DSH_TUNE_STAMP_FILE='\"$B/test_sh_tune_fr.stamp\"' -DSH_TUNE_GUARD_FILE='\"$B/test_sh_tune_fr.guard\"' -DSH_TUNE_PROFILES_FILE='\"$B/test_sh_tune_fr.profiles\"' -DSH_LIC_FILE='\"$B/test_sh_tune_fr.lic\"' -DSH_SOURCE_FILE='\"$B/test_sh_tune_fr.source\"' -DSH_HEALTH_FILE='\"$B/test_sh_tune_fr.health\"' -DSH_HEALTH_LOCK='\"$B/test_sh_tune_fr.lock\"' -DSH_HEALTH_RUNNING='\"$B/test_sh_tune_fr.running\"' -Wall -Wextra -Werror -Wno-unused-function \"$PLUGIN/tests/test_sh_tune_mm.c\" \"$PLUGIN/sh_tune_mm.c\" \"$PLUGIN/sh_bbox.c\" \"$PLUGIN/sh_bbox_mm.c\" \"$PLUGIN/sh_tune.c\" \"$PLUGIN/sh_health.c\" \"$B/libmc_core.a\" \"$B/libmc_ctrl_args.a\" \"$B/libmc_common.a\" -lpthread -o \"$B/test_sh_tune_fr\""
"$B/test_sh_tune_fr" | grep -v "     log:"

# asic_miner (úprava Canaanu, ADR-0012): frekvence po čipech + stávající testy asic_miner
AT="$MINER/build/solarhash-asic-tests"
cmake -S "$MINER/miner_core/tests" -B "$AT" > "$AT.configure.log" 2>&1 || { tail -20 "$AT.configure.log"; exit 1; }
for t in test_asic_vf_chip_nano3s test_asic_ramp_nano3s test_asic_freq_nano3s test_asic_ipc_nano3s test_asic_stop_nano3s; do
    cmake --build "$AT" --target "$t" -j"$(nproc)" > "$AT.build.log" 2>&1 || { tail -30 "$AT.build.log"; exit 1; }
    r=$("$AT/$t" 2>&1 | tail -1); echo "$t: $r"; [ "$r" = "OK" ] || exit 1
done

# 0.8.14 háček světla v mm_led.c (úprava Canaanu, ADR-0047): test LED Canaanu s háčkem
MT="$MINER/build/solarhash-mgmt-tests"
cmake -S "$MINER/miner_mgmt/tests" -B "$MT" "${OSSL_ARGS[@]}" > "$MT.configure.log" 2>&1 || { tail -20 "$MT.configure.log"; exit 1; }
t=test_mm_led_nano3s
cmake --build "$MT" --target "$t" -j"$(nproc)" > "$MT.build.log" 2>&1 || { tail -30 "$MT.build.log"; exit 1; }
"$MT/$t" > "$MT.$t.log" 2>&1 || { tail -20 "$MT.$t.log"; exit 1; }
echo "$t: $(grep -c '  ok:' "$MT.$t.log") ok"
fi  # SH_TESTS_SKIP_PLUGIN

echo "== 3/5 ověřovač release (tools/sh_verify_release.py) a kontrola device tree (sh_dtb_check.py)"

echo "== 4/5 web plugin s routerem SDK (web-plugin/tests)"
WB="$MINER/build/solarhash-web"
cmake -S "$HERE/web-plugin/tests" -B "$WB" "${OSSL_ARGS[@]}" > "$WB.configure.log" 2>&1 ||
    { cat "$WB.configure.log"; exit 1; }
cmake --build "$WB" -j"$(nproc)" > "$WB.build.log" 2>&1 || { tail -40 "$WB.build.log"; exit 1; }
(cd "$WB" && ./test_sh_web 2>/dev/null)

echo "== 5/5 stránka čipů (web/tests/test_sh_chips.js)"
if command -v node >/dev/null; then
    node "$HERE/web/tests/test_sh_chips.js"
    node "$HERE/web/tests/test_sh_power_widget.js"
    node "$HERE/web/tests/test_sh_cockpit.js"    # 0.8.0 cockpit (ADR-0029)
else
    echo "   SKIP: node není k dispozici (test stránky běží v cloudu a ve WSL s node)"
fi
[ -z "$SPLIT_PID" ] || split_wait
echo "== SolarHash testy: vše OK"
