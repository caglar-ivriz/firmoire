# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Check test output against an .expect file (format: see tools/run_qemu.py)."""


def check(out, path):
    errors, pos = [], 0
    for line in open(path):
        line = line.strip()
        if not line or line[0] == "#":
            continue
        if line[0] == "!":
            if line[1:].strip() in out:
                errors.append(f"unexpected {line[1:].strip()!r}")
            continue
        at = out.find(line, pos)
        if at < 0:
            errors.append(f"missing (or out of order) {line!r}")
            break
        pos = at + len(line)
    return errors
