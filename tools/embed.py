#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Write an assembler file that places packages at a fixed distance.
usage: embed.py <out.S> <distance> <package>..."""
import os, sys

out, step, packages = sys.argv[1], int(sys.argv[2], 0), sys.argv[3:]
lines = ['.section .packages, "a"', ".balign 8", ".global board_packages", "board_packages:"]
for i, p in enumerate(packages):
    if os.path.getsize(p) > step:
        sys.exit(f"embed.py: {p} is larger than {step} bytes")
    if i:
        lines.append(f".org board_packages + {i * step}")
    lines.append(f'.incbin "{p}"')
open(out, "w").write("\n".join(lines) + "\n")
