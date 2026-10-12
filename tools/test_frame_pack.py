"""Check truncation, corruption and hostile span metadata before device flashing."""

import struct
import unittest
import zlib

from build_frame_pack import HEADER, ENTRY, validate_pack, BANK_BYTES
from material_config import load_material, ordered_frames


def repair_checksums(data):
    fields = list(HEADER.unpack_from(data))
    end = HEADER.size + fields[2] * ENTRY.size
    fields[6] = zlib.crc32(data[HEADER.size:end])
    fields[7] = zlib.crc32(data[end:])
    fields[8] = 0
    fields[8] = zlib.crc32(HEADER.pack(*fields))
    data[:HEADER.size] = HEADER.pack(*fields)
    return data


class PackChecks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        material = load_material()
        cls.valid = (material["output"] / "frames.carpack").read_bytes()
        cls.width = material.get("target_width", 280)
        cls.height = material.get("target_height", 240)
        cls.capacity = material.get("pack_capacity_bytes", BANK_BYTES)
        cls.count = len(ordered_frames(material))

    def test_complete_sequence(self):
        result = self.validate(self.valid)
        self.assertEqual((result["frame_count"], result["width"], result["height"]), (self.count, self.width, self.height))

    def validate(self, data):
        return validate_pack(data, self.capacity, self.width, self.height)

    def test_truncated_transfers(self):
        for cut in (1, 63, 100, len(self.valid) - 1):
            with self.subTest(cut=cut), self.assertRaises(ValueError):
                self.validate(self.valid[:cut])

    def test_corruption_in_header_table_and_image(self):
        for offset in (8, 65, len(self.valid) - 20):
            data = bytearray(self.valid)
            data[offset] ^= 1
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                self.validate(data)

    def test_out_of_bounds_or_overlapping_entries(self):
        for offset, size in ((0xfffffff0, 200), (0, 100), (6000, 65537)):
            data = bytearray(self.valid)
            struct.pack_into("<II", data, HEADER.size, offset, size)
            with self.subTest(offset=offset, size=size), self.assertRaises(ValueError):
                self.validate(repair_checksums(data))

    def test_wrong_order_even_with_valid_checksums(self):
        data = bytearray(self.valid)
        struct.pack_into("<I", data, HEADER.size + 12, 42)
        with self.assertRaises(ValueError):
            self.validate(repair_checksums(data))

    def test_oversize_declared_pack(self):
        data = bytearray(self.valid)
        struct.pack_into("<I", data, 24, self.capacity + 1)
        with self.assertRaises(ValueError):
            self.validate(repair_checksums(data))


if __name__ == "__main__":
    unittest.main(verbosity=2)
