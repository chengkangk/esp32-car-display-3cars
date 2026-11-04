"""Read-only, identity-guarded whole-flash backup for the OBD 1.75-B board.

No erase/write API is used. A successful manifest requires transfer verification,
whole-device MD5 equality and a parseable, checksum-checked partition table.
"""
import argparse
import hashlib
import json
import sys
from datetime import datetime, timezone
from pathlib import Path

import esptool
from esptool.cmds import detect_flash_size
from esptool.loader import StubFlasher


def inspect_partitions(image, idf_path):
    sys.path.insert(0, str(idf_path / "components" / "partition_table"))
    import gen_esp32part as partitions

    found = []
    for offset in range(0x1000, min(len(image), 0x100000), 0x1000):
        if image[offset:offset + 2] != b"\xaa\x50":
            continue
        try:
            partitions.offset_part_table = offset
            table = partitions.PartitionTable.from_binary(image[offset:offset + 0xC00])
            table.verify()
            if not table or any(p.offset + p.size > len(image) for p in table):
                continue
            found.append((offset, table))
        except partitions.InputError:
            continue
    if len(found) != 1:
        raise RuntimeError(f"Expected exactly one validated partition table, found {len(found)}")
    offset, table = found[0]
    entries = [{"name": p.name, "type": p.type, "subtype": p.subtype,
                "offset": p.offset, "size": p.size, "encrypted": p.encrypted}
               for p in table]
    return offset, entries, table.to_csv()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--expected-mac", required=True)
    parser.add_argument("--expected-flash-mb", type=int, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--resume", action="store_true", help="Verify a retained prefix against this device, then append")
    parser.add_argument("--baud", type=int, default=921600)
    parser.add_argument("--stub-version", choices=("1", "2"), default="1")
    parser.add_argument("--import-read", type=Path,
                        help="Finalize a separately completed official-CLI read after live digest/prefix checks")
    parser.add_argument("--idf-path", type=Path, default=Path("E:/esp/v6.0.2/esp-idf"))
    args = parser.parse_args()
    StubFlasher.set_stub_subdir(args.stub_version)
    args.output.mkdir(parents=True, exist_ok=args.resume)
    partial = args.output / "whole-flash.partial.bin"
    size = args.expected_flash_mb * 1024 * 1024
    if (args.output / "manifest.json").exists() or (args.output / "whole-flash.bin").exists():
        raise FileExistsError("A completed backup must never be overwritten")
    prefix_size = partial.stat().st_size if args.resume and partial.exists() else 0
    if prefix_size > size or prefix_size % (256 * 1024):
        raise RuntimeError("Retained prefix has an invalid size")
    esp = None
    try:
        esp = esptool.detect_chip(port=args.port, baud=args.baud)
        mac = ":".join(f"{byte:02x}" for byte in esp.read_mac())
        if esp.CHIP_NAME != "ESP32-S3" or mac != args.expected_mac.lower():
            raise RuntimeError(f"Unexpected device: {esp.CHIP_NAME} / {mac}")
        security = esp.get_security_info()
        if security["parsed_flags"]["SECURE_BOOT_EN"] or security["flash_crypt_cnt"].bit_count() % 2:
            raise RuntimeError("Secure boot or encrypted flash requires a separate recovery workflow")
        esp = esp.run_stub()
        esp.change_baud(args.baud)
        esptool.attach_flash(esp)
        measured = detect_flash_size(esp)
        if measured != f"{args.expected_flash_mb}MB":
            raise RuntimeError(f"Flash size changed: {measured}")
        if prefix_size:
            prefix_md5 = hashlib.md5(partial.read_bytes()).hexdigest()
            if esp.flash_md5sum(0, prefix_size).lower() != prefix_md5:
                raise RuntimeError("Retained prefix differs from this device; refusing resume")
            print(f"RESUME_PREFIX_VERIFIED {prefix_size}", flush=True)
        if args.import_read:
            if args.import_read.resolve().parent != args.output.resolve():
                raise RuntimeError("Imported read must be an independent file in this backup directory")
            image = args.import_read.read_bytes()
            if len(image) != size:
                raise RuntimeError("Imported read is not a whole-flash image")
            if prefix_size and image[:prefix_size] != partial.read_bytes():
                raise RuntimeError("Imported whole-flash read differs from the verified retained prefix")
        else:
            with partial.open("ab" if args.resume else "xb") as output:
                for offset in range(prefix_size, size, 256 * 1024):
                    data = esptool.read_flash(esp, offset, min(256 * 1024, size - offset), no_progress=True)
                    if data is None or len(data) != min(256 * 1024, size - offset):
                        raise RuntimeError("Incomplete read; partial retained, no successful manifest")
                    output.write(data)
                    output.flush()
                    print(f"BACKUP {offset + len(data)}/{size}", flush=True)
            image = partial.read_bytes()
        device_md5 = esp.flash_md5sum(0, size).lower()
        if len(image) != size or hashlib.md5(image).hexdigest() != device_md5:
            raise RuntimeError("Whole-flash digest mismatch; partial retained")
        partition_offset, entries, csv = inspect_partitions(image, args.idf_path)
        destination = args.output / "whole-flash.bin"
        (args.import_read if args.import_read else partial).rename(destination)
        sha = hashlib.sha256(image).hexdigest()
        (args.output / "whole-flash.sha256").write_text(f"{sha}  {destination.name}\n", encoding="ascii")
        (args.output / "partitions.csv").write_text(csv, encoding="utf-8")
        (args.output / "partition-table.bin").write_bytes(image[partition_offset:partition_offset + 0x1000])
        manifest = {"schema_version": 1, "board": "ESP32-S3-Touch-AMOLED-1.75-B",
                    "created_utc": datetime.now(timezone.utc).isoformat(), "port": args.port,
                    "chip": esp.CHIP_NAME, "mac": mac, "flash_size": size,
                    "backup": destination.name, "sha256": sha, "device_md5": device_md5,
                    "whole_flash_verified": True, "partition_table_offset": partition_offset,
                    "partitions": entries, "security": security,
                    "stub_version": args.stub_version, "baud": args.baud,
                    "read_method": "official-cli-continuous" if args.import_read else "chunked",
                    "retained_prefix_compared": prefix_size}
        (args.output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(manifest, indent=2), flush=True)
    finally:
        if esp is not None:
            esp._port.close() # Leave download mode until deployment; release COM.


if __name__ == "__main__":
    main()
