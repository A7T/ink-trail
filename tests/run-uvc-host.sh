#!/usr/bin/env bash
# Actual UVC C module at fake RTOS/JPEG/USB boundaries; no physical FPS claim.
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
stubs=build-host/uvc-platform
mkdir -p "$stubs/freertos"
for header in esp_heap_caps.h esp_jpeg_enc.h esp_log.h esp_timer.h usb_device_uvc.h freertos/FreeRTOS.h freertos/task.h; do
    printf '#include "host_api.h"\n' > "$stubs/$header"
done
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -O1 -g \
    -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -I "$stubs" -I tests/uvc -I extras/ink_video/include -I main \
    tests/uvc/capture_test.c -o build-host/uvc-capture-test
# Firmware buffers intentionally live until reboot. LeakSanitizer's thread
# enumeration is also unavailable in ptrace-based workspaces; ASan/UBSan stay on.
printf '%s\n' 'HOST BOUNDARY TEST: RTOS/JPEG/USB are simulated; timing and heap values below are fixture values, not ESP32 measurements. ASan/UBSan enabled; leak enumeration disabled.'
ASAN_OPTIONS=detect_leaks=0 build-host/uvc-capture-test
for failure in 1 2 3 4 5 codec reserve usb; do
    ASAN_OPTIONS=detect_leaks=0 build-host/uvc-capture-test "$failure"
done
