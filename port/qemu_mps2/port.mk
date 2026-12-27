# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
CPU            := -mcpu=cortex-m3 -mthumb
FREERTOS_PORT  := ARM_CM3
PORT_SRC       := port/qemu_mps2/board.c port/qemu_mps2/eth.c
PORT_FIRMWARES := porttest osaltest osaltest-protected demo smoke library recovery watchdog signature baremetal freertos live ota tasks tasks-protected osaltest-rtx tasks-rtx osaltest-rtx-protected tasks-rtx-protected osaltest-os2free tasks-os2free interop depends cplusplus screen filter net
