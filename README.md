# SolarHash – firmware pro Avalon Nano 3S

## Ke stažení / Download

**[SolarHash 1.0.2 – ZIP (83 MB)](https://github.com/lsanek/solarhash-nano3s/raw/main/download/SolarHash-Nano3S-1.0.2.zip)**

SHA-256: `e79f98a41585b927be64034a4914e205549fbdb0864baa5c8e475e9f0d68d466`

V balíčku / In the package:
- Česky: `NAVOD.html`, `1-INSTALACE.bat`, `2-NAVRAT-K-PUVODNIMU.bat`
- English: `MANUAL-EN.html`, `1-INSTALL-EN.bat`, `2-RESTORE-EN.bat`

Web: [solarhash.cz](https://solarhash.cz/firmware-nano3s) · [English](https://solarhash.cz/firmware-nano3s-en)

| Zdarma / Free | Placené / Paid (od / from 5 000 sats, Lightning, per Nano) |
|---|---|
| přehledový panel v češtině a angličtině / dashboard in Czech and English | ladění čip po čipu / per-chip tuning |
| tovární režimy, pohotovost, plánování / factory modes, standby, scheduling | ruční ladění napětí a MHz / manual voltage and MHz tuning |
| automatický Boost do 138 W / automatic Boost up to 138 W | vlastní profily / custom profiles |
| Stratum V2, více poolů a rozdělení výkonu / multiple pools and load splitting | |
| ventilátor, světlo, zvuky, statistiky / fan, light, sounds, stats | |

> **Verze / Version:** 1.0.2

Instalace je na vlastní riziko. Pouze pro Avalon Nano 3S. / Install at your own risk. Avalon Nano 3S only.

---

## Zdrojové kódy

# SolarHash pro Avalon Nano 3S – zdrojové kódy

Copyright (c) 2026, Libor Šaněk / SolarHash. [solarhash.cz](https://solarhash.cz)

SolarHash je firmware pro Avalon Nano 3S. Stojí na Canaan SDK for Linux v1.1.2-alpha. SolarHash není výrobek firmy
Canaan ani s ní není spojený.

## Proč jsou tu
Každý si může zkontrolovat, co firmware dělá:

| Co vás zajímá | Kde to najdete |
|---|---|
| Kam se Nano samo připojuje | `solarhash/miner-plugin/sh_tls.c`, `sh_stat.c`, `sh_lic.c`, `sh_pools_core.c`, `solarhash/sv2/` |
| Kdo smí Nano ovládat | `solarhash/web-plugin/sh_web.c`, `solarhash/miner-plugin/sh_app.c` |
| Co se děje s hesly k Wi-Fi a poolu | `solarhash/miner-plugin/sh_wnet.c`, `sh_pools.c` |
| Pojistky napětí, příkonu a teploty | `solarhash/miner-plugin/sh_tune_mm.c`, `sh_pover_mm.c`, `sh_fan_mm.c` |
| Webová stránka | `solarhash/web/` |

Nano se připojuje jen na pooly, které zadáte, na `pool.ntp.org` (čas) a při těžbě na ckpool na jeho veřejnou
statistiku. Při nákupu placené verze ještě na `solarhash.cz` a `coinos.io`. Žádný podíl z těžby si firmware nebere.

## Co tu není
**Ladění čipů** (čip po čipu). Je součástí placené verze a jeho zdrojový kód není zveřejněný. Na jeho místě je
`solarhash/miner-plugin/sh_ct_none.c`, který nic neladí. Ladění nastavuje čipům frekvenci a napětí a platí nad ním stejné
pojistky jako nad vším ostatním (`sh_tune_mm.c`); žádné spojení neotevírá. Firmware sestavený z těchto zdrojů je proto
bez ladění čipů a není bajt po bajtu stejný jako vydaný.

Odkazy na `ADR-…` v komentářích vedou do pracovních poznámek, které tu nejsou.

## Licence
- `solarhash/`: **Elastic License 2.0** (`solarhash/LICENSE`). Kód smíte číst, používat, upravovat a šířit. Nesmíte ho
  nabízet jako hostovanou službu, obcházet licenční klíč placené verze ani odstraňovat označení autora.
- Upravené soubory Canaanu (`apps/`, `product/`): MIT (`LICENSE-Canaan-MIT.txt`).
- `solarhash/sv2/`: MIT nebo Apache-2.0 (Stratum V2 Reference Implementation).
- Písma IBM Plex: SIL OFL 1.1 (`solarhash/web/IBMPlex-OFL.txt`).
- Linux, U-Boot, BusyBox a další části obrazu: `ZDROJE-GPL.md`.

## Sestavení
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

---

# SolarHash for the Avalon Nano 3S – source code

SolarHash is a firmware for the Avalon Nano 3S based on the Canaan SDK for Linux v1.1.2-alpha. It is not a product of
Canaan and is not affiliated with it. The source is here so that anybody can check what the firmware does.

**Not included:** the tuning chip by chip, a part of the paid version. `sh_ct_none.c` stands in its place, so a firmware
built from this source has no chip tuning and differs from the released one. The tuning sets the frequency and voltage of
the chips under the same safeties as everything else (`sh_tune_mm.c`) and opens no connection.

**Licences:** `solarhash/` Elastic License 2.0; changed Canaan files MIT; `solarhash/sv2/` MIT or Apache-2.0; fonts SIL OFL
1.1; Linux, U-Boot, BusyBox and other parts of the image see `ZDROJE-GPL.md`. Build steps are above.
