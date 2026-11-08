"""Check flash baseline preflight and application-only writes without a device."""
import hashlib
import json
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import flash_s3_car_app as flash


class BackupScopeTests(unittest.TestCase):
    source_mac = "02:00:00:00:00:01"
    target_mac = "02:00:00:00:00:02"

    @classmethod
    def setUpClass(cls):
        data = bytearray(0x1000000)
        for position, kind, subtype, offset, size, name in (
                (0x8000, 0, 0, 0x200000, 0x800000, b"factory"),
                (0x8020, 1, 0x82, 0xa00000, 0x600000, b"storage")):
            struct.pack_into("<HBBII16sI", data, position, 0x50aa, kind, subtype, offset, size, name, 0)
        cls.backup = bytes(data)
        cls.md5 = hashlib.md5(cls.backup).hexdigest()
        cls.sha256 = hashlib.sha256(cls.backup).hexdigest()

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.output = self.root / "evidence"
        build = self.root / "build-s3-app"
        build.mkdir()
        (build / "s3_car_app.bin").write_bytes(b"test application")
        self.record = {
            "board": "ESP32-S3-Touch-AMOLED-1.8 V2", "chip": "ESP32-S3",
            "flash_size": len(self.backup), "mac": self.source_mac, "backup": "whole-flash.bin",
            "backup_scope": "supplier", "whole_flash_verified": True, "sha256": self.sha256,
            "local_md5": self.md5, "device_md5": self.md5,
        }
        self.baseline = {
            "schema_version": 1, "board": flash.BOARD, "chip": flash.CHIP,
            "flash_size": len(self.backup), "source_mac": self.source_mac,
            "source_backup_sha256": self.sha256,
            "factory_partition": {"type": 0, "subtype": 0, "offset": 0x200000, "size": 0x800000},
            "storage_partition": {"type": 1, "subtype": 0x82, "offset": 0xa00000, "size": 0x600000},
            "partition_table_md5": hashlib.md5(self.backup[0x8000:0x9000]).hexdigest(),
            "manufacturer_storage_md5": hashlib.md5(self.backup[0xa00000:]).hexdigest(),
        }
        self.esp = Mock(CHIP_NAME="ESP32-S3")
        self.esp.read_mac.return_value = bytes.fromhex(self.target_mac.replace(":", ""))
        self.esp.run_stub.return_value = self.esp
        self.esp.flash_md5sum.side_effect = lambda offset, size: hashlib.md5(
            self.backup[offset:offset + size]).hexdigest()
        self.writes = []

    def write_backup(self):
        (self.root / "whole-flash.bin").write_bytes(self.backup)
        manifest = self.root / "manifest.json"
        manifest.write_text(json.dumps(self.record), encoding="utf-8")
        return manifest

    def run_flash(self, target_mac=None, legacy=False):
        if legacy:
            source = ["--backup-manifest", str(self.write_backup())]
        else:
            baseline = self.root / "baseline.json"
            baseline.write_text(json.dumps(self.baseline), encoding="utf-8")
            source = ["--supplier-baseline", str(baseline)]
        args = ["flash_s3_car_app.py", "--sd-app-only", "--port", "test",
                "--output-dir", str(self.output), *source]
        if target_mac is not None:
            args += ["--expected-mac", target_mac]

        def write_flash(_esp, addr_data, **options):
            self.assertFalse(options["erase_all"])
            self.writes.extend((offset, image.read()) for offset, image in addr_data)

        with (patch("sys.argv", args),
              patch.object(flash, "__file__", str(self.root / "tools" / "flash_s3_car_app.py")),
              patch.object(flash.esptool, "detect_chip", return_value=self.esp),
              patch.object(flash.esptool, "write_flash", new=write_flash),
              patch.object(flash, "detect_flash_size", return_value="16MB")):
            flash.main()

    def test_supplier_baseline_accepts_a_different_target_mac_without_backup_file(self):
        self.run_flash(self.target_mac)
        self.assertEqual(self.writes, [(0x200000, b"test application")])
        result = json.loads((self.output / "flash.json").read_text(encoding="utf-8"))
        self.assertEqual(result["backup_source_mac"], self.source_mac)
        self.assertEqual(result["live_mac"], self.target_mac)
        self.assertTrue(result["flash_baseline_verified"])
        self.assertNotIn("factory_backup_verified", result)
        self.assertTrue(result["manufacturer_storage_unchanged"])
        self.esp.read_flash.assert_not_called()
        self.assertFalse((self.root / "whole-flash.bin").exists())

    def test_supplier_baseline_requires_explicit_target_mac(self):
        with self.assertRaises(SystemExit):
            self.run_flash()
        self.esp.read_mac.assert_not_called()
        self.assertEqual(self.writes, [])

    def test_wrong_live_mac_is_refused(self):
        with self.assertRaisesRegex(SystemExit, "Unexpected chip or device MAC"):
            self.run_flash(self.source_mac)
        self.assertEqual(self.writes, [])

    def test_layout_or_storage_mismatch_is_refused(self):
        original_digest = self.esp.flash_md5sum.side_effect
        for mismatched_offset in (0x8000, 0xa00000):
            with self.subTest(mismatched_offset=mismatched_offset):
                self.esp.flash_md5sum.side_effect = lambda offset, size: (
                    "0" * 32 if offset == mismatched_offset else original_digest(offset, size))
                with self.assertRaisesRegex(RuntimeError, "differ from the selected baseline"):
                    self.run_flash(self.target_mac)
                self.assertEqual(self.writes, [])

    def test_legacy_manifest_is_still_bound_to_source_mac(self):
        del self.record["backup_scope"]
        with self.assertRaisesRegex(SystemExit, "Unexpected chip or device MAC"):
            self.run_flash(legacy=True)
        self.assertEqual(self.writes, [])

    def test_invalid_baseline_is_rejected_before_connecting(self):
        self.baseline["manufacturer_storage_md5"] = None
        with self.assertRaisesRegex(SystemExit, "Invalid S3 V2 flash baseline"):
            self.run_flash(self.target_mac)
        self.esp.read_mac.assert_not_called()
        self.assertEqual(self.writes, [])

    def test_export_validated_baseline_without_connecting(self):
        output = self.root / "baseline.json"
        args = ["flash_s3_car_app.py", "--backup-manifest", str(self.write_backup()),
                "--export-supplier-baseline", str(output)]
        with patch("sys.argv", args), patch.object(flash.esptool, "detect_chip") as connect:
            flash.main()
        connect.assert_not_called()
        self.assertEqual(json.loads(output.read_text(encoding="utf-8")), self.baseline)


if __name__ == "__main__":
    unittest.main()
