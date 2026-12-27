# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
"""The device under test, in QEMU or the connected board, for tests that also reset it."""
import os, pathlib, subprocess, sys, tempfile, threading

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import qemu, stlink, update


class Tested(update.Device):
    def __init__(self, elf, log, machine="mps2-an385"):
        """elf: None for the board."""
        self.proc = None
        if elf:
            self.tmp = tempfile.TemporaryDirectory()
            for end in "in", "out":
                os.mkfifo(f"{self.tmp.name}/m.{end}")
            self.proc = subprocess.Popen(qemu.command(machine, elf, monitor=f"pipe:{self.tmp.name}/m"), stdin=subprocess.PIPE, stdout=subprocess.PIPE)
            self.monitor = open(f"{self.tmp.name}/m.in", "w")
            answers = open(f"{self.tmp.name}/m.out")
            threading.Thread(target=answers.read, daemon=True).start()  # so that QEMU never waits
            super().__init__(self.proc.stdout.fileno(), self.proc.stdin.fileno(), log, paced=False)
        else:
            fd = update.open_serial()
            super().__init__(fd, fd, log)

    def reset(self):
        if self.proc:
            self.monitor.write("system_reset\n")
            self.monitor.flush()
        else:
            subprocess.run(["openocd", "-f", "interface/stlink.cfg", *stlink.options(), "-c", "transport select hla_swd", "-f",
                            stlink.chip().target, "-c", "reset_config none", "-c", "init", "-c", "reset run", "-c", "shutdown"],
                           capture_output=True, timeout=30, check=True)

    def close(self):
        if self.proc:
            self.proc.kill()
            self.proc.wait()
