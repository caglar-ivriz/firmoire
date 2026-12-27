# ST25DV-DISCOVERY port (MB1283, STM32F405, Cortex-M4)

Tested on the board (2026-12-26). The module packages are the same files as on the STM32F746 and in QEMU.

    make deps                                        # once
    export FIRMOIRE_CHIP=f405                       # which chip the tools below look for
    python3 tools/board.py info                      # identifies the chip, writes nothing
    python3 tools/board.py backup                    # saves the internal flash to backups/
    make PORT=stm32f405 board-demo BOARDFLAGS=--overwrite
    python3 tools/board.py restore --overwrite       # brings the old contents back

Connect the ST-LINK USB port. The `board-*` targets erase what is on the board. Another ST-LINK board may
stay connected: the tools choose by chip.

`backup` and `restore` were tested: afterwards the flash is identical to the backup.

## Updating the running board
    make PORT=stm32f405 all
    python3 tools/board.py flash build/stm32f405/live.elf --overwrite
    python3 tools/update.py send build/counter-v1.emod build/mbedtls.emod
    python3 tools/update.py status

### With the screen and touch
![First design](screen-v1.png) ![Second design](screen-v2.png)

    python3 tools/board.py flash build/stm32f405/screen.elf --overwrite
    python3 tools/update.py send build/screen-v1.emod build/mbedtls.emod build/counter-v1.emod
    python3 tools/update.py send build/screen-v2.emod --old build/screen-v1.emod

The screen is drawn by the same LVGL package as on the other boards. Touch a module, and it does some work. Switch on
"Ask first", and a received update waits for "Install" or "Not now", for at most two minutes. This matters on this chip:
right after an installation it erases a slot, and everything stands still for a second.

`python3 tools/board.py screen build/stm32f405/screen.elf OUT.png` reads the picture back from the display's own memory, and
`python3 tools/board.py touch build/stm32f405/screen.elf X Y` touches the screen through the debugger.

### Tasks as modules
![Temperature and curve](tasks.png)

    python3 tools/board.py flash build/stm32f405/tasks.elf --overwrite
    python3 tools/update.py send build/sensor-v1.emod build/monitor-v1.emod build/blink-v1.emod

Three FreeRTOS tasks that the firmware does not know: one measures, one draws, one blinks (see `GUIDE.md`).

## Layout
Six slots of 128 KB, because the flash sectors have that size. A module's variables are in the core-coupled
RAM (32 KB), so the 128 KB of normal RAM stay with the firmware. DMA cannot reach the core-coupled RAM: a
module's own variables must not be DMA buffers. The full map is in `board.h`.

## Measured (168 MHz, modules built with -Os for Cortex-M3)
| | |
|---|---|
| Erase a slot of 128 KB | 0.79 s (all zero) to 1.11 s (blank) |
| Program 64 KB | 0.22 s |
| Install the 63 KB mbedTLS package | 1.7 s |
| Start mbedTLS | 12 ms |
| SHA-256 of 100 KB | 54 ms |
| TLS 1.2 handshake, client and server together | 0.95 s; peak stack 2384 bytes, peak heap 52 KB |
| Filter, for each sample | 799 cycles in software, 35 with the FPU |
| One full picture to the display | 61 ms at 21 MHz, twice the data sheet's rate for the ILI9341; 384,000 random pixels came back without an error |
| One reading of the touch panel | 0.1 ms |
| Longest pause of all tasks during updates | **1.0 s**, while a slot is erased |

The last line is the main difference to the STM32F746. This chip has one flash bank, and while it is erased,
code in flash stands still, interrupts included. So call `module_prepare()` when a pause of a second does no
harm, and keep the watchdog time well above it.

## Results
- `demo`, `smoke`, `watchdog`, `signature`, `baremetal`, `hwbench`, `cplusplus`, `live`, `ota`, `filter`,
  `entropy`, `display`, `screen`, `tasks` pass.
- `torture`: 30 watchdog resets at random moments, 13 inside an update. No confirmed version was lost.

## Not covered
- A finger, in the automatic tests: they simulate touches, and check that the controller is switched on. It was tried by
  hand near the "Ask first" switch; the rest of the screen was not checked for accuracy. The calibration comes from the board's
  original firmware.
- NFC and the buttons have no driver here. Wi-Fi and Bluetooth are on an optional add-on board.
- `freertos` (stress test) needs 200 KB of heap, and `recovery` more room for test packages. FreeRTOS itself
  is used by `live`, `ota` and `filter`.
- Network: the STM32F405 has no Ethernet, so `firmware/net` and `tests/tls.py` cannot run here, and the lwIP module was never used. The TLS
  handshake above has both sides on the board.
