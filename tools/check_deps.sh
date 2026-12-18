#!/bin/sh
# Dependency rule check for the firmware layers (docs/contracts.md, section 1):
#
#   Devices/<drv>/ may include: its own directory, Devices/common/,
#                               Platform/bus.h, the C library.
#   App/           may include: App/, Devices/, Platform/bus.h,
#                               Platform/board.h, Platform/metrics.h,
#                               Platform/experiments.h, the C library,
#                               qpc.h (LR5: QP/C, which reaches the FreeRTOS
#                               headers through its port).
#   Platform/      must not include anything from Devices/ or App/.
#
# HAL, CMSIS, main.h, board_config.h, bus_hal.h and the FreeRTOS headers are
# forbidden in App/ and Devices/: App/ sees the kernel only through the QP/C
# API (LR5 step 8: os.h is no longer allowed there), never by including a
# FreeRTOS header itself. board.h and os.h are forbidden in Devices/.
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

for layer in App Devices Platform; do
    [ -d "$root/$layer" ] || { echo "check-deps: no directory $root/$layer" >&2; exit 2; }
done

sources() {
    find "$@" -type f \( -name '*.c' -o -name '*.h' \) | sort
}

# Prints "<line>:<header>" for each #include of a file; "<line>:" for computed ones.
includes() {
    grep -nE '^[[:space:]]*#[[:space:]]*include' "$1" | tr -d '\r' |
        sed -E 's/^([0-9]+):[[:space:]]*#[[:space:]]*include[[:space:]]*([<"]([^>"]+)[>"])?.*/\1:\3/'
}

# 1. Textual check. Also catches includes hidden behind #if.
hal='(^|/)stm32|(^|[/_])hal([_./]|conf)|(^|/)(cmsis|core_cm|main\.h|board_config\.h|bus_hal\.h)|(^|/)(core|platform|drivers|middlewares)/|\.\./'
# FreeRTOS kernel headers (LR4): only Platform/ may use the kernel directly.
rtos='(^|/)(freertos|freertosconfig|task|queue|semphr|timers|event_groups|stream_buffer|message_buffer|portable|portmacro|croutine)\.h$'

text_check() {
    file=$1
    forbidden=$2
    includes "$file" | while IFS= read -r entry; do
        line=${entry%%:*}
        header=${entry#*:}
        if [ -z "$header" ]; then
            echo "$file:$line: computed #include is not allowed in this layer"
        elif printf '%s\n' "$header" | grep -qiE "$forbidden"; then
            echo "$file:$line: forbidden include \"$header\""
        fi
    done
}

report() {
    [ -z "$1" ] && return
    printf '%s\n' "$1" | sed 's/^/check-deps: /' >&2
    status=1
}

for file in $(sources "$root/App"); do
    report "$(text_check "$file" "$hal|$rtos|(^|/)os\.h$")"
done
for file in $(sources "$root/Devices"); do
    report "$(text_check "$file" "$hal|$rtos|(^|/)(board|os)\.h$")"
done

# Platform/ must not reach up: no header that lives in Devices/ or App/.
upper=$(sources "$root/Devices" "$root/App" | sed 's|.*/||' | grep '\.h$' | sort -u |
    sed 's/\./\\./g' | tr '\n' '|' | sed 's/|$//')
if [ -n "$upper" ]; then
    for file in $(sources "$root/Platform"); do
        report "$(text_check "$file" "(^|/)($upper)$|(^|/)(app|devices)/")"
    done
fi

# 2. Compiler check. Follows transitive includes: with the include paths a
# layer could use, every header a file reaches must be one it may depend on.
include_flags() {
    find "$root/App" "$root/Devices" "$root/Platform" -type d | sed 's/^/-I/'
}
flags=$(include_flags)

# LR5: qpc.h -> qp_port.h -> FreeRTOS.h -> FreeRTOSConfig.h. These are the only
# kernel files App/ may reach, and only through qpc.h (the textual check above
# still rejects a direct FreeRTOS include).
qp_allowed=""
for dir in Middlewares/qpc/include Middlewares/qpc/ports/freertos Middlewares/FreeRTOS/include \
    Middlewares/FreeRTOS/portable/GCC/ARM_CM4F; do
    if [ -d "$root/$dir" ]; then
        flags="$flags -I$root/$dir"
        qp_allowed="$qp_allowed $root/$dir"
    fi
done
if [ -f "$root/Core/Inc/FreeRTOSConfig.h" ]; then
    flags="$flags -idirafter $root/Core/Inc"
    qp_allowed="$qp_allowed $root/Core/Inc/FreeRTOSConfig.h"
fi

# check_file FILE ALLOWED... ; ALLOWED entries are directories or single files.
check_file() {
    file=$1
    shift
    # shellcheck disable=SC2086
    if ! deps=$($cc -MM -x c $flags "$file" 2>&1); then
        fail "$file: include does not compile without HAL"
        printf '%s\n' "$deps" >&2
        return
    fi
    for dep in $(printf '%s\n' "$deps" | sed -e 's/^[^:]*://' -e 's/\\$//'); do
        allowed=0
        for ok in "$@"; do
            case $dep in "$ok" | "$ok"/*) allowed=1 ;; esac
        done
        [ "$allowed" -eq 1 ] || fail "$file: must not depend on $dep"
    done
}

for file in $(sources "$root/Devices"); do
    own=$(dirname "$file")
    check_file "$file" "$own" "$root/Devices/common" "$root/Platform/bus.h"
done
for file in $(sources "$root/App"); do
    # shellcheck disable=SC2086
    check_file "$file" "$root/App" "$root/Devices" "$root/Platform/bus.h" "$root/Platform/board.h" \
        "$root/Platform/metrics.h" "$root/Platform/experiments.h" $qp_allowed
done

[ "$status" -eq 0 ] && echo "check-deps: OK (layer rules of docs/contracts.md hold)"
exit "$status"
