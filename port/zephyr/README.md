# Firmoire on Zephyr

The same signed packages, the same loader and the same `firmware/tasks` as with FreeRTOS, on Zephyr 4.5.1. Tested on both boards
and in QEMU with the same test (`tests/tasks.py`, 74 checks): tasks are added, replaced and removed at runtime; ones that crash or hang
are rolled back. They also run with memory protection, as in our `tasks-protected` for FreeRTOS.

    tools/fetch_zephyr.sh                        # once: about 800 MB into third_party/, nothing system-wide
    make test-zephyr                             # in QEMU, a Cortex-M3
    make ZEPHYR_BOARD=mps2/an521/cpu0 test-zephyr  # the same on a Cortex-M33
    tools/zephyr.sh stm32f746g_disco tasks       # or st25dv_mb1283_disco
    FIRMOIRE_CHIP=f746 python3 tools/board.py flash build/zephyr/stm32f746/tasks.elf --overwrite
    FIRMOIRE_CHIP=f746 python3 tools/update.py send build/sensor-v1.emod build/monitor-v1.emod

`firmware/tasks` with the packages sensor, monitor and blink on Zephyr, read back from the displays:

![STM32F746](tasks-stm32f746.png) ![STM32F405](tasks-stm32f405.png)

## Memory protection

The tasks from modules run in Zephyr's user mode. On by default if the chip has an MPU; `CONFIG_FIRMOIRE_PROTECT=n` turns it off.

| | a task may |
|---|---|
| its stack, its variables, its heap, the variables of its library | read, write |
| the flash, with all modules and the firmware | read, run |
| all other RAM, devices, system registers, interrupts | nothing |
| the firmware | call the services, which check every pointer |

If it does something else, hangs or does not end, only this task is stopped, and the loader goes back to the version before. The others go on, and the
device does not restart:

    app: rogue: FAULT, stopped (pc 0x8080170 lr 0x808016f)
    app: pc is in module 104 v2, offset 0x130

`tests/tasks.py --protected --libraries` does the same with a library: versions that crash in `init()` or only in use, a task that damages its library, two tasks
that want the same one, and mbedTLS with hashes, encryption and certificates.

`tests/tasks.py --protected --rogues` sends versions of `modules/rogue/`, each of which tries another kind of damage: write to the firmware, another
module, the flash, through a null pointer, send the firmware's memory over Ethernet, reset the chip, disable interrupts, use too much stack, run code from RAM, pass bad pointers,
fail in `init()` or `deinit()`, never end.

**What it costs**

| | |
|---|---|
| flash | 29 KB more |
| RAM of the firmware | 5 KB more |
| RAM for each task | 1.1 KB for a second stack, used inside services; its own stack and its variables are rounded up to a power of two |
| a call of a service | 2 microseconds on both boards |

**Limits**

- A task can read the whole flash. Do not keep secrets there that a module must not see.
- It protects the firmware from modules, not from Zephyr's drivers or our loader. A service that goes wrong still restarts the device.
- It is made against errors, not against an attacker with a signing key. For instance, a Cortex-M7 reports a forbidden write to a system register
  a few instructions late. If an interrupt comes exactly then, the device could restart after all. Not seen in 200 attempts.
- A task can waste CPU time up to its `busy_ms`, keep a shared mutex as long, use up the 8 mutexes and 8 queues, fill queues it has opened, and write to the log and the display.
- A task can use one library module, such as mbedTLS, and a library serves one task (`GUIDE.md`, "A task with a library"). The MPU has 8 regions. Of
  these a task needs 5: stack, guard of its second stack, variables, heap, library.
- Heaps of 16 KB or more come from an area of their own (`CONFIG_FIRMOIRE_OSAL_AREA`): by default one of 32 KB or two of 16 KB. TLS needs 32 KB, lwIP 16 KB. Stacks above 8 KB may not fit either, depending on what else is there: the MPU needs them aligned to their size.
- On the STM32F746, the firmware itself could run code from RAM (`mpu_regions.c`), because the two external memories need a region each. Tasks cannot.
- The slots must be memory that the MPU lets a task read. For flash inside the chip Zephyr does that; otherwise the overlay must
  (`boards/mps2_an385.overlay`).
- Modules that were installed by firmware without protection have the wrong place in RAM. They are left out, with a message: remove and send them again.

## Cortex-M33

Works in QEMU (`mps2/an521/cpu0`), in the secure state, with the same packages and tests, TLS included. No chip has run it. What is different there, and what a
port to a chip has to know:

- **`CONFIG_MPU_ALLOW_FLASH_WRITE` must stay off.** On an ARMv8-M it lets every task write to the flash, too. The build refuses it together with protection. So the
  slots are read-only even for the firmware. A driver that programs the flash through its normal addresses needs another way, such as a second address of
  the same memory, as our simulated flash has, or the MPU off for that moment. Look at how Zephyr's driver for the chip does it.
- Our `Kconfig` selects two of Zephyr's options for firmware in the secure state. Without `ARM_SECURE_BUSFAULT_HARDFAULT_NMI`, a task that touches a system
  register restarts the device. Without `ARM_STORE_EXC_RETURN`, one that leaves the secure state takes the next thread with it.
- System registers are not subject to the MPU, and Zephyr's check of pointers (`arch_buffer_validate()`) then calls them accessible to tasks (seen in QEMU). `osal/zephyr.c`
  refuses them itself. **Services that you add to Zephyr yourself, with its own check only, should do the same.**
- Memory of tasks is rounded to 32 bytes instead of a power of two, so there is one heap, without `CONFIG_FIRMOIRE_OSAL_AREA`.
- Not tried: a non-secure image beside ours, Trusted Firmware-M, a core with FPU under Zephyr, firmware without protection.

## Ethernet, TLS and external flash

`tests/tls.py --protected` runs a complete HTTPS client in two protected tasks: `modules/wire` with lwIP, `modules/fetch` with mbedTLS (`GUIDE.md`, "Network and TLS
for tasks"). In QEMU: `make test-zephyr-tls`. The STM32F746 needs more than its three internal slots for that, so there is a variant with 32 slots of 64 KB in the
external flash, from 0x90800000 to 0x90A00000. It never writes to the rest of that flash:

    tools/zephyr.sh stm32f746g_disco/qspi tasks
    make NET_ADDRESS=10.2.2.50 NET_MASK=255.255.0.0 tls-packages      # an address in the network of the cable
    FIRMOIRE_CHIP=f746 python3 tools/board.py flash build/zephyr/stm32f746-qspi/tasks.elf --overwrite
    FIRMOIRE_CHIP=f746 python3 tests/tls.py --board --protected

It takes 98 KB of internal flash and 193 KB of RAM, 128 KB of that as heap. Ethernet and external flash use our own drivers (`port/stm32f746/`), not Zephyr's.

## Another board

If Zephyr supports it, a port is one devicetree overlay and a few options: `boards/BOARD.overlay` and `boards/BOARD.conf`. The overlay says where the
registry, the slots and the RAM for modules are (`dts/bindings/firmoire,memory.yaml`). Serial port, flash, watchdog, display, LEDs, temperature and
random numbers come from Zephyr's drivers. Then run `porttest`, which erases the registry and the slots, and `osaltest`.

- **Look at the partitions of the board first.** Zephyr's default for the STM32F746G-DISCO puts partitions over the whole external flash. Our
  overlay removes them, because the board has data of its owner there.
- `FIRMOIRE_KEPT` must be RAM that no cache covers.
- The image of an STM32F4 or F7 begins behind the registry, so a small boot stub is linked in (`stm32_boot.ld`). With MCUboot it is not needed; not tried.
- The Cortex-M must be an M3, M4, M7 or M33.
- For flash with ECC, `FLASH_WRITE_SIZE` comes from `write-block-size` in the devicetree, or from `write-size` in our node.

## Size of `firmware/tasks`

| | FreeRTOS | FreeRTOS with protection | Zephyr | Zephyr with protection |
|---|---|---|---|---|
| STM32F746, flash | 45 KB | 48 KB | 64 KB | 93 KB |
| STM32F405, flash | 43 KB | 46 KB | 62 KB | 92 KB |
| internal RAM, STM32F405 | 76 KB | 101 KB | 82 KB | 97 KB |
| of that, heap | 64 KB | 88 KB | 64 KB | 74 KB |

Part of the difference is not the kernel: Zephyr's figures contain general drivers, ours only what this firmware needs.

## Zephyr's own way: LLEXT

Zephyr can load modules itself. Measured with our mbedTLS module, the same object files (LLEXT: `tests/llext/run.sh`, in QEMU):

| | LLEXT | Firmoire |
|---|---|---|
| RAM for the loaded module | 65219 bytes | 368 bytes |
| size of the file | 108572 bytes (ELF, without debug information) | 63140 bytes (with signature) |
| code runs from | RAM | flash |

LLEXT can use code in place only if it needs no relocation, or if it was linked for its final address. Ordinary ARM code needs relocation, so it is copied to
RAM at every start. That suits small extensions, and chips with much RAM.

| | LLEXT | Firmoire |
|---|---|---|
| finds functions | by name, in both directions; a module can call every function that the firmware exports | one table in each direction |
| builds against | headers and options of that firmware (EDK) | a small header; one package for several firmwares and chips |
| signatures, versions, rollback, installation after a power cut | left to the application | built in |
| architectures | ARM, ARM64, RISC-V, Xtensa, ARC, x86 and others | Arm Cortex-M3, M4, M7, M33; RISC-V (rv32imc), but not under Zephyr |
| user mode | supported | supported for tasks |
| maturity | part of a large project | this repository |

LLEXT fits if modules are small, change often, and use much of Zephyr. Firmoire fits if they are large, stay installed, must be updated safely in the field, or if RAM is
short. Both can be used in one firmware.

## Known differences

- On the ST25DV-DISCOVERY the chip's temperature reads 10 to 15 degrees higher than with our own driver, probably because ours corrects for the supply
  voltage, and jumps more, because ours takes an average.
- `os_task_ready()` reads a field inside Zephyr's thread structure, because there is no official function. It may need a change for later versions.
- Not tried under Zephyr: touch, and random resets during updates.
