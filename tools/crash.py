#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Explains a crash: where it was, in which lines of the source, and who had called that code.

  crash.py [LOG] [--firmware FIRMWARE.elf] [--modules FOLDER...]

LOG is the output of the device with the lines "crash: ...", or - for the standard input. The last crash in it counts.
FOLDER: with the packages (*.emod) and, beside each, the ELF file from which it was made. Default: build and build/riscv.
Keep the ELF files of everything you ship: without them, a crash in the field stays a list of numbers."""
import argparse, functools, pathlib, re, struct, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TOOL = {40: "toolchain/bin/arm-none-eabi-", 243: "toolchain-riscv/bin/riscv-none-elf-"}  # by the machine in the ELF file
MAGIC = {b"EMO2": 40, b"EMV2": 243}
LINKED = 0x10000000  # where the flash part of modules is linked, see modules/module.ld


class Code:
    """The code in an ELF file, and where it is on the device: moved by this distance"""
    def __init__(self, name, elf, moved=0):
        self.name, self.elf, self.moved = name, elf, moved
        b = pathlib.Path(elf).read_bytes()
        self.machine, = struct.unpack_from("<H", b, 18)
        offset, = struct.unpack_from("<I", b, 32)
        size, count = struct.unpack_from("<2H", b, 46)
        headers = [struct.unpack_from("<10I", b, offset + i * size) for i in range(count)]
        self.parts = [(h[3], b[h[4]:h[4] + h[5]]) for h in headers if h[1] == 1 and h[2] & 4]  # executable

    def bytes_before(self, address, n):
        for start, data in self.parts:
            if start + n <= address <= start + len(data):
                return data[address - start - n:address - start]
        return None

    def has(self, address):
        return any(start <= (address - self.moved & 0xFFFFFFFF) < start + len(data) for start, data in self.parts)

    def follows_call(self, address):
        """Could a call have left this return address?"""
        if self.machine == 40 and not address & 1:
            return False
        at = (address & ~1) - self.moved
        b = self.bytes_before(at, 4)
        short = self.bytes_before(at, 2)
        if not short:
            return False
        half, = struct.unpack("<H", short)
        if self.machine == 40:  # blx register, or bl
            return half & 0xFF87 == 0x4780 or b and struct.unpack("<H", b[:2])[0] & 0xF800 == 0xF000 and half & 0xD000 == 0xD000
        return (half & 0xF07F == 0x9002 and half & 0xF80 != 0 or half & 0xE003 == 0x2001  # c.jalr, c.jal
                or b and (struct.unpack("<I", b)[0] & 0xFFF) in (0x0EF, 0x0E7))              # jal ra, jalr ra

    @functools.lru_cache(None)
    def line(self, address):
        out = subprocess.run([ROOT / "third_party" / (TOOL[self.machine] + "addr2line"), "-pfie", self.elf, hex((address & ~1) - self.moved)],
                             capture_output=True, text=True).stdout.strip()
        return out.replace(str(ROOT) + "/", "").replace("\n (inlined by) ", ", inlined into ")


def find_elf(folders, module, version, machine):
    for folder in folders:
        for path in sorted(pathlib.Path(folder).glob("*.emod")):
            head = path.read_bytes()[:16]
            if len(head) == 16 and MAGIC.get(head[:4]) == machine and struct.unpack_from("<2I", head, 8) == (module, version):
                if path.with_suffix(".elf").exists():
                    return path.with_suffix(".elf")
    return None


def explain(lines, folders, firmware=None):
    """The text for the last crash in these lines, or None"""
    cause, regs, stack, places = None, {}, [], {}
    for line in lines:
        m = re.search(r"crash: (.*?)\s*$", line)
        if not m:
            continue
        text = m[1]
        if "(cfsr " in text or "(mcause " in text:
            cause, regs, stack, places = text, {}, [], {}
        elif m := re.fullmatch(r"module (\d+) v(\d+) is at (\w+)", text):
            places[int(m[1]), int(m[2])] = int(m[3], 16)
        elif m := re.fullmatch(r"stack (\w+):((?: \w+)+)", text):
            at = int(m[1], 16)
            stack += [(at + 4 * i, int(v, 16)) for i, v in enumerate(m[2].split())]
        else:
            regs.update((k, int(v, 16)) for k, v in re.findall(r"(\w+) (0x[0-9a-f]+)", text))
    if cause is None:
        return None
    machine = 243 if "mcause" in cause else 40
    codes, out = [Code("the firmware", firmware)] if firmware else [], [cause]
    for (module, version), at in places.items():
        elf = find_elf(folders, module, version, machine)
        if elf:
            codes.append(Code(f"module {module} v{version}", elf, at - LINKED))
        else:
            out.append(f"(no ELF file for module {module} v{version}: see --modules)")

    def where(address):
        for c in codes:
            if c.has(address & ~1):
                return f"{c.line(address)}   [{c.name}]"
        return None
    pc, lr = regs.get("pc"), regs.get("lr", regs.get("ra"))
    if pc is not None:
        out.append(f"at    {where(pc) or f'{pc:#x}, which is in no known code'}")
    else:
        out.append("at    an unknown place: the registers could not be saved")
    callers, seen = [], set()
    for value in ([lr] if lr is not None else []) + [v for _, v in stack]:
        for c in codes:
            if c.has(value & ~1) and c.follows_call(value) and value not in seen:
                seen.add(value)
                callers.append(f"      {c.line((value & ~1) - 2)}   [{c.name}]")
    if callers:
        out += ["probably called from (nearest first; some may be left over from earlier calls)"] + callers
    if regs:
        names = list(regs)
        out += ["registers"] + ["      " + "  ".join(f"{n:>4} {regs[n]:08x}" for n in names[i:i + 4]) for i in range(0, len(names), 4)]
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log", nargs="?", default="-")
    ap.add_argument("--firmware")
    ap.add_argument("--modules", nargs="+", default=[ROOT / "build", ROOT / "build/riscv"])
    a = ap.parse_args()
    data = sys.stdin.buffer.read() if a.log == "-" else pathlib.Path(a.log).read_bytes()
    text = explain(data.decode(errors="replace").splitlines(), a.modules, a.firmware)
    if not text:
        sys.exit("no crash in it")
    print(text)


if __name__ == "__main__":
    main()
