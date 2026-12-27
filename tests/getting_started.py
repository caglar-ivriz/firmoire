#!/usr/bin/env python3
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""Does what GETTING_STARTED.md says: runs its commands, with its hello.c, in a folder of its own."""
import os, pathlib, re, subprocess, sys, tempfile, time

ROOT = pathlib.Path(__file__).resolve().parent.parent
failed = 0


def check(good, what):
    global failed
    failed += not good
    print("ok   " if good else "FAIL ", what, flush=True)


blocks = re.findall(r"^```(\w+) ?(\w*)\n(.*?)^```$", (ROOT / "GETTING_STARTED.md").read_text(), re.M | re.S)
device, shown = None, ""  # shown: what the last commands have printed
with tempfile.TemporaryDirectory() as folder:
    here = pathlib.Path(folder)
    for name in "tools", "include", "keys", "modules", "third_party":
        (here / name).symlink_to(ROOT / name)
    (here / "build").mkdir()  # not the real one: somebody may use the simulator
    (here / "build/tasks-protected.elf").symlink_to(ROOT / "build/tasks-protected.elf")
    env = dict(os.environ, FIRMOIRE_SERIAL_LINK=str(here / "build/serial"))
    try:
        for kind, how, text in blocks:
            if kind == "c":
                (here / "hello.c").write_text(text)
            elif kind == "diff":
                old, new = (re.search(rf"^\{sign}(.*\n)", text, re.M)[1] for sign in "-+")
                source = (here / "hello.c").read_text()
                check(source.count(old) == 1, f"change: {new.strip()}")
                (here / "hello.c").write_text(source.replace(old, new))
            elif how == "device":
                device = subprocess.Popen(text.split(), cwd=here, env=env, stdout=subprocess.DEVNULL)
                for _ in range(100):
                    if (here / "build/serial").exists():
                        break
                    time.sleep(0.1)
            elif kind == "sh":
                shown, good = "", True
                for command in text.splitlines():
                    if command.startswith("make "):
                        continue  # done already
                    r = subprocess.run(command.split(), cwd=here, env=env, capture_output=True, text=True, timeout=60)
                    shown += r.stdout + r.stderr
                    good = good and r.returncode == 0
                check(good != (how == "fails"), text.strip().splitlines()[-1])
                if good == (how == "fails"):
                    print(shown)
                if "status" in text:
                    check("running: no modules" in shown, "no modules")
                if "symbols.py" in text:
                    check(shown.startswith("run at ") and "hello.c:" in shown, f"the line: {shown.strip().split('/')[-1]}")
                if "remove" in text:
                    check(shown.endswith("running: no modules\n"), "removed")
            elif kind == "text":
                # Without what may change: addresses, sizes, times
                plain = lambda s: re.sub(r"0x[0-9a-f]+(?! lr)|\b\d[\d.]*(?= (bytes|s\)))|(?<=free: )\d+", "#", s)
                rest = plain(shown)
                lines = plain(text).splitlines()
                for i, line in enumerate(lines):
                    if i and line == lines[i - 1]:
                        continue  # how often it says so depends on the speed of the computer
                    found = line in rest
                    if not found:
                        check(False, f"the page promises: {line}")
                    rest = rest.split(line, 1)[-1] if found else rest
                offset = re.search(r"offset (\w+)", text)
                check(not offset or offset[0] in shown, "the output is as the page says")
    finally:
        if device:
            device.terminate()
            device.wait()
print(f"getting_started: {failed} failed\n" + ("FAIL" if failed else "PASS"))
sys.exit(bool(failed))
