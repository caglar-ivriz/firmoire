#!/bin/sh
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# Download pinned dependencies into third_party/. Safe to re-run. "fetch_deps.sh riscv": only the compiler for RISC-V, which nothing else needs.
set -eu
cd "$(dirname "$0")/.."
mkdir -p third_party/dl
GH=https://github.com

fetch() { # name url sha256 [only these members of a tar archive]
    [ -f "third_party/$1/.ok" ] && return
    f="third_party/dl/$(basename "$2")"
    [ -f "$f" ] || { curl -fL --retry 3 -sS -o "$f.part" "$2"; mv "$f.part" "$f"; }
    echo "$3  $f" | shasum -a 256 -c -
    name=$1; shift 3
    rm -rf "third_party/$name"; mkdir -p "third_party/$name"
    case "$f" in
        *.zip) unzip -q "$f" -d "third_party/$name" ;;
        *)     tar -xf "$f" -C "third_party/$name" --strip-components=1 "$@" ;;
    esac
    touch "third_party/$name/.ok"
}

# SHA-256 as published with the release
case "$(uname -sm)" in
    "Darwin arm64")  HOST=darwin-arm64 SUM=574082d35e49a2bcbdc355836b2a3ae5e5bb3b9456c9f5e37177db2ab4aad870 ;;
    "Darwin x86_64") HOST=darwin-x64   SUM=5be906a5194c3173e145a58048e5607ffff947773237802b93e55e23c415f1b6 ;;
    "Linux x86_64")  HOST=linux-x64    SUM=da6a49ad4003944b823c6c93702a8787c922ab34bd7e918ec0eaf6933a9b1ff6 ;;
    "Linux aarch64") HOST=linux-arm64  SUM=67980c7990eba7bb7ffdf39699102effd70889f5ac427be19a8c8a6c5fab2972 ;;
    *) echo "no toolchain for $(uname -sm)" >&2; exit 1 ;;
esac
if [ "${1:-}" = riscv ]; then
    case $HOST in
        darwin-arm64) SUM=6588e8351455fad8aca37551f0e5a5543f3346bfa9a837cf03cbd3bdd4989f8f ;;
        darwin-x64)   SUM=98e83f097b10163869dabffd58389ac8e4eb41bae0f67124569158655be593ea ;;
        linux-x64)    SUM=aaaa8060c914851a3e5ee1ba82cc3d6f80972f90638a05c6e823a37557a33758 ;;
        linux-arm64)  SUM=4e60e2a54c16385e4e2476d08240f857495d5a61609d97e1ee49f72875a6ec1e ;;
    esac
    fetch toolchain-riscv $GH/xpack-dev-tools/riscv-none-elf-gcc-xpack/releases/download/v15.2.0-1/xpack-riscv-none-elf-gcc-15.2.0-1-$HOST.tar.gz $SUM
    exit
fi
fetch mbedtls $GH/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2 \
    bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
fetch freertos $GH/FreeRTOS/FreeRTOS-Kernel/releases/download/V11.3.3/FreeRTOS-KernelV11.3.3.zip \
    dd728be9ecfdcea4121b89ed015dff77eb0d3fa8ce2bff4b660da748b298990f
fetch toolchain $GH/xpack-dev-tools/arm-none-eabi-gcc-xpack/releases/download/v15.2.1-1.1/xpack-arm-none-eabi-gcc-15.2.1-1.1-$HOST.tar.gz $SUM
fetch cmsis_f7 $GH/STMicroelectronics/cmsis-device-f7/archive/52e4aad017cd5daa760cb5803f96dfa77a0d6d85.tar.gz \
    ace8e842ca89542c498f5876045ad9f932ec8a5aae27bd4b8ce907f42d1bef29
fetch cmsis_f4 $GH/STMicroelectronics/cmsis-device-f4/archive/refs/tags/v2.6.10.tar.gz \
    b0566d2e07f6f38d69f3ba78ffa8bbac6f393c5b0fa31dd9e84f2ab42994fe7b
fetch cmsis $GH/ARM-software/CMSIS_6/archive/af1b110e46a1720349f6f125e386e126767699bd.tar.gz \
    8c01ea5b9c79d2766ef134194259cd7b97c0419f2d0a55356d44c8bf9aad1d1f
# Only for the test of osal/cmsis_rtos2.c
fetch cmsis_rtx $GH/ARM-software/CMSIS-RTX/archive/refs/tags/v5.9.1.tar.gz \
    0d97b4e0c92ab8b4fbadf0bee7f59fb0e071419b9be8b28f9d6dc49dc75612ce \
    CMSIS-RTX-5.9.1/Source CMSIS-RTX-5.9.1/Include CMSIS-RTX-5.9.1/Config CMSIS-RTX-5.9.1/LICENSE
fetch cmsis_freertos $GH/ARM-software/CMSIS-FreeRTOS/archive/refs/tags/v11.3.3.tar.gz \
    c1eb9dcdf43378a93a8f1564033a9bdbcad889a619d6f23fed0607bee630438e \
    CMSIS-FreeRTOS-11.3.3/CMSIS/RTOS2 CMSIS-FreeRTOS-11.3.3/LICENSE
# Two releases, to have a real update
fetch lwip-2.2.0 $GH/lwip-tcpip/lwip/archive/refs/tags/STABLE-2_2_0_RELEASE.tar.gz \
    631bead5344605141ab5367dc7913eb81671469d5467c40cdb29701313855afe
fetch lwip-2.2.1 $GH/lwip-tcpip/lwip/archive/refs/tags/STABLE-2_2_1_RELEASE.tar.gz \
    ce0b7461c0ad9602c376f0bf07c5eb7253b48c7bf66f011c6bf3e2a96731c539
fetch lvgl $GH/lvgl/lvgl/archive/refs/tags/v9.6.1.tar.gz \
    5ceff62b9d773b9c7b6e4f5ff062433c38283a5cc902ebff31dcc8ff19d9d7b8 \
    lvgl-9.6.1/src lvgl-9.6.1/include lvgl-9.6.1/lvgl.h lvgl-9.6.1/LICENCE.txt
