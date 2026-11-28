#!/bin/sh
# Dependency rule check for the firmware layers:
#   Devices/ may include only Devices/ and the C library;
#   App/     may include only App/, Devices/ and the C library.
# Neither may include stm32*, HAL, CMSIS, Core/ or Platform/ headers.
#
# Usage: check_deps.sh [firmware-dir]
set -u

root=${1:-firmware}
cc=${CC:-gcc}
status=0

fail() {
    echo "check-deps: $*" >&2
    status=1
}

for layer in App Devices; do
    [ -d "$root/$layer" ] || { echo "check-deps: no directory $root/$layer" >&2; exit 2; }
done

files=$(find "$root/App" "$root/Devices" -type f \( -name '*.c' -o -name '*.h' \) | sort)
[ -n "$files" ] || { echo "check-deps: no sources under $root" >&2; exit 2; }

# 1. Textual check. Also catches includes hidden behind #if.
forbidden='(^|/)stm32|(^|[/_])hal([_./]|conf)|(^|/)(cmsis|core_cm|main\.h|board\.h|platform\.h)|(^|/)(core|platform|drivers)/|\.\./'
for file in $files; do
    hits=$(grep -nE '^[[:space:]]*#[[:space:]]*include' "$file" | tr -d '\r')
    [ -n "$hits" ] || continue
    while IFS= read -r line; do
        header=$(printf '%s\n' "$line" |
            sed -nE 's/^[0-9]+:[[:space:]]*#[[:space:]]*include[[:space:]]*[<"]([^>"]+)[>"].*/\1/p')
        if [ -z "$header" ]; then
            fail "$file:${line%%:*}: computed #include is not allowed in this layer"
        elif printf '%s\n' "$header" | grep -qiE "$forbidden"; then
            fail "$file:${line%%:*}: forbidden include \"$header\""
        fi
    done <<LINES
$hits
LINES
done

# 2. Compiler check. Follows transitive includes: with only the allowed include
# paths, every project header a file reaches must lie in an allowed layer.
include_flags() {
    for dir in "$@"; do
        find "$dir" -type d | sed 's/^/-I/'
    done
}

check_layer() {
    layer=$1
    shift
    flags=$(include_flags "$@")
    for file in $(find "$root/$layer" -type f \( -name '*.c' -o -name '*.h' \) | sort); do
        # shellcheck disable=SC2086
        if ! deps=$($cc -MM -x c $flags "$file" 2>&1); then
            fail "$file: unresolved include"
            printf '%s\n' "$deps" >&2
            continue
        fi
        for dep in $(printf '%s\n' "$deps" | sed -e 's/^[^:]*://' -e 's/\\$//'); do
            allowed=0
            for dir in "$@"; do
                case $dep in "$dir"/*) allowed=1 ;; esac
            done
            [ "$allowed" -eq 1 ] || fail "$file: $layer/ must not depend on $dep"
        done
    done
}

check_layer Devices "$root/Devices"
check_layer App "$root/App" "$root/Devices"

[ "$status" -eq 0 ] && echo "check-deps: OK (App/ and Devices/ are free of HAL)"
exit "$status"
