#!/usr/bin/env bash
# Builds "Level-Up Reroll (standalone)/exefs/subsdk9" from src/.
# Needs devkitA64 + switch-tools; DEVKITPRO defaults to D:/devkitPro.
set -euo pipefail
cd "$(dirname "$0")"
DKP="${DEVKITPRO:-D:/devkitPro}"
BIN="$DKP/devkitA64/bin"
CXX="$BIN/aarch64-none-elf-g++"
OUT=build
MOD="Level-Up Reroll (standalone)"
mkdir -p "$OUT" "$MOD/exefs"

FLAGS=(-march=armv8-a -mtune=cortex-a57 -fPIC -fno-plt -O2 -std=gnu++20
  -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -fno-exceptions -fno-rtti
  -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fno-threadsafe-statics
  -mgeneral-regs-only -fvisibility=hidden -ffunction-sections -fdata-sections -Wall -Wextra)

"$CXX" "${FLAGS[@]}" -c src/loader.cpp -o "$OUT/loader.o"
"$CXX" -c src/crt0.s -o "$OUT/crt0.o"
"$CXX" -c src/plugin.s -o "$OUT/plugin.o"

"$CXX" -nostdlib -nostartfiles -Wl,-T,src/link.ld -Wl,-pie -Wl,--no-dynamic-linker \
  -Wl,-z,text -Wl,-z,now -Wl,--build-id=sha1 -Wl,-init=reroll_loader_init -Wl,--gc-sections \
  -Wl,-Map,"$OUT/loader.map" -o "$OUT/loader.elf" "$OUT/crt0.o" "$OUT/loader.o" "$OUT/plugin.o" -lgcc

"$DKP/tools/bin/elf2nso" "$OUT/loader.elf" "$MOD/exefs/subsdk9"
cp LICENSE-reroll_plugin.txt "$MOD/LICENSE-reroll_plugin.txt"
echo "built: $MOD/exefs/subsdk9"
