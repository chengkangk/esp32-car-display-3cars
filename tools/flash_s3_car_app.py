"""Flash only the Car Display app after validating the device's live partition table."""
import argparse
import hashlib
import inspect
import io
import json
import re
import struct
from pathlib import Path

import esptool
from esptool.cmds import detect_flash_size
from esptool.loader import StubFlasher


BOARD = "ESP32-S3-Touch-AMOLED-1.8 V2"
CHIP = "ESP32-S3"
FLASH_SIZE = 0x1000000
PARTITION_TABLE_OFFSET = 0x8000
SECTOR_SIZE = 0x1000
APP_OFFSET = 0x200000
APP_LIMIT = 0x680000
PARTITION_ENTRY = struct.Struct("<2sBBII16sI")
TABLE_END = b"\xff" * PARTITION_ENTRY.size
TABLE_MD5_PREFIX = b"\xeb\xeb" + b"\xff" * 14


def validate_partition_table(table, erase_end):
    if len(table) != SECTOR_SIZE:
        raise ValueError("Incomplete live partition table")
    entries = []
    labels = set()
    md5_seen = False
    for index in range(0, 0xc00, PARTITION_ENTRY.size):
        entry = table[index:index + PARTITION_ENTRY.size]
        if entry == TABLE_END:
            if any(byte != 0xff for byte in table[index:0xc00]):
                raise ValueError("Data after live partition table terminator")
            break
        if not md5_seen and entry.startswith(TABLE_MD5_PREFIX):
            if entry[16:] != hashlib.md5(table[:index]).digest():
                raise ValueError("Live partition table checksum mismatch")
            md5_seen = True
            continue
        magic, kind, subtype, offset, size, label, flags = PARTITION_ENTRY.unpack(entry)
        alignment = 0x10000 if kind == 0 else SECTOR_SIZE
        if (md5_seen or magic != b"\xaa\x50" or offset % alignment or
                offset < PARTITION_TABLE_OFFSET + SECTOR_SIZE or not size or offset + size > FLASH_SIZE):
            raise ValueError("Invalid live partition table entry")
        label = label.rstrip(b"\0").decode("ascii")
        if not label or label in labels:
            raise ValueError("Invalid or duplicate live partition label")
        labels.add(label)
        entries.append({"name": label, "type": kind, "subtype": subtype,
                        "offset": offset, "size": size, "flags": flags})
    else:
        raise ValueError("Missing live partition table terminator")

    previous_end = PARTITION_TABLE_OFFSET + SECTOR_SIZE
    for entry in sorted(entries, key=lambda entry: entry["offset"]):
        if entry["offset"] < previous_end:
            raise ValueError("Overlapping live partitions")
        previous_end = entry["offset"] + entry["size"]

    factories = [entry for entry in entries if (entry["type"], entry["subtype"]) == (0, 0)]
    if len(factories) != 1:
        raise ValueError("Expected exactly one factory app partition")
    factory = factories[0]
    if (factory["offset"] != APP_OFFSET or factory["flags"] != 0 or
            erase_end > factory["offset"] + factory["size"]):
        raise ValueError("Application erase range does not fit an unflagged factory partition at 0x200000")
    return factory


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sd-app-only", action="store_true", required=True, help="Update only the app")
    parser.add_argument("--output-dir", type=Path, help="Keep this flash's independent logs and manifest here")
    parser.add_argument("--image", type=Path, help="Application image, relative to the repository unless absolute")
    parser.add_argument("--port", required=True)
    parser.add_argument("--expected-mac", required=True, help="Target MAC from live identification")
    args = parser.parse_args()
    expected_mac = args.expected_mac.lower()
    if not re.fullmatch(r"(?:[0-9a-f]{2}:){5}[0-9a-f]{2}", expected_mac):
        parser.error("Invalid target MAC")

    root = Path(__file__).resolve().parents[1]
    path = (args.image if args.image is not None else root / "build-s3-app/s3_car_app.bin").resolve()
    data = path.read_bytes()
    if not data or len(data) > APP_LIMIT:
        raise SystemExit(f"Invalid image length for {path}")
    erase_size = (len(data) + SECTOR_SIZE - 1) // SECTOR_SIZE * SECTOR_SIZE
    erase_end = APP_OFFSET + erase_size
    preserved = [(0, APP_OFFSET), (erase_end, FLASH_SIZE - erase_end)]
    artifacts = args.output_dir or root / "artifacts/s3-sd-720-2026-10-11"
    artifacts.mkdir(parents=True, exist_ok=True)

    StubFlasher.set_stub_subdir("1")
    esp = None
    try:
        esp = esptool.detect_chip(port=args.port, connect_mode="default-reset")
        mac = ":".join(f"{byte:02x}" for byte in esp.read_mac())
        if esp.CHIP_NAME != CHIP or mac != expected_mac:
            raise SystemExit("Unexpected chip or device MAC; refusing to flash")
        esp = esp.run_stub()
        detected_flash_size = detect_flash_size(esp)
        if detected_flash_size not in ("16MB", FLASH_SIZE, FLASH_SIZE - 1):
            raise SystemExit("Unexpected flash capacity; refusing to flash")
        esp.change_baud(921600)
        table = esp.read_flash(PARTITION_TABLE_OFFSET, SECTOR_SIZE)
        try:
            factory = validate_partition_table(table, erase_end)
        except ValueError as exc:
            raise SystemExit(f"{exc}; refusing to flash") from exc
        before_hashes = [esp.flash_md5sum(offset, size).lower() for offset, size in preserved]
        with io.BytesIO(data) as image:
            image.name = str(path)
            write_args = argparse.Namespace(
                addr_filename=[(APP_OFFSET, image)], flash_size="16MB", flash_mode="dio",
                flash_freq="80m", compress=True, no_compress=False, no_stub=False,
                erase_all=False, force=False, encrypt=False,
                encrypt_files=None, ignore_flash_encryption_efuse_setting=False,
            )
            # esptool 4.x accepts a CLI namespace; 5.x takes addr_data and options.
            if "addr_data" in inspect.signature(esptool.write_flash).parameters:
                esptool.write_flash(
                    esp, write_args.addr_filename, flash_size=write_args.flash_size,
                    flash_mode=write_args.flash_mode, flash_freq=write_args.flash_freq,
                    compress=write_args.compress, no_compress=write_args.no_compress,
                    erase_all=write_args.erase_all, force=write_args.force,
                    encrypt=write_args.encrypt, encrypt_files=write_args.encrypt_files,
                    ignore_flash_enc_efuse=write_args.ignore_flash_encryption_efuse_setting,
                )
            else:
                esptool.write_flash(esp, write_args)
        after_hashes = [esp.flash_md5sum(offset, size).lower() for offset, size in preserved]
        if after_hashes != before_hashes:
            raise RuntimeError("Flash outside the application erase range changed")

        manifest = {
            "board": BOARD, "port": args.port, "expected_mac": expected_mac, "live_mac": mac,
            "images": [{"offset": hex(APP_OFFSET), "path": str(path), "bytes": len(data),
                        "sha256": hashlib.sha256(data).hexdigest()}],
            "factory_partition": factory, "partition_table_md5": hashlib.md5(table).hexdigest(),
            "partition_layout_verified": True,
            "erase_range": {"offset": hex(APP_OFFSET), "bytes": erase_size},
            "write_md5_verified": True, "preserved_regions_unchanged": True,
            "sd_app_only": True, "whole_flash_erase": False,
            "esptool_version": esptool.__version__, "stub_version": "1",
            "preserved_regions": [
                {"offset": hex(offset), "bytes": size, "md5": digest}
                for (offset, size), digest in zip(preserved, before_hashes)
            ],
        }
        (artifacts / "flash.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        print("Flash verified; regions outside the application erase range unchanged", flush=True)
        esp.hard_reset()
    finally:
        if esp is not None:
            esp._port.close()


if __name__ == "__main__":
    main()
