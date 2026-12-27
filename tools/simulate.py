#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""A simulated device to play with: runs a firmware in QEMU until Ctrl-C.

Its serial port is the file build/serial. So, in another terminal:

  python3 tools/update.py --port build/serial status
"""
import argparse, os, pathlib, re, signal, subprocess, sys

from qemu import command

LINK = pathlib.Path(os.environ.get("FIRMOIRE_SERIAL_LINK") or pathlib.Path(__file__).resolve().parent.parent / "build/serial")

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("firmware", help="for example build/tasks-protected.elf")
ap.add_argument("--machine", default="mps2-an385", help="(default: %(default)s, a Cortex-M3; rv32 is RISC-V)")
a = ap.parse_args()
if not pathlib.Path(a.firmware).is_file():
    sys.exit(f"{a.firmware} does not exist: build it with make")
for s in signal.SIGINT, signal.SIGTERM:
    signal.signal(s, signal.default_int_handler)
try:
    qemu = subprocess.Popen(command(a.machine, a.firmware, serial="pty"), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
except FileNotFoundError:
    sys.exit(f"{command(a.machine, a.firmware)[0]} is not installed")
try:
    for line in qemu.stdout:
        if m := re.search(r"redirected to (\S+)", line):
            LINK.parent.mkdir(exist_ok=True)
            LINK.unlink(missing_ok=True)
            LINK.symlink_to(m[1])
            print("The device runs. Its serial port: build/serial. End it with Ctrl-C.", flush=True)
        else:
            print(line, end="", flush=True)
    sys.exit(qemu.wait())
except KeyboardInterrupt:
    print()
finally:
    qemu.kill()
    qemu.wait()
    LINK.unlink(missing_ok=True)
