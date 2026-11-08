"""Flash only the Car Display app after checking the S3 V2 flash layout."""
import hashlib
import argparse
from contextlib import ExitStack
import inspect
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
PARTITION_TABLE_SIZE = 0x1000
APP_OFFSET = 0x200000
APP_LIMIT = 0x680000
STORAGE = {"type": 1, "subtype": 0x82, "offset": 0xa00000, "size": 0x600000}


def hex_digest(value, length):
    return isinstance(value, str) and re.fullmatch(rf"[0-9a-f]{{{length}}}", value) is not None


def validate_baseline(baseline):
    if (not isinstance(baseline, dict) or baseline.get("schema_version") != 1 or baseline.get("board") != BOARD or
            baseline.get("chip") != CHIP or baseline.get("flash_size") != FLASH_SIZE or
            not hex_digest(baseline.get("partition_table_md5"), 32) or
            not hex_digest(baseline.get("manufacturer_storage_md5"), 32) or
            not hex_digest(baseline.get("source_backup_sha256"), 64)):
        raise SystemExit("Invalid S3 V2 flash baseline")
    factory = baseline.get("factory_partition")
    if (not isinstance(factory, dict) or factory.get("type") != 0 or factory.get("subtype") != 0 or
            factory.get("offset") != APP_OFFSET or not isinstance(factory.get("size"), int) or
            not APP_LIMIT <= factory["size"] <= STORAGE["offset"] - APP_OFFSET or
            baseline.get("storage_partition") != STORAGE):
        raise SystemExit("Factory partition layout is incompatible with app-only flashing")


def baseline_from_backup(manifest_path):
    record = json.loads(manifest_path.read_text(encoding="utf-8"))
    scope = record.get("backup_scope", "device")
    if (scope not in ("device", "supplier") or record.get("board") != BOARD or
            record.get("chip") != CHIP or record.get("flash_size") != FLASH_SIZE or
            record.get("whole_flash_verified") is not True or
            not hex_digest(record.get("local_md5"), 32) or record["local_md5"] != record.get("device_md5")):
        raise SystemExit("Unverified or incompatible backup manifest")
    backup_dir = manifest_path.resolve().parent
    backup = (backup_dir / record["backup"]).resolve()
    if not backup.is_relative_to(backup_dir):
        raise SystemExit("Backup path escapes its manifest directory")
    data = backup.read_bytes()
    backup_sha = hashlib.sha256(data).hexdigest()
    if (len(data) != FLASH_SIZE or backup_sha != record["sha256"] or
            hashlib.md5(data).hexdigest() != record["local_md5"]):
        raise SystemExit("Factory backup verification failed")
    table = data[PARTITION_TABLE_OFFSET:PARTITION_TABLE_OFFSET + PARTITION_TABLE_SIZE]
    partitions = {}
    for position in range(0, 0xc00, 32):
        magic, kind, subtype, offset, size, label, _ = struct.unpack_from("<HBBII16sI", table, position)
        if magic != 0x50aa:
            break
        partitions[label.rstrip(b"\0").decode("ascii")] = {
            "type": kind, "subtype": subtype, "offset": offset, "size": size}
    baseline = {
        "schema_version": 1, "board": BOARD, "chip": CHIP, "flash_size": FLASH_SIZE,
        "source_mac": record["mac"].lower(), "source_backup_sha256": backup_sha,
        "factory_partition": partitions.get("factory"), "storage_partition": partitions.get("storage"),
        "partition_table_md5": hashlib.md5(table).hexdigest(),
        "manufacturer_storage_md5": hashlib.md5(data[STORAGE["offset"]:]).hexdigest(),
    }
    validate_baseline(baseline)
    return baseline, scope, backup


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sd-app-only", action="store_true", help="Update only the app; retain the existing partition table and all other data")
    parser.add_argument("--output-dir", type=Path, help="Keep this flash's independent logs and manifest here")
    parser.add_argument("--port", default="COM4")
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--supplier-baseline", type=Path, help="Supplier flash baseline JSON")
    source.add_argument("--backup-manifest", type=Path, help="Verified supplier or device backup manifest")
    parser.add_argument("--export-supplier-baseline", type=Path, help="Export a baseline from --backup-manifest without connecting to a device")
    parser.add_argument("--expected-mac", help="Target's live MAC, required when using a supplier baseline or backup")
    args = parser.parse_args()
    evidence = {}
    if args.supplier_baseline is not None:
        baseline = json.loads(args.supplier_baseline.read_text(encoding="utf-8"))
        validate_baseline(baseline)
        scope = "supplier"
        evidence["supplier_baseline"] = str(args.supplier_baseline.resolve())
    else:
        baseline, scope, backup = baseline_from_backup(args.backup_manifest)
        evidence.update(factory_backup=str(backup), factory_backup_verified=True,
                        factory_backup_sha256=baseline["source_backup_sha256"])
    source_mac = baseline.get("source_mac", "")
    if not isinstance(source_mac, str) or not re.fullmatch(r"(?:[0-9a-f]{2}:){5}[0-9a-f]{2}", source_mac):
        parser.error("Invalid baseline source MAC")
    if args.export_supplier_baseline is not None:
        if args.backup_manifest is None or scope != "supplier" or args.sd_app_only:
            parser.error("--export-supplier-baseline requires a supplier --backup-manifest without --sd-app-only")
        with args.export_supplier_baseline.open("x", encoding="utf-8") as output:
            json.dump(baseline, output, indent=2)
            output.write("\n")
        return
    if not args.sd_app_only:
        parser.error("This repository requires --sd-app-only")
    root = Path(__file__).resolve().parents[1]
    build = root / "build-s3-app"
    artifacts = root / "artifacts/s3-sd-720-2026-10-11"
    if args.output_dir:
        artifacts = args.output_dir.resolve()
    artifacts.mkdir(parents=True, exist_ok=True)
    expected_mac = args.expected_mac.lower() if args.expected_mac else source_mac
    if scope == "supplier" and not args.expected_mac:
        parser.error("A supplier baseline requires --expected-mac from live identification")
    if scope == "device" and expected_mac != source_mac:
        parser.error("The target MAC differs from the device backup MAC")
    if not re.fullmatch(r"(?:[0-9a-f]{2}:){5}[0-9a-f]{2}", expected_mac):
        parser.error("Invalid target MAC")
    inputs = [(APP_OFFSET, build / "s3_car_app.bin", APP_LIMIT)]
    manifest = {"board": BOARD, "port": args.port,
                "expected_mac": expected_mac, "images": [],
                "backup_scope": scope, "backup_source_mac": source_mac,
                "source_backup_sha256": baseline["source_backup_sha256"],
                "whole_flash_erase": False, **evidence}
    for offset, path, capacity in inputs:
        data = path.read_bytes()
        if not data or len(data) > capacity:
            raise SystemExit(f"Invalid image length for {path}")
        manifest["images"].append({"offset": hex(offset), "path": str(path),
                                   "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()})
    StubFlasher.set_stub_subdir("1")
    esp = None
    try:
        esp = esptool.detect_chip(port=args.port, connect_mode="default-reset")
        mac = ":".join(f"{byte:02x}" for byte in esp.read_mac())
        if esp.CHIP_NAME != CHIP or mac != manifest["expected_mac"]:
            raise SystemExit("Unexpected chip or device MAC; refusing to flash")
        esp = esp.run_stub()
        detected_flash_size = detect_flash_size(esp)
        if detected_flash_size not in ("16MB", FLASH_SIZE, FLASH_SIZE - 1):
            raise SystemExit("Unexpected flash capacity; refusing to flash")
        esp.change_baud(921600)
        partition_md5 = esp.flash_md5sum(PARTITION_TABLE_OFFSET, PARTITION_TABLE_SIZE).lower()
        storage_md5 = esp.flash_md5sum(STORAGE["offset"], STORAGE["size"]).lower()
        if (partition_md5 != baseline["partition_table_md5"] or
                storage_md5 != baseline["manufacturer_storage_md5"]):
            raise RuntimeError("Device partition table or resources differ from the selected baseline")
        app_end = APP_OFFSET + APP_LIMIT
        preserved = [(0, APP_OFFSET), (app_end, FLASH_SIZE - app_end)]
        before_hashes = [esp.flash_md5sum(offset, size).lower() for offset, size in preserved]
        # esptool 4.x accepts a CLI namespace; 5.x takes addr_data and options.
        with ExitStack() as stack:
            write_args = argparse.Namespace(
                addr_filename=[
                    (offset, stack.enter_context(path.open("rb")))
                    for offset, path, _ in inputs
                ],
                flash_size="16MB", flash_mode="dio", flash_freq="80m",
                compress=True, no_compress=False, no_stub=False,
                erase_all=False, force=False, encrypt=False,
                encrypt_files=None, ignore_flash_encryption_efuse_setting=False,
            )
            if "addr_data" in inspect.signature(esptool.write_flash).parameters:
                esptool.write_flash(
                    esp,
                    write_args.addr_filename,
                    flash_freq=write_args.flash_freq,
                    flash_mode=write_args.flash_mode,
                    flash_size=write_args.flash_size,
                    compress=write_args.compress,
                    no_compress=write_args.no_compress,
                    erase_all=write_args.erase_all,
                    force=write_args.force,
                    encrypt=write_args.encrypt,
                    encrypt_files=write_args.encrypt_files,
                    ignore_flash_enc_efuse=write_args.ignore_flash_encryption_efuse_setting,
                )
            else:
                esptool.write_flash(esp, write_args)
        if esp.flash_md5sum(STORAGE["offset"], STORAGE["size"]).lower() != storage_md5:
            raise RuntimeError("Manufacturer SPIFFS resources changed during flashing")
        after_hashes = [esp.flash_md5sum(offset, size).lower() for offset, size in preserved]
        if after_hashes != before_hashes:
            raise RuntimeError("Flash outside the app partition changed")
        manifest.update(live_mac=mac, partition_table_md5=partition_md5, flash_baseline_verified=True,
                        write_md5_verified=True, manufacturer_storage_md5=storage_md5,
                        manufacturer_storage_unchanged=True, esptool_version=esptool.__version__,
                        stub_version="1")
        manifest.update(sd_app_only=True, preserved_regions=[
            {"offset": hex(offset), "bytes": size, "md5": digest}
            for (offset, size), digest in zip(preserved, before_hashes)])
        (artifacts / "flash.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        print("Flash verified; manufacturer SPIFFS resources unchanged", flush=True)
        esp.hard_reset()
    finally:
        if esp is not None:
            esp._port.close()


if __name__ == "__main__":
    main()
