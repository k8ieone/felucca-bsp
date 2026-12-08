#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Build the charger probe: examples/chargeprobe/build/chargeprobe.bin (see README.md for the package).
#   JIELI_TOOLCHAIN=~/.jieli/toolchain examples/chargeprobe/build.sh
set -e
TC="${JIELI_TOOLCHAIN:?JIELI_TOOLCHAIN must point at the JieLi Linux toolchain}"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$HERE/../.."
OUT="$HERE/build"
rm -rf "$OUT"; mkdir -p "$OUT"
CC="$TC/pi32v2/bin/clang -target pi32v2"
$CC -c "$ROOT/chip/crt0.S" -o "$OUT/crt0.o"
$CC -c "$ROOT/chip/fm1_vec.S" -o "$OUT/vec.o"
$CC -c "$ROOT/chip/fm1_isr.S" -o "$OUT/isr.o"
$CC -Os -ffunction-sections -fno-builtin -Wall -Wno-unused-function \
    -I"$ROOT/chip" -I"$ROOT/boards/fm1" -c "$HERE/chargeprobe.c" -o "$OUT/chargeprobe.o"
"$TC/pi32v2/bin/ld" --gc-sections -e _start -T "$HERE/app.ld" "$OUT/crt0.o" "$OUT/vec.o" "$OUT/isr.o" "$OUT/chargeprobe.o" \
    -o "$OUT/chargeprobe.elf"
"$TC/common/bin/objcopy" -O binary -j .text "$OUT/chargeprobe.elf" "$OUT/text.bin"
"$TC/common/bin/objcopy" -O binary -j .data "$OUT/chargeprobe.elf" "$OUT/data.bin"
"$TC/common/bin/objcopy" -O binary -j .ram_text "$OUT/chargeprobe.elf" "$OUT/rt.bin"
python3 - "$TC" "$OUT" "$OUT/chargeprobe.bin" <<'PY'
import re, subprocess, sys
tc, out, dest = sys.argv[1:]
syms = subprocess.run([f"{tc}/common/bin/objdump", "-t", f"{out}/chargeprobe.elf"], capture_output=True, text=True, check=True).stdout
load = int(re.search(r"^([0-9a-f]+) .*\s_data_load$", syms, re.M).group(1), 16)
rt_load = int(re.search(r"^([0-9a-f]+) .*\s_rt_load$", syms, re.M).group(1), 16)
start = int(re.search(r"^([0-9a-f]+) .*\s_start$", syms, re.M).group(1), 16)
assert start == 0x02000120, hex(start)
img = bytearray(open(f"{out}/text.bin", "rb").read())
data = open(f"{out}/data.bin", "rb").read()
rt = open(f"{out}/rt.bin", "rb").read()        # the flash driver, copied to RAM at start
for at, part in sorted([(rt_load, rt), (load, data)]):
    if part:
        assert at - 0x02000120 >= len(img), "sections overlap"
        img += b"\xff" * (at - 0x02000120 - len(img)) + part
img += b"\xff" * (-len(img) % 4)
open(dest, "wb").write(img)
print(f"{dest.rsplit('/', 1)[-1]}: {len(img)} bytes")
PY
