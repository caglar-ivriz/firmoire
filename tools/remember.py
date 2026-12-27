#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""remember.py FILE WORD...: writes the words to FILE, but only if it does not contain them already. The Makefile uses it to
notice that a setting has changed since the last build."""
import pathlib, sys, time

path, text = pathlib.Path(sys.argv[1]), "\n".join(sys.argv[2:]) + "\n"
if not path.exists() or path.read_text() != text:
    path.parent.mkdir(parents=True, exist_ok=True)
    time.sleep(1.01 - time.time() % 1)  # old versions of make only compare seconds: this must be newer than all that was built before
    path.write_text(text)
