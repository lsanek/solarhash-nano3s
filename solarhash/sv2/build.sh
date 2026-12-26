#!/bin/bash
# SPDX-License-Identifier: Elastic-2.0
# SolarHash firmware for the Avalon Nano 3S.
# Copyright (c) 2026, Libor Šaněk / SolarHash.
# CZ: Sestaví sh-sv2 (Stratum V2, ADR-0072) ze zdrojáků SRI a ověří, že vyjde stejný jako v repu.
#
# sh-sv2 is translator_sv2 of the Stratum V2 reference implementation (MIT or Apache-2.0) with
# solarhash.patch. The binary is kept in the repo, so the firmware build needs no Rust.
#   needs   git, Rust 1.91.1 with the standard library for riscv64gc-unknown-linux-gnu,
#           riscv64-linux-gnu-gcc 13 (Ubuntu 24.04: rustc-1.91 cargo-1.91 gcc-riscv64-linux-gnu,
#           libstd-rust-1.91-dev:riscv64; or rustup target add riscv64gc-unknown-linux-gnu)
#   use     solarhash/sv2/build.sh [work directory]          CARGO=, RUSTC= choose the compiler
#   result  <work directory>/sh-sv2, compared with sh-sv2.sha256
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="https://github.com/stratum-mining/sv2-apps.git"
TAG="v0.9.2"
COMMIT="b37785efcffb765beb7e41396291774bd2e9858f"
TARGET="riscv64gc-unknown-linux-gnu"
W="${1:-$(mktemp -d)}"
CARGO="${CARGO:-cargo}"
mkdir -p "$W"
W="$(cd "$W" && pwd)"

[ -d "$W/src" ] || git -c advice.detachedHead=false clone -q --depth 1 --branch "$TAG" "$REPO" "$W/src"
cd "$W/src"
[ "$(git rev-parse HEAD)" = "$COMMIT" ] || { echo "$TAG is not $COMMIT"; exit 1; }
git checkout -q -- .
rm -f rust-toolchain.toml # it asks for the exact compiler of the authors
git apply "$HERE/solarhash.patch"

# libgcc goes into the program: it needs only libc and libm of the image, like core_miner
mkdir -p "$W/lib"
echo 'INPUT(-lgcc_eh -lgcc)' > "$W/lib/libgcc_s.so"

"$CARGO" fetch -q --locked --target "$TARGET"
CRATES="$(find "${CARGO_HOME:-$HOME/.cargo}/registry/src" -maxdepth 1 -name 'index.crates.io-*' | head -1)"
SYSROOT="$("${RUSTC:-rustc}" --print sysroot)"
export CARGO_TARGET_DIR="$W/target"
export CARGO_TARGET_RISCV64GC_UNKNOWN_LINUX_GNU_LINKER=riscv64-linux-gnu-gcc
export CC_riscv64gc_unknown_linux_gnu=riscv64-linux-gnu-gcc
export CXX_riscv64gc_unknown_linux_gnu=riscv64-linux-gnu-g++
export CFLAGS_riscv64gc_unknown_linux_gnu="-ffile-prefix-map=$CRATES=/crates -ffile-prefix-map=$W=/build"
export RUSTFLAGS="-L native=$W/lib --remap-path-prefix=$CRATES=/crates --remap-path-prefix=$W=/build --remap-path-prefix=$SYSROOT=/rust"
"$CARGO" build --release --locked -p translator_sv2 --no-default-features --target "$TARGET" \
    --config 'profile.release.opt-level="z"' --config 'profile.release.lto=true' \
    --config 'profile.release.codegen-units=1' --config 'profile.release.strip=true' \
    --config 'profile.release.panic="abort"'
cp "$CARGO_TARGET_DIR/$TARGET/release/translator_sv2" "$W/sh-sv2"
sha256sum "$W/sh-sv2"
if (cd "$W" && sha256sum -c --quiet "$HERE/sh-sv2.sha256"); then
    echo "ok: the same as solarhash/sv2/sh-sv2"
else
    echo "different from solarhash/sv2/sh-sv2 (another compiler?)"
    exit 1
fi
