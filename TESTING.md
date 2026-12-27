# What is tested, and what is not

`make test` runs all of this in QEMU (Cortex-M3 and M7). `make PORT=qemu_an505 test` does it for a Cortex-M33, `make PORT=qemu_virt test` for RISC-V, `make test-zephyr` for Zephyr.

## Where it runs
| | Simulated (QEMU) | Real board |
|---|---|---|
| Cortex-M3 | yes | no |
| Cortex-M4 | no | ST25DV-DISCOVERY (STM32F405) |
| Cortex-M7 | yes | STM32F746G-DISCO |
| Cortex-M33 | yes | **no** |
| RISC-V (`rv32imc`) | yes, with FreeRTOS or without an RTOS | **no** |

Nothing is known about caches, timing, real flash drivers and real power cuts on Cortex-M33 and RISC-V chips.

| | Simulated | Real boards |
|---|---|---|
| No RTOS, FreeRTOS | yes | both |
| Zephyr 4.5.1 | yes (not on RISC-V) | both |
| Keil RTX 5.9.1, through CMSIS-RTOS2 | yes (Arm only) | both |
| Updates over Ethernet | yes (not on RISC-V) | STM32F746 |

## What the tests do
- **Loader:** random operations with a power cut after any write, flash that loses bits or takes 4 to 32 bytes at once, damaged and forged packages. The relocated modules are compared
  with modules that the linker has placed at the same address.
- **Going back:** a removed module does not return in an older version, also after a power cut or damage, and if the list of removed modules is full.
- **Rollback:** versions that crash, hang, fail in `init()` or are never confirmed.
- **Resets:** over 1000 random hardware resets on boards, a third of them or more during an update, without losing a confirmed version.
- **Tasks as modules:** adding, replacing and removing them while others run, queues, shared mutexes whose owner crashes, restarts.
- **Memory protection:** a hostile task that tries 25 kinds of damage, and service calls with random arguments, over 500,000 on the two boards.
- **Signatures:** every byte of a signature changed, another key, no signature, and the choices described in `GUIDE.md`.
- **Libraries with their original functions:** SHA-256, HMAC, AES-GCM, ECDSA and Base64 of Mbed TLS, called in a module, and changes that `tools/library_module.py` must refuse.
- **TLS:** between two tasks, over a network, and against OpenSSL and LibreSSL.
- **Your port or RTOS:** `firmware/porttest` checks a new board, `firmware/osaltest` a new RTOS.

On GitHub, a part of this runs for every change (`.github/workflows/test.yml`): the loader, the packer, and the main paths on a Cortex-M3.

Not part of `make test`, because they take long: `tests/soak.py`, `tests/tasks_soak.py`, `tests/loader/seeds.sh`.

## Known limits
- Without memory protection, a module can do anything the firmware can. With it, a task can still read all of the flash, also secrets that the firmware keeps there.
- With protection, a task can use one library module, and each library serves one task.
- On RISC-V there is no Ethernet, no module that uses the FPU, and `tools/build_module.py` and `tools/library_module.py` do not support it.
- Two resets within the first seconds after a start count against the module that was being watched both times: its older version runs, or none, until power-on.
- Hangs leave no crash report.

## Not tested
- Real power cuts. Resets stop the flash controller, but the supply stays stable.
- A chip whose flash has ECC. The loader is ready for it in simulation, but there is no driver, and no handler for the fault that reading a damaged unit raises.
- The non-secure state of a Cortex-M33.
- Signing with a real HSM or cloud service. Only a command that uses openssl was tried.
- A library made by `tools/library_module.py` in a protected task.
- IPv6, and DNS (built in, but no test uses it). DHCP only in QEMU.
- The tools run on macOS, and on Ubuntu 24.04 (arm64) in a container. On x86-64 (Ubuntu 24.04), the part that GitHub runs passes. Not tried: the board tools on Linux.
