"""Flash the temporary car-app profile only to the backed-up S3 V2 device."""
import hashlib
import argparse
from contextlib import ExitStack
import inspect
import json
import struct
from pathlib import Path

import esptool
from esptool.cmds import detect_flash_size
from esptool.loader import StubFlasher


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sd-app-only", action="store_true", help="Update only the app; retain the existing partition table and all other data")
    parser.add_argument("--output-dir", type=Path, help="Keep this flash's independent logs and manifest here")
    parser.add_argument("--port", default="COM4")
    parser.add_argument("--backup-manifest", type=Path, help="Verified factory backup manifest for another S3 V2; requires --sd-app-only")
    parser.add_argument("--skip-backup", action="store_true", help="Skip the full-flash backup and use app-only writes with an explicit live MAC")
    parser.add_argument("--expected-mac", help="Live device MAC required with --skip-backup")
    parser.add_argument("--no-stub", action="store_true", help="Use ROM commands without uploading the RAM stub")
    args = parser.parse_args()
    if not args.sd_app_only or not args.backup_manifest or args.skip_backup or args.no_stub:
        raise SystemExit("This repository requires --sd-app-only and an explicit verified backup manifest")
    if args.skip_backup and (not args.sd_app_only or args.backup_manifest or not args.expected_mac):
        raise SystemExit("--skip-backup requires --sd-app-only and --expected-mac, and cannot use --backup-manifest")
    if args.no_stub and not args.skip_backup:
        raise SystemExit("--no-stub is supported only with explicit --skip-backup app-only mode")
    root = Path(__file__).resolve().parents[1]
    build = root / "build-s3-app"
    artifacts = root / "artifacts/s3-car-app-2026-10-11"
    if args.sd_app_only:
        artifacts = root / "artifacts/s3-sd-720-2026-10-11"
    if args.output_dir:
        artifacts = args.output_dir.resolve()
    artifacts.mkdir(parents=True, exist_ok=True)
    backup = root / "backups/s3-v2-2026-10-11/factory-flash-16mb.bin"
    expected_mac = "44:bd:8d:78:c1:44"
    backup_sha = "06702a4d6926862473127efb1c38a9bc8e1d4087e79d4f031cc7b4e9321ea047"
    if args.backup_manifest:
        if not args.sd_app_only:
            raise SystemExit("Another device requires app-only flashing")
        record = json.loads(args.backup_manifest.read_text(encoding="utf-8"))
        if (record.get("board") != "ESP32-S3-Touch-AMOLED-1.8 V2" or
                record.get("chip") != "ESP32-S3" or record.get("flash_size") != 0x1000000 or
                not record.get("whole_flash_verified") or record.get("local_md5") != record.get("device_md5")):
            raise SystemExit("Unverified or incompatible device backup manifest")
        backup_dir = args.backup_manifest.resolve().parent
        backup = (backup_dir / record["backup"]).resolve()
        if not backup.is_relative_to(backup_dir):
            raise SystemExit("Backup path escapes its manifest directory")
        expected_mac, backup_sha = record["mac"], record["sha256"]
    if not args.skip_backup and (backup.stat().st_size != 0x1000000 or hashlib.sha256(backup.read_bytes()).hexdigest() != backup_sha):
        raise SystemExit("Factory backup verification failed; refusing to flash")
    if args.backup_manifest:
        # Preserve the new board's factory partition table, bootloader and data.
        data = backup.read_bytes()
        partitions = {}
        for position in range(0x8000, 0x8000 + 0xc00, 32):
            magic, kind, subtype, offset, size, label, flags = struct.unpack_from("<HBBII16sI", data, position)
            if magic != 0x50aa:
                break
            partitions[label.rstrip(b"\0").decode("ascii")] = (kind, subtype, offset, size)
        factory = partitions.get("factory", ())
        if (len(factory) != 4 or factory[:3] != (0, 0, 0x200000) or factory[3] < 0x680000 or
                partitions.get("storage") != (1, 0x82, 0xa00000, 0x600000)):
            raise SystemExit("Factory partition layout is incompatible with app-only flashing")
    inputs = [
        (0x0, build / "bootloader/bootloader.bin", 0x8000),
        (0x8000, build / "partition_table/partition-table.bin", 0x1000),
        (0x110000, build / "srmodels/srmodels.bin", 960 * 1024),
        (0x200000, build / "s3_car_app.bin", 0x680000),
        (0x880000, artifacts / "frames.carpack", 0x180000),
    ]
    if args.sd_app_only:
        inputs = [(0x200000, build / "s3_car_app.bin", 0x680000)]
    if args.skip_backup:
        expected_mac = args.expected_mac.lower()
    manifest = {"board": "ESP32-S3-Touch-AMOLED-1.8 V2", "port": args.port,
                "expected_mac": expected_mac, "images": [],
                "factory_backup": None if args.skip_backup else str(backup),
                "factory_backup_sha256": None if args.skip_backup else backup_sha,
                "factory_backup_verified": not args.skip_backup, "whole_flash_erase": False}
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
        if esp.CHIP_NAME != "ESP32-S3" or mac != manifest["expected_mac"]:
            raise SystemExit("Unexpected chip or device MAC; refusing to flash")
        if not args.no_stub:
            esp = esp.run_stub()
        detected_flash_size = detect_flash_size(esp)
        # The ROM loader can report the raw 0xFFFFFF last address, which
        # esptool's chip table maps to None. In explicit no-stub mode the
        # caller must independently confirm flash-id as 16MB before invoking
        # this script; the configured write range remains the fixed 16MiB map.
        if args.no_stub and detected_flash_size is None:
            detected_flash_size = 0x1000000
        if detected_flash_size not in ("16MB", 0x1000000, 0xFFFFFF):
            raise SystemExit("Unexpected flash capacity; refusing to flash")
        esp.change_baud(921600)
        storage_md5 = esp.flash_md5sum(0xa00000, 0x600000).lower()
        preserved = [(0x0, 0x200000), (0x880000, 0x780000)] if args.sd_app_only else []
        before_hashes = [esp.flash_md5sum(offset, size).lower() for offset, size in preserved]
        if args.backup_manifest:
            backup_data = backup.read_bytes()
            partition_md5 = hashlib.md5(backup_data[0x8000:0x9000]).hexdigest()
            resource_md5 = hashlib.md5(backup_data[0xa00000:0x1000000]).hexdigest()
            if esp.flash_md5sum(0x8000, 0x1000).lower() != partition_md5 or storage_md5 != resource_md5:
                raise RuntimeError("Device partition table or resources differ from its factory backup")
        # esptool 4.x accepts a CLI namespace; 5.x takes addr_data and options.
        with ExitStack() as stack:
            write_args = argparse.Namespace(
                addr_filename=[
                    (offset, stack.enter_context(path.open("rb")))
                    for offset, path, _ in inputs
                ],
                flash_size="16MB", flash_mode="dio", flash_freq="80m",
                compress=not args.no_stub, no_compress=args.no_stub, no_stub=args.no_stub,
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
        if esp.flash_md5sum(0xa00000, 0x600000).lower() != storage_md5:
            raise RuntimeError("Manufacturer SPIFFS resources changed during flashing")
        after_hashes = [esp.flash_md5sum(offset, size).lower() for offset, size in preserved]
        if after_hashes != before_hashes:
            raise RuntimeError("Flash outside the app partition changed")
        manifest.update(write_md5_verified=True, manufacturer_storage_md5=storage_md5,
                        manufacturer_storage_unchanged=True, esptool_version=esptool.__version__,
                        stub_version="none" if args.no_stub else "1")
        manifest.update(sd_app_only=args.sd_app_only, preserved_regions=[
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
