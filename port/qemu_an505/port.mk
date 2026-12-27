# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# Cortex-M33 in QEMU: make PORT=qemu_an505 test. Shares the drivers of qemu_mps2
CPU            := -mcpu=cortex-m33 -mfpu=fpv5-sp-d16 -mfloat-abi=softfp -mthumb
MACHINE        := mps2-an505
FREERTOS_PORT  := ARM_CM33_NTZ/non_secure
PORT_SRC       := port/qemu_mps2/board.c port/qemu_mps2/eth.c
PORT_FIRMWARES := porttest osaltest osaltest-protected demo smoke library recovery watchdog signature baremetal freertos live ota tasks tasks-protected osaltest-rtx tasks-rtx osaltest-rtx-protected tasks-rtx-protected osaltest-os2free tasks-os2free interop depends cplusplus screen filter net
