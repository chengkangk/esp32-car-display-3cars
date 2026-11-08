"""Exercise the combined QOI flow with a fake USB connection."""
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import prepare_s3_qoi


class QoiWorkflowTests(unittest.TestCase):
    def run_workflow(self, source_crc="1234abcd", ready=b"I CarDisplay: QOIPREP READY\n",
                     coverage=1):
        events = []
        client = Mock()

        def command(_request, operation, _value=None, on_line=None):
            events.append(operation)
            if operation == "QOIPREP":
                on_line(f"I car_codec: QOIPREP BEGIN frames=2 original_header_crc={source_crc}\n".encode())

        def lines():
            yield b"I car_codec: QOIPREP END status=complete frames=2 all_rgb565_equal=1 readback_verified=1\n"
            events.append("reader state")
            yield ready
            yield (f"I car_codec: QOICHECK END status=complete frames=2 "
                   f"equal_rgb565=1 dirty_coverage={coverage} readonly=1\n").encode()

        client.command.side_effect = command
        client.connection.readline.side_effect = lines()
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            (folder / "manifest.json").write_text(
                json.dumps({"frame_count": 2, "header_crc32": "1234abcd"}), encoding="utf-8")
            check = folder / "qoi-check.log"
            args = ["prepare_s3_qoi.py", "--port", "test", "--prepared", directory,
                    "--output", str(folder / "qoi-prepare.log"), "--check-output", str(check)]
            with patch.object(prepare_s3_qoi, "Installer", return_value=client) as connect, patch("sys.argv", args):
                try:
                    prepare_s3_qoi.main()
                except RuntimeError as exc:
                    result = str(exc)
                else:
                    result = json.loads(check.with_suffix(".json").read_text(encoding="utf-8"))
                connect.assert_called_once()
                client.connection.close.assert_called_once()
                if isinstance(result, str):
                    self.assertFalse(check.with_suffix(".json").exists())
        return events, result

    def test_select_once_and_check_after_reader_resumes(self):
        events, result = self.run_workflow()
        self.assertEqual(events, ["SELECT", "QOIPREP", "reader state", "QOICHECK"])
        self.assertEqual(result["dirty_coverage"], "1")

    def test_wrong_jpeg_source_stops_before_check(self):
        events, result = self.run_workflow(source_crc="00000000")
        self.assertEqual(events, ["SELECT", "QOIPREP"])
        self.assertIn("does not match", result)

    def test_board_fault_after_prepare_stops_before_check(self):
        events, result = self.run_workflow(ready=b"Guru Meditation\n")
        self.assertEqual(events, ["SELECT", "QOIPREP", "reader state"])
        self.assertIn("Board runtime fault", result)

    def test_dirty_coverage_failure_has_no_pass_record(self):
        events, result = self.run_workflow(coverage=0)
        self.assertEqual(events[-1], "QOICHECK")
        self.assertIn("dirty coverage differ", result)


if __name__ == "__main__":
    unittest.main()
