#!/bin/sh
# Memory report of a firmware build (LR3): sections, flash and RAM by component
# (LR4, needs python3), largest symbols in RAM and flash, largest stack frames
# from the -fstack-usage files.
#
#   sh tools/mem_report.sh [build dir] [rows]      (make memory runs it in Docker)
#
# Stack frames are per function; the real stack depth is a call chain of them
# and is measured on the board with the mem command (stack painting).
set -eu

build=${1:-firmware/build}
rows=${2:-15}
elf=$build/firmware.elf
tool=${PREFIX:-arm-none-eabi-}
tab=$(printf '\t')

[ -f "$elf" ] || { echo "mem_report: no $elf, run make build first" >&2; exit 2; }

echo "== sections, bytes"
"${tool}size" -A "$elf" |
    awk '$1 ~ /^\.(isr_vector|text|rodata|ARM|init_array|fini_array|data|bss|_user_heap_stack)$/ {
             printf "%-18s %8d\n", $1, $2 }'

echo "== by component, bytes (linker map)"
python3 "$(dirname "$0")/mem_components.py" "$build/firmware.map" \
    --src "$(dirname "$build")"

symbols() {
    "${tool}nm" --print-size --size-sort --reverse-sort --radix=d "$elf" |
        awk -v types="$1" 'NF == 4 && index(types, $3) { printf "%8d  %s\n", $2, $4 }' |
        head -n "$rows"
}

echo "== largest symbols in RAM (.data, .bss), bytes"
symbols "bBdD"

echo "== largest symbols in flash (code, constants), bytes"
symbols "tTrR"

echo "== largest stack frames, bytes (from *.su)"
find "$build" -name '*.su' -exec cat {} + |
    awk -F"$tab" '{ n = split($1, part, "/"); printf "%d\t%s\t%s\n", $2, $3, part[n] }' |
    sort -t "$tab" -k1,1nr | head -n "$rows" |
    awk -F"$tab" '{ printf "%8d  %-16s %s\n", $1, $2, $3 }'
