#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
obj=${1:-output/lpae16/probe}/arch/arm/mm/proc-v7.o
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cross=arm-linux-gnueabihf-
read -r start size < <("${cross}nm" -S "$obj" | awk '$4=="cpu_v7_set_pte_ext" {print $1,$2}')
"${cross}objcopy" -O binary -j .text "$obj" "$tmp/text"
cat > "$tmp/code.S" <<ASM
.syntax unified
.arm
.text
.global write_pte
.type write_pte,%function
write_pte:
.incbin "$tmp/text", 0x$start, 0x$size
.section .note.GNU-stack,"",%progbits
ASM
"${cross}gcc" -static -O2 -Wall experiments/test-pte.c "$tmp/code.S" -o "$tmp/test"
qemu-arm -cpu cortex-a15 "$tmp/test"
