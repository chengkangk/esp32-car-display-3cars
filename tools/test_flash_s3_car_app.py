"""Exercise live partition validation and app-only writes without a device."""
import hashlib
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, call, patch

import flash_s3_car_app as flash


def partition(name, kind, subtype, offset, size, flags=0):
    return flash.PARTITION_ENTRY.pack(b"\xaa\x50", kind, subtype, offset, size, name, flags)


def partition_table(*entries):
    data = b"".join(entries)
    data += flash.TABLE_MD5_PREFIX + hashlib.md5(data).digest()
    return data.ljust(flash.SECTOR_SIZE, b"\xff")


class AppOnlyFlashTests(unittest.TestCase):
    mac = "02:00:00:00:00:02"
    image = b"A" * 4097

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.output = self.root / "evidence"
        build = self.root / "build-s3-app"
        build.mkdir()
        (build / "s3_car_app.bin").write_bytes(self.image)
        self.factory = partition(b"factory", 0, 0, 0x200000, 0x6000)
        self.storage = partition(b"storage", 1, 0x82, 0x206000, 0x2000)
        self.esp = Mock(CHIP_NAME="ESP32-S3")
        self.esp.read_mac.return_value = bytes.fromhex(self.mac.replace(":", ""))
        self.esp.run_stub.return_value = self.esp
        self.esp.read_flash.return_value = partition_table(self.factory, self.storage)
        self.esp.flash_md5sum.return_value = "a" * 32
        self.writes = []

    def run_flash(self, expected_mac=None):
        args = ["flash_s3_car_app.py", "--sd-app-only", "--port", "test",
                "--expected-mac", expected_mac or self.mac, "--output-dir", str(self.output)]

        def write_flash(_esp, addr_data, **options):
            self.assertFalse(options["erase_all"])
            self.writes.extend((offset, image.read()) for offset, image in addr_data)

        with (patch("sys.argv", args),
              patch.object(flash, "__file__", str(self.root / "tools" / "flash_s3_car_app.py")),
              patch.object(flash.esptool, "detect_chip", return_value=self.esp),
              patch.object(flash.esptool, "write_flash", new=write_flash),
              patch.object(flash, "detect_flash_size", return_value="16MB")):
            flash.main()

    def test_live_layout_writes_app_only_and_hashes_two_preserved_regions(self):
        self.run_flash()
        self.assertEqual(self.writes, [(0x200000, self.image)])
        self.esp.read_flash.assert_called_once_with(0x8000, 0x1000)
        ranges = [call(0, 0x200000), call(0x202000, 0x1000000 - 0x202000)]
        self.assertEqual(self.esp.flash_md5sum.call_args_list, ranges * 2)
        result = json.loads((self.output / "flash.json").read_text(encoding="utf-8"))
        self.assertEqual(result["factory_partition"]["size"], 0x6000)
        self.assertEqual(result["erase_range"], {"offset": "0x200000", "bytes": 0x2000})
        self.assertTrue(result["partition_layout_verified"])
        self.assertTrue(result["preserved_regions_unchanged"])

    def test_wrong_live_mac_is_refused(self):
        with self.assertRaisesRegex(SystemExit, "Unexpected chip or device MAC"):
            self.run_flash("02:00:00:00:00:03")
        self.esp.read_flash.assert_not_called()
        self.assertEqual(self.writes, [])

    def test_sector_rounded_erase_must_fit_factory(self):
        too_small = partition(b"factory", 0, 0, 0x200000, 0x1fff)
        self.esp.read_flash.return_value = partition_table(too_small)
        with self.assertRaisesRegex(SystemExit, "erase range does not fit"):
            self.run_flash()
        self.assertEqual(self.writes, [])

    def test_overlapping_partitions_are_refused(self):
        overlaps_factory = partition(b"storage", 1, 0x82, 0x203000, 0x2000)
        self.esp.read_flash.return_value = partition_table(self.factory, overlaps_factory)
        with self.assertRaisesRegex(SystemExit, "Overlapping live partitions"):
            self.run_flash()
        self.assertEqual(self.writes, [])

    def test_corrupt_partition_table_is_refused(self):
        table = bytearray(self.esp.read_flash.return_value)
        table[8] ^= 1
        self.esp.read_flash.return_value = bytes(table)
        with self.assertRaisesRegex(SystemExit, "partition table checksum mismatch"):
            self.run_flash()
        self.assertEqual(self.writes, [])

    def test_preserved_region_change_is_reported_as_failure(self):
        self.esp.flash_md5sum.side_effect = ["a" * 32] * 3 + ["b" * 32]
        with self.assertRaisesRegex(RuntimeError, "outside the application erase range changed"):
            self.run_flash()
        self.esp.hard_reset.assert_not_called()
        self.assertFalse((self.output / "flash.json").exists())


if __name__ == "__main__":
    unittest.main()
