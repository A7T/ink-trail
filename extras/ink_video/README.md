# Optional UVC output

The board keeps its native 240 × 135 LCD composition. UVC captures a completed
RGB565 LCD frame, enlarges its active area to 320 × 180, adds 30 black rows above
and below, and software-encodes JPEG at quality 54. The one advertised mode is
**320 × 240 MJPEG, target 8 fps**. Neither this target nor the 20 fps LCD target is
a measured hardware result.

## Reproducible build

Load ESP-IDF 5.5.6, then run `idf.py -B build-uvc -DINK_TRAIL_UVC=ON build` from
the repository root. The pinned dependency versions are in `dependencies.uvc.lock`.
No manual component editing is needed.

The upstream `usb_device_uvc 1.3.1` single-size MJPEG macro advertises a continuous
frame-rate range even when the application implements one rate. After dependency
resolution, CMake runs `scripts/configure-uvc-descriptor.py`. It checks the upstream
version and two SHA-256 hashes, copies the descriptor translation unit and header
into the build directory, and changes only the maximum frame interval to match
the default/minimum interval. CMake compiles that private translation unit in
place of the original. The managed component remains byte-identical, including
its license and content manifest. Reconfiguration is idempotent; a different
upstream file fails clearly instead of silently modifying an unknown version.

Old custom `sdkconfig.uvc` files with multi-size or other modes are rejected by
CMake. Regenerate that profile or explicitly select the supported mode.

Inspect the linked descriptor with:

```sh
python scripts/verify-uvc-descriptor.py --output build-uvc/descriptor.json
```

## Capture and buffer ownership

LCD/game buffers and task stacks are allocated before optional UVC initialization.
The publisher remains inactive until initialization succeeds and the host opens
the stream. Completed LCD pixels are copied into one PSRAM capture slot when its
125 ms capture clock is due. This clock is preserved against the LCD's 50 ms
cadence; rounding each capture to "now plus 125 ms" would produce only 6.67 fps.

The capture slot has EMPTY, COPYING, READY and READING states. Only ownership and
metadata change under the spinlock. The 64,800-byte copy and all pixel loops run
outside it. LCD never waits for the encoder. The worker scales the protected slot
into its own QVGA input buffer, releases the slot, then encodes. A busy capture
slot is skipped; an unconsumed READY capture may be replaced with a newer frame.
There is no additional game render or copied `InkGame` queue.

Two JPEG slots retain the ready/borrowed distinction. USB never borrows a slot
being encoded, and the encoder never writes a borrowed slot. Generation counters
discard old captures or encoded frames across host stop/start events. A slow
encoder drops work instead of replaying a backlog.

Explicit additional buffers are **316,704 B PSRAM** and a **49,152 B internal
transfer buffer**. JPEG, TinyUSB and UVC task stacks are 8 KiB, 4 KiB and 4 KiB.
Thus identified extra internal buffers/stacks total **65,536 B** before codec,
control objects and allocator overhead. No game-state queue remains. Including
the LCD frame, explicit PSRAM pixel buffers total **381,504 B**.

Allocation/codec failure disables UVC and releases its allocations. The LCD game
continues. A low internal-memory reserve also disables optional UVC before driver
initialization. If a partially initialized USB driver might still hold pointers,
capture is disabled and backing memory is retained until reboot to prevent a
use-after-free.

## Diagnostics and verification boundary

Active-stream logs report captures, encodes, handed-out frames, replaced captures,
busy skips, dropped encodes, largest encoded JPEG, copy/scale/encoding times,
internal free/minimum/largest heap block and JPEG task stack high-water mark.
"Handed" counts driver frame callbacks, not successful host reception.

This profile sends diagnostics to the configured UART0 console at 115200 baud;
it does not add a USB CDC serial interface to the UVC device. Opening the camera
therefore does not also open a log console on that same USB device.

`tests/run-uvc-host.sh` compiles this actual C module with simulated RTOS/USB/JPEG
boundaries under AddressSanitizer and UndefinedBehaviorSanitizer. It checks
coherent copied pixels, black bars/scaling, restart during capture and encoding,
retained USB loans, rejected oversized JPEG results, unsupported modes, and early
allocation/codec/reserve/USB failure paths. Its accelerated timing and heap values
are fixtures, not ESP32 measurements. Leak enumeration is disabled because firmware
buffers persist until reboot and ptrace-based workspaces cannot enumerate threads
for LeakSanitizer; early allocation cleanup is checked explicitly.

Physical USB enumeration, Mac/other host continuous capture, actual LCD/UVC frame
rates and minimum real heap still require this board. The FS isochronous endpoint
is 512 B per 1 ms. The 48 KiB × 8 fps payload cap is 393,216 B/s before packet
headers, not a measurement of actual game JPEG size or delivered frame rate.
