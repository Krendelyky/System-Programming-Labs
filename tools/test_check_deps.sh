#!/bin/sh
# Proves that check_deps.sh accepts a clean tree and rejects each violation.
set -u

script=$(dirname "$0")/check_deps.sh
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
status=0

reset_tree() {
    rm -rf "$tmp/fw"
    mkdir -p "$tmp/fw/App" "$tmp/fw/Devices/bus" "$tmp/fw/Platform"
    echo '#include <stdint.h>' >"$tmp/fw/Devices/bus/bus.h"
    echo '#include "bus.h"' >"$tmp/fw/App/app.c"
    echo '#include <stdint.h>' >"$tmp/fw/Platform/board.h"
}

expect() {
    want=$1
    name=$2
    sh "$script" "$tmp/fw" >/dev/null 2>&1
    got=$?
    if { [ "$want" = pass ] && [ "$got" -ne 0 ]; } ||
        { [ "$want" = fail ] && [ "$got" -ne 1 ]; }; then
        echo "check-deps self-test FAILED: $name (exit $got)" >&2
        status=1
    fi
}

reset_tree
expect pass "clean tree"

for header in '"stm32f4xx_hal.h"' '<stm32f4xx.h>' '"stm32f4xx_hal_i2c.h"' '"main.h"' \
    '"core_cm4.h"' '"board.h"' '"../Platform/board.h"'; do
    for target in App/app.c Devices/bus/bus.h; do
        reset_tree
        echo "#include $header" >>"$tmp/fw/$target"
        expect fail "$target includes $header"
    done
done

reset_tree
printf '#if 0\n#include "stm32f4xx_hal.h"\n#endif\n' >>"$tmp/fw/App/app.c"
expect fail "include inside #if 0"

reset_tree
echo '#include "app.h"' >>"$tmp/fw/Devices/bus/bus.h"
echo '#include <stdint.h>' >"$tmp/fw/App/app.h"
expect fail "Devices includes App"

[ "$status" -eq 0 ] && echo "check-deps self-test: OK"
exit "$status"
