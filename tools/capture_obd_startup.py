"""Capture one bounded USB-JTAG startup for an explicitly selected OBD board."""
import argparse
import time
from pathlib import Path

import serial
from esptool.reset import HardReset

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--port", required=True)
p.add_argument("--output", type=Path, required=True)
p.add_argument("--seconds", type=int, default=20)
a = p.parse_args()
if not 5 <= a.seconds <= 60:
    p.error("Capture must be bounded to 5..60 seconds")
with a.output.open("xb") as log:
    connection = serial.Serial()
    connection.port, connection.baudrate, connection.timeout = a.port, 115200, .2
    connection.dtr = connection.rts = False
    try:
        connection.open()
        HardReset(connection, uses_usb=True)()
        deadline = time.monotonic() + a.seconds
        while time.monotonic() < deadline:
            try:
                if not connection.is_open:
                    connection.open()
                data = connection.read(4096)
                log.write(data); log.flush()
                print(data.decode(errors="replace"), end="", flush=True)
            except serial.SerialException:
                connection.close()
                time.sleep(.3)
    finally:
        connection.close()
