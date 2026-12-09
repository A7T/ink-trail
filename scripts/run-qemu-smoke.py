#!/usr/bin/env python3
"""Run the target diagnostic image in the Espressif ESP32-S3 QEMU machine.
The image is copied and padded to 4 MiB; the input file is never changed.
This checks Xtensa execution, game logic and RGB565 rendering, not physical I/O.
"""
import argparse
import os
import re
from pathlib import Path
import selectors
import shutil
import subprocess
import tempfile
import time


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, default=root / "dist/ink-trail-qemu-0x0.bin")
    parser.add_argument("--qemu", default="qemu-system-xtensa")
    parser.add_argument("--timeout", type=float, default=120)
    parser.add_argument("--log", type=Path, default=root / "build-qemu/smoke.txt")
    args = parser.parse_args()
    executable = shutil.which(args.qemu)
    if not executable:
        parser.error("Espressif qemu-system-xtensa is required in PATH (or use --qemu).")
    data = args.image.read_bytes()
    if not data or len(data) > 4 * 1024 * 1024:
        parser.error("Merged image must be nonempty and fit in 4 MiB.")
    args.log.parent.mkdir(parents=True, exist_ok=True)
    transcript = bytearray()
    succeeded = False
    with tempfile.TemporaryDirectory(prefix="ink-qemu-") as temporary:
        flash = Path(temporary) / "flash.bin"
        flash.write_bytes(data + b"\xff" * (4 * 1024 * 1024 - len(data)))
        command = [executable, "-machine", "esp32s3", "-nographic", "-no-reboot",
                   "-drive", f"file={flash},if=mtd,format=raw"]
        process = subprocess.Popen(command, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        selector = selectors.DefaultSelector()
        selector.register(process.stdout, selectors.EVENT_READ)
        deadline = time.monotonic() + args.timeout
        try:
            while time.monotonic() < deadline:
                events = selector.select(timeout=min(1, max(0, deadline-time.monotonic())))
                for key, _ in events:
                    chunk = os.read(key.fd, 65536)
                    if not chunk:
                        selector.unregister(key.fileobj)
                        break
                    transcript.extend(chunk)
                    print(chunk.decode("utf-8", errors="replace"), end="", flush=True)
                if b"INK FAIL:" in transcript or b"Guru Meditation" in transcript:
                    break
                if b"INK PASS:" in transcript and re.search(br"INK PERFORMANCE:[^\r\n]+\r?\n", transcript):
                    succeeded = True
                    break
                if process.poll() is not None:
                    break
        finally:
            selector.close()
            if process.poll() is None:
                process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            args.log.write_bytes(transcript)
    if not succeeded:
        raise SystemExit(f"QEMU smoke failed or timed out; see {args.log}")
    print(f"QEMU smoke passed; log: {args.log}")


if __name__ == "__main__":
    main()
