# Porting Firmoire to another board or chip

For Cortex-M3, M4, M7 and M33, and for 32-bit RISC-V. A port is one directory, `port/<name>/`. Modules and the loader
stay as they are, and the same signed packages run on the new board. (One package for all four Arm processors, another one for RISC-V.)

| Your board has | Work |
|---|---|
| an STM32F4 or F7 with one flash bank | `board.h`, `chip.h`, `board.c` with clocks and pins, `firmware.ld`, `port.mk`. The drivers are shared (`port/common/stm32*`) |
| another Cortex-M3, M4 or M7 | also: serial port, flash, reset, watchdog |
| Zephyr | a devicetree overlay, see `port/zephyr/README.md` |
| a Cortex-M33 | as above. Works in QEMU (`port/qemu_an505`), not tried on a chip: see below |
| a 32-bit RISC-V chip | works in QEMU (`port/qemu_virt`), not tried on a chip: see "RISC-V" below |
| Cortex-M0 or M23, or another architecture | the packer and a small part of the loader must be extended first, see "Another architecture" below |

## Steps

1. **Plan the memory map** in `board.h`. `port/common/board_api.h` explains every name; take `port/stm32f405/board.h` as an example.
   - Registry: two erase units, the smaller the better.
   - Slots: each a whole number of erase units, as many as `GUIDE.md`, "How many slots?", asks for.
   - RAM for modules: a piece that the firmware does not use. Unaligned access must work. Code never runs from it.
2. **Write `firmware.ld`.** It keeps the firmware out of registry, slots and module RAM, and defines `_firmware`,
   `_ram_start`, `_estack`, `_heap_end`, and a section `.noinit` in RAM that keeps its contents over a reset.
   If the chip starts at an address that you need for something else, a small boot stub helps (`stm32_boot.S`).
3. **Write `board.c`**, in this order, because each step helps to find errors in the next:

   | Function | Note |
   |---|---|
   | `board_early_init()` | FPU and caches on. `.data` and `.bss` are not ready yet |
   | `board_init()`, `board_putc()` | clocks and serial port. Readable text shows that `CPU_HZ` is right |
   | `board_reset()`, `board_exit()` | wait until the last character is out. `tools/board.py` waits for the `EXIT` line |
   | `flash_erase()`, `flash_program()` | see below |
   | `board_watchdog_start()`, `_feed()` | longer than the longest single erase |
   | `board_getc()` | must not lose input while the flash is erased: use DMA or a buffer |

4. **Optional parts** have a macro in `board.h`: `BOARD_HAS_TRNG`, `_LED`, `_TEMPERATURE`, `_TOUCH`, `_LCD` or `_LCD_MEMORY`. Leave out what
   the board does not have. TLS needs the random generator.
5. **Add `port.mk`** with compiler flags, source files and the firmware to build. Then:

       make PORT=<name> board-porttest

   For this, `tools/board.py` must know the board (flash tool, serial port, chip).

## The test for ports

`firmware/porttest` checks what the loader relies on, and says which promise is broken. It **erases the registry and the slots**, resets the
board several times and takes about half a minute. It needs no modules. It covers

- the memory map, and all of the RAM for modules,
- erasing and programming, that neighbours stay unharmed, and that the driver refuses all other addresses,
- that new code at an old address runs at once,
- `.noinit`, `.data` and `.bss` after a reset, faults, and the watchdog, also during long erases,
- random numbers, temperature and `malloc`.

It does not cover input, display, touch and LEDs. After it, run `board-live` (updates over the serial port), then `board-tasks`.

## Flash: what goes wrong most often

- **Caches.** After an erase or a write, data reads *and* instruction fetches must see the new contents. If not, a new module
  version runs with instructions of the old one. A reset hides the error, and most tests pass.
- **Flags.** Error flags often stay set from earlier; clear them first, and check them after every word.
- **Waiting.** On most chips the CPU stands still while the bank it runs from is erased. Feed the watchdog before each erase unit.
- **Range.** Begin with `if (!flash_may_change(addr, size)) return false;`. It protects the firmware from errors in your own code.
- **Write size.** Flash with ECC takes 8 bytes at once (STM32L4, G4), 16 (U5, H5) or 32 (most H7), and each such unit only once after an erase; look
  into the manual of your chip. Define `FLASH_WRITE_SIZE` in `board.h`, as in `port/qemu_an505/board.h`. The loader then only writes whole units.
  Without the define it is 4. If you change it later, the registry and all slots must be erased.
- **Units damaged by a power cut**, with ECC. Reading one can raise an NMI (L4, G4, U5, H5) or a bus fault (H7), and the loader does read them: it looks for
  the newest valid record. The handler must clear the flag of the flash controller and return, so that the read ends with any value; after a bus fault it
  must also step over the instruction. The loader copes with every value, even a different one each time. **No handler for this exists here yet**, and
  `firmware/porttest` cannot check it: a damaged unit takes a real power cut, or two writes to the same unit.

`flash_power_cut_after` is a hook for tests: reset after that many words, or at the end of the unit with the last one.

## Cortex-M33

`make PORT=qemu_an505 test` runs everything on a simulated one: the same packages, without an RTOS and with FreeRTOS or Keil RTX5, with and without memory protection. For a real chip:

- **The flash** probably has ECC, see "Write size" and "Units damaged by a power cut" above. The simulated one takes 16 bytes at once, each unit once, and the loader works with that. The driver and the handler for damaged units are what is missing.
- **Zephyr** works there as well, with some traps: `port/zephyr/README.md`, "Cortex-M33".
- **Security state.** We have only run everything in the secure state, as after a reset with TrustZone unused. For FreeRTOS, use one of the kernel's `ARM_CM33_NTZ` ports.
- **Modules** are built for the Cortex-M3, as for all chips. The packer refuses modules that are built for the M33 itself.
- `MODRAM_REGIONS` is 32 there: the MPU takes any multiple of 32 bytes.

## RISC-V

`make deps-riscv` fetches a compiler, and `make PORT=qemu_virt test` runs the tests on QEMU's `virt` machine: without an RTOS and with FreeRTOS, with TLS, updates while running,
tasks, libraries, C++, LVGL and simulated power cuts. For a real chip:

- **The processor** must be 32-bit with the extensions I, M and C, run in machine mode, and be able to read its flash as data. Modules are built for `rv32imc` with the
  `ilp32` calling convention, and the packer refuses anything else. The firmware may use more extensions, but must use the same calling convention.
- **Write** `board.c` as above. Also `board_interrupt()`, for the interrupt controller of the chip, and `CPU_HZ`, `MTIME_ADDR` and `MTIMECMP_ADDR` for the standard timer. A chip without that
  timer needs its own `board_tick_start()` (`port/common/startup.c`) and settings in `FreeRTOSConfig.h`.
- **Instruction cache:** `flash_erase()` and `flash_program()` must end with `fence.i`, or with whatever the chip wants. Many RISC-V chips run from external serial flash behind a cache.
- **Faults:** the start code uses a stack of its own for them, so an overflowing stack is reported as well.
- **Memory protection** for tasks (`tasks-protected`, FreeRTOS only) needs user mode and a PMP with 5 free entries that can cover 32 bytes (`NAPOT`). Entries 0 to 4 are used; if the boot code has locked one
  of them, no protected task is created. `board.h` needs `FLASH_REGION_ADDR` and `FLASH_REGION_SIZE`, and `firmware.ld` the section `.aligned`, as on Arm. On a chip that also has supervisor mode with paging, an
  `sfence.vma` must follow each change of the PMP: add it to `protect()` in `osal/confined_riscv.c`.
- **Missing:** Ethernet, modules that use the FPU, Zephyr, and `tools/build_module.py` for your own project. Keil RTX5 only exists for Arm.

## Another RTOS

The RTOS is independent of the board. `include/osal.h` lists about 35 small functions; `osal/freertos.c` and `osal/zephyr.c` are examples of about
100 lines. Then run `firmware/osaltest`. Only `firmware/tasks` uses this interface; loader and modules need no RTOS.

**An RTOS with the CMSIS-RTOS2 API** needs no new adapter: `osal/cmsis_rtos2.c` uses nothing but that API. It is tested with Keil RTX5 (`tasks-rtx`) and with FreeRTOS through
Arm's layer (`tasks-os2free`). For another one:

1. Compile `osal/cmsis_rtos2.c` and `osal/pool.c`, with `OS_HEAP_SIZE` (heap in bytes) and, for more than 16 tasks, `OS_MAX_TASKS`.
2. Write a small file like `osal/cmsis_rtx.c`: call `os_failed("stack overflow", os_cmsis_task(id))` from the RTOS's own hook, and, if it allows that, let the RTOS take its memory
   from `os_calloc()`. Otherwise it has a heap of its own, and `os_heap_free()` does not show what is lost there.
3. Configure it: a tick of 1 ms (`os_start()` checks that), and equal priorities that take turns after about 1 ms.
4. Give each port a `device.h`, the CMSIS header of the chip, if the RTOS wants one.
5. Run `firmware/osaltest`. The API leaves some things open, so do not skip this. Then run `tests/tasks.py`.

This gives tasks no memory protection: a crash restarts the device. Only for Keil RTX5 have we added it, see below. For FreeRTOS and Zephyr, use our own adapters, which can
protect memory, too.

Memory protection for tasks is a separate, optional part of `osal.h` (`OS_PROTECTS`). Zephyr has its own user mode for it. For FreeRTOS and Keil RTX5 we have added
it in `osal/confined.c` and `osal/confined_arm.c`, without changing the kernels; the firmwares are `tasks-protected` and `osaltest-protected`, `tasks-rtx-protected` and `osaltest-rtx-protected`. What it needs
from a board:

- an MPU with 8 regions (Cortex-M3, M4, M7, M33; optional there, so look into the manual of the chip). Regions 0 to 2 are left to the board;
- in `board.h`: `FLASH_REGION_ADDR` and `FLASH_REGION_SIZE`, one region with the firmware and the slots. Slots elsewhere need a region of the board that lets tasks read them;
- in the linker script: the section `.aligned` at an address that is a multiple of 32 KB;
- `CONFINED_AREA`: memory for stacks and heaps of these tasks. A TLS connection takes 32 KB in one piece;
- `port/common/startup.c`, which asks `os_fault()` before it restarts the device.

The kernel's names for the handlers that switch tasks, and for SVC, change with `OS_PROTECTS` (`FreeRTOSConfig.h`, `RTX_Config.h`), because ours come first.

For one more RTOS on these processors, write a file like `osal/freertos_confined.c` or `osal/rtx_confined.c`, each about 100 lines or less. `osal/confined.h` lists what it provides. The
RTOS must:

- let tasks run without privileges, on a stack that we supply;
- call us at each switch to another task, before that task runs;
- let us put our own handler before its SVC handler, and before each handler that stores registers on a task's stack.

**An SVC of a protected task must never reach the RTOS**, unless you know everything it can do there. That of RTX, for example, runs any function whose address it gets, with all
privileges. `tests/tasks.py --protected --rogues` tries that, and `tests/gate_fuzz.py` makes random calls.

## Another architecture

RISC-V was added this way. The method itself needs nothing special: code that runs from flash, and a linker that keeps the relocations. These parts know
the instruction set, and need a counterpart; look for `__riscv` and `riscv` to see what it took:

- `tools/pack.py` and `modules/module.ld`: which relocations there are, and which can be corrected. **On Arm, every address is a whole word** (`-mword-relocations`), so the loader
  only adds a number to words. RISC-V splits addresses over two instructions, and the loader corrects those that lead from code to RAM (`FIRMOIRE_RELOC_CODE`);
- `include/firmoire_abi.h`: a magic number of its own, so that a device refuses packages for another processor;
- `loader/loader.c`: `cpu_level()`, which asks what the processor can do, and `correct()` for split addresses, if there are any;
- `port/common/startup.c` and `report.c`: start, timer, faults, and the crash report. The fault handler saves all registers before it uses any, stores them with `crash_begin()`,
  `crash_know()` and `crash_end()` (`include/firmoire_crash.h`), and calls `fault_report()`. It must not trust a register of the code that crashed, such as RISC-V's `gp`;
- `tools/crash.py`: what a call looks like there, to find return addresses on the stack;
- `osal/freertos.c`: a few lines for critical sections;
- the flash driver, if the chip has an instruction cache;
- `osal/confined_riscv.c`, only for memory protection: the PMP, the way into the services, and faults of tasks. `osal/confined.h` lists what such a file provides.

The Cortex-M0 and M23 are closer, but lack instructions that modules for the Cortex-M3 use, so they need packages of their own.

Everything else in the loader is ordinary C for a 32-bit processor: registry, installation, rollback, signatures, differences, and the protocol for updates.
