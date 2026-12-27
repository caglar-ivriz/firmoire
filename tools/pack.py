#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Build and sign module packages.

  pack.py ELF OUT --id N --version N [--key KEY | --sign-command COMMAND]
                                                   module ELF (linked with --emit-relocs) to package;
                                                   without a key or command it is not signed
  pack.py sign PACKAGE --key KEY | --sign-command COMMAND
                                                   add or replace the signature
  pack.py pubkeys NAME OUT.c KEY...                public keys as C source for the firmware

KEY is an ECDSA P-256 private key in PEM format. Signing uses the openssl command.
COMMAND signs with anything else, such as a key in an HSM or in the cloud, or another scheme: a shell command that
gets the bytes to sign on its standard input and writes the signature to its standard output.
"""
import argparse, pathlib, re, struct, subprocess, sys, zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
SIGNATURE_SIZE = 64  # of an unsigned package, all zeros: include/firmoire_verify.h
ABS32, TARGET1 = 2, 38
MOVW_MOVT = {43, 44, 47, 48}
# NONE, REL32, THM_CALL, THM_JUMP24, V4BX, PREL31, THM_JUMP19, THM_ALU_PREL,
# THM_PC12, THM_JUMP11, THM_JUMP8
IGNORED = {0, 40}
PC_RELATIVE = {3, 10, 30, 42, 51, 53, 54, 102, 103}
# RISC-V. Jumps and branches first; then differences of two labels in one section, and marks for the linker
RV_32, RV_PCREL_HI, RV_PCREL_LO_I, RV_PCREL_LO_S, RV_ADD32 = 1, 23, 24, 25, 35
RV_JUMPS = {16, 17, 18, 19, 44, 45}
RV_IGNORED = {0, 43, 51} | set(range(33, 41)) | set(range(52, 57)) | {60, 61}
RV_ABSOLUTE = {26, 27, 28}
MAGIC = {40: b"EMO2", 243: b"EMV2"}  # by the machine in the ELF file: Arm, RISC-V
SHF_ALLOC = 2
SHT_SYMTAB, SHT_RELA, SHT_NOBITS, SHT_REL = 2, 4, 8, 9
SHN_UNDEF, SHN_ABS = 0, 0xFFF1


def die(msg):
    sys.exit(f"pack.py: error: {msg}")


def cstr(blob, off):
    return blob[off:blob.index(b"\0", off)].decode()


class Elf:
    def __init__(self, path):
        self.b = b = open(path, "rb").read()
        self.machine = struct.unpack_from("<H", b, 18)[0]
        if b[:6] != b"\x7fELF\x01\x01" or self.machine not in MAGIC:
            die("not a 32-bit little-endian ELF for Arm or RISC-V")
        shoff = struct.unpack_from("<I", b, 32)[0]
        entsize, num, stridx = struct.unpack_from("<HHH", b, 46)
        keys = "name type flags addr offset size link info align entsize".split()
        self.sec = [dict(zip(keys, struct.unpack_from("<10I", b, shoff + i * entsize)))
                    for i in range(num)]
        names = self.data(self.sec[stridx])
        for s in self.sec:
            s["name"] = cstr(names, s["name"])
        symtab = next((s for s in self.sec if s["type"] == SHT_SYMTAB), None)
        if not symtab:
            die("no symbol table")
        strs = self.data(self.sec[symtab["link"]])
        self.sym = [(cstr(strs, n), v, shndx) for n, v, _, _, _, shndx
                    in struct.iter_unpack("<IIIBBH", self.data(symtab))]

    def data(self, s):
        return self.b[s["offset"]:s["offset"] + s["size"]]


def check_riscv(elf):
    """Every device with RISC-V has rv32imc, so a module may use that and nothing else."""
    sec = next((s for s in elf.sec if s["type"] == 0x70000003), None)
    m = re.search(rb"rv32[a-z0-9_]+", elf.data(sec)) if sec else None
    if not m:
        die("no .riscv.attributes: cannot tell for which processor this was built")
    base, *more = re.sub(r"\d+p\d+", "", m[0].decode()).split("_")
    extra = set(base[4:]) | set(more)
    extra -= {"i", "m", "c", "zicsr", "zifencei", "zmmul", "zca"}
    if extra or struct.unpack_from("<I", elf.b, 36)[0] & 0xE:  # floating-point ABI, or the small register set
        die(f"the module must be built for rv32imc with -mabi=ilp32 (it also uses: {', '.join(sorted(extra)) or 'another ABI'})")


def cpu_needs(elf):
    """[(feature, level)] of the processor, from the attributes that the compiler left. See firmoire_abi.h."""
    if elf.machine == 243:
        check_riscv(elf)
        return []
    sec = next((s for s in elf.sec if s["type"] == 0x70000003), None)
    if not sec:
        die("no .ARM.attributes: cannot tell for which processor this was built")
    b, tags = elf.data(sec), {}

    def number(at):
        value = shift = 0
        while True:
            value |= (b[at] & 127) << shift
            at, shift = at + 1, shift + 7
            if not b[at - 1] & 128:
                return value, at
    if b[:1] != b"A" or b[5:11] != b"aeabi\0" or b[11] != 1:
        die("unexpected .ARM.attributes")
    at, end = 16, 11 + struct.unpack_from("<I", b, 12)[0]
    while at < end:
        tag, at = number(at)
        if tag in (4, 5, 65, 67) or tag > 32 and tag % 2:
            at = b.index(b"\0", at) + 1
        elif tag == 32:
            at = b.index(b"\0", number(at)[1]) + 1
        else:
            tags[tag], at = number(at)
    arch, fp, fp_use, args = (tags.get(t, 0) for t in (6, 10, 27, 28))
    if arch not in (10, 11, 12, 13):  # v7, v6-M, v6S-M, v7E-M
        die(f"built for an unsupported processor (Tag_CPU_arch {arch})")
    if args:
        die("built with -mfloat-abi=hard: use softfp, so that firmware and module agree on calls")
    if fp:
        return [(0xFFFFFF02, 3 if fp_use != 1 else 1 if fp in (5, 6) else 2)]
    return [(0xFFFFFF01, 1)] if arch == 13 else []


def openssl(*args, data=None):
    r = subprocess.run(["openssl", *args], input=data, capture_output=True)
    if r.returncode:
        die(f"openssl {args[0]}: {r.stderr.decode().strip()}")
    return r.stdout


def public_point(key):
    """Of a private or public key file."""
    with open(key, "rb") as f:
        public = ["-pubin"] if b"BEGIN PUBLIC KEY" in f.read() else []
    der = openssl("pkey", *public, "-in", key, "-pubout", "-outform", "DER")
    # A P-256 SubjectPublicKeyInfo is a fixed 26-byte prefix and the point.
    if len(der) != 91 or der[:26] != bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d030107034200"):
        die(f"{key} is not a P-256 key")
    return der[26:]


def raw_ecdsa(der):
    """r | s from SEQUENCE { INTEGER r, INTEGER s }, or None if it is something else."""
    if len(der) < 8 or der[0] != 0x30 or der[1] != len(der) - 2:
        return None
    out, pos = b"", 2
    for _ in range(2):
        if pos + 2 > len(der) or der[pos] != 2 or not 0 < der[pos + 1] <= 33 or pos + 2 + der[pos + 1] > len(der):
            return None
        number = int.from_bytes(der[pos + 2:pos + 2 + der[pos + 1]], "big")
        if number >= 1 << 256:
            return None
        out += number.to_bytes(32, "big")
        pos += 2 + der[pos + 1]
    return out if pos == len(der) else None


def signature(data, key):
    public_point(key)  # checks the key type
    return raw_ecdsa(openssl("dgst", "-sha256", "-sign", key, data=data))


def foreign_signature(data, command):
    r = subprocess.run(command, shell=True, input=data, stdout=subprocess.PIPE)
    if r.returncode or not r.stdout:
        die(f"the command to sign failed (exit code {r.returncode}, {len(r.stdout)} bytes): {command}")
    return raw_ecdsa(r.stdout) or r.stdout  # most tools and services give ECDSA signatures as DER


def signed_size(package):
    image_size, = struct.unpack_from("<I", package, 16)
    relocs, = struct.unpack_from("<I", package, 36)
    size = 64 + image_size + 4 * relocs
    if package[:4] not in MAGIC.values() or len(package) < size:
        die("not a complete package")
    return size


def sign(path, key=None, command=None):
    with open(path, "rb") as f:
        body = f.read()
    return write(path, body[:signed_size(body)], key, command)


def write(path, body, key, command):
    """Signs first: if that fails, no unsigned package may be left behind."""
    end = signature(body, key) if key else foreign_signature(body, command) if command else bytes(SIGNATURE_SIZE)
    with open(path, "wb") as f:
        f.write(body + end)
    return len(end)


def sign_options(ap, required):
    g = ap.add_mutually_exclusive_group(required=required)
    g.add_argument("--key", help="sign with this private key")
    g.add_argument("--sign-command", metavar="COMMAND", help="reads the bytes to sign, writes the signature")


def riscv_relocs(elf, text, data_offset, ram_base, image):
    """The words that contain addresses, and the instruction pairs that reach from the code to the RAM. All other code is independent of its address,
    because it is compiled with -mcmodel=medany."""
    relocs, highs, lows = {}, {}, []
    base = text["addr"]
    for rs in elf.sec:
        if rs["type"] == SHT_REL:
            die("REL relocations are not expected here")
        if rs["type"] != SHT_RELA or not elf.sec[rs["info"]]["flags"] & SHF_ALLOC:
            continue
        target = elf.sec[rs["info"]]
        for r_off, r_info, addend in struct.iter_unpack("<IIi", elf.data(rs)):
            kind = r_info & 0xFF
            name, value, shndx = elf.sym[r_info >> 8]
            where = f"{target['name']}+{r_off - target['addr']:#x} -> {name or 'section'}"
            if kind in RV_IGNORED:
                if kind == RV_ADD32 and shndx < len(elf.sec) and elf.sec[shndx] is not target:
                    die(f"difference between two sections at {where}")
                continue
            if kind in (RV_PCREL_LO_I, RV_PCREL_LO_S):
                lows.append((r_off, value, target, where))
                continue
            if kind in RV_ABSOLUTE:
                die(f"absolute address in an instruction at {where}; compile with -mcmodel=medany")
            if shndx == SHN_UNDEF:
                if kind == RV_32:
                    continue  # unresolved weak symbol: stays NULL
                die(f"undefined symbol used by code at {where}")
            if shndx == SHN_ABS:
                die(f"absolute symbol at {where}: cannot tell address from constant")
            in_ram = elf.sec[shndx]["name"] in (".data", ".bss")
            if kind == RV_32:
                off = r_off - base if target is text else r_off - ram_base + data_offset
                if off % 4:
                    die(f"unaligned pointer at {where} (packed struct?)")
                relocs[off] = off | in_ram
            elif target is not text and in_ram and kind in RV_JUMPS | {RV_PCREL_HI}:
                highs[r_off] = None  # code in RAM: its distance to other things there stays the same
            elif target is not text or kind in RV_JUMPS and in_ram:
                die(f"PC-relative reference between flash and RAM at {where}")
            elif kind == RV_PCREL_HI:
                highs[r_off] = (value + addend - r_off) & 0xFFFFFFFF if in_ram else None
            elif kind not in RV_JUMPS:
                die(f"unsupported relocation type {kind} at {where}")

    def instruction(at):
        return struct.unpack_from("<I", image, at - base)[0]

    def add(at, low):
        off = at - base
        if off >= 1 << 20:
            die("the code of a module for RISC-V must fit into 1 MB")
        relocs[off] = low << 20 | off & 0xFFFFC | 2 | off >> 1 & 1
    for at, distance in highs.items():
        if distance is None:
            continue
        if instruction(at) & 0x7F != 0x17 or instruction(at) >> 12 != (distance + 0x800 >> 12) & 0xFFFFF:
            die(f"unexpected instruction at {at - base:#x}: is linker relaxation at work?")
        add(at, distance & 0xFFF)
    for at, high, target, where in lows:
        if high not in highs:
            die(f"no matching auipc for {where}")
        if highs[high] is None:
            continue
        word = instruction(at)
        low = (word >> 25 << 5 | word >> 7 & 31) if word & 0x7F in (0x23, 0x27) else word >> 20
        if low != highs[high] & 0xFFF:
            die(f"unexpected instruction at {where}")
        add(at, 0)
    places = sorted(relocs)
    if any(b - a < 4 for a, b in zip(places, places[1:])):
        die("overlapping relocations")
    return [relocs[p] for p in places]


def main():
    if sys.argv[1:2] == ["sign"]:
        ap = argparse.ArgumentParser(prog="pack.py sign")
        ap.add_argument("package")
        sign_options(ap, True)
        a = ap.parse_args(sys.argv[2:])
        print(f"{a.package}: signature of {sign(a.package, a.key, a.sign_command)} bytes")
        return
    if sys.argv[1:2] == ["pubkeys"]:
        if len(sys.argv) < 5:
            die("usage: pack.py pubkeys NAME OUT.c KEY...")
        name, out, keys = sys.argv[2], sys.argv[3], sys.argv[4:]
        if public_point(ROOT / "keys/test_private.pem") in [public_point(k) for k in keys] and name == "firmoire_trusted_key":
            print("note: this firmware trusts the public test key, so anyone can sign packages for it (keys/README.md)", file=sys.stderr)
        rows = "".join("    {" + ", ".join(f"0x{b:02x}" for b in public_point(k)) + "},\n" for k in keys)
        with open(out, "w") as f:
            f.write(f'#include "firmoire_verify.h"\n'
                    f"extern const firmoire_public_key_t {name}s[];\nextern const unsigned {name}_count;\n"
                    f"const firmoire_public_key_t {name}s[] = {{\n{rows}}};\nconst unsigned {name}_count = {len(keys)};\n")
        return
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("elf")
    ap.add_argument("out")
    ap.add_argument("--id", type=int, required=True)
    ap.add_argument("--version", type=int, required=True)
    ap.add_argument("--abi", help="default: 1.0, or 1.1 if the module needs other modules")
    sign_options(ap, False)
    a = ap.parse_args()
    if not 0 < a.id < 0xFFFFFF00:
        die("--id must be from 1 to 0xFFFFFEFF")
    elf = Elf(a.elf)

    alloc = {s["name"]: s for s in elf.sec if s["flags"] & SHF_ALLOC and s["size"]}
    extra = set(alloc) - {".text", ".data", ".bss"}
    if extra:
        die(f"unsupported sections {sorted(extra)} (old-style constructors?)")
    text, data, bss = (alloc.get(n) for n in (".text", ".data", ".bss"))
    if not text:
        die("no .text")
    if text["align"] > 64:
        die("flash alignment above 64 is not possible: images start 64 bytes into a slot")
    flash_base = text["addr"]
    ram = [s for s in (data, bss) if s]
    # Even empty RAM sections can be pointed at, so take the base from them too.
    ram_base = min(s["addr"] for s in elf.sec if s["name"] in (".data", ".bss"))
    ram_size = max((s["addr"] + s["size"] for s in ram), default=ram_base) - ram_base
    ram_align = max([4] + [s["align"] for s in ram])
    image = elf.data(text)
    image += b"\0" * (-len(image) % 4)
    data_offset = len(image)
    if data:
        image += elf.data(data)
        image += b"\0" * (-len(image) % 4)

    relocs = set()
    for rs in elf.sec if elf.machine == 40 else []:
        if rs["type"] not in (SHT_REL, SHT_RELA):
            continue
        target = elf.sec[rs["info"]]
        if not target["flags"] & SHF_ALLOC:
            continue  # debug info
        if rs["type"] == SHT_RELA:
            die("RELA relocations are not supported")
        for r_off, r_info in struct.iter_unpack("<II", elf.data(rs)):
            kind = r_info & 0xFF
            name, value, shndx = elf.sym[r_info >> 8]
            where = f"{target['name']}+{r_off - target['addr']:#x} -> {name or 'section'}"
            if kind in IGNORED:
                continue
            if kind in MOVW_MOVT:
                die(f"MOVW/MOVT address pair at {where}; compile with -mword-relocations")
            if shndx == SHN_UNDEF:
                if kind in (ABS32, TARGET1):
                    continue  # unresolved weak symbol: stays NULL
                die(f"branch to undefined symbol at {where}")
            if shndx == SHN_ABS:
                die(f"absolute symbol at {where}: cannot tell address from constant")
            in_ram = elf.sec[shndx]["name"] in (".data", ".bss")  # flags lie if .data holds only code
            if kind in PC_RELATIVE:
                if in_ram or target is not text:
                    die(f"PC-relative reference between flash and RAM at {where}")
                continue
            if kind not in (ABS32, TARGET1):
                die(f"unsupported relocation type {kind} at {where}")
            off = r_off - flash_base if target is text else r_off - ram_base + data_offset
            if off % 4:
                die(f"unaligned pointer at {where} (packed struct?)")
            relocs.add(off | in_ram)

    entry = [v for n, v, sh in elf.sym if n == "module_entry" and sh < len(elf.sec) and elf.sec[sh] is text]
    if not entry:
        die("module_entry not found in flash (is it missing, or not const?)")
    relocs = sorted(relocs) if elf.machine == 40 else riscv_relocs(elf, text, data_offset, ram_base, image)
    table = b"".join(struct.pack("<I", r) for r in relocs)
    where = {n: v for n, v, sh in elf.sym if n in ("module_constructors", "module_constructors_end")}
    if len(set(where.values())) > 1 and not any("module_run_constructors" in n for n, v, sh in elf.sym):
        die("the module has constructors, but init() does not call module_run_constructors() (firmoire_constructors.h)")
    needs = [v for n, v, sh in elf.sym if n == "module_needs" and sh < len(elf.sec)]
    declared = []
    contents = ""
    if any(n == "module_contains" for n, v, sh in elf.sym):
        at = entry[0] - flash_base + 12  # behind module_entry_t, where the loader looks
        label = image[at:image.index(0, at)] if image[at:at + 4] == b"@(#)" else die("module_contains is not behind module_entry: use modules/module.ld")
        contents = label[4:].decode(errors="replace")
        if len(contents) > 31 or not re.fullmatch("[ -~]+", contents):
            die("MODULE_CONTAINS() takes 1 to 31 printable characters")
    if needs:
        if elf.sec[[sh for n, v, sh in elf.sym if n == "module_needs"][0]] is not text:
            die("module_needs is not in flash (is it const?)")
        at, count = needs[0] - flash_base, 0
        while at + 8 <= data_offset and struct.unpack_from("<I", image, at)[0]:
            declared.append(struct.unpack_from("<2I", image, at))
            at, count = at + 8, count + 1
        if at + 8 > data_offset or count > 8:
            die("module_needs must have at most 8 entries and end with {0, 0}")
    for feature, level in cpu_needs(elf):
        name = {0xFFFFFF01: "FIRMOIRE_CPU_DSP", 0xFFFFFF02: "FIRMOIRE_CPU_FPU"}[feature]
        if not any((f == feature and v >= level) or (f == 0xFFFFFF02 and feature == 0xFFFFFF01) for f, v in declared):
            die(f"the module uses instructions that Cortex-M3 does not have: build it for cortex-m3, "
                f"or add {{{name}, {level}}} to module_needs")
    major, minor = map(int, (a.abi or ("1.1" if needs else "1.0")).split("."))
    head = struct.pack("<4sHH13I", MAGIC[elf.machine], major, minor, a.id, a.version,
                       len(image), data_offset, data["size"] if data else 0,
                       ram_size, ram_align, len(relocs), entry[0] - flash_base,
                       flash_base, ram_base, zlib.crc32(table + image), needs[0] - flash_base if needs else 0)
    head += struct.pack("<I", zlib.crc32(head))
    end = write(a.out, head + table + image, a.key, a.sign_command)
    print(f"{a.out}: v{a.version}{f' ({contents})' if contents else ''} image={len(image)} ram={ram_size} "
          f"relocs={len(relocs)} package={len(head + image + table)} bytes, "
          f"{f'signature of {end} bytes' if a.sign_command else 'signed' if a.key else 'UNSIGNED'}")


if __name__ == "__main__":
    main()
