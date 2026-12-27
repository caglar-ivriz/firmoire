#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Check pack.py against the linker.

Each module is linked at the package's placeholder addresses and at three other
address pairs. Relocating the package must give exactly the bytes of the direct
link; otherwise the packer must have refused the module.
usage: packer_test.py <toolchain prefix> <work dir> <mbedTLS objects...>
"""
import concurrent.futures, os, pathlib, re, struct, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
PREFIX, WORK, MBED = sys.argv[1], pathlib.Path(sys.argv[2]), sys.argv[3:]
RISCV = "riscv" in PREFIX
CPU = ["-march=rv32imc_zicsr_zifencei", "-mabi=ilp32"] if RISCV else ["-mcpu=cortex-m3", "-mthumb"]
CFLAGS = CPU + ["-Os", "-std=gnu11", "-w", "-ffunction-sections", "-fdata-sections", "-fno-common",
                "-mcmodel=medany" if RISCV else "-mword-relocations", f"-I{ROOT}/include"]
LDFLAGS = CPU + ["--specs=nano.specs", "-nostartfiles", "-Wl,--gc-sections", "-Wl,--fatal-warnings",
                 "-Wl,--no-warn-rwx-segments", "-Wl,--emit-relocs"]
BASES = [(0x00100000, 0x20200000), (0x30040000, 0x7F000000), (0x00480000, 0x12340000)]
# Must be refused, with this in the message. Every other case must relocate correctly.
REFUSED = {
    "nonconst_entry": "module_entry", "ctor": "constructors", "flashalign": "alignment",
    "ramfunc": "between flash and RAM", "ramcallsflash": "", "packed": "unaligned",
    "contains_long": "1 to 31", "needs_noend": "end with", "needs_nine": "at most 8", "needs_nonconst": "is it const",
    "cpu_dsp": "FIRMOIRE_CPU_DSP, 1", "cpu_fpu4": "FIRMOIRE_CPU_FPU, 1", "cpu_fpu5_low": "FIRMOIRE_CPU_FPU, 2",
    "cpu_double_low": "FIRMOIRE_CPU_FPU, 3",
    "weakcall": "undefined symbol",  # stricter than needed: the linker turns the call into a no-op
    "rv_atomic": "also uses: a", "rv_float": "also uses: d, f", "rv_medlow": "compile with -mcmodel=medany", "rv_big": "must fit into 1 MB",
}
if RISCV:  # there, code refers to a weak variable or function by its distance, and that of NULL changes
    REFUSED |= {"weakcall": "", "ramfunc": "", "ramfunc_long": ""}


def run(*cmd):
    return subprocess.run([str(c) for c in cmd], capture_output=True, text=True)


def link(objs, flash, ram, out):
    ld = (ROOT / "modules/module.ld").read_text()
    out.with_suffix(".ld").write_text(ld.replace("0x10000000", hex(flash)).replace("0x60000000", hex(ram)))
    r = run(PREFIX + "gcc", *LDFLAGS, "-T", out.with_suffix(".ld"), *objs, "-o", out)
    if r.returncode:
        raise RuntimeError("link failed: " + r.stderr[-400:])


def pack(elf):
    out = elf.with_suffix(".emod")
    r = run(sys.executable, ROOT / "tools/pack.py", elf, out, "--id", 1, "--version", 1)
    return (None, r.stderr.strip()) if r.returncode else (out.read_bytes(), "")


def image(pkg):
    start = 64 + 4 * struct.unpack_from("<I", pkg, 36)[0]
    return pkg[start:start + struct.unpack_from("<I", pkg, 16)[0]]


def relocate(pkg, flash, ram):
    count, _, link_flash, link_ram = struct.unpack_from("<4I", pkg, 36)
    im, code = bytearray(image(pkg)), []
    for entry in struct.unpack_from(f"<{count}I", pkg, 64):
        if RISCV and entry & 2:
            code.append(entry)
            continue
        word, = struct.unpack_from("<I", im, entry & ~3)
        delta = ram - link_ram if entry & 1 else flash - link_flash
        struct.pack_into("<I", im, entry & ~3, (word + delta) & 0xFFFFFFFF)
    # RISC-V: written without the trick of the loader, from the definition. An auipc and its partners lead to one place in RAM
    d, at = (ram - link_ram) - (flash - link_flash), lambda e: e & 0xFFFFC | (e & 1) << 1
    for entry in code:
        word, = struct.unpack_from("<I", im, at(entry))
        op = word & 0x7F
        if op == 0x17:
            low = entry >> 20
            distance = (word & 0xFFFFF000) + low - (low & 0x800) * 2 + d
            word = word & 0xFFF | (distance + 0x800) & 0xFFFFF000
        elif op in (0x23, 0x27):
            low = (word >> 25 << 5 | word >> 7 & 31) + d & 0xFFF
            word = word & 0x01FFF07F | low >> 5 << 25 | (low & 31) << 7
        else:
            word = word & 0xFFFFF | ((word >> 20) + d & 0xFFF) << 20
        struct.pack_into("<I", im, at(entry), word)
    return bytes(im), count


def check(name, src=None, objs=None):
    try:
        base = WORK / name
        if src:
            m = re.search(r"^//.*flags:(.*)", src.read_text(), re.M)
            flags = m[1].split() if m else []
            r = run(PREFIX + "gcc", *CFLAGS, *flags, "-c", src, "-o", base.with_suffix(".o"))
            if r.returncode:
                return False, "compile failed: " + r.stderr[-300:]
            objs = [base.with_suffix(".o")]
        link(objs, 0x10000000, 0x60000000, base.with_suffix(".a.elf"))
        pkg, err = pack(base.with_suffix(".a.elf"))
        if name in REFUSED:
            return pkg is None and REFUSED[name] in err, err or "ACCEPTED, but must be refused"
        if pkg is None:
            return False, "refused: " + err
        for flash, ram in BASES:
            link(objs, flash, ram, base.with_suffix(".b.elf"))
            want, err = pack(base.with_suffix(".b.elf"))
            got, count = relocate(pkg, flash, ram)
            if want is None or got != image(want):
                return False, f"differs from the direct link at {flash:#x}/{ram:#x} {err}"
        return True, f"{count} relocations, identical at {len(BASES)} other addresses"
    except Exception as e:
        return False, repr(e)


WORK.mkdir(parents=True, exist_ok=True)
jobs = {p.stem: dict(src=p) for p in sorted((ROOT / "tests/packer").glob("*.c"))
        if not p.stem.startswith(("cpu_", "secrel") if RISCV else "rv_")}
jobs["counter"] = dict(src=ROOT / "modules/counter/counter.c")
jobs["mbedtls"] = dict(objs=MBED)
with concurrent.futures.ThreadPoolExecutor(min(6, os.cpu_count() or 2)) as ex:
    results = {n: ex.submit(check, n, **j) for n, j in jobs.items()}
bad = 0
for n, f in results.items():
    ok, msg = f.result()
    bad += not ok
    print(f"{'ok  ' if ok else 'FAIL'} {n}: {msg}")
print(f"{'FAIL' if bad else 'PASS'}: packer, {len(jobs)} modules, {bad} wrong")
sys.exit(bool(bad))
