#!/bin/sh
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# How much RAM does our mbedTLS module need with Zephyr's LLEXT? Needs build/mbedtls.emod and tools/fetch_zephyr.sh.
set -eu
cd "$(dirname "$0")/../.."
ROOT=$PWD Z=$PWD/third_party/zephyr OUT=$PWD/build/zephyr/llext
CC=third_party/toolchain/bin/arm-none-eabi-gcc
unset MAKEFLAGS MFLAGS MAKELEVEL # as in tools/zephyr.sh
mkdir -p "$OUT"
$CC -mcpu=cortex-m3 -mthumb -Os -Iinclude -c tests/llext/export.c -o "$OUT/export.o"
$CC -mcpu=cortex-m3 -mthumb -r -nostdlib -Wl,--gc-sections -Wl,-e,module_entry -Wl,-u,module_entry -T tests/llext/merge.ld \
    build/mbedtls/*.o "$OUT/export.o" --specs=nano.specs -Wl,--start-group -lc_nano -lgcc -Wl,--end-group -o "$OUT/mbedtls.o"
third_party/toolchain/bin/arm-none-eabi-strip --strip-debug --strip-unneeded -o "$OUT/mbedtls.llext" "$OUT/mbedtls.o"
export PATH="$Z/venv/bin:$PATH" ZEPHYR_BASE="$Z/zephyr" ZEPHYR_TOOLCHAIN_VARIANT=gnuarmemb GNUARMEMB_TOOLCHAIN_PATH="$ROOT/third_party/toolchain"
[ -f "$OUT/app/build.ninja" ] || cmake -GNinja -S tests/llext -B "$OUT/app" -DBOARD=mps2/an385 -DEXTENSION="$OUT/mbedtls.llext" \
    -DZEPHYR_MODULES="$Z/cmsis;$Z/cmsis_6" -DUSER_CACHE_DIR="$ROOT/build/zephyr/cache" >"$OUT/cmake.log" 2>&1 || { tail -30 "$OUT/cmake.log"; exit 1; }
ninja -C "$OUT/app" >"$OUT/ninja.log" 2>&1 || { grep -E -A5 "error|undefined" "$OUT/ninja.log" | head -30; exit 1; }
python3 tools/run_qemu.py "$OUT/app/zephyr/zephyr.elf" --timeout 30
