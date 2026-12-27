#!/bin/sh
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# More random loader tests than `make test`: seeds.sh TEST FIRST_SEED LAST_SEED [JOBS]
# TEST: fuzz, cut or malformed. Each seed runs in two flash layouts:
# three slots of 256 KB, and small ones that a module fills several of. Prints only failures and counts.
# UNIT=8, 16 or 32 in the environment: flash that is written in larger units.
set -eu
cd "$(dirname "$0")/../.."
if [ "$1" = one ]; then
    out=build/seeds/$2-$3-$4-${UNIT:-4}; mkdir -p build/seeds
    layout=-DLAYOUT_TINY_SLOTS; [ "$4" = tiny ] || layout=-DLAYOUT_LIKE_STM32F746
    third_party/toolchain/bin/arm-none-eabi-gcc -mcpu=cortex-m3 -mthumb -O2 -g -std=gnu11 -w -Iinclude -Iport/qemu_mps2 \
        -DSEED="$3" $layout -DFLASH_WRITE_SIZE="${UNIT:-4}u" -DCUT_PARTS=1 -DCUT_PART=0 --specs=nano.specs --specs=nosys.specs -nostartfiles -Wl,--gc-sections \
        -Wl,--no-warn-rwx-segments -Wl,--defsym=__exidx_start=0,--defsym=__exidx_end=0 -T port/qemu_mps2/firmware.ld \
        "tests/loader/$2.c" port/common/startup.c port/common/report.c port/qemu_mps2/board.c -o "$out.elf" >"$out.log" 2>&1 || { echo "FAIL $2 $3 $4 unit ${UNIT:-4}: build"; exit 0; }
    if python3 tools/run_qemu.py "$out.elf" --timeout 600 >"$out.log" 2>&1; then echo PASS; else echo "FAIL $2 $3 $4 unit ${UNIT:-4}: see $out.log"; fi
    exit 0
fi
i=$2
while [ "$i" -le "$3" ]; do echo "$1 $i tiny"; echo "$1 $i f746"; i=$((i + 1)); done |
    xargs -P "${4:-6}" -L 1 sh tests/loader/seeds.sh one |
    awk '/^PASS/ {good++; next} {print; bad++} END {print good + 0 " passed, " bad + 0 " failed"; exit bad > 0}'
