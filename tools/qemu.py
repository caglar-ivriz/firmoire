# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""How to start QEMU for each simulated board, and where the packages for it are."""
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
RISCV = "rv32"  # our name for QEMU's 32-bit RISC-V board "virt", as port/qemu_virt uses it


def command(machine, elf, *more, serial="stdio", monitor="none"):
    if machine == RISCV:
        start = ["qemu-system-riscv32", "-M", "virt", "-cpu", "rv32", "-bios", "none", "-nic", "none", "-device", "i6300esb"]
    else:
        start = ["qemu-system-arm", "-M", machine, "-semihosting"]
    return [*start, "-display", "none", "-monitor", monitor, "-serial", serial, "-kernel", str(elf), *more]


def packages(machine):
    return ROOT / "build" / ("riscv" if machine == RISCV else "")


def signing(machine):
    """ecdsa, none or custom: SIGNING when the packages were built"""
    return (packages(machine) / "signing.txt").read_text().split()[0]


def staging(machine):
    return 0x80200000 if machine == RISCV else 0x200000  # STAGING_ADDR in board.h
