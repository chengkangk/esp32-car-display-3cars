"""Back up the confirmed S3 V2 on COM4 in bounded, device-digest-checked blocks.

This helper never erases or writes device flash. It intentionally guards the
chip, flash size and MAC measured for this device on 2026-10-11.
Diagnostic only: the final successful whole-flash CLI command is recorded in
docs/s3-factory-backup.md and should be preferred for normal backups.
"""

raise SystemExit("This backup tool is bound to a historical device and is disabled. Identify the current 1.8 V2 and follow the verified backup workflow.")

import argparse
import hashlib
import json
from pathlib import Path

import esptool
from esptool.cmds import detect_flash_size
from esptool.loader import StubFlasher


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--resume", action="store_true")
    parser.add_argument("--stub-version", choices=("1", "2"), default="1")
    args = parser.parse_args()
    StubFlasher.set_stub_subdir(args.stub_version)
    backup_dir = Path(__file__).resolve().parents[1] / "backups" / "s3-v2-2026-10-11"
    backup_dir.mkdir(exist_ok=True)
    destination = backup_dir / "factory-flash-16mb.bin"
    partial = destination.with_suffix(".partial.bin")
    if destination.exists() or (partial.exists() and not args.resume):
        raise SystemExit("Backup or partial file exists; refusing to overwrite.")
    expected_mac = "44:bd:8d:78:c1:44"
    size = 16 * 1024 * 1024
    block_bytes = 64 * 1024
    offset = partial.stat().st_size if partial.exists() else 0
    if offset > size or offset % block_bytes:
        raise SystemExit("Partial backup has an invalid length; do not resume.")
    expected_prefix = hashlib.md5(partial.read_bytes()).hexdigest() if offset else None
    device_md5 = None
    failures = 0
    esp = None
    try:
        with partial.open("ab" if args.resume else "xb") as output:
            while offset < size:
                try:
                    esp = esptool.detect_chip(port="COM4", connect_mode="default-reset")
                    if esp.CHIP_NAME != "ESP32-S3":
                        raise SystemExit(f"Expected ESP32-S3, found {esp.CHIP_NAME}.")
                    mac = ":".join(f"{byte:02x}" for byte in esp.read_mac())
                    if mac != expected_mac:
                        raise SystemExit("Device identity changed; refusing to mix backups.")
                    esp = esp.run_stub()
                    esptool.attach_flash(esp)
                    if detect_flash_size(esp) != "16MB":
                        raise SystemExit("Flash size differs from the measured 16MB.")
                    if expected_prefix is not None:
                        if esp.flash_md5sum(0, offset).lower() != expected_prefix:
                            raise SystemExit("Device content differs from partial backup; refusing to resume.")
                        print(f"Verified existing {offset} bytes against device MD5", flush=True)
                        expected_prefix = None
                    for _ in range(4):
                        if offset >= size:
                            break
                        # esptool.read_flash compares each transfer with the
                        # digest returned by the running device stub.
                        data = esptool.read_flash(esp, offset, block_bytes, no_progress=True)
                        if data is None or len(data) != block_bytes:
                            raise RuntimeError(f"Incomplete block at {offset:#x}.")
                        output.write(data)
                        output.flush()
                        offset += block_bytes
                        failures = 0
                    print(f"Verified {offset}/{size} bytes ({offset * 100 // size}%)", flush=True)
                except esptool.util.FatalError as error:
                    failures += 1
                    print(f"Transfer interrupted at {offset:#x}: {error}", flush=True)
                    if failures >= 3:
                        raise
                finally:
                    if esp is not None:
                        if offset == size:
                            device_md5 = esp.flash_md5sum(0, size).lower()
                            local_md5 = hashlib.md5(partial.read_bytes()).hexdigest()
                            if device_md5 != local_md5:
                                raise RuntimeError("Whole-flash MD5 differs; partial file retained.")
                            print(f"Whole-flash MD5 verified: {device_md5}", flush=True)
                            esp.hard_reset()
                        esp._port.close()
                        esp = None
        if partial.stat().st_size != size:
            raise RuntimeError("Incomplete backup; partial file retained.")
        if device_md5 is None:
            raise RuntimeError("Whole-flash device MD5 was not verified; partial retained.")
        digest = hashlib.sha256(partial.read_bytes()).hexdigest()
        partial.rename(destination)
        destination.with_suffix(".sha256").write_text(
            f"{digest}  {destination.name}\n", encoding="ascii"
        )
        (backup_dir / "manifest.json").write_text(json.dumps({
            "date": "2026-10-11",
            "board": "ESP32-S3-Touch-AMOLED-1.8 V2",
            "chip": "ESP32-S3", "port": "COM4", "mac": expected_mac,
            "offset": 0, "size_bytes": size, "sha256": digest,
            "file": destination.name, "esptool_version": "5.3.1",
            "read_block_bytes": block_bytes, "device_digest_per_block": True,
            "stub_version": args.stub_version, "whole_device_md5": device_md5,
            "device_flash_written": False,
        }, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(f"Backup complete: {destination}", flush=True)
        print(f"SHA256: {digest}", flush=True)
    finally:
        if esp is not None:
            esp._port.close()


if __name__ == "__main__":
    main()
