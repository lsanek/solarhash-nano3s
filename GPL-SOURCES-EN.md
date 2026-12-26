# Source code of the GPL and LGPL parts

The SolarHash firmware contains compiled programs written by others whose licenses give a right to the source code.
Apart from the kernel (the `gpio26` pin enabled in the board description) we have not changed them; the Canaan SDK builds them from public sources.

**Written offer:** anyone who has the SolarHash firmware gets, on request and for no more than the cost of sending it, the
complete corresponding source code of all these parts in the exact versions, with the patches and the build scripts. Valid
for three years from the release of that firmware version. Write to firmware@solarhash.cz and state the version.

To download directly:

| Part | Version | License | Source |
|---|---|---|---|
| Linux | 6.6.36 | GPL-2.0-only | Canaan SDK, `os/linux` (Git submodule) and patches in `product/k230/`; ours in this folder |
| U-Boot | 2025.07 | GPL-2.0-or-later | Canaan SDK, `bootloader/u-boot` and patches in `product/k230/common/recipes-bsp/u-boot/` |
| OpenSBI | 1.7 | BSD-2-Clause, parts GPL-2.0-only | Canaan SDK, `bootloader/opensbi` and patches in `product/k230/` |
| Wi-Fi driver rtl8723du | 1.0 | GPL-2.0-only | SDK recipe `rtl8723du_1.0.bb` |
| BusyBox | 1.35.0 | GPL-2.0-only | recipe `busybox_1.35.0.bb` |
| BlueZ | 5.65 | GPL-2.0-or-later, LGPL-2.1-or-later | recipe `bluez5_5.65.bb` |
| chrony | 4.3 | GPL-2.0-only | recipe `chrony_4.3.bb` |
| D-Bus | 1.14.0 | AFL-2.1 or GPL-2.0-or-later | recipe `dbus_1.14.0.bb` |
| kmod | 30 | GPL-2.0-or-later, LGPL-2.1-or-later | recipe `kmod_30.bb` |
| procps | 3.3.17 | GPL-2.0-or-later, LGPL-2.0-or-later | recipe `procps_3.3.17.bb` |
| mtd-utils (UBIFS) | 2.1.4 | GPL-2.0-or-later | recipe `mtd-utils_git.bb` |
| fb-test | 1.1.0 | GPL-2.0-only | recipe `fb-test_1.1.0.bb` |
| base-files, base-passwd, netbase, init-ifupdown, initscripts, update-rc.d | per recipe | GPL-2.0 | recipes OpenEmbedded |
| GLib | 2.72.3 | LGPL-2.1-or-later | recipe `glib-2.0_2.72.3.bb` |
| glibc, libgcc | per SDK | LGPL-2.1-or-later, GPL-3.0 with runtime exception | SDK toolchain |
| readline (if BlueZ or chrony bundles it) | 8.1.2 | GPL-3.0-or-later | recipe `readline_8.1.2.bb` |

Canaan SDK: https://github.com/Canaan-Creative/canaan_sdk_for_linux, commit `07fe73f`. A recipe (`.bb`) holds the address and
checksum of the original archive and the list of patches; `./build.sh setup` downloads them. The license texts of all packages are in the firmware image
in `/usr/share/common-licenses/` and in the SDK in `third-party-license/`.

You can write a modified image to your Nano over USB while holding the BOOT button; the firmware does not prevent it.
