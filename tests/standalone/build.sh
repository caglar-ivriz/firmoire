#!/bin/sh
# Copyright 2026 Caglar Ivriz. SPDX-License-Identifier: Apache-2.0
# Builds a firmware with only what GUIDE.md lists under "In your own project".
# build.sh OUTPUT_DIRECTORY [ecdsa | command | none | custom]: who may install modules. command: ECDSA, but the key is only known to another program
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; cd "$1"
CC=$ROOT/third_party/toolchain/bin/arm-none-eabi-gcc
MBED=$ROOT/third_party/mbedtls
KEY=$ROOT/keys/test_private.pem
VERIFY=$ROOT/loader/verify
ECDSA="bignum bignum_core ecp ecp_curves ecdsa sha256 platform platform_util constant_time asn1parse asn1write"
SIZE=64
case "${2:-ecdsa}" in
    ecdsa) set -- --key "$KEY"; SOURCES="$VERIFY/digest.c $VERIFY/verify.c public_key.c"; FILES=$ECDSA ;;
    command) set -- --sign-command "openssl dgst -sha256 -sign '$KEY'"; SOURCES="$VERIFY/digest.c $VERIFY/verify.c public_key.c"; FILES=$ECDSA ;;
    none) set --; SOURCES="$VERIFY/none.c"; FILES= ;;
    custom) set -- --sign-command "python3 '$ROOT/tests/signing/hmac_sign.py'"; SIZE=32
        SOURCES="$VERIFY/digest.c $ROOT/tests/signing/hmac_check.c"; FILES="sha256 platform_util" ;;
esac
python3 "$ROOT/tools/build_module.py" -o counter.emod --id 1 --version 1 "$@" "$ROOT/modules/counter/counter.c"
python3 - <<'PY'
data = open("counter.emod", "rb").read()
end = 64 + int.from_bytes(data[16:20], "little") + 4 * int.from_bytes(data[36:40], "little")
signed = any(data[end:])
# What must be refused: another signature. Or, if the firmware does not ask for one, a damaged package
bad = bytearray(data)
bad[end + 5 if signed else 100] ^= 1
with open("package.h", "w") as f:
    for name, b in ("package", data), ("bad", bad):
        f.write(f"static const unsigned char {name}[] __attribute__((aligned(4))) = {{" + ",".join(map(str, b)) + "};\n")
PY
python3 "$ROOT/tools/pack.py" pubkeys firmoire_trusted_key public_key.c "$KEY" 2>/dev/null # it would warn about the test key
LIB=
for f in $FILES; do
    LIB="$LIB $MBED/library/$f.c"
done
HERE=$ROOT/tests/standalone
# shellcheck disable=SC2086
$CC -mcpu=cortex-m3 -mthumb -Os -g -std=gnu11 -Wall -ffunction-sections -fdata-sections \
    -I"$HERE" -I. -I"$ROOT/include" -I"$ROOT/loader/verify" -I"$MBED/include" '-DMBEDTLS_CONFIG_FILE="config.h"' \
    -DFIRMOIRE_SIGNATURE_SIZE=${SIZE}u "$HERE/main.c" "$ROOT/loader/loader.c" $SOURCES $LIB \
    --specs=nano.specs --specs=nosys.specs -nostartfiles -Wl,--gc-sections -Wl,--no-warn-rwx-segments \
    -Wl,--defsym=end=_heap_start -T "$ROOT/port/qemu_mps2/firmware.ld" -o firmware.elf 2>warnings.txt || { cat warnings.txt; exit 1; }
