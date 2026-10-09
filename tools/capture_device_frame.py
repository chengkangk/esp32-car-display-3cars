"""Export the firmware's displayed RGB565 snapshot over USB, with CRC validation."""
import json
import re
import time
import zlib
import sys
from pathlib import Path
import serial

root = Path(__file__).resolve().parents[1]
command = b"S\n" if len(sys.argv) > 1 and sys.argv[1] == "S" else b"D\n"
output = root / ("backups/device-frame-spi" if command == b"S\n" else "backups/device-frame")
output.mkdir(parents=True, exist_ok=True)
connection = serial.Serial()
connection.port = "COM3"
connection.baudrate = 115200
connection.timeout = 0.5
connection.dtr = connection.rts = False
connection.open()
metadata = None
payload = None
spans = set()
deadline = time.monotonic() + 45

def received_lines(connection, log, deadline):
    pending = bytearray()
    retry_at = time.monotonic() + 3
    while time.monotonic() < deadline:
        if metadata is None and time.monotonic() >= retry_at:
            connection.write(command)
            retry_at = time.monotonic() + 3
        chunk = connection.read(min(8192, max(1, connection.in_waiting)))
        log.write(chunk)
        log.flush()
        pending.extend(chunk)
        while b"\n" in pending:
            line, _, rest = pending.partition(b"\n")
            pending = bytearray(rest)
            yield bytes(line)

try:
    connection.reset_input_buffer()
    connection.write(command)
    print("Requested device RGB565 snapshot; waiting for CRC-verified export", flush=True)
    with (output / "capture.log").open("wb") as log:
        for line in received_lines(connection, log, deadline):
            header = re.search(rb"CAR_DUMP_BEGIN frame=(\d+) width=(\d+) height=(\d+) size=(\d+) crc=([0-9a-f]+)", line)
            if header:
                frame, width, height, size = map(int, header.groups()[:4])
                if size != width * height * 2 or size > 280 * 240 * 2:
                    raise ValueError("Invalid dump dimensions")
                metadata = dict(frame=frame, width=width, height=height, size=size, crc=int(header[5], 16))
                payload = bytearray(size)
            record = re.search(rb"CARPIX:([0-9a-f]{6}):([0-9a-f]+)", line)
            if record and payload is not None:
                offset = int(record[1], 16)
                data = bytes.fromhex(record[2].decode())
                if offset % 64 or len(data) != min(64, len(payload) - offset) or offset >= len(payload):
                    raise ValueError("Invalid dump span")
                payload[offset:offset + len(data)] = data
                spans.add(offset)
            if b"CAR_DUMP_END" in line:
                if payload is None or len(spans) != (len(payload) + 63) // 64 or zlib.crc32(payload) != metadata["crc"]:
                    raise ValueError("Incomplete or corrupt device snapshot")
                (output / "pixels.rgb565").write_bytes(payload)
                (output / "metadata.json").write_text(json.dumps(metadata, indent=2) + "\n")
                print(json.dumps(metadata), flush=True)
                break
        else:
            raise TimeoutError("No complete device snapshot received")
finally:
    connection.close()
