# Zdrojové kódy částí pod GPL a LGPL / Source code of the GPL and LGPL parts

Firmware SolarHash obsahuje hotové programy, které napsal někdo jiný a jejichž licence dává právo na zdrojový kód.
Kromě jádra (zapnutý vývod `gpio26` v popisu desky) jsme je neměnili; staví je Canaan SDK z veřejných zdrojů.

**Písemná nabídka:** kdo má firmware SolarHash, dostane na požádání zdrojové kódy všech těchto částí v přesných
verzích, včetně záplat a návodu k sestavení, jen za cenu poslání. Platí tři roky od vydání dané verze firmwaru.
Napište na firmware@solarhash.cz a uveďte verzi firmwaru.

**Written offer:** anyone who has the SolarHash firmware gets, on request and for no more than the cost of sending it, the
complete corresponding source code of all these parts in the exact versions, with the patches and the build scripts. Valid
for three years from the release of that firmware version. Write to firmware@solarhash.cz and state the version.

Přímo ke stažení / to download directly:

| Část | Verze | Licence | Zdroj |
|---|---|---|---|
| Linux | 6.6.36 | GPL-2.0-only | Canaan SDK, `os/linux` (Git submodul) a záplaty v `product/k230/`; naše v této složce |
| U-Boot | 2025.07 | GPL-2.0-or-later | Canaan SDK, `bootloader/u-boot` a záplaty v `product/k230/common/recipes-bsp/u-boot/` |
| OpenSBI | 1.7 | BSD-2-Clause, části GPL-2.0-only | Canaan SDK, `bootloader/opensbi` a záplaty v `product/k230/` |
| Ovladač Wi-Fi rtl8723du | 1.0 | GPL-2.0-only | recept SDK `rtl8723du_1.0.bb` |
| BusyBox | 1.35.0 | GPL-2.0-only | recept `busybox_1.35.0.bb` |
| BlueZ | 5.65 | GPL-2.0-or-later, LGPL-2.1-or-later | recept `bluez5_5.65.bb` |
| chrony | 4.3 | GPL-2.0-only | recept `chrony_4.3.bb` |
| D-Bus | 1.14.0 | AFL-2.1 nebo GPL-2.0-or-later | recept `dbus_1.14.0.bb` |
| kmod | 30 | GPL-2.0-or-later, LGPL-2.1-or-later | recept `kmod_30.bb` |
| procps | 3.3.17 | GPL-2.0-or-later, LGPL-2.0-or-later | recept `procps_3.3.17.bb` |
| mtd-utils (UBIFS) | 2.1.4 | GPL-2.0-or-later | recept `mtd-utils_git.bb` |
| fb-test | 1.1.0 | GPL-2.0-only | recept `fb-test_1.1.0.bb` |
| base-files, base-passwd, netbase, init-ifupdown, initscripts, update-rc.d | podle receptu | GPL-2.0 | recepty OpenEmbedded |
| GLib | 2.72.3 | LGPL-2.1-or-later | recept `glib-2.0_2.72.3.bb` |
| glibc, libgcc | podle SDK | LGPL-2.1-or-later, GPL-3.0 s výjimkou pro běh | nástroje SDK |
| readline (pokud ji BlueZ nebo chrony přibalí) | 8.1.2 | GPL-3.0-or-later | recept `readline_8.1.2.bb` |

Canaan SDK: https://github.com/Canaan-Creative/canaan_sdk_for_linux, commit `07fe73f`. Recept (`.bb`) obsahuje adresu a
otisk původního archivu a seznam záplat; `./build.sh setup` je stáhne. Texty licencí všech balíčků jsou v obrazu firmwaru
ve složce `/usr/share/common-licenses/` a v SDK ve složce `third-party-license/`.

Upravený obraz si do svého Nana nahrajete přes USB s podrženým tlačítkem BOOT; firmware tomu nijak nebrání.
