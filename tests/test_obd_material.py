"""Validate the actual generated pack before embedding/flashing it."""
import hashlib
import io
import json
import os
from pathlib import Path
import struct
import unittest

from PIL import Image


class MaterialPackTest(unittest.TestCase):
    def test_every_frame_and_manifest(self):
        path = Path(os.environ["OBD_MATERIAL_PACK"])
        data = path.read_bytes()
        manifest = json.loads(path.with_suffix(".json").read_text(encoding="utf-8"))
        magic, version, cars, dashboard, length = struct.unpack_from("<8sIIII", data)
        self.assertEqual((magic, version, cars, dashboard, length),
                         (b"OBDMAT01", 1, 720, 8, len(data)))
        self.assertEqual(hashlib.sha256(data).hexdigest(), manifest["sha256"])
        self.assertEqual(manifest["car_order"], "reverse_keep_first")
        self.assertEqual([Path(x["source"]).stem.split(".")[-1] for x in manifest["frames"][:3]], ["1", "720", "719"])
        end = 24 + 16 * (cars + dashboard)
        for index in range(cars + dashboard):
            offset, size, width, height = struct.unpack_from("<IIII", data, 24 + index * 16)
            self.assertEqual(offset, end)
            self.assertLessEqual(offset + size, len(data))
            self.assertEqual((width, height), (360, 250) if index < cars else (248, 112))
            with Image.open(io.BytesIO(data[offset:offset + size])) as image:
                image.load()
                self.assertEqual(image.size, (width, height))
                self.assertEqual(image.format, "JPEG")
                self.assertFalse(image.info.get("progressive", False))
            end += size
        self.assertEqual(end, len(data))


if __name__ == "__main__":
    unittest.main()
