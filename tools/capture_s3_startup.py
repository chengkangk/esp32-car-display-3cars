"""Reset the S3 over USB and capture a bounded startup log."""
import argparse
import time
from pathlib import Path
import serial
from esptool.reset import HardReset

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--port', default='COM4')
p.add_argument('--output', type=Path, required=True)
a = p.parse_args()
s = serial.Serial()
s.port = a.port; s.baudrate = 115200; s.timeout = 0.2
s.dtr = s.rts = False
s.open()
try:
    HardReset(s, uses_usb=True)()
    deadline = time.monotonic() + 15
    with a.output.open('xb') as output:
        while time.monotonic() < deadline:
            try:
                data = s.read(4096)
                output.write(data); output.flush()
                print(data.decode(errors='replace'), end='', flush=True)
            except serial.SerialException:
                s.close()
                time.sleep(0.3)
                try:
                    s.open()
                except serial.SerialException:
                    pass
finally:
    s.close()
