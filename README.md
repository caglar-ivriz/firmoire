# Firmoire

*Firmware* + *armoire*: think of the flash as a piece of furniture with compartments. Replace what is in one, and leave the others closed.

Update parts of a microcontroller's firmware separately. It is made for chips that have no MMU,
and the parts need not be position-independent code.

It runs on Arm Cortex-M3, M4, M7 and M33, and on 32-bit RISC-V. The M33 and RISC-V have only been tried in simulation, not on a chip.
Others are possible, but more work than a new board ([PORTING.md](PORTING.md), "Another architecture").

A **module** (for example mbedTLS) is linked once at placeholder addresses and shipped as
a small package: code, a list of the places that contain addresses, and a signature. The
device copies it into a flash slot, corrects those places once, and from then on runs it in
place at full speed. Firmware and other modules call it through a table of functions.

This screen is itself a module: the LVGL graphics library with one design. The second
picture is after a 3.1 KB update, without a restart:

![First design, dark](port/stm32f746/screen-v1.png) ![Second design, light](port/stm32f746/screen-v2.png)

**This is a new project (version 0.1.0).** It is tested thoroughly in simulation and on two boards ([TESTING.md](TESTING.md)), but no product uses it yet, and nobody outside the project has reviewed
its security. Until version 1.0, the API and the format of packages may change; [CHANGELOG.md](CHANGELOG.md) will say so. What the signature protects against, and what not: [SECURITY.md](SECURITY.md).

## What it does
- **One binary for all:** the same mbedTLS package runs with and without an RTOS, on
  Cortex-M3, M4, M7 and M33, in any slot. RISC-V has other instructions, so it needs its own package, built from the same source.
- **Large libraries, unchanged:** mbedTLS (63 KB), lwIP (35 KB) and LVGL (164 KB) needed only a small
  file that connects them to the services of the firmware. LVGL draws the same pixels on all these processors, also on RISC-V.
- **Any C library as a module:** list the functions that you want, also ones for later, and a tool makes the module and a header with the original names. It refuses a new version that would break
  firmware already in use.
- **Safe updates:** a new version must prove itself. If it crashes, hangs or is not
  confirmed, the previous version comes back. An interrupted
  update is harmless: tested with thousands of simulated power cuts and hundreds of
  hardware resets.
- **Signed, in the way you choose:** by default, only packages signed with your key (ECDSA P-256) are installed. The key can stay in an HSM or a cloud service. You can also plug in a scheme
  of your own, or do without signatures. A device does not go back to an older version, even if the module was removed in between. The limits: [SECURITY.md](SECURITY.md).
- **Crash reports:** after a crash, the device prints the cause, all registers and part of the stack, and keeps them over the reset. A tool turns that into
  lines of the source, in the module and in the firmware that called it.
- **At a convenient time:** the example with a touch screen can ask the person at the device before a new version takes over.
- **Small updates:** a device that has the previous version needs only the difference:
  9 KB instead of 63 KB from mbedTLS 3.6.7 to 3.6.8. The result is checked like any package.
- **Modules outlive the firmware:** replace the firmware alone, and the installed modules
  keep running under the new one.
- **Tasks as modules:** a task of FreeRTOS, Keil RTX5 or Zephyr can be added to a running device, replaced and removed, without a restart. The
  firmware needs no knowledge of it. A task that crashes or hangs is rolled back. Tasks exchange data through queues
  and share mutexes, which are freed if their owner crashes.
- **Memory protection for these tasks, on FreeRTOS, Keil RTX5 and Zephyr:** the MPU (on RISC-V, the PMP) keeps each one in its own memory. If one does something forbidden, crashes
  or hangs, only that task is stopped and rolled back; the device does not restart.
  Each of these tasks can use one library module, such as mbedTLS, which is updated and rolled back on its own.
- **HTTPS from two such tasks:** one has the network and lwIP, the other mbedTLS, with queues between them. All four modules can be
  replaced one by one while the rest goes on.
- **Tasks judge their own updates:** a new version, also of a library, that runs but does not do its work is replaced by the older one.
- **Modules can use modules:** they declare what they need, with a minimum version.
- **Internal or external flash:** modules also run in place from QSPI flash.
- **Small slots:** a module takes as many adjacent slots as it needs, so small ones waste little.
- **Over Ethernet:** a device fetches its updates over HTTPS. The TCP/IP library (lwIP) and the TLS
  library are modules too, and are replaced over the connection that they provide. A new version is only
  confirmed after it has reached the update server again.
- **Updates while running:** over a serial port, or any other byte stream. Other tasks keep
  using the old version meanwhile. The new one can start without restarting the device.
  Measured pauses: below 0.5 ms on an STM32F746, but 1 s on an STM32F405, which stops while its flash is erased.

## What it costs
| | |
|---|---|
| Module code, compared with static linking | same size (mbedTLS: 61,956 and 61,976 bytes), same instructions |
| Calls into a module | through a function pointer |
| Loader | 7 KB of flash; 1.1 KB more to receive packages and deltas |
| RAM to receive an update | 1.7 KB, or a buffer for the whole package |
| Signature check (ECDSA; can be replaced or left out) | 18 KB of flash, 6 KB of RAM |
| Flash for updates | room for a second version of a module, so that the old one survives |
| Install mbedTLS on an STM32F746 | 0.7 s in external flash, 1.5 s in internal flash (larger erase units) |
| Start mbedTLS on every boot | 8 ms, or 11 ms from external flash |

These figures are for Arm. On RISC-V, mbedTLS takes 77,336 bytes, and differences between versions are about twice as large.

## When is it worth it?
When a large part changes on its own schedule: security fixes in a TLS library, a radio
stack, customer logic. Then an update is 63 KB or less instead of the whole firmware, and the rest
stays as it was tested. For small firmware that always ships as a whole, two complete
firmware slots are simpler.

For Arm, modules are normally built for Cortex-M3, and then run on all four processors. Drawing with LVGL gains less
than 5 % from a build for Cortex-M7, but floating point gains a lot from the FPU: a filter
runs 17 times faster on an STM32F746 and 23 times on an STM32F405, with the same package. Such a module declares what it needs, and other devices refuse it.

A module is only isolated if it is a task and the firmware uses the MPU or PMP for it. Otherwise it can overwrite anything.
So only sign code you trust.

## Try it
[GETTING_STARTED.md](GETTING_STARTED.md): write a module, send it to a simulated device, update it while it runs, and see a broken version rolled back.
It takes a few commands and no hardware.

All the tests:

    make deps          # toolchain and libraries, into third_party/
    make -j4 test      # everything in QEMU; needs qemu, openssl, python3 and a C compiler

Used on macOS arm64; the QEMU tests also pass on Ubuntu 24.04 (arm64). Packages needed there: `make gcc libc6-dev
curl ca-certificates unzip bzip2 python3 openssl perl qemu-system-arm`.

`make PORT=qemu_an505 test` runs the tests on a simulated Cortex-M33 instead of a Cortex-M3.
For RISC-V: `make deps-riscv` once (a compiler, 1.5 GB on disk), then `make PORT=qemu_virt test`. It needs `qemu-system-riscv32`.

With Keil RTX5, or another RTOS that has the CMSIS-RTOS2 API: [PORTING.md](PORTING.md), "Another RTOS".
With Zephyr instead of FreeRTOS: [port/zephyr](port/zephyr/README.md), also compared there with Zephyr's own LLEXT.

On a board: [STM32F746G-DISCO](port/stm32f746/README.md) (Cortex-M7) or
[ST25DV-DISCOVERY](port/stm32f405/README.md) (STM32F405, Cortex-M4).

## Where to read on
| | |
|---|---|
| [GETTING_STARTED.md](GETTING_STARTED.md) | the first module, step by step |
| [GUIDE.md](GUIDE.md) | write firmware that uses modules, write a module |
| [PORTING.md](PORTING.md) | bring it to another board, RTOS or architecture |
| [TESTING.md](TESTING.md) | what is tested, what is missing |
| [SECURITY.md](SECURITY.md) | what it protects against, what not, and how to report a problem |
| [CONTRIBUTING.md](CONTRIBUTING.md) | reports and pull requests |
| [keys/README.md](keys/README.md) | use your own signing key. Other ways to sign, or none: [GUIDE.md](GUIDE.md), "Signatures" |

`loader/` runs on the device, `tools/pack.py` makes packages, `modules/` and `firmware/`
hold examples, `port/` the boards.

## Licence
Copyright 2026 Caglar Ivriz. Firmoire is licensed under the [Apache License 2.0](LICENSE): you may use, change and distribute it, also in commercial products. If you pass it on, include
the licence and [NOTICE](NOTICE).

- `port/stm32f746/font8x8_basic.h` is by Daniel Hepper and in the public domain.
- `make deps` and `tools/fetch_zephyr.sh` download other projects into `third_party/`, which keep their own licences. Firmware and packages built from them contain their code, for example
  Mbed TLS (Apache-2.0 or GPL-2.0-or-later), lwIP (BSD), LVGL (MIT) or FreeRTOS (MIT). If you distribute such binaries, include their notices as well.
