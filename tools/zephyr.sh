#!/bin/sh
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# Build a firmware for Zephyr: zephyr.sh BOARD FIRMWARE, for example: zephyr.sh mps2/an385 tasks
# Result: build/zephyr/<board>/<firmware>.elf. Run tools/fetch_zephyr.sh once before.
set -eu
cd "$(dirname "$0")/.."
ROOT=$PWD Z=$PWD/third_party/zephyr
case "$1" in
    mps2/an385) name=qemu ;;
    mps2/an521/cpu0) name=qemu_an521 ;; # a Cortex-M33
    stm32f746g_disco) name=stm32f746 ;;
    stm32f746g_disco/qspi) name=stm32f746-qspi ;; # slots in the external flash, and Ethernet
    st25dv_mb1283_disco) name=stm32f405 ;; # tools/board.py finds the chip in the path
    *) name=$(echo "$1" | tr / _) ;;
esac
[ -f "$Z/venv/.ok" ] || { echo "run tools/fetch_zephyr.sh first" >&2; exit 1; }
export PATH="$Z/venv/bin:$PATH" ZEPHYR_BASE="$Z/zephyr"
export ZEPHYR_TOOLCHAIN_VARIANT=gnuarmemb GNUARMEMB_TOOLCHAIN_PATH="$ROOT/third_party/toolchain"
unset MAKEFLAGS MFLAGS MAKELEVEL # ninja would disturb the job control of the make that called this
dir=build/zephyr/$name/$2
extra= board=$1
[ $name != stm32f746-qspi ] || { board=stm32f746g_disco; extra="-DSLOTS_IN_QSPI=1 -DEXTRA_DTC_OVERLAY_FILE=$PWD/port/zephyr/boards/qspi.overlay -DCONFIG_FIRMOIRE_OSAL_HEAP=131072 -DCONFIG_FIRMOIRE_OSAL_AREA=65536"; }
[ "$2" != porttest ] || extra="$extra -DCONFIG_COMMON_LIBC_MALLOC_ARENA_SIZE=8192" # the others use the heap of osal/zephyr.c
mkdir -p "$dir"
# Who may install modules (GUIDE.md, "Signatures"): the same variables as for make, which passes them on
absolute() { for f in $1; do case $f in /*) printf '%s;' "$f" ;; *) printf '%s;' "$ROOT/$f" ;; esac; done; }
settings="${SIGNING:-ecdsa} $(absolute "${TRUSTED_KEYS:-${SIGNING_KEY:-keys/test_private.pem}}") $(absolute "${VERIFY_SOURCES:-}") ${SIGNATURE_SIZE:-64}"
[ "$settings" = "$(cat "$dir/signing.txt" 2>/dev/null)" ] || { rm -f "$dir/build.ninja"; printf '%s\n' "$settings" >"$dir/signing.txt"; }
[ -f "$dir/build.ninja" ] && [ -z "$(find port/zephyr/boards port/zephyr/Kconfig port/zephyr/prj.conf port/zephyr/CMakeLists.txt port/zephyr/heap.ld -newer "$dir/build.ninja")" ] || cmake --fresh -GNinja -S port/zephyr -B "$dir" -DBOARD="$board" -DFIRMWARE="$2" $extra \
    -DSIGNING="${SIGNING:-ecdsa}" -DSIGNATURE_SIZE="${SIGNATURE_SIZE:-64}" -DVERIFY_SOURCES="$(absolute "${VERIFY_SOURCES:-}")" \
    -DTRUSTED_KEYS="$(absolute "${TRUSTED_KEYS:-${SIGNING_KEY:-keys/test_private.pem}}")" \
    -DZEPHYR_MODULES="$Z/cmsis;$Z/cmsis_6;$Z/hal_stm32" -DUSER_CACHE_DIR="$ROOT/build/zephyr/cache" >"$dir/cmake.log" 2>&1 ||
    { cat "$dir/cmake.log"; exit 1; }
ninja -C "$dir" >"$dir/ninja.log" 2>&1 || { grep -E -A8 "error:|warning:|undefined|will not fit|overlaps" "$dir/ninja.log" | cut -c1-300 | head -60; exit 1; }
grep -E "warning:|^ +(FLASH|RAM):" "$dir/ninja.log" || true
# Zephyr makes its table of interrupts from an earlier link: the devices must still be at the same addresses, or no interrupt works
devices() { "$ROOT/third_party/toolchain/bin/arm-none-eabi-nm" "$1" | grep -E " (__device_dts_ord_[0-9]+|_sw_isr_table)$" | sort -k3; }
[ "$(devices "$dir/zephyr/zephyr_pre0.elf")" = "$(devices "$dir/zephyr/zephyr.elf")" ] || { echo "$dir: the devices moved after Zephyr had made the table of interrupts" >&2; exit 1; }
cp "$dir/zephyr/zephyr.elf" "build/zephyr/$name/$2.elf"
