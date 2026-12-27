#!/bin/sh
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# Download a pinned Zephyr into third_party/, with only the parts that our boards need, and
# its build tools into a Python environment there. Nothing is installed system-wide.
# Safe to re-run. `west` is not needed: tools/zephyr.sh passes the modules to CMake.
set -eu
cd "$(dirname "$0")/.."
GH=https://github.com/zephyrproject-rtos
mkdir -p third_party/zephyr

get() { # directory repository commit [only these paths]
    dir="third_party/zephyr/$1" url="$GH/$2" rev=$3; shift 3
    [ -f "$dir/.git/firmoire-ok" ] && return
    [ -d "$dir/.git" ] || git init -q "$dir"
    git -C "$dir" config remote.origin.url "$url"
    if [ $# -gt 0 ]; then
        git -C "$dir" config remote.origin.promisor true
        git -C "$dir" config remote.origin.partialclonefilter blob:none
        git -C "$dir" sparse-checkout set "$@"
        git -C "$dir" fetch -q --depth 1 --filter=blob:none origin "$rev"
    else
        git -C "$dir" fetch -q --depth 1 origin "$rev"
    fi
    git -C "$dir" -c advice.detachedHead=false checkout -q "$rev"
    touch "$dir/.git/firmoire-ok"
    echo "$dir: $(du -sh "$dir" | cut -f1)"
}

# Zephyr v4.5.1, and the revisions its west.yml names
get zephyr zephyr 4e66dbffab0d56bca34990519c5d1cdcc98dcf36
get cmsis_6 CMSIS_6 1c1840af7a7e757d6e2fec3ddb0e5ce0dfcc93c8
get cmsis cmsis 512cc7e895e8491696b61f7ba8066b4a182569b8
get hal_stm32 hal_stm32 c9550199186236d610092f4005f8c9bae2a6bfcf \
    zephyr dts/st/f4 dts/st/f7 scripts stm32cube/common_ll stm32cube/stm32f4xx stm32cube/stm32f7xx

venv=third_party/zephyr/venv
if [ ! -f "$venv/.ok" ]; then
    python3 -m venv "$venv"
    "$venv/bin/pip" install -q --disable-pip-version-check \
        -r tools/zephyr_requirements.txt
    touch "$venv/.ok"
fi
