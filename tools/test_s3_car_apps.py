"""Configuration boundaries and generated slot mapping."""
import json
from pathlib import Path
import tempfile
import unittest

from configure_s3_car_apps import load_config


class CarAppsConfigTests(unittest.TestCase):
    def load(self, config):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "apps.json"
            path.write_text(json.dumps(config), encoding="utf-8")
            return load_config(path)

    def test_omitted_count_uses_every_material(self):
        for count in (1, 4, 5, 9, 12):
            with self.subTest(count=count):
                materials, names, paths = self.load({"materials": [{} for _ in range(count)]})
                self.assertEqual(len(materials), count)
                self.assertEqual(names[-1], f"Car Display {count}")
                self.assertEqual(paths[0], "/sdcard/cars")
                self.assertEqual(paths[1:], [f"/sdcard/cars/{slot}" for slot in range(2, count + 1)])

    def test_legacy_count_can_select_a_prefix(self):
        materials, names, paths = self.load({"count": 1, "materials": [{"name": "Car Display"}] * 3})
        self.assertEqual(len(materials), 1)
        self.assertEqual(names, ["Car Display"])
        self.assertEqual(paths, ["/sdcard/cars"])

    def test_three_distinct_slots(self):
        materials, names, paths = self.load({"count": 3, "materials": [{}, {}, {}]})
        self.assertEqual(names, ["Car Display 1", "Car Display 2", "Car Display 3"])
        self.assertEqual(paths, ["/sdcard/cars", "/sdcard/cars/2", "/sdcard/cars/3"])

    def test_invalid_counts(self):
        for count in (0, -1, True, 1.5, "3", 4):
            with self.subTest(count=count), self.assertRaises(ValueError):
                self.load({"count": count, "materials": [{}, {}, {}]})

    def test_empty_materials(self):
        with self.assertRaises(ValueError):
            self.load({"materials": []})

    def test_duplicate_names(self):
        with self.assertRaises(ValueError):
            self.load({"count": 2, "materials": [{"name": "Car"}, {"name": "Car"}]})


if __name__ == "__main__":
    unittest.main()
