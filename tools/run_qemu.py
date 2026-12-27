#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Run a firmware in QEMU with packages placed in the staging areas.

Each line of the --expect file must appear in the output as a substring, in
that order.
Lines starting with '!' must not appear anywhere; '#' starts a comment line.
The firmware must also end with board_exit(true).
"""
import argparse, subprocess, sys

import expect, qemu

STRIDE, COUNT = 0x50000, 6  # see board.h

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("firmware")
ap.add_argument("packages", nargs="*")
ap.add_argument("--expect")
ap.add_argument("--timeout", type=float, default=120, help="seconds (default: %(default)s)")
ap.add_argument("--machine", default="mps2-an385", help="mps2-an500 is a Cortex-M7, rv32 is RISC-V (default: %(default)s)")
ap.add_argument("--icount", type=int, metavar="SHIFT",
                help="advance time by 2^SHIFT ns per instruction instead of following the host clock")
a = ap.parse_args()
if len(a.packages) > COUNT:
    ap.error(f"at most {COUNT} packages")
cmd = qemu.command(a.machine, a.firmware)
if a.icount is not None:
    cmd += ["-icount", f"shift={a.icount}"]
for i, p in enumerate(a.packages):
    cmd += ["-device", f"loader,file={p},addr={qemu.staging(a.machine) + i * STRIDE:#x},force-raw=on"]
try:
    r = subprocess.run(cmd, stdin=subprocess.DEVNULL, capture_output=True, timeout=a.timeout)
except subprocess.TimeoutExpired as e:
    print((e.stdout or b"").decode(errors="replace"))
    sys.exit(f"FAIL: timeout after {a.timeout:g} s")
out = r.stdout.decode(errors="replace")
print(out + r.stderr.decode(errors="replace"), end="")
errors = [] if r.returncode == 0 else [f"exit code {r.returncode}"]
if a.expect:
    errors += expect.check(out, a.expect)
print("\n".join(["FAIL:"] + errors) if errors else "PASS")
sys.exit(bool(errors))
