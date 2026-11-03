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

    def test_omitted_count_defaults_to_one(self):
        materials, names, paths = self.load({"materials": [{"name": "Car Display"}] * 3})
        self.assertEqual(len(materials), 1)
        self.assertEqual(names, ["Car Display"])
        self.assertEqual(paths, ["/sdcard/cars"])

    def test_three_distinct_slots(self):
        materials, names, paths = self.load({"count": 3, "materials": [{}, {}, {}]})
        self.assertEqual(names, ["Car Display 1", "Car Display 2", "Car Display 3"])
        self.assertEqual(paths, ["/sdcard/cars", "/sdcard/cars/2", "/sdcard/cars/3"])

    def test_invalid_counts(self):
        for count in (0, -1, 9, True, 1.5, "3", 4):
            with self.subTest(count=count), self.assertRaises(ValueError):
                self.load({"count": count, "materials": [{}, {}, {}]})

    def test_duplicate_names(self):
        with self.assertRaises(ValueError):
            self.load({"count": 2, "materials": [{"name": "Car"}, {"name": "Car"}]})


if __name__ == "__main__":
    unittest.main()
