"""Flash the temporary car-app profile only to the backed-up S3 V2 device."""
import hashlib
import argparse
import json
from pathlib import Path

import esptool
from esptool.cmds import detect_flash_size
from esptool.loader import StubFlasher


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sd-app-only", action="store_true", help="Update only the app; retain the existing partition table and all other data")
    parser.add_argument("--output-dir", type=Path, help="Keep this flash's independent logs and manifest here")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    build = root / "build-s3-app"
    artifacts = root / "artifacts/s3-car-app-2026-10-11"
    if args.sd_app_only:
        artifacts = root / "artifacts/s3-sd-720-2026-10-11"
    if args.output_dir:
        artifacts = args.output_dir.resolve()
    artifacts.mkdir(parents=True, exist_ok=True)
    backup = root / "backups/s3-v2-2026-10-11/factory-flash-16mb.bin"
    if backup.stat().st_size != 0x1000000 or hashlib.sha256(backup.read_bytes()).hexdigest() != (
        "06702a4d6926862473127efb1c38a9bc8e1d4087e79d4f031cc7b4e9321ea047"
    ):
        raise SystemExit("Factory backup verification failed; refusing to flash")
    inputs = [
        (0x0, build / "bootloader/bootloader.bin", 0x8000),
        (0x8000, build / "partition_table/partition-table.bin", 0x1000),
        (0x110000, build / "srmodels/srmodels.bin", 960 * 1024),
        (0x200000, build / "s3_car_app.bin", 0x680000),
        (0x880000, artifacts / "frames.carpack", 0x180000),
    ]
    if args.sd_app_only:
        inputs = [(0x200000, build / "s3_car_app.bin", 0x680000)]
    manifest = {"board": "ESP32-S3-Touch-AMOLED-1.8 V2", "port": "COM4",
                "expected_mac": "44:bd:8d:78:c1:44", "images": [],
                "factory_backup_verified": True, "whole_flash_erase": False}
    for offset, path, capacity in inputs:
        data = path.read_bytes()
        if not data or len(data) > capacity:
            raise SystemExit(f"Invalid image length for {path}")
        manifest["images"].append({"offset": hex(offset), "path": str(path),
                                   "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()})
    StubFlasher.set_stub_subdir("1")
    esp = None
    try:
        esp = esptool.detect_chip(port="COM4", connect_mode="default-reset")
        mac = ":".join(f"{byte:02x}" for byte in esp.read_mac())
        if esp.CHIP_NAME != "ESP32-S3" or mac != manifest["expected_mac"]:
            raise SystemExit("Unexpected chip or device MAC; refusing to flash")
        esp = esp.run_stub()
        esptool.attach_flash(esp)
        if detect_flash_size(esp) != "16MB":
            raise SystemExit("Unexpected flash capacity; refusing to flash")
        esp.change_baud(921600)
        storage_md5 = esp.flash_md5sum(0xa00000, 0x600000).lower()
        preserved = [(0x0, 0x200000), (0x880000, 0x780000)] if args.sd_app_only else []
        before_hashes = [esp.flash_md5sum(offset, size).lower() for offset, size in preserved]
        esptool.write_flash(esp, [(offset, str(path)) for offset, path, _ in inputs],
                            flash_size="16MB", flash_mode="dio", flash_freq="80m",
                            compress=True, no_progress=True, erase_all=False)
        if esp.flash_md5sum(0xa00000, 0x600000).lower() != storage_md5:
            raise RuntimeError("Manufacturer SPIFFS resources changed during flashing")
        after_hashes = [esp.flash_md5sum(offset, size).lower() for offset, size in preserved]
        if after_hashes != before_hashes:
            raise RuntimeError("Flash outside the app partition changed")
        manifest.update(write_md5_verified=True, manufacturer_storage_md5=storage_md5,
                        manufacturer_storage_unchanged=True, esptool_version=esptool.__version__,
                        stub_version="1")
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
