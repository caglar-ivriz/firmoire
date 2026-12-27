# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# make            build everything       make test        run all QEMU tests
# make test-X     run one firmware       make deps        fetch third_party/
# make PORT=qemu_an505 test              the same on a Cortex-M33
# make PORT=stm32f746                    build for the board, see tools/board.py
# make PORT=qemu_virt test               the same on RISC-V; needs make deps-riscv
PORT ?= qemu_mps2
TP   := third_party
PACK := python3 tools/pack.py
# Who may install modules: GUIDE.md, "Signatures".
#   ecdsa: whoever has SIGNING_KEY. none: anyone. custom: VERIFY_SOURCES check what SIGN_COMMAND has signed
SIGNING ?= ecdsa
SIGNING_KEY ?= keys/test_private.pem # everybody has this one: see keys/README.md
SIGNING_KEY := $(strip $(SIGNING_KEY))
# Instead of SIGNING_KEY, also for ecdsa: a command that reads what is to be signed, and writes the signature
SIGN_COMMAND ?=
# What the firmware accepts: public or private key files, separated by spaces
TRUSTED_KEYS ?= $(if $(SIGN_COMMAND),,$(SIGNING_KEY))
# Only for custom
VERIFY_SOURCES ?=
SIGNATURE_SIZE ?=
RUN  := python3 tools/run_qemu.py
PD   := port/$(firstword $(subst -, ,$(PORT)))
include $(PD)/port.mk
# Modules are built once for each architecture. MB: their directory, B: the one of the firmware
MB   := build$(if $(ARCH),/$(ARCH))
B    := $(if $(filter qemu_mps2,$(PORT)),build,build/$(PORT))
TOOL := $(TP)/$(if $(ARCH),toolchain-riscv/bin/riscv-none-elf-,toolchain/bin/arm-none-eabi-)
CC   := $(TOOL)gcc

ifeq ($(filter ecdsa none custom,$(SIGNING)),)
$(error SIGNING is ecdsa, none or custom, not "$(SIGNING)")
endif
ifeq ($(SIGNING)$(strip $(TRUSTED_KEYS)),ecdsa)
$(error with SIGN_COMMAND, name the public keys in TRUSTED_KEYS)
endif
ifeq ($(SIGNING),custom)
$(if $(and $(VERIFY_SOURCES),$(SIGN_COMMAND)),,$(error SIGNING=custom needs VERIFY_SOURCES and SIGN_COMMAND))
endif
export SIGN_COMMAND SIGNING SIGNING_KEY TRUSTED_KEYS VERIFY_SOURCES SIGNATURE_SIZE
SIGN := $(if $(filter none,$(SIGNING)),,$(if $(SIGN_COMMAND),--sign-command "$$SIGN_COMMAND",--key $(SIGNING_KEY)))
# These files change when the settings do, so that everything concerned is built again
SIGN_SETTINGS   := $(MB)/signing.txt
VERIFY_SETTINGS := $(B)/verify/settings.txt
$(shell python3 tools/remember.py $(SIGN_SETTINGS) $(SIGNING) $(if $(filter none,$(SIGNING)),,"$(SIGNING_KEY)" '$(subst ','\'',$(SIGN_COMMAND))'))
$(shell python3 tools/remember.py $(VERIFY_SETTINGS) $(SIGNING) $(TRUSTED_KEYS) $(VERIFY_SOURCES) $(SIGNATURE_SIZE))
SIGN_DEPS := $(SIGN_SETTINGS) $(if $(findstring --key,$(SIGN)),$(SIGNING_KEY))

ON := $(if $(MACHINE),--machine $(MACHINE))

COMMON := -Os -g -std=c11 -Wall -Wextra -Werror -MMD -MP -ffunction-sections -fdata-sections -fno-common -Iinclude $(if $(SIGNATURE_SIZE),-DFIRMOIRE_SIGNATURE_SIZE=$(SIGNATURE_SIZE)u)
LDCOMMON := --specs=nano.specs -nostartfiles -Wl,--gc-sections -Wl,--fatal-warnings -Wl,--no-warn-rwx-segments
CFLAGS := $(CPU) $(COMMON) -I$(PD) $(PORT_FLAGS)
LINK   := $(CPU) $(LDCOMMON)
ifeq ($(ARCH),riscv)
# What every RISC-V microcontroller with 32 bits has. medany: code reaches everything by its distance, so only the way to the RAM needs correction.
MODCPU := -march=rv32imc_zicsr_zifencei -mabi=ilp32
MODFLAGS := $(MODCPU) $(COMMON) -mcmodel=medany -msmall-data-limit=0
else
# Modules are always built for Cortex-M3, so one package serves every ARMv7-M board.
MODCPU := -mcpu=cortex-m3 -mthumb
# Addresses only in whole 32-bit words (no MOVW/MOVT): all the device relocator handles.
MODFLAGS := $(MODCPU) $(COMMON) -mword-relocations
endif
MODLINK  := $(MODCPU) $(LDCOMMON) -Wl,--emit-relocs -T modules/module.ld

.PHONY: all test deps deps-riscv clean
.SECONDARY:
.DELETE_ON_ERROR:
all:
deps:
	tools/fetch_deps.sh
deps-riscv: deps
	tools/fetch_deps.sh riscv
clean:
	rm -rf $(MB)

# --- counter module, one build per test version ---
FLAGS_1 :=
FLAGS_2 := -DSCALE=10
FLAGS_3 := -DCRASH_IN_INIT
FLAGS_4 := -DFAIL_INIT
FLAGS_7 := -DHANG_IN_INIT
FLAGS_8 := -DCRASH_IN_USE
ABI_6   := --abi 2.0
COUNTER := $(foreach v,1 2 3 4 5 6,$(MB)/counter-v$(v).emod)
COUNTER_DEPS := modules/counter/counter.c modules/module.ld $(wildcard include/*.h) Makefile

$(MB)/counter-v%.elf: $(COUNTER_DEPS)
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) $(FLAGS_$*) $(MODLINK) $< -o $@
$(MB)/counter-v%.emod: $(MB)/counter-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 1 --version $* $(ABI_$*) $(SIGN)
# v5: damaged in transit
$(MB)/counter-v5.emod: $(MB)/counter-v5.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 1 --version 5 $(SIGN)
	python3 -c "p='$@'; b=bytearray(open(p,'rb').read()); b[100]^=1; open(p,'wb').write(b)"

# --- mbedTLS module ---
MBED      := $(TP)/mbedtls
MBED_OBJ  := $(patsubst $(MBED)/library/%.c,$(MB)/mbedtls/%.o,$(wildcard $(MBED)/library/*.c)) $(MB)/mbedtls/module.o
MBEDFLAGS := $(MODFLAGS) -Imodules/mbedtls -I$(MBED)/include -DMBEDTLS_CONFIG_FILE='"config.h"'
MBED_VERSION ?= 1

$(MB)/mbedtls/module.o: modules/mbedtls/module.c Makefile
	@mkdir -p $(@D)
	$(CC) $(MBEDFLAGS) -I$(MBED)/library -c $< -o $@
$(MB)/mbedtls/%.o: $(MBED)/library/%.c Makefile
	@mkdir -p $(@D)
	@$(CC) $(MBEDFLAGS) -c $< -o $@
$(MB)/mbedtls.elf: $(MBED_OBJ) modules/module.ld
	$(CC) $(MODLINK) $(MBED_OBJ) -o $@
$(MB)/mbedtls.emod: $(MB)/mbedtls.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 2 --version $(MBED_VERSION) $(SIGN)

# The same functions at other addresses, for update tests
$(MB)/mbedtls-v2.elf: $(MBED_OBJ) modules/module.ld
	$(CC) $(MODLINK) $(MB)/mbedtls/module.o $(filter-out %/module.o,$(MBED_OBJ)) -o $@
$(MB)/mbedtls-v2.emod: $(MB)/mbedtls-v2.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 2 --version 2 $(SIGN)

# --- fingerprint module: uses the mbedTLS module; version N needs mbedTLS version N ---
$(MB)/fingerprint-v%.elf: modules/fingerprint/fingerprint.c modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) -DMBEDTLS_VERSION_NEEDED=$* $(MODLINK) $< -o $@
$(MB)/fingerprint-v%.emod: $(MB)/fingerprint-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 3 --version $* $(SIGN)

# --- modules that are tasks: blink (100); v3 crashes, v4 hangs, v5 does not end when it should, v8 crashes after a while,
# v10 hangs, and another task notices it first. primes (101) ---
BLINK_2 := -DON_MS=60 -DOFF_MS=240
BLINK_3 := -DCRASH
BLINK_4 := -DHANG
BLINK_5 := -DSTUBBORN
BLINK_8 := -DCRASH_LATE
BLINK_10 := -DHANG -DBUSY_MS=5000
$(MB)/blink-v%.elf: modules/blink/blink.c modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) $(BLINK_$*) $(MODLINK) $< -o $@
$(MB)/blink-v%.emod: $(MB)/blink-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 100 --version $* $(SIGN)
$(MB)/primes.elf: modules/primes/primes.c modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) $(MODLINK) $< -o $@
$(MB)/primes.emod: $(MB)/primes.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 101 --version 1 $(SIGN)

# sensor (102) fills a queue, monitor (103) shows what comes out; version 2 differs, so that an update can be seen
SENSOR_2 := -DPERIOD_MS=100
MONITOR_2 := -DLIGHT
$(MB)/sensor-v%.elf: modules/sensor/sensor.c modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) $(SENSOR_$*) $(MODLINK) $< -o $@
$(MB)/sensor-v%.emod: $(MB)/sensor-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 102 --version $* $(SIGN)
$(MB)/monitor-v%.elf: modules/monitor/monitor.c modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) -Iport/stm32f746 $(MONITOR_$*) $(MODLINK) $< -o $@
$(MB)/monitor-v%.emod: $(MB)/monitor-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 103 --version $* $(SIGN)

# rogue (104): version 1 + N does harm number N; 1 and 21 are harmless, 27 as well, 28 calls services at random (tests/gate_fuzz.py), 24 is harmful only right after a reset. Only for firmware that protects its memory
$(MB)/rogue-v%.elf: modules/rogue/rogue.c modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) -DHARM="($*-1)" $(MODLINK) $< -o $@
$(MB)/rogue-v%.emod: $(MB)/rogue-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 104 --version $* $(SIGN)
ROGUES := $(foreach v,1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 $(if $(ARCH),31),$(MB)/rogue-v$(v).emod)

# locker (110 to 116): tasks that share mutexes, see modules/locker/locker.c
LOCKER_IDS := alice:110 bob:111 thief:112 low:113 hog:114 link:115 high:116
LOCKER_alice-v1 := -DINSIDE_MS=300 -DOUTSIDE_MS=10
LOCKER_alice-v2 := $(LOCKER_alice-v1)
LOCKER_alice-v4 := $(LOCKER_alice-v1)
LOCKER_alice-v3 := -DSECOND=MUTEX_Y -DBUSY_MS=3000
LOCKER_bob-v2   := -DKIND=CRASH
LOCKER_bob-v3   := -DKIND=KEEP -DBUSY_MS=400
LOCKER_bob-v4   := -DKIND=SPIN -DBUSY_MS=400
LOCKER_bob-v5   := -DWAIT_MS=40
LOCKER_bob-v6   := -DFIRST=MUTEX_Y -DSECOND=MUTEX_X -DBUSY_MS=400
LOCKER_bob-v10  := -DKIND=RETURN
LOCKER_bob-v9   := -DKIND=CRASH
LOCKER_thief-v1 := -DKIND=THIEF -DOUTSIDE_MS=5
LOCKER_low-v1   := -DPRIORITY=1 -DWORK_MS=40 -DINSIDE_MS=1 -DPIECES=4 -DOUTSIDE_MS=5 -DBUSY_MS=2000
LOCKER_low-v2   := $(LOCKER_low-v1) -DFIRST=MUTEX_Y
LOCKER_hog-v1   := -DKIND=HOG -DWORK_MS=800 -DOUTSIDE_MS=20 -DBUSY_MS=2000
LOCKER_link-v1  := -DPRIORITY=1 -DSECOND=MUTEX_Y -DINSIDE_MS=5 -DOUTSIDE_MS=5
LOCKER_high-v1  := -DKIND=MEASURE -DPRIORITY=3 -DINSIDE_MS=0 -DBUSY_MS=5000
$(MB)/locker-%.elf: modules/locker/locker.c modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) -DNAME='"$(firstword $(subst -v, ,$*))"' $(LOCKER_$*) $(MODLINK) $< -o $@
$(MB)/locker-%.emod: $(MB)/locker-%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id $(patsubst $(firstword $(subst -v, ,$*)):%,%,$(filter $(firstword $(subst -v, ,$*)):%,$(LOCKER_IDS))) --version $(lastword $(subst -v, ,$*)) $(SIGN)

# tally (106 and 107) uses the library counter: v2 damages it, v3 needs two libraries, v5 damages it after 3 seconds. digest (105) uses mbedTLS
TALLY_2 := -DDAMAGE_AFTER=1
TALLY_3 := -DNEEDS_TWO
TALLY_5 := -DDAMAGE_AFTER=15
$(MB)/tally-v%.elf: modules/tally/tally.c modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) $(TALLY_$*) $(MODLINK) $< -o $@
$(MB)/tally-v%.emod: $(MB)/tally-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 106 --version $* $(SIGN)
$(MB)/second.elf: modules/tally/tally.c modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) -DNAME='"second"' $(MODLINK) $< -o $@
$(MB)/second.emod: $(MB)/second.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 107 --version 1 $(SIGN)
$(MB)/digest.elf $(MB)/digest-v2.elf: modules/digest/digest.c firmware/baremetal/certs.h modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) -Ifirmware/baremetal $(if $(findstring v2,$@),-DFAILS) $(MODLINK) $< -o $@
$(MB)/digest.emod $(MB)/digest-v2.emod: %.emod: %.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 105 --version $(if $(findstring v2,$@),2,1) $(SIGN)
# wire (108) has the network, with lwIP; v2 crashes soon, v4 hears nothing, v5 crashes once. fetch (109) uses it for HTTPS, with mbedTLS; v2 sends nonsense to
# wire and crashes, v4 expects another server. The -sim ones are for
# QEMU: address by DHCP, and the server at a fixed address, which tests/tls.py forwards to itself. For a board without DHCP: make NET_ADDRESS=...
WIRE_2  := -DCRASH_AFTER=700
WIRE_4  := -DDEAF -DPROOF_MS=5000
WIRE_5  := -DCRASHES_LATE
$(MB)/wire-v%.elf: modules/wire/wire.c modules/module.ld $(wildcard include/*.h) $(B)/net_address.h Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) $(if $(findstring sim,$*),,-include $(B)/net_address.h) $(WIRE_$(firstword $(subst -, ,$*))) $(MODLINK) $< -o $@
$(MB)/wire-v%.emod: $(MB)/wire-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 108 --version $(firstword $(subst -, ,$*)) $(SIGN)
FETCH_2     := -DTALKS_NONSENSE
FETCH_1-sim := -DSERVER='"10.0.2.100"' -DSERVER_PORT=4343
FETCH_3-sim := $(FETCH_1-sim)
FETCH_4     := -DHOST='"other.firmoire.test"' -DPROOF_MS=5000
FETCH_4-sim := $(FETCH_1-sim) $(FETCH_4)
$(MB)/fetch-v%.elf: modules/fetch/fetch.c firmware/baremetal/certs.h modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(MODFLAGS) -Ifirmware/baremetal $(FETCH_$*) $(MODLINK) $< -o $@
$(MB)/fetch-v%.emod: $(MB)/fetch-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 109 --version $(firstword $(subst -, ,$*)) $(SIGN)
$(MB)/foreign.emod: $(MB)/primes.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 200 --version 1 $(SIGN)

# --- greeter module: C++ ---
MODCXXFLAGS := $(filter-out -std=%,$(MODFLAGS)) -std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit
$(MB)/greeter.elf: modules/greeter/greeter.cpp modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC:gcc=g++) $(MODCXXFLAGS) $(MODLINK) $< -o $@
$(MB)/greeter.emod: $(MB)/greeter.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 4 --version 1 $(SIGN)

# --- screen module: LVGL with a screen design; version 3 crashes while it draws, version 4 ignores touch ---
LVGL        := $(TP)/lvgl
LVGL_SRC    := $(shell find $(LVGL)/src/core $(LVGL)/src/display $(LVGL)/src/draw/sw $(LVGL)/src/draw/convert $(LVGL)/src/font $(LVGL)/src/fs $(LVGL)/src/image \
                 $(LVGL)/src/indev $(LVGL)/src/layouts $(LVGL)/src/misc $(LVGL)/src/osal $(LVGL)/src/stdlib $(LVGL)/src/tick \
                 $(LVGL)/src/themes $(LVGL)/src/widgets $(LVGL)/src/others $(LVGL)/src/debugging -name '*.c' 2>/dev/null) \
               $(wildcard $(LVGL)/src/*.c $(LVGL)/src/draw/*.c)
LVGL_OBJ    := $(patsubst $(LVGL)/src/%.c,$(MB)/lvgl/%.o,$(LVGL_SRC))
SCREENFLAGS := $(MODFLAGS) -Imodules/screen -I$(LVGL)/include -I$(LVGL) -DLV_CONF_INCLUDE_SIMPLE
SCREEN_1    := -DDESIGN=1
SCREEN_2    := -DDESIGN=2
SCREEN_3    := -DDESIGN=2 -DCRASH_WHILE_DRAWING
SCREEN_4    := -DDESIGN=2 -DDEAF
$(MB)/lvgl/%.o: $(LVGL)/src/%.c modules/screen/lv_conf.h Makefile
	@mkdir -p $(@D)
	@$(CC) $(SCREENFLAGS) -std=gnu11 -w -c $< -o $@
$(MB)/lvgl/screen-v%.o: modules/screen/screen.c modules/screen/lv_conf.h $(wildcard include/*.h) Makefile
	@mkdir -p $(@D)
	$(CC) $(SCREENFLAGS) $(SCREEN_$*) -c $< -o $@
$(MB)/screen-v%.elf: $(MB)/lvgl/screen-v%.o $(LVGL_OBJ) modules/module.ld
	@$(CC) $(MODLINK) $< $(LVGL_OBJ) -o $@
$(MB)/screen-v%.emod: $(MB)/screen-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 5 --version $* $(SIGN)

# --- filter module: floating point; version 1 for every processor, version 2 with FPU ---
FILTERFLAGS := $(MODFLAGS) -ffp-contract=off
CPU_1 :=
CPU_2 := -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=softfp -DUSES_FPU
$(MB)/filter-v%.elf: modules/filter/filter.c modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(FILTERFLAGS) $(CPU_$*) $(MODLINK) $(CPU_$*) $< -o $@
$(MB)/filter-v%.emod: $(MB)/filter-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 6 --version $* $(SIGN)

# --- lwIP module: version 1 is lwIP 2.2.0, version 2 is 2.2.1, version 3 cannot send TCP ---
LWIP_1 := 2.2.0
LWIP_2 := 2.2.1
LWIP_3 := 2.2.1
LWIPFLAGS_1 := -DLWIP_2_2_0
LWIPFLAGS_3 := -DBROKEN_TCP
LWIP_FILES := $(addprefix core/,def dns inet_chksum init ip mem memp netif pbuf sys tcp tcp_in tcp_out timeouts udp) \
              $(addprefix core/ipv4/,acd dhcp etharp icmp ip4 ip4_addr) netif/ethernet
$(MB)/lwip-v%.elf: $(wildcard modules/lwip/* modules/lwip/arch/*) modules/module.ld $(wildcard include/*.h) Makefile
	@mkdir -p $(MB)
	$(CC) $(filter-out -MMD -MP,$(MODFLAGS)) -Imodules/lwip -I$(TP)/lwip-$(LWIP_$*)/src/include $(LWIPFLAGS_$*) $(MODLINK) \
	  modules/lwip/module.c $(LWIP_FILES:%=$(TP)/lwip-$(LWIP_$*)/src/%.c) -o $@
$(MB)/lwip-v%.emod: $(MB)/lwip-v%.elf tools/pack.py $(SIGN_DEPS)
	$(PACK) $< $@ --id 7 --version $* $(SIGN)

# --- signature check, linked into every firmware ---
VERIFY_ecdsa  := bignum bignum_core ecp ecp_curves ecdsa sha256 platform platform_util constant_time asn1parse asn1write digest verify public_key
VERIFY_none   := none
VERIFY_custom := sha256 platform_util digest $(patsubst %.c,custom/%,$(VERIFY_SOURCES))
VERIFY_OBJ := $(patsubst %,$(B)/verify/%.o,$(VERIFY_$(SIGNING)))
VERIFYFLAGS := $(CPU) $(COMMON) -Iloader/verify -I$(MBED)/include -DMBEDTLS_CONFIG_FILE='"config.h"'
$(patsubst %,$(B)/verify/%.o,digest verify none): $(B)/verify/%.o: loader/verify/%.c include/firmoire_verify.h Makefile $(PD)/port.mk $(VERIFY_SETTINGS)
	@mkdir -p $(@D)
	$(CC) $(VERIFYFLAGS) -c $< -o $@
$(B)/verify/custom/%.o: %.c include/firmoire_verify.h Makefile $(PD)/port.mk $(VERIFY_SETTINGS)
	@mkdir -p $(@D)
	$(CC) $(VERIFYFLAGS) -c $< -o $@
$(B)/verify/public_key.c: $(TRUSTED_KEYS) tools/pack.py $(VERIFY_SETTINGS)
	@mkdir -p $(@D)
	$(PACK) pubkeys firmoire_trusted_key $@ $(TRUSTED_KEYS)
$(B)/verify/public_key.o: $(B)/verify/public_key.c
	$(CC) $(VERIFYFLAGS) -c $< -o $@
$(B)/verify/%.o: $(MBED)/library/%.c loader/verify/config.h Makefile $(PD)/port.mk
	@mkdir -p $(@D)
	$(CC) $(VERIFYFLAGS) -c $< -o $@

# --- firmwares: $(call firmware,name,extra sources,extra flags,packages) ---
# Builds firmware/<name>/*.c with the loader and the port, and adds test-<name>,
# which checks the output against tests/<name>.expect. Pass options to the test
# runner with, for example, RUNFLAGS="--icount 2".
# Ports with EMBED link the packages into the firmware and add board-<name>.
define firmware
OBJ_$(1) := $(patsubst %,$(B)/$(1)/%.o,$(basename $(wildcard firmware/$(1)/*.c) $(2) loader/loader.c loader/update.c loader/delta.c port/common/startup.c port/common/report.c $(PORT_SRC)))
STAGE_$(1) := $(or $(STAGING_$(1)),0x10000)
$(B)/$(1)/%.o: %.c Makefile $(PD)/port.mk $(VERIFY_SETTINGS)
	@mkdir -p $$(@D)
	$(CC) $(CFLAGS) $(if $(EMBED),-DSTAGING_SIZE=$$(STAGE_$(1))) -Ifirmware/$(1) $(3) -c $$< -o $$@
$(B)/$(1)/%.o: %.S Makefile $(PD)/port.mk
	@mkdir -p $$(@D)
	$(CC) $(CPU) $(3) -c $$< -o $$@
$(B)/$(1)/packages.S: $(4) tools/embed.py $(PD)/port.mk
	@mkdir -p $$(@D)
	python3 tools/embed.py $$@ $$(STAGE_$(1)) $(4)
$(B)/$(1)/packages.o: $(B)/$(1)/packages.S
	$(CC) $(CPU) -c $$< -o $$@
$(B)/$(1).elf: $$(OBJ_$(1)) $(VERIFY_OBJ) $(if $(EMBED),$(B)/$(1)/packages.o) $(PD)/firmware.ld
	$(CC) $(LINK) -T $(PD)/firmware.ld $$(filter %.o,$$^) -o $$@
-include $$(OBJ_$(1):.o=.d)
all: $(B)/$(1).elf $(4)
.PHONY: test-$(1) test-m7-$(1) board-$(1)
$(if $(EMBED),board-$(1): $(B)/$(1).elf $(LIVE_$(1))
	$(if $(SCRIPT_$(1)),python3 tools/board.py flash $$< $(BOARDFLAGS) && python3 $(SCRIPT_$(1)) --board $(if $(filter screen,$(1)),--touch $$<),\
	python3 tools/board.py run $$< --expect $(or $(EXPECT_$(1)),tests/$(1).expect) $(BOARDFLAGS))
,test: test-$(1)
test-$(1): $(B)/$(1).elf $(4) $(LIVE_$(1))
	$(if $(SCRIPT_$(1)),python3 $(SCRIPT_$(1)) $(ON) $$< $(4),\
	$(RUN) $(ON) $(RUNFLAGS) $(B)/$(1).elf $(4) --expect $(or $(EXPECT_$(1)),tests/$(1).expect))
test-m7-$(1): $(B)/$(1).elf $(4) $(LIVE_$(1))
	$(if $(SCRIPT_$(1)),python3 $(SCRIPT_$(1)) --machine mps2-an500 $$< $(4),\
	$(RUN) --machine mps2-an500 $(RUNFLAGS) $(B)/$(1).elf $(4) --expect $(or $(EXPECT_$(1)),tests/$(1).expect))
)
endef
FREERTOS     := $(TP)/freertos/FreeRTOS-KernelV11.3.3
SRC_freertos := $(addprefix $(FREERTOS)/,tasks.c queue.c list.c stream_buffer.c portable/MemMang/heap_4.c portable/GCC/$(FREERTOS_PORT)/port.c $(if $(findstring CM33,$(FREERTOS_PORT)),portable/GCC/$(FREERTOS_PORT)/portasm.c) $(if $(ARCH),portable/GCC/RISC-V/portASM.S)) \
                $(if $(ARCH),port/common/freertos_riscv.c)
INC_kernel   := -I$(FREERTOS)/include -I$(FREERTOS)/portable/GCC/$(FREERTOS_PORT) $(if $(ARCH),-I$(FREERTOS)/portable/GCC/RISC-V/chip_specific_extensions/RISCV_MTIME_CLINT_no_extensions)
INC_freertos := $(INC_kernel) $(FLAGS_freertos)
SRC_ota      := $(SRC_freertos)
INC_ota      := $(INC_kernel) -Ifirmware/freertos -DNO_SWITCH_TRACE $(FLAGS_ota)
PKG_demo      := $(COUNTER)
PKG_watchdog  := $(MB)/counter-v1.emod $(MB)/counter-v7.emod
# Signed by a key the firmware does not trust, and not signed at all
$(MB)/other_key.pem:
	@mkdir -p $(MB)
	openssl ecparam -name prime256v1 -genkey -noout -out $@
$(MB)/counter-other.emod: $(MB)/counter-v1.elf tools/pack.py $(MB)/other_key.pem
	$(PACK) $< $@ --id 1 --version 1 --key $(MB)/other_key.pem
$(MB)/counter-unsigned.emod: $(MB)/counter-v1.elf tools/pack.py
	$(PACK) $< $@ --id 1 --version 1
$(B)/verify/other_key.c: $(MB)/other_key.pem tools/pack.py
	@mkdir -p $(@D)
	$(PACK) pubkeys other_key $@ $<
SRC_signature := $(B)/verify/other_key.c
PKG_signature := $(MB)/counter-v1.emod $(MB)/counter-other.emod $(MB)/counter-unsigned.emod
PKG_hwbench   := $(MB)/mbedtls.emod
PKG_torture   := $(MB)/mbedtls.emod
# Signs its own packages, always with the public test key
INC_torture   := $(VERIFYFLAGS)
SRC_torture   := $(B)/verify/test_key.c
$(B)/verify/test_key.c: keys/test_private.pem tools/test_key.py
	@mkdir -p $(@D)
	python3 tools/test_key.py $@
# include/osal.h on FreeRTOS
SRC_tasks     := $(SRC_freertos) osal/freertos.c
INC_tasks     := $(INC_kernel) -Ifirmware/freertos -DNO_SWITCH_TRACE -DconfigTICK_RATE_HZ=1000u -DconfigTOTAL_HEAP_SIZE=64*1024
SRC_osaltest  := $(SRC_tasks)
INC_osaltest  := $(INC_tasks)
PKG_osaltest  :=
PKG_tasks     :=
# The same two with memory protection
CONFINED_AREA ?= 96*1024
CONFINED      := -DOS_PROTECTS -DMODRAM_REGIONS$(if $(findstring CM33,$(FREERTOS_PORT)),=32) -DCONFINED_AREA='($(CONFINED_AREA))' -DconfigTOTAL_HEAP_SIZE=24*1024
SRC_tasks-protected    := firmware/tasks/main.c $(SRC_tasks) osal/freertos_confined.c osal/confined.c osal/confined_$(or $(ARCH),arm).c osal/pool.c
INC_tasks-protected    := $(filter-out -DconfigTOTAL_HEAP_SIZE=%,$(INC_tasks)) $(CONFINED)
SRC_osaltest-protected := firmware/osaltest/main.c $(filter-out firmware/%,$(SRC_tasks-protected))
INC_osaltest-protected := $(INC_tasks-protected)
PKG_osaltest-protected :=
PKG_tasks-protected    :=
# The same two on any RTOS with the CMSIS-RTOS2 API: Keil RTX5, and FreeRTOS through Arm's layer for it. Without protection
CMSIS_HEAP    ?= 64*1024
RTX           := $(TP)/cmsis_rtx
SRC_os2       := osal/cmsis_rtos2.c osal/pool.c
INC_os2       := -Ifirmware/cmsis_rtos2 -isystem $(TP)/cmsis/CMSIS/Core/Include -isystem $(TP)/cmsis/CMSIS/RTOS2/Include -D_RTE_ -DOS_HEAP_SIZE='($(CMSIS_HEAP))'
SRC_rtx       := $(SRC_os2) osal/cmsis_rtx.c $(TP)/cmsis/CMSIS/RTOS2/Source/os_systick.c \
                 $(patsubst %,$(RTX)/Source/%.c,$(addprefix rtx_,delay evflags evr kernel lib memory mempool msgqueue mutex semaphore system thread timer)) \
                 $(RTX)/Source/GCC/$(if $(findstring m33,$(CPU)),irq_armv8mml,irq_armv7m).S
SRC_os2free   := $(SRC_os2) osal/cmsis_freertos.c $(TP)/cmsis_freertos/CMSIS/RTOS2/FreeRTOS/Source/cmsis_os2.c $(filter-out %/heap_4.c,$(SRC_freertos))
INC_rtx       := $(INC_os2) -isystem $(RTX)/Include
SRC_rtx-protected := $(SRC_rtx) osal/rtx_confined.c osal/confined.c osal/confined_arm.c
INC_rtx-protected := $(filter-out -DOS_HEAP_SIZE=%,$(INC_rtx)) -DOS_HEAP_SIZE='(24*1024)' -DOS_CMSIS_RTX $(filter-out -DconfigTOTAL%,$(CONFINED))
INC_os2free   := $(INC_os2) $(INC_kernel) -isystem $(TP)/cmsis_freertos/CMSIS/RTOS2/FreeRTOS/Include -Ifirmware/freertos -DOS_CMSIS -DNO_SWITCH_TRACE -DconfigTICK_RATE_HZ=1000u
$(foreach f,tasks osaltest,$(foreach o,rtx rtx-protected os2free,$(eval SRC_$(f)-$(o) := firmware/$(f)/main.c $(SRC_$(o)))$(eval INC_$(f)-$(o) := $(INC_$(o)))$(eval PKG_$(f)-$(o) :=)))
PKG_porttest  :=
PKG_live      :=
PKG_ota       :=
PKG_screen    :=
PKG_net       :=
# Networks without DHCP: make NET_ADDRESS=192.168.7.50 NET_MASK=255.255.255.0 ...
NET_ADDRESS   ?=
NET_MASK      ?= 255.255.255.0
INC_net       := -include $(B)/net_address.h
NET_CONFIG    := \#define NET_ADDRESS "$(NET_ADDRESS)"\n\#define NET_MASK "$(NET_MASK)"
.PHONY: FORCE
$(B)/net_address.h: FORCE
	@mkdir -p $(B); printf '$(NET_CONFIG)\n' > $@.new; cmp -s $@.new $@ || cp $@.new $@
PKG_depends   := $(MB)/fingerprint-v1.emod $(MB)/mbedtls.emod $(MB)/fingerprint-v2.emod $(MB)/mbedtls-v2.emod
PKG_qspi      :=
PKG_display   :=
SRC_filter    := $(SRC_freertos)
INC_filter    := $(INC_kernel) -Ifirmware/freertos -DNO_SWITCH_TRACE -DconfigTOTAL_HEAP_SIZE=32*1024
PKG_filter    := $(MB)/filter-v1.emod $(MB)/filter-v2.emod
PKG_cplusplus := $(MB)/greeter.emod
PKG_interop   := $(MB)/mbedtls.emod
# Test scripts, for firmware that needs more than an .expect file
SCRIPT_live    := tests/live.py
SCRIPT_ota     := tests/live.py --traffic
SCRIPT_interop := tests/interop.py
SCRIPT_screen  := tests/screen.py
SCRIPT_net     := tests/net.py
SCRIPT_tasks   := tests/tasks.py
SCRIPT_tasks-protected := tests/tasks.py --protected
LIVE_tasks    := $(patsubst %,$(MB)/%.emod,sensor-v1 sensor-v2 monitor-v1 monitor-v2 primes foreign) $(patsubst %,$(MB)/blink-v%.emod,1 2 3 4 5 6 7 8 9 10)
LIVE_tasks-protected = $(LIVE_tasks)
LIVE_tasks-rtx = $(LIVE_tasks)
LIVE_tasks-rtx-protected = $(LIVE_tasks)
LIVE_tasks-os2free = $(LIVE_tasks)
EXPECT_osaltest-rtx     := tests/osaltest.expect
EXPECT_osaltest-os2free := tests/osaltest.expect
SCRIPT_tasks-rtx     := tests/tasks.py
SCRIPT_tasks-rtx-protected := tests/tasks.py --protected
EXPECT_osaltest-rtx-protected := tests/osaltest-protected.expect
SCRIPT_tasks-os2free := tests/tasks.py
LIBRARY_TASKS := $(patsubst %,$(MB)/%.emod,primes counter-v1 counter-v2 counter-v3 counter-v4 counter-v7 counter-v8 mbedtls mbedtls-v2 fingerprint-v1 \
                 digest digest-v2 second tally-v1 tally-v2 tally-v3 tally-v4 tally-v5)
MUTEX_TASKS   := $(MB)/primes.emod $(patsubst %,$(MB)/locker-%.emod,alice-v1 alice-v2 alice-v3 alice-v4 $(foreach v,1 2 3 4 5 6 8 9 10,bob-v$(v)) \
                 thief-v1 low-v1 low-v2 hog-v1 link-v1 high-v1)
TLS_TASKS     := $(patsubst %,$(MB)/%.emod,lwip-v1 lwip-v2 mbedtls mbedtls-v2 wire-v1-sim wire-v2-sim wire-v3-sim fetch-v1-sim fetch-v2 fetch-v3-sim)
TRIAL_TASKS   := $(patsubst %,$(MB)/%.emod,lwip-v1 lwip-v2 lwip-v3 mbedtls wire-v1-sim wire-v4-sim wire-v5-sim fetch-v1-sim fetch-v4-sim)
# For a board: make NET_ADDRESS=... tls-packages
.PHONY: tls-packages
tls-packages: $(patsubst %,$(MB)/%.emod,lwip-v1 lwip-v2 lwip-v3 mbedtls mbedtls-v2 $(foreach v,1 2 3 4 5,wire-v$(v)) $(foreach v,1 2 3 4,fetch-v$(v)))
LIVE_screen   := $(MB)/counter-v1.emod $(MB)/counter-v2.emod $(patsubst %,$(MB)/screen-v%.emod,1 2 3 4)
LIVE_live     := $(MB)/mbedtls.emod $(MB)/fingerprint-v1.emod $(patsubst %,$(MB)/counter-v%.emod,1 2 3 5 7) $(MB)/mbedtls-v2.emod # sent by tests/live.py
LIVE_ota      := $(LIVE_live)
LIVE_net      := $(patsubst %,$(MB)/%.emod,lwip-v1 lwip-v2 lwip-v3 mbedtls mbedtls-v2 counter-v1 counter-v2 counter-v5)
PKG_smoke     := $(MB)/mbedtls.emod
# Mbed TLS with its original functions. This also writes modules/crypto/crypto_module.h, if something has changed
$(MB)/crypto.emod: $(wildcard modules/crypto/*) modules/mbedtls/platform.h modules/mbedtls/config.h modules/module.ld include/firmoire_abi.h \
                   tools/library_module.py tools/build_module.py tools/pack.py $(SIGN_DEPS)
	@mkdir -p $(MB)
	python3 tools/library_module.py modules/crypto/crypto.library -o $@ --version 1 $(SIGN)
PKG_library   := $(MB)/crypto.emod
INC_library   := -Imodules/crypto -Imodules/mbedtls -I$(MBED)/include -DMBEDTLS_CONFIG_FILE='"config.h"'
PKG_recovery  := $(MB)/mbedtls.emod $(MB)/mbedtls-v2.emod
PKG_baremetal := $(MB)/mbedtls.emod
PKG_freertos  := $(MB)/mbedtls.emod
# These two test ECDSA itself
PORT_FIRMWARES := $(if $(filter ecdsa,$(SIGNING)),$(PORT_FIRMWARES),$(filter-out signature torture,$(PORT_FIRMWARES)))
$(foreach f,$(PORT_FIRMWARES),$(eval $(call firmware,$(f),$(SRC_$(f)),$(INC_$(f)),$(PKG_$(f)))))
$(OBJ_net): $(B)/net_address.h

RESTART_TASKS := $(patsubst %,$(MB)/%.emod,counter-v1 mbedtls blink-v1 rogue-v21 rogue-v24 digest tally-v1)
# Modules on RTX: what test-tasks-rtx does not cover
ifneq ($(filter qemu_mps2 qemu_an505,$(PORT)),)
.PHONY: test-rtx-mutexes test-rtx-libraries test-rtx-tls test-rtx-trial test-rtx-restart
test: test-rtx-mutexes test-rtx-libraries test-rtx-tls test-rtx-trial test-rtx-restart
test-rtx-mutexes: $(B)/tasks-rtx.elf $(MUTEX_TASKS)
	python3 tests/tasks.py $(ON) $< --mutexes
test-rtx-libraries: $(B)/tasks-rtx.elf $(LIBRARY_TASKS)
	python3 tests/tasks.py $(ON) $< --libraries
test-rtx-tls: $(B)/tasks-rtx.elf $(TLS_TASKS)
	python3 tests/tls.py $(ON) $<
test-rtx-trial: $(B)/tasks-rtx.elf $(TRIAL_TASKS)
	python3 tests/tls.py $(ON) --trial $<
test-rtx-restart: $(B)/tasks-rtx.elf $(RESTART_TASKS)
	python3 tests/restart.py $(ON) $<
# and with protection
.PHONY: $(patsubst %,test-rtx-protected-%,rogues fuzz mutexes libraries tls trial restart)
test: $(patsubst %,test-rtx-protected-%,rogues fuzz mutexes libraries tls trial restart)
test-rtx-protected-rogues: $(B)/tasks-rtx-protected.elf $(MB)/primes.emod $(ROGUES)
	python3 tests/tasks.py $(ON) $< --protected --rogues
test-rtx-protected-fuzz: $(B)/tasks-rtx-protected.elf $(MB)/primes.emod $(MB)/rogue-v28.elf
	python3 tests/gate_fuzz.py $(ON) $<
test-rtx-protected-mutexes: $(B)/tasks-rtx-protected.elf $(MUTEX_TASKS)
	python3 tests/tasks.py $(ON) $< --protected --mutexes
test-rtx-protected-libraries: $(B)/tasks-rtx-protected.elf $(LIBRARY_TASKS)
	python3 tests/tasks.py $(ON) $< --protected --libraries
test-rtx-protected-tls: $(B)/tasks-rtx-protected.elf $(TLS_TASKS)
	python3 tests/tls.py $(ON) $< --protected
test-rtx-protected-trial: $(B)/tasks-rtx-protected.elf $(TRIAL_TASKS)
	python3 tests/tls.py $(ON) $< --protected --trial
test-rtx-protected-restart: $(B)/tasks-rtx-protected.elf $(RESTART_TASKS)
	python3 tests/restart.py $(ON) $<
endif
ifeq ($(PORT),qemu_an505)
.PHONY: test-mutexes test-protected-mutexes
test: test-mutexes test-protected-mutexes
test-mutexes: $(B)/tasks.elf $(MUTEX_TASKS)
	python3 tests/tasks.py $(ON) $< --mutexes
test-protected-mutexes: $(B)/tasks-protected.elf $(MUTEX_TASKS)
	python3 tests/tasks.py $(ON) $< --protected --mutexes
.PHONY: test-libraries test-tls test-trial test-restart
test: test-libraries test-tls test-trial test-restart
.PHONY: test-protected-fuzz test-protected-rogues test-protected-libraries test-protected-tls test-protected-trial test-protected-restart
test: test-protected-fuzz test-protected-rogues test-protected-libraries test-protected-tls test-protected-trial test-protected-restart
test-protected-fuzz: $(B)/tasks-protected.elf $(MB)/primes.emod $(MB)/rogue-v28.elf
	python3 tests/gate_fuzz.py $(ON) $<
test-protected-rogues: $(B)/tasks-protected.elf $(MB)/primes.emod $(ROGUES)
	python3 tests/tasks.py $(ON) $< --protected --rogues
test-protected-libraries: $(B)/tasks-protected.elf $(LIBRARY_TASKS)
	python3 tests/tasks.py $(ON) $< --protected --libraries
test-protected-tls: $(B)/tasks-protected.elf $(TLS_TASKS)
	python3 tests/tls.py $(ON) $< --protected
test-protected-trial: $(B)/tasks-protected.elf $(TRIAL_TASKS)
	python3 tests/tls.py $(ON) $< --protected --trial
test-protected-restart: $(B)/tasks-protected.elf $(RESTART_TASKS)
	python3 tests/restart.py $(ON) $<
test-libraries: $(B)/tasks.elf $(LIBRARY_TASKS)
	python3 tests/tasks.py $(ON) $< --libraries
test-tls: $(B)/tasks.elf $(TLS_TASKS)
	python3 tests/tls.py $(ON) $<
test-trial: $(B)/tasks.elf $(TRIAL_TASKS)
	python3 tests/tls.py $(ON) --trial $<
test-restart: $(B)/tasks.elf $(RESTART_TASKS)
	python3 tests/restart.py $(ON) $<
endif

ifeq ($(PORT),qemu_mps2)
.PHONY: test-mutexes test-protected-mutexes test-m7-protected-mutexes
test: test-mutexes test-protected-mutexes test-m7-protected-mutexes
test-mutexes: $(B)/tasks.elf $(MUTEX_TASKS)
	python3 tests/tasks.py $< --mutexes
test-protected-mutexes: $(B)/tasks-protected.elf $(MUTEX_TASKS)
	python3 tests/tasks.py $< --protected --mutexes
test-m7-protected-mutexes: $(B)/tasks-protected.elf $(MUTEX_TASKS)
	python3 tests/tasks.py --machine mps2-an500 $< --protected --mutexes
.PHONY: test-restart test-m7-restart test-protected-restart
test: test-restart test-m7-restart test-protected-restart
test-restart: $(B)/tasks.elf $(RESTART_TASKS)
	python3 tests/restart.py $<
test-m7-restart: $(B)/tasks.elf $(RESTART_TASKS)
	python3 tests/restart.py --machine mps2-an500 $<
test-protected-restart: $(B)/tasks-protected.elf $(RESTART_TASKS)
	python3 tests/restart.py $<
.PHONY: test-libraries test-m7-libraries test-tls test-m7-tls test-trial test-m7-trial
test: test-tls test-trial
test-trial: $(B)/tasks.elf $(TRIAL_TASKS)
	python3 tests/tls.py --trial $<
test-m7-trial: $(B)/tasks.elf $(TRIAL_TASKS)
	python3 tests/tls.py --trial --machine mps2-an500 $<
test-tls: $(B)/tasks.elf $(TLS_TASKS)
	python3 tests/tls.py $<
test-m7-tls: $(B)/tasks.elf $(TLS_TASKS)
	python3 tests/tls.py --machine mps2-an500 $<
test: test-libraries
test-libraries: $(B)/tasks.elf $(LIBRARY_TASKS)
	python3 tests/tasks.py $< --libraries
test-m7-libraries: $(B)/tasks.elf $(LIBRARY_TASKS)
	python3 tests/tasks.py --machine mps2-an500 $< --libraries

# The same firmware and modules on a Cortex-M7
.PHONY: test-m7
test: test-m7
test-m7: test-m7-porttest test-m7-osaltest test-m7-osaltest-rtx test-m7-osaltest-os2free test-m7-tasks-rtx test-m7-osaltest-rtx-protected test-m7-tasks-rtx-protected test-m7-live test-m7-ota test-m7-interop test-m7-depends test-m7-cplusplus test-m7-smoke test-m7-baremetal test-m7-freertos test-m7-screen test-m7-filter test-m7-net test-m7-tasks test-m7-osaltest-protected test-m7-tasks-protected test-m7-libraries test-m7-tls test-m7-trial

endif

ifneq ($(filter qemu_mps2 qemu_virt,$(PORT)),)
# --- loader tests: loader.c under power cuts, random life cycles, malformed packages ---
LOADER_TESTS := scenarios several lend fuzz malformed regions-fuzz regions-malformed f746-fuzz f746-malformed $(foreach n,0 1 2,cut$(n) f746-cut$(n)) # cut in 3 parts: slow
# The same for flash with ECC, which is written in units of 8, 16 or 32 bytes, each only once
WIDE := w16-scenarios w16-several w16-lend w16-f746-fuzz $(foreach n,0 1 2,w16-f746-cut$(n)) $(foreach w,8 16 32,w$(w)-fuzz w$(w)-malformed $(foreach n,0 1 2,w$(w)-cut$(n)))
LOADER_TESTS += $(WIDE) $(if $(ARCH),code)
# Flash layouts, see board.h: f746-* like that board; malformed as the other QEMU tests
LAYOUT_scenarios := -DLAYOUT_FOUR_SLOTS
LAYOUT_malformed :=
LAYOUT_fuzz      := -DLAYOUT_TINY_SLOTS
LAYOUT_several   := -DLAYOUT_TINY_SLOTS
LOADER_FLAGS := $(CPU) -O2 -g -std=gnu11 -Wall -Wno-clobbered -Wno-unused -Iinclude -I$(PD) \
                --specs=nano.specs --specs=nosys.specs -nostartfiles -Wl,--gc-sections -Wl,--no-warn-rwx-segments \
                -Wl,--defsym=__exidx_start=0,--defsym=__exidx_end=0
$(B)/loader-%.elf: tests/loader/%.c tests/loader/harness.h loader/loader.c $(wildcard include/*.h $(PD)/* port/common/*) Makefile
	@mkdir -p $(B)
	$(CC) $(LOADER_FLAGS) $(LAYOUT_$*) -T $(PD)/firmware.ld $< port/common/startup.c port/common/report.c $(PORT_SRC) -o $@
$(B)/loader-cut%.elf: tests/loader/cut.c tests/loader/harness.h loader/loader.c $(wildcard include/*.h $(PD)/* port/common/*) Makefile
	@mkdir -p $(B)
	$(CC) $(LOADER_FLAGS) -DLAYOUT_TINY_SLOTS -DCUT_PARTS=3 -DCUT_PART=$* -T $(PD)/firmware.ld $< port/common/startup.c port/common/report.c $(PORT_SRC) -o $@
$(B)/loader-f746-cut%.elf: tests/loader/cut.c tests/loader/harness.h loader/loader.c $(wildcard include/*.h $(PD)/* port/common/*) Makefile
	@mkdir -p $(B)
	$(CC) $(LOADER_FLAGS) -DLAYOUT_LIKE_STM32F746 -DCUT_PARTS=3 -DCUT_PART=$* -T $(PD)/firmware.ld $< port/common/startup.c port/common/report.c $(PORT_SRC) -o $@
# With RAM of modules that an MPU region can cover
$(B)/loader-regions-%.elf: tests/loader/%.c tests/loader/harness.h loader/loader.c $(wildcard include/*.h $(PD)/* port/common/*) Makefile
	@mkdir -p $(B)
	$(CC) $(LOADER_FLAGS) $(LAYOUT_$*) -DMODRAM_REGIONS -T $(PD)/firmware.ld $< port/common/startup.c port/common/report.c $(PORT_SRC) -o $@
# Again with three slots and large registry sectors, as on the STM32F746
$(B)/loader-f746-%.elf: tests/loader/%.c tests/loader/harness.h loader/loader.c $(wildcard include/*.h $(PD)/* port/common/*) Makefile
	@mkdir -p $(B)
	$(CC) $(LOADER_FLAGS) -DLAYOUT_LIKE_STM32F746 -T $(PD)/firmware.ld $< port/common/startup.c port/common/report.c $(PORT_SRC) -o $@
# WIDE: w<unit>-[f746-]<test>[part]
wide_part = $(filter 0 1 2,$(patsubst cut%,%,$(filter cut%,$(subst -, ,$1))))
wide_test = $(if $(call wide_part,$1),cut,$(lastword $(subst -, ,$1)))
$(WIDE:%=$(B)/loader-%.elf): $(B)/loader-%.elf: $(wildcard tests/loader/* include/*.h $(PD)/* port/common/*) loader/loader.c Makefile
	@mkdir -p $(B)
	$(CC) $(LOADER_FLAGS) -DFLASH_WRITE_SIZE=$(patsubst w%,%,$(firstword $(subst -, ,$*)))u \
		$(if $(findstring f746,$*),-DLAYOUT_LIKE_STM32F746,$(if $(call wide_part,$*),-DLAYOUT_TINY_SLOTS,$(LAYOUT_$(call wide_test,$*)))) \
		$(if $(call wide_part,$*),-DCUT_PARTS=3 -DCUT_PART=$(call wide_part,$*)) \
		-T $(PD)/firmware.ld tests/loader/$(call wide_test,$*).c port/common/startup.c port/common/report.c $(PORT_SRC) -o $@
.PHONY: test-loader $(LOADER_TESTS:%=test-loader-%)
test: test-loader
test-loader: $(LOADER_TESTS:%=test-loader-%)
$(LOADER_TESTS:%=test-loader-%): test-loader-%: $(B)/loader-%.elf
	$(RUN) $(ON) $< --timeout 900 # enough for a slow computer
endif

ifeq ($(PORT),qemu_virt)
.PHONY: test-mutexes test-libraries test-restart test-packer
test: test-mutexes test-libraries test-restart test-packer
test-mutexes: $(B)/tasks.elf $(MUTEX_TASKS)
	python3 tests/tasks.py $(ON) $< --mutexes
test-libraries: $(B)/tasks.elf $(LIBRARY_TASKS)
	python3 tests/tasks.py $(ON) $< --libraries
test-restart: $(B)/tasks.elf $(RESTART_TASKS)
	python3 tests/restart.py $(ON) $<
.PHONY: test-protected-rogues test-protected-fuzz test-protected-mutexes test-protected-libraries test-protected-restart
test: test-protected-rogues test-protected-fuzz test-protected-mutexes test-protected-libraries test-protected-restart
test-protected-rogues: $(B)/tasks-protected.elf $(MB)/primes.emod $(ROGUES)
	python3 tests/tasks.py $(ON) $< --protected --rogues
test-protected-fuzz: $(B)/tasks-protected.elf $(MB)/primes.emod $(MB)/rogue-v28.elf
	python3 tests/gate_fuzz.py $(ON) $<
test-protected-mutexes: $(B)/tasks-protected.elf $(MUTEX_TASKS)
	python3 tests/tasks.py $(ON) $< --protected --mutexes
test-protected-libraries: $(B)/tasks-protected.elf $(LIBRARY_TASKS)
	python3 tests/tasks.py $(ON) $< --protected --libraries
test-protected-restart: $(B)/tasks-protected.elf $(RESTART_TASKS)
	python3 tests/restart.py $(ON) $<
test-packer: $(MBED_OBJ)
	python3 tests/packer_test.py $(TOOL) $(B)/packer $(MBED_OBJ)
endif

ifeq ($(PORT),qemu_mps2)

# --- tools/plan.py follows the same placement rule as the loader ---
.PHONY: test-plan
test: test-plan
LAYOUT_place := -DLAYOUT_TINY_SLOTS
test-plan: $(B)/loader-place.elf $(MB)/screen-v1.emod $(MB)/mbedtls.emod $(MB)/counter-v1.emod
	python3 tests/plan_test.py $^

# --- serial receiver, compiled for this computer ---
.PHONY: test-update
test: test-update
test-update: $(B)/host-update
	@if $< overrun 2>/dev/null; then echo "FAIL: an overrun goes unnoticed"; exit 1; fi
	$<
$(B)/host-update: tests/host/update.c tests/host/board.h tests/host/guarded.h loader/update.c loader/delta.c $(wildcard include/*.h)
	@mkdir -p $(B)
	cc -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=undefined -fno-sanitize-recover -Itests/host -Iinclude tests/host/update.c loader/update.c loader/delta.c -o $@

# --- deltas: the decoder on this computer; tests/live.py uses them on the device ---
.PHONY: test-delta
test: test-delta
test-delta: $(B)/host-delta $(MB)/mbedtls.emod $(MB)/mbedtls-v2.emod
	python3 tools/delta.py $(MB)/mbedtls.emod $(MB)/mbedtls-v2.emod $(B)/test.edelta
	$< $(MB)/mbedtls.emod $(MB)/mbedtls-v2.emod $(B)/test.edelta
$(B)/host-delta: tests/host/delta.c tests/host/guarded.h loader/delta.c $(wildcard include/*.h)
	@mkdir -p $(B)
	cc -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=undefined -fno-sanitize-recover -Itests/host -Iinclude tests/host/delta.c loader/delta.c -o $@

.PHONY: test-protected-fuzz test-m7-protected-fuzz test-protected-rogues test-protected-libraries test-protected-tls test-protected-trial
test: test-protected-fuzz test-m7-protected-fuzz test-protected-rogues test-protected-libraries test-protected-tls test-protected-trial
test-protected-fuzz: $(B)/tasks-protected.elf $(MB)/primes.emod $(MB)/rogue-v28.elf
	python3 tests/gate_fuzz.py $<
test-m7-protected-fuzz: $(B)/tasks-protected.elf $(MB)/primes.emod $(MB)/rogue-v28.elf
	python3 tests/gate_fuzz.py --machine mps2-an500 $<
test-protected-rogues: $(B)/tasks-protected.elf $(MB)/primes.emod $(ROGUES)
	python3 tests/tasks.py $< --protected --rogues
test-protected-libraries: $(B)/tasks-protected.elf $(LIBRARY_TASKS)
	python3 tests/tasks.py $< --protected --libraries
test-protected-tls: $(B)/tasks-protected.elf $(TLS_TASKS)
	python3 tests/tls.py $< --protected
test-protected-trial: $(B)/tasks-protected.elf $(TRIAL_TASKS)
	python3 tests/tls.py $< --protected --trial

# --- the same firmware on Zephyr: run tools/fetch_zephyr.sh first. Not part of "make test" ---
# On a Cortex-M33: make ZEPHYR_BOARD=mps2/an521/cpu0 test-zephyr
ZEPHYR_BOARD ?= mps2/an385
ifeq ($(ZEPHYR_BOARD),mps2/an521/cpu0)
ZB := build/zephyr/qemu_an521
ZM := --machine mps2-an521
else
ZB := build/zephyr/qemu
endif
.PHONY: test-zephyr test-zephyr-mutexes test-zephyr-osaltest test-zephyr-porttest test-zephyr-tasks test-zephyr-rogues test-zephyr-libraries test-zephyr-tls test-zephyr-trial test-zephyr-restart test-zephyr-tasks-elf test-zephyr-llext
test-zephyr: test-zephyr-mutexes test-zephyr-osaltest test-zephyr-porttest test-zephyr-tasks test-zephyr-rogues test-zephyr-libraries test-zephyr-tls test-zephyr-trial test-zephyr-restart $(if $(ZM),,test-zephyr-llext)
test-zephyr-osaltest test-zephyr-porttest: test-zephyr-%:
	tools/zephyr.sh $(ZEPHYR_BOARD) $*
	python3 tools/run_qemu.py $(ZM) $(ZB)/$*.elf --expect $(firstword $(wildcard tests/$*-protected.expect tests/$*.expect))
test-zephyr-tasks-elf:
	tools/zephyr.sh $(ZEPHYR_BOARD) tasks
test-zephyr-tasks: $(LIVE_tasks) test-zephyr-tasks-elf
	python3 tests/tasks.py $(ZB)/tasks.elf $(ZM) --protected
test-zephyr-rogues: $(MB)/primes.emod $(ROGUES) test-zephyr-tasks-elf
	python3 tests/tasks.py $(ZB)/tasks.elf $(ZM) --protected --rogues
test-zephyr-libraries: $(LIBRARY_TASKS) test-zephyr-tasks-elf
	python3 tests/tasks.py $(ZB)/tasks.elf $(ZM) --protected --libraries
test-zephyr-mutexes: $(MUTEX_TASKS) test-zephyr-tasks-elf
	python3 tests/tasks.py $(ZB)/tasks.elf $(ZM) --protected --mutexes
test-zephyr-tls: $(TLS_TASKS) test-zephyr-tasks-elf
	python3 tests/tls.py $(ZB)/tasks.elf $(ZM) --protected
test-zephyr-trial: $(TRIAL_TASKS) test-zephyr-tasks-elf
	python3 tests/tls.py --trial $(ZB)/tasks.elf $(ZM) --protected
test-zephyr-restart: $(RESTART_TASKS) test-zephyr-tasks-elf
	python3 tests/restart.py $(ZB)/tasks.elf $(ZM)
test-zephyr-llext: $(MB)/mbedtls.emod
	tests/llext/run.sh

# --- packer tests ---
# With MOVW/MOVT address pairs the packer must refuse, not emit a broken package.
.PHONY: test-packer
test: test-packer
test-packer: $(MBED_OBJ)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -mno-word-relocations -mslow-flash-data $(MODLINK) modules/counter/counter.c -o $(B)/movw.elf
	@if $(PACK) $(B)/movw.elf $(B)/movw.emod --id 1 --version 1 2>$(B)/movw.log; \
	  then echo "FAIL: MOVW/MOVT accepted"; exit 1; fi; \
	  grep -q "MOVW/MOVT" $(B)/movw.log && echo "PASS: packer rejects MOVW/MOVT"
	python3 tests/packer_test.py $(TOOL) $(B)/packer $(MBED_OBJ)

# --- a project of its own, with only the files that GUIDE.md lists ---
# --- the commands and the code in GETTING_STARTED.md ---
.PHONY: test-getting-started
test: test-getting-started
test-getting-started: $(MB)/tasks-protected.elf
	python3 tests/getting_started.py

.PHONY: test-standalone test-signing test-library-tool
test: test-standalone test-signing test-library-tool
test-library-tool:
	python3 tests/library_test.py $(abspath $(CC))
test-signing: $(MB)/counter-v1.emod
	python3 tests/signing/sign_test.py $<
test-standalone: $(MB)/counter-v1.emod $(MBED)/include
	sh tests/standalone/build.sh $(B)/standalone
	sh tests/standalone/build.sh $(B)/standalone-command command
	sh tests/standalone/build.sh $(B)/standalone-none none
	sh tests/standalone/build.sh $(B)/standalone-custom custom
	@python3 -c "a, b = (open(f, 'rb').read()[:-64] for f in ('$(B)/standalone/counter.emod', '$<')); \
	  exit(0 if a == b else 'FAIL: build_module.py and the Makefile give different packages')"
	for s in "" -command -none -custom; do $(RUN) $(B)/standalone$$s/firmware.elf || exit 1; done
endif

-include $(wildcard $(MB)/*.d $(MB)/mbedtls/*.d)
