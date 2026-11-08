"""Reset the S3 over USB and capture startup evidence."""
import argparse
import re
import time
from pathlib import Path

import serial
from esptool.reset import HardReset


BOOT = re.compile(rb"Loaded app from partition at offset 0x([0-9a-fA-F]+)\b")
MATERIAL = re.compile(rb"Material ready: [1-9][0-9]* frames, [1-9][0-9]*x[1-9][0-9]*\s*$")
REQUIRED = {
    "app": {"boot", "app"},
    "sd": {"boot", "app", "sd"},
    "material": {"boot", "app", "sd", "material"},
    "qoi": {"boot", "app", "sd", "material", "qoi"},
}


class StartupEvidence:
    def __init__(self):
        self.pending = b""
        self.seen = set()

    def feed(self, data):
        *lines, self.pending = (self.pending + data).split(b"\n")
        for line in lines:
            if line.startswith((b"ESP-ROM:", b"rst:")):
                self.seen.clear()
            boot = BOOT.search(line)
            if boot:
                self.seen.clear()
                if int(boot[1], 16) == 0x200000:
                    self.seen.add("boot")
            if "boot" not in self.seen:
                continue
            if any(marker in line.lower() for marker in (
                    b"guru meditation", b"stack overflow", b"watchdog got triggered", b"abort()")):
                raise SystemExit(f"Startup fault: {line.decode(errors='replace')}")
            if b"Entering SD car app;" in line:
                self.seen.add("app")
            if b"SD mounted at /sdcard " in line:
                self.seen.add("sd")
            if MATERIAL.search(line):
                self.seen.add("material")
            if b"Using RGB565-preserving QOI companion" in line:
                self.seen.add("qoi")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM4")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--until", choices=REQUIRED,
                        help="Exit once this stage is ready, with a 15-second timeout")
    args = parser.parse_args()

    connection = serial.Serial()
    connection.port = args.port
    connection.baudrate = 115200
    connection.timeout = 0.2
    connection.dtr = connection.rts = False
    evidence = StartupEvidence() if args.until else None
    with args.output.open("xb") as output:
        connection.open()
        try:
            connection.reset_input_buffer()
            HardReset(connection, uses_usb=True)()
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                try:
                    data = connection.read(4096)
                except serial.SerialException:
                    connection.close()
                    time.sleep(0.3)
                    try:
                        connection.open()
                    except serial.SerialException:
                        pass
                    continue
                output.write(data)
                output.flush()
                print(data.decode(errors="replace"), end="", flush=True)
                if evidence is not None:
                    evidence.feed(data)
                    if REQUIRED[args.until] <= evidence.seen:
                        return
            if evidence is not None:
                missing = ", ".join(sorted(REQUIRED[args.until] - evidence.seen))
                raise SystemExit(f"Startup timed out waiting for {args.until}: missing {missing}")
        finally:
            connection.close()


if __name__ == "__main__":
    main()
