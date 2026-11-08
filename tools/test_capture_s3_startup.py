"""Check bounded startup capture with simulated serial input."""
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import capture_s3_startup as capture


BOOT = b"I (442) boot: Loaded app from partition at offset 0x200000\r\n"
APP = b"I (1759) car_app: Entering SD car app; default Touch\r\n"
SD = b"I (1824) StorageService: SD mounted at /sdcard (generation 1)\r\n"
MATERIAL = b"I (1869) car_app: Material ready: 720 frames, 448x368\r\n"
QOI = b"I (1864) car_pack: Using RGB565-preserving QOI companion; original JPEG retained\r\n"


class StartupCaptureTests(unittest.TestCase):
    def test_stages_and_split_serial_line(self):
        evidence = capture.StartupEvidence()
        evidence.feed(BOOT + APP)
        self.assertEqual(evidence.seen, capture.REQUIRED["app"])
        evidence.feed(SD + MATERIAL)
        self.assertEqual(evidence.seen, capture.REQUIRED["material"])
        evidence.feed(QOI[:40])
        self.assertNotIn("qoi", evidence.seen)
        evidence.feed(QOI[40:])
        self.assertEqual(evidence.seen, capture.REQUIRED["qoi"])

    def test_wrong_partition_or_reboot_clears_evidence(self):
        evidence = capture.StartupEvidence()
        evidence.feed(BOOT + APP + SD + QOI + b"ESP-ROM:esp32s3\r\n" + MATERIAL)
        self.assertFalse(evidence.seen)
        evidence.feed(BOOT.replace(b"0x200000", b"0x210000") + APP + SD + QOI + MATERIAL)
        self.assertFalse(evidence.seen)

    def test_ready_exits_before_timeout(self):
        self.run_capture([BOOT, APP + SD + QOI + MATERIAL], [0, 0, 1])
        self.connection.read.assert_has_calls([unittest.mock.call(4096)] * 2)
        self.assertEqual(self.connection.read.call_count, 2)

    def test_timeout_reports_missing_stage(self):
        with self.assertRaisesRegex(SystemExit, "missing qoi"):
            self.run_capture([BOOT + APP + SD + MATERIAL], [0, 0, 15])

    def run_capture(self, chunks, ticks):
        self.connection = Mock()
        self.connection.read.side_effect = chunks
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "startup.log"
            args = ["capture_s3_startup.py", "--port", "test", "--until", "qoi", "--output", str(log)]
            with (patch("sys.argv", args), patch.object(capture.serial, "Serial", return_value=self.connection),
                  patch.object(capture, "HardReset"), patch.object(capture.time, "monotonic", side_effect=ticks)):
                try:
                    capture.main()
                finally:
                    self.assertEqual(log.read_bytes(), b"".join(chunks))
                    self.connection.close.assert_called_once()


if __name__ == "__main__":
    unittest.main()
