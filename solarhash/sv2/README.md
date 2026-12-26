# sh-sv2 – Stratum V2 v Nanu (ADR-0072)

- **Co to je:** `translator_sv2` z referenční implementace Stratum V2 (SRI), github.com/stratum-mining/sv2-apps,
  značka `v0.9.2`, commit `b37785efcffb765beb7e41396291774bd2e9858f`. Licence MIT nebo Apache-2.0
  (`LICENSE-MIT`, `LICENSE-APACHE`), knihovny uvnitř jsou v `KNIHOVNY.txt`.
- **Naše úpravy:** jen `solarhash.patch` – jméno těžaře beze změny a obtížnost bez zaokrouhlení.
- **`sh-sv2`:** hotový program pro Nano (RISC-V). Je v repu, aby sestavení firmwaru nepotřebovalo Rust.
- **`build.sh`:** sestaví ho znovu ze zdrojáků a porovná s `sh-sv2.sha256`. Dvě sestavení v různých složkách
  dala na bajt stejný soubor (24. 12., rustc 1.91.1, riscv64-linux-gnu-gcc 13).
- Potřebuje jen `libc` a `libm` z obrazu, stejně jako `core_miner`.
- V Nanu leží vedle `core_miner` (`/mntapp/release/linux/app/sh-sv2`), spouští ho `miner-plugin/sh_sv2_core.c`.
