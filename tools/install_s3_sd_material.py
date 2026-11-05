"""Install the selected car pack to the board's SD card over local USB."""
raise SystemExit("SD installation is disabled pending review for the current 1.8 V2 deployment. See README.md.")
import argparse
import base64
import hashlib
import json
import re
import time
import zlib
from pathlib import Path

import serial
from material_config import load_material


class Installer:
    def __init__(self, port, log):
        self.connection = serial.Serial()
        self.connection.port = port
        self.connection.baudrate = 115200
        self.connection.timeout = 0.2
        self.connection.write_timeout = 10
        self.connection.dtr = self.connection.rts = False
        self.connection.open()
        self.log = log

    def command(self, command, operation, value=None, timeout=10, retry=False):
        for attempt in range(3 if retry else 1):
            self.connection.write((command + "\n").encode("ascii"))
            self.connection.flush()
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                line = self.connection.readline()
                if not line:
                    continue
                self.log.write(line)
                match = re.search(rb"CARUSB (OK|ERROR) ([A-Z_]+) (\d+)", line)
                if not match:
                    continue
                status, name, number = match.groups()
                if status == b"ERROR":
                    # DATA validation rejects a damaged USB line before any
                    # fwrite. Retry only if the board is still at this exact
                    # chunk's starting offset; write/offset errors stay fatal.
                    if (retry and operation == "DATA" and name == b"DATA" and
                            int(number) == int(command.split()[2]) and attempt < 2):
                        print(f"Retrying USB DATA at offset {int(number)} after validation rejection", flush=True)
                        break
                    raise RuntimeError(f"Device rejected operation: {line.decode(errors='replace').strip()}")
                if name.decode() == operation and (value is None or int(number) == value):
                    return int(number)
            if attempt == 2 or not retry:
                raise TimeoutError(f"No matching device acknowledgement for {operation}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM4")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--slot", type=int, help="1-based Car Display app index (requires multi-app firmware)")
    parser.add_argument("--prepared", type=Path, help="Prepared material directory instead of active-material.json")
    args = parser.parse_args()
    if args.slot is not None and not 1 <= args.slot <= 8:
        parser.error("slot must be 1..8")
    material = load_material()
    if args.prepared:
        material["output"] = args.prepared
    pack = material["output"] / "frames.carpack"
    data = pack.read_bytes()
    manifest = json.loads((material["output"] / "manifest.json").read_text())
    sha = hashlib.sha256(data).hexdigest()
    if sha != manifest["sha256"] or len(data) != manifest["bytes"]:
        raise SystemExit("Local material pack does not match its manifest")
    args.output.mkdir(parents=True, exist_ok=True)
    with (args.output / "usb-install.log").open("xb") as log:
        client = Installer(args.port, log)
        started = time.monotonic()
        try:
            client.command("CARUSB PING", "PING")
            client.command("CARUSB HOME", "HOME", timeout=15)
            if args.slot is not None:
                client.command(f"CARUSB SELECT {args.slot}", "SELECT", args.slot)
            client.command(f"CARUSB BEGIN {len(data)} {zlib.crc32(data):08x}", "BEGIN", 0, timeout=20)
            last_report = 0
            for offset in range(0, len(data), 8192):
                chunk = data[offset:offset + 8192]
                command = f"CARUSB DATA {offset} {zlib.crc32(chunk):08x} {base64.b64encode(chunk).decode()}"
                client.command(command, "DATA", offset + len(chunk), retry=True)
                elapsed = time.monotonic() - started
                if elapsed - last_report >= 10:
                    done = offset + len(chunk)
                    print(f"SD 安装进度 {done / len(data):.1%}，{done:,}/{len(data):,} 字节，{elapsed:.1f} 秒", flush=True)
                    last_report = elapsed
            print("传输完成，开发板正在读取 SD 临时文件并校验；请保留 USB 连接", flush=True)
            client.command("CARUSB END", "END", len(data), timeout=180)
            result = {"port": args.port, "material_id": manifest["material_id"],
                      "sd_path": "/cars/frames.carpack" if args.slot in (None, 1) else f"/cars/{args.slot}/frames.carpack", "bytes": len(data),
                      "frame_count": manifest["frame_count"], "sha256": sha,
                      "crc32": f"{zlib.crc32(data):08x}",
                      "device_readback_crc_verified": True,
                      "device_pack_payload_verified": True,
                      "elapsed_seconds": round(time.monotonic() - started, 2)}
            (args.output / "install.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
            print(json.dumps(result, indent=2), flush=True)
        except Exception:
            try:
                client.command("CARUSB ABORT", "ABORT", timeout=3)
            except Exception:
                pass
            raise
        finally:
            client.connection.close()


if __name__ == "__main__":
    main()
