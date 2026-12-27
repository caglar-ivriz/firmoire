#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Finds your way from addresses on the device back to a module's source.

  symbols.py MODULE.elf OFFSET       the source line, for "pc is in module 1 v3, offset 0x7c"
  symbols.py MODULE.elf FLASH RAM    the GDB command to debug the module where it is, for
                                     "install: module 1 v3 -> slot 2, flash 0x180040, ram 0x20200000"

MODULE.elf must be the one the installed package was made from."""
import pathlib, struct, sys

THIRD_PARTY = pathlib.Path(__file__).resolve().parent.parent / "third_party"
ADDR2LINE = {40: "toolchain/bin/arm-none-eabi-addr2line", 243: "toolchain-riscv/bin/riscv-none-elf-addr2line"}  # by the machine in the ELF file
FLASH, RAM = 0x10000000, 0x60000000  # where modules are linked, see modules/module.ld


def sections(path):
    """{name: address} of the sections that exist on the device"""
    e = open(path, "rb").read()
    offset, = struct.unpack_from("<I", e, 32)
    size, count, names = struct.unpack_from("<3H", e, 46)
    headers = [struct.unpack_from("<10I", e, offset + i * size) for i in range(count)]
    at = headers[names][4]
    return {e[at + h[0]:e.index(b"\0", at + h[0])].decode(): h[3] for h in headers if h[2] & 2 and h[5]}


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    elf, *numbers = sys.argv[1:]
    numbers = [int(n, 0) for n in numbers]
    if len(numbers) == 1:
        import subprocess
        machine, = struct.unpack_from("<H", open(elf, "rb").read(20), 18)
        sys.exit(subprocess.run([THIRD_PARTY / ADDR2LINE[machine], "-pfie", elf, hex(FLASH + numbers[0])]).returncode)
    print(f"add-symbol-file {elf} " + " ".join(
        f"-s {name} {a - RAM + numbers[1] if a >= RAM else a - FLASH + numbers[0]:#x}" for name, a in sections(elf).items()))


main()
