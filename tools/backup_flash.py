"""Read the measured 16 MiB C5 flash in bounded, digest-checked blocks.

Uses the installed esptool 5.3.1 API. This tool never writes device flash.
Enter download mode with BOOT + RST before running it.
"""

import argparse
import hashlib
from pathlib import Path

import esptool
from esptool.cmds import detect_flash_size


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM3")
    parser.add_argument("--reset", choices=("no-reset", "default-reset"), default="no-reset")
    parser.add_argument("--resume", action="store_true", help="Resume verified blocks in the partial file")
    args = parser.parse_args()
    backup_dir = Path(__file__).resolve().parents[1] / "backups"
    backup_dir.mkdir(exist_ok=True)
    destination = backup_dir / "factory-flash-2026-10-09.bin"
    partial = destination.with_suffix(".partial.bin")
    if destination.exists() or (partial.exists() and not args.resume):
        raise SystemExit("Backup or partial file already exists; inspect it before retrying.")
    size = 16 * 1024 * 1024
    block_size = 64 * 1024
    offset = partial.stat().st_size if partial.exists() else 0
    if offset > size or offset % block_size:
        raise SystemExit("Partial file has an invalid length; do not resume it.")
    expected_prefix = None
    if offset:
        with partial.open("rb") as existing:
            expected_prefix = existing.read(block_size)
    esp = None
    consecutive_failures = 0
    try:
        with partial.open("ab" if args.resume else "xb") as output:
            while offset < size:
                try:
                    esp = esptool.detect_chip(port=args.port, connect_mode=args.reset)
                    if esp.CHIP_NAME != "ESP32-C5":
                        raise SystemExit(f"Expected ESP32-C5, found {esp.CHIP_NAME}.")
                    esp = esp.run_stub()
                    esptool.attach_flash(esp)
                    if detect_flash_size(esp) != "16MB":
                        raise SystemExit("Expected the previously measured 16MB flash.")
                    if expected_prefix is not None:
                        prefix = esptool.read_flash(esp, 0, block_size, no_progress=True)
                        if prefix != expected_prefix:
                            raise SystemExit("Device content changed; refusing to resume.")
                        expected_prefix = None
                    # Keep each connection short; long transfers failed on this setup.
                    for _ in range(4):
                        if offset == size:
                            break
                        # esptool verifies each returned block against the device MD5.
                        data = esptool.read_flash(esp, offset, block_size, no_progress=True)
                        if data is None or len(data) != block_size:
                            raise RuntimeError(f"Incomplete block at {offset:#x}.")
                        output.write(data)
                        output.flush()
                        offset += block_size
                        consecutive_failures = 0
                        print(f"Verified {offset}/{size} bytes", flush=True)
                except esptool.util.FatalError as error:
                    consecutive_failures += 1
                    print(f"Read interrupted at {offset:#x}: {error}", flush=True)
                    if consecutive_failures >= 3:
                        raise
                finally:
                    if esp is not None:
                        esp._port.close()
                        esp = None
        if partial.stat().st_size != size:
            raise RuntimeError("Incomplete backup; partial file retained.")
        digest = hashlib.sha256()
        with partial.open("rb") as verified_file:
            while data := verified_file.read(block_size):
                digest.update(data)
        partial.rename(destination)
        destination.with_suffix(".sha256").write_text(
            f"{digest.hexdigest()}  {destination.name}\n", encoding="ascii"
        )
        print(f"Backup complete: {destination}", flush=True)
        print(f"SHA256: {digest.hexdigest()}", flush=True)
    finally:
        if esp is not None:
            esp._port.close()


if __name__ == "__main__":
    main()
