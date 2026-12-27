#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""How much flash and RAM a set of modules needs, from their packages.

  plan.py [--slot-size 64K] [--slots N] [--ram 32K] [--protected] PACKAGE...

Give one package of each module that your product will have. With --slots and --ram it checks
your memory map (board.h): exit status 1 if something does not fit. Allow for growth.
"""
import argparse, random, struct, sys

import update

HEADER = 64
CPU = {0xFFFFFF01: "DSP instructions", 0xFFFFFF02: "FPU level"}


def size(text):
    unit = {"K": 1024, "M": 1024 * 1024}.get(text[-1:].upper())
    return int(text[:-1], 0) * unit if unit else int(text, 0)


def read(path, unit):
    p = open(path, "rb").read()
    if p[:4] not in (b"EMO2", b"EMV2") or len(p) < HEADER:
        sys.exit(f"plan.py: {path} is not a package")
    # module_header_t in include/firmoire_abi.h
    _, _, _, id, version, image, _, _, ram, align, relocs, _, _, _, _, needs = struct.unpack_from("<IHH13I", p)
    at, wanted = HEADER + 4 * relocs + needs, []
    while needs and (need := struct.unpack_from("<2I", p, at))[0]:
        wanted.append(f"{CPU[need[0]]} {need[1]}" if need[0] in CPU else f"module {need[0]} v{need[1]}")
        at += 8
    return dict(path=path, id=id, name=update.named(id, version, update.contents(p)), flash=HEADER + -(-image // unit) * unit + 4 * relocs, ram=ram, align=align, needs=wanted)


def place(use, module, n, largest):
    """pick_run() in loader/loader.c. use: per slot None, or (module, kind)."""
    total, best = len(use), None
    for backups in (False, True):
        free = [u is None or u[1] == "old" or (backups and u[1] == "backup") for u in use]
        for a in range(total - n + 1):
            first = a if n == 1 else total - n - a
            if not all(free[first:first + n]):
                continue
            gap = run = 0
            for i, u in enumerate(use):
                stays = u is not None and u[1] == "current" and u[0] != module
                run = 0 if stays or first <= i < first + n else run + 1
                gap = max(gap, run)
            if not backups and gap >= largest:
                return first
            if backups and (best is None or gap > best[0]):
                best = gap, first
    return best and best[1]


def works(sizes, total, runs=600, steps=300):
    """Random updates of random modules; one in seven new versions is bad. Does each find room?"""
    for seed in range(runs):
        rng, use, installed = random.Random(seed), [None] * total, set()
        for _ in range(steps):
            m = rng.randrange(len(sizes))
            n = sizes[m]
            first = place(use, m, n, max([sizes[x] for x in installed] + [n]))
            if first is None:
                return False
            gone = {use[i][2] for i in range(first, first + n) if use[i]}
            use = [None if u and u[2] in gone else u for u in use]
            if rng.randrange(7) == 0:
                continue  # rolled back: its slots are free again
            for i, u in enumerate(use):
                if u and u[0] == m:
                    use[i] = (m, "backup" if u[1] == "current" else "old", u[2])
            use[first:first + n] = [(m, "current", object())] * n
            installed.add(m)
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("packages", nargs="+")
    ap.add_argument("--slot-size", type=size, default=size("64K"))
    ap.add_argument("--slots", type=int)
    ap.add_argument("--ram", type=size)
    ap.add_argument("--protected", action="store_true", help="for firmware with memory protection (MODRAM_REGIONS)")
    ap.add_argument("--write-size", type=int, choices=(4, 8, 16, 32), default=4, help="FLASH_WRITE_SIZE of your board")
    a = ap.parse_args()
    modules = sorted((read(p, a.write_size) for p in a.packages), key=lambda m: m["id"])
    if len({m["id"] for m in modules}) < len(modules):
        sys.exit("plan.py: give only one package of each module")
    for m in modules:
        m["slots"] = -(-m["flash"] // a.slot_size)
        used = 100 * m["flash"] // (m["slots"] * a.slot_size)
        print(f"{m['name']}: {m['flash']} bytes, {m['slots']} slot{'s' * (m['slots'] > 1)} ({used} % full), "
              f"{m['ram']} bytes of RAM" + (f", needs {', '.join(m['needs'])}" if m["needs"] else ""))
    sizes = [m["slots"] for m in modules]
    enough = sum(sizes) + 1 if max(sizes) == 1 else 2 * sum(sizes) + max(sizes)
    keeps = 2 * sum(sizes) + max(sizes)
    ok = True
    print(f"\nslots of {a.slot_size // 1024} KB: {enough} are enough for every update"
          + (f", {keeps} also keep a backup of every module" if keeps > enough else ", and usually keep backups"))
    if a.slots is not None:
        if a.slots >= enough:
            print(f"  your {a.slots}: enough")
        elif a.slots < sum(sizes) + max(sizes):
            ok = False
            print(f"  your {a.slots}: NOT ENOUGH, at least {sum(sizes) + max(sizes)}")
        elif works(sizes, a.slots):
            print(f"  your {a.slots}: no update failed in a simulation, but there is little to spare")
        else:
            ok = False
            print(f"  your {a.slots}: NOT ENOUGH, simulated updates failed for lack of adjacent free slots")
    # Two versions of a module may overlap. An unlucky order can waste some bytes for alignment.
    if a.protected:  # powers of two, each aligned to itself: at worst, gaps as large as the module
        rooms = [max(32, 1 << (m["ram"] - 1).bit_length()) if m["ram"] else 0 for m in modules]
        ram = sum(rooms) + sum(max(room, m["align"]) - 32 for room, m in zip(rooms, modules) if room)
    else:
        ram = sum(m["ram"] + m["align"] - 4 for m in modules)
    print(f"RAM for modules: {ram} bytes, if new versions need no more than these")
    if a.ram is not None:
        ok &= a.ram >= ram
        print(f"  your {a.ram}: {'enough' if a.ram >= ram else 'NOT ENOUGH'}")
    sys.exit(not ok)


if __name__ == "__main__":
    main()
