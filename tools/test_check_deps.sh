#!/bin/sh
# Proves that check_deps.sh accepts a clean tree and rejects each violation.
set -u

script=$(dirname "$0")/check_deps.sh
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
status=0

# Smallest tree that follows every rule.
reset_tree() {
    rm -rf "$tmp/fw"
    mkdir -p "$tmp/fw/App" "$tmp/fw/Devices/drv" "$tmp/fw/Devices/other" \
        "$tmp/fw/Devices/common" "$tmp/fw/Platform"
    echo '#include <stdint.h>' >"$tmp/fw/Platform/bus.h"
    echo '#include "bus.h"' >"$tmp/fw/Platform/board.h"
    echo '#include <stdbool.h>' >"$tmp/fw/Platform/os.h"
    echo '#include "main.h"' >"$tmp/fw/Platform/board_config.h"
    printf '#include "board.h"\n#include "board_config.h"\n' >"$tmp/fw/Platform/board.c"
    echo '#include <stdint.h>' >"$tmp/fw/Devices/common/util.h"
    printf '#include "bus.h"\n#include "util.h"\n' >"$tmp/fw/Devices/drv/drv.h"
    echo '#include "drv.h"' >"$tmp/fw/Devices/drv/drv.c"
    echo '#include "bus.h"' >"$tmp/fw/Devices/other/other.h"
    echo '#include "board.h"' >"$tmp/fw/Platform/metrics.h"
    printf '#include "board.h"\n#include "drv.h"\n#include "metrics.h"\n#include "other.h"\n' \
        >"$tmp/fw/App/app.c"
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
    '"core_cm4.h"' '"board_config.h"' '"bus_hal.h"' '"../Platform/board.h"'; do
    for target in App/app.c Devices/drv/drv.h; do
        reset_tree
        echo "#include $header" >>"$tmp/fw/$target"
        expect fail "$target includes $header"
    done
done

reset_tree
echo '#include "board.h"' >>"$tmp/fw/Devices/drv/drv.c"
expect fail "Devices includes board.h"

# LR4: the kernel is reached through os.h only, and only from App/.
for header in '"FreeRTOS.h"' '"task.h"' '"queue.h"' '"semphr.h"' '"stream_buffer.h"' \
    '"FreeRTOSConfig.h"'; do
    for target in App/app.c Devices/drv/drv.h; do
        reset_tree
        echo "#include $header" >>"$tmp/fw/$target"
        expect fail "$target includes $header"
    done
done

reset_tree
echo '#include "os.h"' >>"$tmp/fw/Devices/drv/drv.c"
expect fail "Devices includes os.h"

# LR5 step 8: App/ reaches the kernel through QP/C only, os.h is gone from it.
reset_tree
echo '#include "os.h"' >>"$tmp/fw/App/app.c"
expect fail "App includes os.h"

reset_tree
echo '#include "os.h"' >>"$tmp/fw/Platform/metrics.h"
expect fail "App reaches os.h through a Platform header"

reset_tree
echo '#include "other.h"' >>"$tmp/fw/Devices/drv/drv.c"
expect fail "driver includes another driver"

reset_tree
printf '#if 0\n#include "stm32f4xx_hal.h"\n#endif\n' >>"$tmp/fw/App/app.c"
expect fail "include inside #if 0"

reset_tree
echo '#include HEADER' >>"$tmp/fw/App/app.c"
expect fail "computed include"

reset_tree
echo '#include "app.h"' >>"$tmp/fw/Devices/drv/drv.h"
echo '#include <stdint.h>' >"$tmp/fw/App/app.h"
expect fail "Devices includes App"

reset_tree
echo '#include "drv.h"' >>"$tmp/fw/Platform/board.c"
expect fail "Platform includes Devices"

[ "$status" -eq 0 ] && echo "check-deps self-test: OK"
exit "$status"
