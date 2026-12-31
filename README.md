# SolarHash – firmware for Avalon Nano 3S

**English** · [Česky](#česky)

## Download

**[SolarHash 1.0.9 – ZIP (84 MB)](https://github.com/lsanek/solarhash-nano3s/raw/main/download/SolarHash-Nano3S-1.0.9.zip)**

SHA-256: `7ff526d151c2c9506390e9e9b30dfcb9b2137829a40e922bcd297192d745cd2a`

In the package: `MANUAL-EN.html` (read it first), `1-INSTALL-EN.bat`, `2-RESTORE-EN.bat` (back to the original firmware).

Web: [solarhash.cz](https://solarhash.cz/firmware-nano3s-en)

| Free | Paid (from 5,000 sats, Lightning, per Nano) |
|---|---|
| dashboard in English and Czech | per-chip tuning |
| factory modes, standby, scheduling | manual voltage and MHz tuning |
| automatic Boost up to 140 W | custom profiles |
| | adjustable Boost ceiling 140–168 W (with a confirmed stronger power supply) |
| | “More TH/s” tuning: add 1–10 W per run, up to 168 W with a confirmed stronger supply |
| Stratum V2, multiple pools and load splitting | |
| fan, light, sounds, stats | |
| Signal messages (via CallMeBot), memory wear indicator | |

**Version 1.0.9.** Install at your own risk. Avalon Nano 3S only.

## Source code

Copyright (c) 2026, Libor Šaněk / SolarHash. SolarHash is based on the Canaan SDK for Linux v1.1.2-alpha. It is not a
product of Canaan and is not affiliated with it. The source is here so that anybody can check what the firmware does.
Comments in the code are in Czech.

| What you want to know | Where to find it |
|---|---|
| Where the Nano connects on its own | `solarhash/miner-plugin/sh_tls.c`, `sh_stat.c`, `sh_lic.c`, `sh_pools_core.c`, `solarhash/sv2/` |
| Who can control the Nano | `solarhash/web-plugin/sh_web.c`, `solarhash/miner-plugin/sh_app.c` |
| What happens to Wi-Fi and pool passwords | `solarhash/miner-plugin/sh_wnet.c`, `sh_pools.c` |
| Voltage, power and temperature safeties | `solarhash/miner-plugin/sh_tune_mm.c`, `sh_pover_mm.c`, `sh_fan_mm.c` |
| Web page | `solarhash/web/` |

The Nano connects only to the pools you enter, to `pool.ntp.org` (time), to `signal.callmebot.com` if you turn on Signal messages, and, when mining on ckpool, to its public
statistics. When buying the paid version also to `solarhash.cz` and `coinos.io`. The firmware takes no share of your mining.

**Not included:** the per-chip tuning, a part of the paid version. `solarhash/miner-plugin/sh_ct_none.c` stands in its
place and tunes nothing, so a firmware built from this source has no chip tuning and is not byte for byte the released one.
The tuning sets the frequency and voltage of the chips under the same safeties as everything else (`sh_tune_mm.c`) and
opens no connection.

`ADR-…` references in comments point to working notes that are not included.

### Licences
- `solarhash/`: **Elastic License 2.0** (`solarhash/LICENSE`). You may read, use, modify and share the code. You may not
  offer it as a hosted service, get around the licence key of the paid version or remove the author's notices.
- Changed Canaan files (`apps/`, `product/`): MIT (`LICENSE-Canaan-MIT.txt`).
- `solarhash/sv2/`: MIT or Apache-2.0 (Stratum V2 Reference Implementation).
- IBM Plex fonts: SIL OFL 1.1 (`solarhash/web/IBMPlex-OFL.txt`).
- Linux, U-Boot, BusyBox and other parts of the image: [`GPL-SOURCES-EN.md`](GPL-SOURCES-EN.md).

### Build
```sh
git clone https://github.com/Canaan-Creative/canaan_sdk_for_linux.git
cd canaan_sdk_for_linux
git checkout 07fe73f
# unpack the content of this repository here (files in apps/ and product/ get overwritten)
# your own update key: docs/miner/KEYS.md in the SDK, save the public part as aup_public.pem in the SDK root
./build.sh setup
./build.sh nano3s
```
Tests on a PC: `solarhash/run_tests.sh`.

---

## Česky

**[Stáhnout SolarHash 1.0.9 – ZIP](https://github.com/lsanek/solarhash-nano3s/raw/main/download/SolarHash-Nano3S-1.0.9.zip)** (SHA-256 výše)

V balíčku: `NAVOD.html` (přečtěte nejdřív), `1-INSTALACE.bat`, `2-NAVRAT-K-PUVODNIMU.bat`.

Web: [solarhash.cz](https://solarhash.cz/firmware-nano3s)

| Zdarma | Placené (od 5 000 sats, Lightning, za jedno Nano) |
|---|---|
| přehledový panel v češtině a angličtině | ladění čip po čipu |
| tovární režimy, pohotovost, plánování | ruční ladění napětí a MHz |
| automatický Boost do 140 W | vlastní profily |
| | nastavitelný strop Boostu 140–168 W (s potvrzeným silnějším zdrojem) |
| | ladění „Víc TH/s“: přidá 1–10 W na spuštění, se silnějším zdrojem až do 168 W |
| Stratum V2, více poolů a rozdělení výkonu | |
| ventilátor, světlo, zvuky, statistiky | |
| zprávy na Signal (přes CallMeBot), ukazatel opotřebení paměti | |

Instalace je na vlastní riziko. Pouze pro Avalon Nano 3S.

### Zdrojové kódy

Copyright (c) 2026, Libor Šaněk / SolarHash. [solarhash.cz](https://solarhash.cz)

SolarHash je firmware pro Avalon Nano 3S. Stojí na Canaan SDK for Linux v1.1.2-alpha. SolarHash není výrobek firmy
Canaan ani s ní není spojený.

#### Proč jsou tu
Každý si může zkontrolovat, co firmware dělá:

| Co vás zajímá | Kde to najdete |
|---|---|
| Kam se Nano samo připojuje | `solarhash/miner-plugin/sh_tls.c`, `sh_stat.c`, `sh_lic.c`, `sh_pools_core.c`, `solarhash/sv2/` |
| Kdo smí Nano ovládat | `solarhash/web-plugin/sh_web.c`, `solarhash/miner-plugin/sh_app.c` |
| Co se děje s hesly k Wi-Fi a poolu | `solarhash/miner-plugin/sh_wnet.c`, `sh_pools.c` |
| Pojistky napětí, příkonu a teploty | `solarhash/miner-plugin/sh_tune_mm.c`, `sh_pover_mm.c`, `sh_fan_mm.c` |
| Webová stránka | `solarhash/web/` |

Nano se připojuje jen na pooly, které zadáte, na `pool.ntp.org` (čas), po zapnutí zpráv na Signal na `signal.callmebot.com` a při těžbě na ckpool na jeho veřejnou
statistiku. Při nákupu placené verze ještě na `solarhash.cz` a `coinos.io`. Žádný podíl z těžby si firmware nebere.

#### Co tu není
**Ladění čipů** (čip po čipu). Je součástí placené verze a jeho zdrojový kód není zveřejněný. Na jeho místě je
`solarhash/miner-plugin/sh_ct_none.c`, který nic neladí. Ladění nastavuje čipům frekvenci a napětí a platí nad ním stejné
pojistky jako nad vším ostatním (`sh_tune_mm.c`); žádné spojení neotevírá. Firmware sestavený z těchto zdrojů je proto
bez ladění čipů a není bajt po bajtu stejný jako vydaný.

Odkazy na `ADR-…` v komentářích vedou do pracovních poznámek, které tu nejsou.

#### Licence
- `solarhash/`: **Elastic License 2.0** (`solarhash/LICENSE`). Kód smíte číst, používat, upravovat a šířit. Nesmíte ho
  nabízet jako hostovanou službu, obcházet licenční klíč placené verze ani odstraňovat označení autora.
- Upravené soubory Canaanu (`apps/`, `product/`): MIT (`LICENSE-Canaan-MIT.txt`).
- `solarhash/sv2/`: MIT nebo Apache-2.0 (Stratum V2 Reference Implementation).
- Písma IBM Plex: SIL OFL 1.1 (`solarhash/web/IBMPlex-OFL.txt`).
- Linux, U-Boot, BusyBox a další části obrazu: `ZDROJE-GPL.md`.

#### Sestavení
```sh
git clone https://github.com/Canaan-Creative/canaan_sdk_for_linux.git
cd canaan_sdk_for_linux
git checkout 07fe73f
# sem rozbalte obsah této složky (soubory v apps/ a product/ se přepíšou)
# vlastní klíč pro aktualizace: docs/miner/KEYS.md v SDK, veřejnou část uložte jako aup_public.pem do kořene SDK
./build.sh setup
./build.sh nano3s
```
Testy na počítači: `solarhash/run_tests.sh`.
