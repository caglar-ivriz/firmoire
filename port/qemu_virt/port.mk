# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# RISC-V (rv32imac) in QEMU: make PORT=qemu_virt test. Needs its own compiler: make deps-riscv
ARCH           := riscv
CPU            := -march=rv32imac_zicsr_zifencei -mabi=ilp32 -mcmodel=medany
MACHINE        := rv32
FREERTOS_PORT  := RISC-V
PORT_SRC       := port/qemu_virt/board.c
# Not here: Ethernet, the FPU (filter), a second serial port (interop), and Keil RTX5, which is for Arm only
PORT_FIRMWARES := porttest osaltest demo smoke recovery watchdog signature baremetal freertos live ota tasks osaltest-protected tasks-protected depends cplusplus screen
