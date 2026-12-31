# Architektura SolarHash firmware

## Přehled

SolarHash firmware = **Canaan SDK for Linux v1.1.2-alpha** (MIT) + vrstva SolarHash
(Elastic License 2.0) připojená oficiálními rozšiřujícími body SDK.

```
 ┌──────────────────────── Avalon Nano 3S (K230 + 12× A3197S) ────────────────────────┐
 │                                                                                     │
 │  miner_web (HTTPS :443, REST :8443) ◄── WEB_PLUGIN ── solarhash/web-plugin  (A, E, G)│
 │        │                                                                            │
 │  core_miner (pool, API :4028, ascset) ◄── API_PLUGIN ── solarhash/miner-plugin (F0…)│
 │        │                                                                            │
 │  mm_miner (supervisor: V/F smyčka, ventilátor, napájení, LED, displej, tlačítka)    │
 │        │      ▲ CTRL_PLUGIN_VF_TICK / VF_RESPAWN ── optimalizátor (F1)              │
 │        ▼                                                                            │
 │  asic_miner (UART /dev/ttyS3, PLL, PVT, SPDLOG) ── po čipech jen F2 (IPC, Canaan)   │
 └─────────────────────────────────────────────────────────────────────────────────────┘
```

## Procesy (Canaan)

| Proces | Úloha | Náš zásah |
|---|---|---|
| `mm_miner` | supervisor, V/F smyčka (`mm_vf.c`), servo výkonu, aging, ventilátor, UI | řídicí operace `sh-fan` + háček VF_TICK (B), F1, tlačítko (E) |
| `asic_miner` | komunikace s čipy, PLL broadcast, telemetrie PASS/FAIL | až F2 (nová IPC zpráva) |
| `core_miner` | pool, cgminer API :4028, `ascset` settery | API plugin (`sh-power`, `sh-fan` …) |
| `sh-sv2` | Stratum V2: šifrované spojení s poolem, pro `core_miner` pool V1 na 127.0.0.1; běží jen se spojením na pool V2 (ADR-0072) | program SRI, `solarhash/sv2` |
| `miner_web` | web, REST | web plugin (A, E, G) |

## Rozšiřující body SDK

| Bod | Zapnutí | Použití |
|---|---|---|
| `API_PLUGIN` | `-DAPI_PLUGIN=ON -DAPI_PLUGIN_DIR=solarhash/miner-plugin` (recept) | vlastní `ascset` příkazy, řídicí operace, háčky V/F smyčky |
| `WEB_PLUGIN` | `-DWEB_PLUGIN=ON -DWEB_PLUGIN_DIR=…` | vlastní REST zdroje a stránky |

## Struktura `solarhash/`

```
solarhash/
├── VERSION               SemVer firmwaru
├── CHANGELOG.md          změny po verzích
├── LICENSE               Elastic License 2.0
├── README.md
├── run_tests.sh          testy T1 (spouští i sh-build.sh)
├── web/                  stránky ve webu Nana (A: sh-chips.html) + tests/
├── web-plugin/           WEB_PLUGIN pro miner_web (REST /api/v1/solarhash) + tests/
├── miner-plugin/         API_PLUGIN pro core_miner / mm_miner
│   ├── api_plugin.cmake      zapojení do buildu
│   ├── api_plugin_cmds.h     seznam ascset příkazů
│   ├── ctrl_plugin_cmds.h    řídicí operace a háčky V/F
│   ├── sh_power.c            F0: příkon v mW
│   ├── sh_fan.h / sh_fan.c   B: ventilátor – logika, meze, pojistka (bez I/O)
│   ├── sh_fan_args.c         B: řídicí operace sh-fan (mc_ctrl_args: core i mm)
│   ├── sh_fan_core.c         B: ascset sh-fan v core_miner (čtení, předání do mm)
│   ├── sh_fan_mm.c           B: mm_miner – uložení, regulátor na nejteplejší čip (ADR-0008)
│   ├── sh_flash.c            opotřebení paměti (sh-flash, jen čtení, ADR-0102)
│   ├── sh_signal.c / _core.c zprávy na Signal přes CallMeBot (sh-signal, ADR-0103)
│   ├── sh_net.c              Wi-Fi Nana (sh-net, jen čtení)
│   ├── sh_tune*.c            ladění napětí/frekvence, profil Boost, razítko pro autotest (ADR-0012, 0016)
│   ├── sh_ct.c, sh_ct_run.c  ladění po čipech – rozhodování a běh (ADR-0051, 0053)
│   ├── sh_auto.c             autotest Boostu – body a verdikty (ADR-0015)
│   ├── sh_auto_run.c         autotest – řadič: pojistky, hranice 149 W, Použít (ADR-0016)
│   ├── sh_auto_core.c        autotest – vlákno a I/O v core_miner
│   ├── sh_wifi*.c            hlídač Wi-Fi donglu (ADR-0014)
│   ├── sh_lic.c, sh_lic_core.c  placený režim – faktura, platba, licence (ADR-0054)
│   └── tests/
├── license-server/       licenční server na solarhash.cz (Node, do obrazu Nana nepatří)
├── tools/
│   ├── sh-build.sh           release build (6 bloků)
│   ├── sh_verify_release.py  nezávislá kontrola kdimg/aup
│   ├── sh_dtb_check.py       stav uzlů v sestaveném .dtb (gpio26), bez dtc
│   ├── sh_public_src.py      čistý ZIP zdrojů ke zveřejnění (ADR-0077)
│   ├── sh_web_zip.py, web/   ZIP pro zákazníky: instalace, návrat, návod
│   ├── sh_power_log.py       záznam příkonu + pool, report T5 (běží na notebooku)
│   └── tests/
└── docs/
    ├── ENGINEERING.md    standard vývoje
    ├── ARCHITECTURE.md   tento dokument
    ├── RELEASE.md        postup vydání a přijetí
    ├── MERENI.md         srovnávací základ a záznamy přijetí
    └── adr/              záznamy rozhodnutí
```

## Změny v souborech Canaanu

Úplný seznam. Každá je označená `SolarHash:` a má test.

| Soubor | Změna | Důvod | Test |
|---|---|---|---|
| `apps/miner-web/web/civetweb_glue.c` | přihlášení bez aktivace v App | web bez účtu Canaan | ruční (T4) |
| `apps/miner/app/core_stats.c` | `pin_mw` = Vin × Iin bez zaokrouhlení | F0 | `test_core_telem` |
| `apps/miner/miner_core/api/mc_api_types.h` | pole `pin_mw` | F0 | `test_core_telem` |
| `apps/miner/miner_core/tests/test_core_telem.c` | 2 kontroly `pin_mw` | F0 | — |
| `…/recipes-apps/miner/avalon-miner_1.0.bb` | vlastní OTA klíč, zapnutí pluginu | podpis, plugin | `sh-build.sh` blok 1 a 5 |
| `apps/miner-web/web/civetweb_glue.c` | `/sh-chips.html`, `/sh-power.js`, `/sh-theme.css` (0.6.1) v seznamu povolených souborů | A, ADR-0013 | `sh-build.sh` blok 5 |
| `apps/miner/app/core_miner_main.c`, `apps/miner/miner_core/api/api_plugin.h` | `API_PLUGIN_CORE_START()` po startu API serveru (bez pluginu prázdné) – spouští hlídač čipů (0.7.2) | A, ADR-0018 | `run_tests.sh` blok 1 (core_miner s pluginem), `test_sh_chip.c` |
| `apps/miner-web/assets/dashboard.html` | odkaz „Čipy / Chips“ v hlavičce; vzhled `sh-theme.css` a nápis SolarHash v hlavičce (0.6.1); přepínač výkonu `sh-power.js` 0.6.1–0.7.1, od 0.7.2 odstraněn (panel jen na stránce čipů, ADR-0017) | A, ADR-0013, ADR-0017 | test `pages` SDK, `test_sh_power_widget.js`, `sh-build.sh` blok 5, T4 |
| `…/recipes-apps/miner-web/miner-web_0.1.bb` | web plugin, instalace `sh-chips.html`, `sh-power.js`, `sh-theme.css`, sledování `solarhash/web*` | A, ADR-0013 | `sh-build.sh` blok 1 a 5 |
| `apps/miner/common/proto/ctrl_plugin.h` | hák `CTRL_PLUGIN_MM_RULES` (pravidla mm pluginu) | ADR-0014 | build, `test_sh_wifi` |
| `apps/miner/app/mm_miner_main.c` | `CTRL_PLUGIN_MM_RULES` v tabulce pravidel mm | ADR-0014: hlídač Wi-Fi donglu | build, přejímka 0.6.5 |
| `apps/miner/common/proto/miner_ipc.h` | zpráva `MSG_ASIC_VF_CHIP` (19), `mc_asic_vf_chip` | I: frekvence po čipech (ADR-0012) | `test_asic_vf_chip` |
| `apps/miner/app/asic_internal.h` | `chip_off[]`, `cmd_off[]` v `struct asic_board` | I | `test_asic_vf_chip` |
| `apps/miner/app/asic_miner_main.c` | příjem `MSG_ASIC_VF_CHIP`, čipy s posunem jednotlivě v `set_asic_freq()` | I | `test_asic_vf_chip` + testy asic_miner SDK |
| `apps/miner/miner_core/tests/` | `test_asic_vf_chip.c` + záznam v CMakeLists.txt | I | — |
| `apps/miner-web/web/router.c` | `/runlog`: soubor pluginu (`sh-boost.json`) i pro stránku přihlášenou cookie, logy dál jen s tokenem (0.7.1) | ADR-0016: tabulka Boost | `test_sh_web` (s routerem 0.7.0 selže), `test_router` SDK |
| `…/recipes-kernel/linux/linux-k230_6.6.36.bb` + `files/0202-riscv-dts-k230-nano3s-gpio26-wifi-power.patch` | `&gpio26` okay v `k230-nano3s.dts` (0.7.1) | ADR-0016: spínač Wi-Fi donglu | `sh-build.sh` blok 5 (`sh_dtb_check.py`), přejímka (d) |
| `apps/miner/osif/osif_logpath.h` | `miner.log`, `web.log` v `/tmp/log` (RAM), `miner_op.log` dál na `data` (0.7.3) | ADR-0020: šetření flash | `test_mm_logrot`, `run_tests.sh` |
| `apps/miner/osif/linux/osif_log_linux.c` | WARN a ERR i do logu operátora na flash (0.7.3) | ADR-0020: po restartu vidět chyby | build, přejímka 0.7.3 |
| `apps/miner/app/mm_logrot.c` + `apps/miner/miner_mgmt/tests/test_mm_logrot.c` | stropy 1 MiB (`miner.log`), 512 KiB (`web.log`), 2 MiB (`miner_op.log`) (0.7.3) | ADR-0020: RAM 128 MiB | `test_mm_logrot` |
| `apps/miner-web/web/logexport.c` | stažení `miner_op.log` z jeho vlastní cesty (flash), ostatní logy dál ze složky `miner.log` (0.7.3) | ADR-0020 | testy miner-web SDK (19), přejímka 0.7.3 |
| `…/nano3s/services/avalon-miner.init`, `apps/miner-web/services/miner-web.init` | logy do `/tmp/log`, `miner_op.log` na `data`, jednorázové smazání starých logů z flash; `stop` smaže značku běhu `sh_running` (zdraví Nana) (0.7.3) | ADR-0020, ADR-0021 | `test_init.sh` SDK, přejímka 0.7.3 |
| `apps/miner/hal/board/board_nano3s.h` | `MAX_POUT_LIMIT_ABNORMAL` 155 → 165 W: okamžité vypnutí čipů (3 měření) až nad 165 W; 155 W hlídá plugin s odpočtem 30 s a restartem Nana (`sh_pover_mm.c`) | ADR-0045 | testy SDK `test_mm_fault`, `test_mm_vf` (berou mez z makra), `test_sh_tune`, přejímka |
| `apps/miner/app/mm_led.c` | slabá funkce `sh_light_frame()` a její volání ve vlákně LED: dokud plugin ukazuje stav (výstraha, 155 W, blok …), kreslí snímek on; bez pluginu nic nedělá, v Tmě nic, nic se neukládá | ADR-0047 | `test_sh_led_hook.c` (proti neupravenému selže), `test_mm_led` SDK, `run_tests.sh` |
| `apps/miner/miner_core/api/mc_api_setter.c` | slabý `sh_api_set_done(subcmd, args, reads, result)` po každém `ascset`: zvuk změny / uložení / odmítnutí (sh_light_core.c); bez pluginu beze změny | krok 100, 0.8.20, ADR-0049 | `test_sh_light_core`, `test_sh_sound` |
| `apps/miner/miner_core/api/mc_api_setter.c`, `miner_core/tests/test_setter.c` | tabulka deklarací příkazů `MC_API_DECL_MAX` 16 → 32: sedmnáctý příkaz (`sh-lic`) se nevešel a nešel číst bez hesla na portu 4028 | krok 136, 0.8.33 | `test_sh_reads`, `test_setter` |
| `apps/miner-web/web/router.c`, `apps/miner-web/web/upload.c` | slabé `sh_web_cookie_revoked / _revoke / _login`: platí jen cookie z přihlášení (i přes QR), které si plugin pamatuje na flash (64 relací); ODHLÁSIT ji vyškrtne; bez pluginu beze změny | krok 98, 0.8.19; krok 119, 0.8.27 | `test_sh_web` |
| `apps/miner/app/mm_ota.c` | slabá funkce `sh_light_ota(procenta)` a její volání při nahrávání firmwaru (start 0, průběh, konec 100 / −1): plugin kreslí žlutý pás; bez pluginu nic nedělá | ADR-0047 doplněk 0.8.15 | `test_sh_light_mm.c`, build mm_miner |
| `…/nano3s/recipes-core/images/nano3s-image-full.bb` | účet root v obrazu zamčený (`EXTRA_USERS_PARAMS`), sestavení to kontroluje (0.10.4) | ADR-0076 | `sh_root_locked` v receptu |
| `…/nano3s/recipes-core/images/nano3s-image-full.bb` | `IMAGE_FEATURES:append = " ssh-server-openssh "` zakomentováno – obraz bez SSH serveru (od první verze sestavené po 0.8.11) | ADR-0039: SSH nepoužíváme, otevřený port 22 s přihlášením root/root | přejímka: port 22 zavřený (zatím neověřeno v Nanu) |

## Data a měření

| Údaj | Zdroj | Přesnost / poznámka |
|---|---|---|
| Hashrate (rychlý, po čipech) | SPDLOG PASS čítače → `GHSspd` | statisíce vzorků/okno; ztracené hashe nevidí (4. 12.: 466 MHz +18 % proti ověřeným) |
| Hashrate (ověřený) | Diff1 Work: nonce obtížnosti 4096 ověřené procesorem | ~25 nonce/min: 15 min ±6 %, 30 min ±4 % (ADR-0024; obtížnost 64 čipy nepřijaly) |
| Hashrate (pravdivý) | pool, Difficulty Accepted | ±0,9 % za 21 h při diff 10000 |
| Příkon desky | INA226 → `sh-power` PMW | 1,25 mV / 0,37 mA |
| Vstupní napětí | INA226 → `PS[2]`, `sh-power` VIN | 27,94 V při 19 W, ~27,35 V při 147 W; pokles o 0,5 V za hledání = adaptér na hraně (ADR-0025) |
| Mez napájení | PD adaptér 140 W (28 V × 5 A) | ~149 W ho 5. 12. vypnul; strop hledání 148 W (ADR-0025) |
| Příkon ze zdi | Shelly Plug M Gen3 | zahrnuje zdroj |
| Teplota, napětí čipu | PVT každého čipu | ΣPVT_V ≈ napětí větve (čipy v sérii) |
| Černá skříňka | mm_miner každou s: příkon (W), VIN, proud, větev, PLL ladění, Tmax, ventilátor, stav | 120 s na flash po 10 s (horko) / 60 s; po startu `sh_bbox_prev.csv` (ADR-0048) |

## Paměť zařízení (SPI-NAND, A/B)

OTA (`.aup`) zapisuje neaktivní slot: `uboot`, `uboot_env`, `linux`, `rootfs`, `app`.
Část `data` (Wi-Fi, pooly, kalibrace; SolarHash `sh_boost.json`, stav hledání
`sh_boost.state` (0.7.8, ADR-0025), `sh_health.txt`, černá skříňka `sh_bbox.csv` a
`sh_bbox_prev.csv` (0.8.16, ADR-0048)) OTA nemění. Plný flash (`.kdimg`) přepíše vše
včetně `data` → nová kalibrace (aging).
