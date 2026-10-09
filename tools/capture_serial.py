"""Capture a bounded COM3 session without changing BOOT or reset signals."""

import argparse
import time
from pathlib import Path

import serial


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM3")
    parser.add_argument("--seconds", type=int, default=35)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--reconnect", action="store_true", help="Reopen after a manual RST disconnect, within the original time limit")
    args = parser.parse_args()
    if not 1 <= args.seconds <= 60:
        parser.error("seconds must be between 1 and 60")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    connection = serial.Serial()
    connection.port = args.port
    connection.baudrate = 115200
    connection.timeout = 0.5
    connection.dtr = False
    connection.rts = False
    connection.open()
    print(f"Reading {args.port} for {args.seconds}s; output={args.output}", flush=True)
    try:
        deadline = time.monotonic() + args.seconds
        with args.output.open("xb") as output:
            while time.monotonic() < deadline:
                try:
                    data = connection.read(4096)
                except serial.SerialException:
                    if not args.reconnect:
                        raise
                    connection.close()
                    print("USB serial disconnected; waiting to reopen without reset signals", flush=True)
                    while time.monotonic() < deadline:
                        try:
                            connection.open()
                            break
                        except serial.SerialException:
                            time.sleep(0.2)
                    if not connection.is_open:
                        break
                    continue
                if data:
                    output.write(data)
                    output.flush()
                    print(data.decode("utf-8", errors="replace"), end="", flush=True)
    finally:
        connection.close()


if __name__ == "__main__":
    main()
