# STM32F746G-DISCO port

Tested on the board (2026-12-26, core revision r0p1).

Measured at 216 MHz, code in internal flash, caches on, module built with -Os for
Cortex-M3: 457 ms (98.6 million cycles) for a TLS 1.2 handshake, client and server
together; peak stack 2384 bytes; peak heap 52384 bytes for both sides.

    make deps                               # once
    make PORT=stm32f746                     # builds build/stm32f746/*.elf
    python3 tools/board.py info        # identifies the chip, writes nothing
    python3 tools/board.py backup      # saves the internal flash to backups/
    make PORT=stm32f746 board-demo BOARDFLAGS=--overwrite
    make PORT=stm32f746 board-smoke BOARDFLAGS=--overwrite
    make PORT=stm32f746 board-baremetal BOARDFLAGS=--overwrite
    python3 tools/board.py restore --overwrite    # brings the old contents back

Connect the ST-LINK USB port. The `board-*` targets erase what is on the board.

## Included
Clock (216 MHz), caches, UART on the ST-LINK virtual COM port, internal flash, reset.
The memory map is in `board.h`.

External RAM (SDRAM at 72 MHz), used by `firmware/screen` for a true-color picture.

Hardware random generator, watchdog (8 s nominal, at least 5.4 s).

## Measured (216 MHz, 3.2 V, room temperature)
| | |
|---|---|
| Erase a slot of 256 KB | 0.58 s (all zero) to 1.02 s (blank); 64 KB of external flash: 0.24 to 0.28 s |
| Erase a 32 KB registry sector | 0.20 s |
| Program 64 KB | 0.23 s |
| Install the 63 KB mbedTLS package, including 0.1 s for the signature | 1.5 s |
| First start (registry write, CRC, seeding) | 8 ms |
| Longest pause of the other tasks during an update, after `module_prepare()` | below 0.5 ms (without the call 0.92 s, external slots 0.83 s) |

During these erases every SysTick was served, because loop and handler were in the
cache. Code that is not cached stalls until the erase ends.

## Results
- `demo`, `smoke`, `watchdog`, `signature`, `baremetal`, `freertos`, `hwbench`, `cplusplus`, `live`, `ota`,
  `screen`, `filter`, `tasks` pass.
- `torture`: the chip's watchdog resets it at random moments during continuous updates. With the current
  loader: internal slots 60 resets, 46 inside an update; external slots 100 and 54. No confirmed version
  was lost, as in over 1000 resets with earlier loaders.
  `python3 tools/board.py torture build/stm32f746/torture.elf --overwrite --quiet`
- `entropy`: 28 million words from the random generator without an error flag, a timeout or a repeated
  word. Yet one FreeRTOS run failed because the generator reported a fault; which one was not
  recorded. `board_entropy()` now restarts it and tries again, and reports only a lasting fault.
- FreeRTOS: a TLS session needs an unbroken 16 KB heap block. With 168 KB of heap_4 the
  stress test failed although its peak use is 151 KB, most likely from fragmentation;
  200 KB passes. Leave headroom, or reserve session buffers.

## Updating the running board
    make PORT=stm32f746 all
    python3 tools/board.py flash build/stm32f746/live.elf --overwrite
    python3 tools/update.py send build/counter-v1.emod
    python3 tools/update.py send build/mbedtls.emod
    python3 tools/update.py status

The 63 KB mbedTLS package takes 11 s, including the restart and self-test.
`make PORT=stm32f746 board-live BOARDFLAGS=--overwrite` tests this with faulty versions,
a damaged package and a line that damages a quarter of all blocks.

The screen shows the running versions and what became of the last update:

![counter v3 failed, went back to v2](screen.png)

### A screen that is a module itself
`firmware/screen` draws with LVGL, which is part of the module `screen`. A new design takes
over in 0.08 s (external slots: 0.23 s), including its self-test:

    python3 tools/board.py flash build/stm32f746-qspi/screen.elf --overwrite
    python3 tools/update.py send build/screen-v1.emod build/mbedtls.emod build/counter-v1.emod
    python3 tools/update.py send build/screen-v2.emod --old build/screen-v1.emod

![First design](screen-v1.png) ![Second design](screen-v2.png)

The pictures are without touch. With it, there is a switch "Ask first": a received update then waits for "Install"
or "Not now", for at most two minutes. Touching a module lets it do some work. Before a new design is
confirmed, the firmware presses its buttons; a design that does not react is rolled back.

The internal flash has only 3 slots, so use the external variant for three modules.

`python3 tools/board.py restore --overwrite` brings back the firmware saved by
`backup`. Tested: the flash is identical and the old firmware runs.

The serial bridge of this board's ST-LINK (firmware V2J27) stops passing data to the chip
after a USB packet whose length is a multiple of 8, until it is plugged in again or
`python3 tools/board.py usb-reset` revives it.
`tools/update.py` avoids such packets; other terminal programs do not.
Using the debugger during an upload stops it as well.

Its reset pin can stop working too, after an interrupted OpenOCD run, and `usb-reset` does not
help there. OpenOCD reports nothing: new firmware is written but never started. So
`board.py` always uses the chip's own system reset, and `torture` lets the watchdog reset the chip.

## Updates over Ethernet
External slots only, because three modules need room for updates. First over the serial port, then over the cable:

    make PORT=stm32f746-qspi all               # without DHCP: NET_ADDRESS=192.168.7.50 NET_MASK=255.255.255.0
    python3 tools/board.py flash build/stm32f746-qspi/net.elf --overwrite
    python3 tools/update.py send build/lwip-v1.emod build/mbedtls.emod
    python3 tools/update_server.py FOLDER

The whole mbedTLS package (63 KB) arrives in 1.0 s, with the TLS handshake and writing the flash; lwIP (35 KB)
in 0.9 s, or 5 KB as a difference. The test, about 5 minutes: `python3 tests/net.py --board`, right after `flash`.

Without DHCP the board says "no IP address yet": for example, with the cable plugged directly into a computer.
On macOS, the program that runs the server needs the permission "Local Network".

## Module slots in the external flash
    python3 tools/board.py backup-qspi --overwrite          # once; takes 3 minutes
    make PORT=stm32f746-qspi all

This variant has 32 slots of 64 KB instead of 3 of 256 KB. LVGL takes 3 of them. It uses 2 MB in the middle of
the external flash (0x90800000), which was blank on this board; the rest is not touched.
The registry stays in internal flash.

| | internal | external |
|---|---|---|
| Slots | 3 x 256 KB | 32 x 64 KB |
| Install the mbedTLS package | 1.5 s | 0.7 s |
| SHA-256 of 100 KB (small loop, runs from the cache) | 23 ms | 23 ms |
| TLS handshake, both sides | 0.45 s | 1.08 s |
| FreeRTOS stress test | 62 s | 190 s |
| First picture of the LVGL module, cold cache | 36 ms | 144 ms |

So it suits many or rarely used modules; keep heavy computation in internal flash.

While the external flash is written, nothing in it can run, so interrupts are off: about
0.24 s for each 64 KB erased, by the data sheet at most 3 s. Do not install an update
while that would hurt, and call no module from a fault handler.

All tests above pass in this variant too. In its `torture`, three of four versions take two slots.
Boards with the Winbond chip should work, more slowly, but this one has the Micron chip.

## Not covered
- Real power loss. A reset stops the flash controller at a random moment, but the
  supply stays stable.
- A finger, in the automatic tests: they simulate touches, and only check that the touch controller answers. It was tried
  it by hand near the "Ask first" switch; the rest of the screen was not checked for accuracy.
- DHCP on a real network: the board was connected directly to a computer.
- The picture on the glass. `board.py screen` reads it from memory, so it missed wrong
  colors that only a photo showed: the color table was on in true-color mode. It now checks
  that setting.
- The `recovery` test: its two mbedTLS packages do not fit in sector 4.
