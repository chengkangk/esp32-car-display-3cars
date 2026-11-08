"""Read-only board-side comparison of every companion frame against JPEG."""
import argparse
import json
import re
import time
from pathlib import Path

from install_s3_sd_material import Installer


def qoi_lines(client, operation, timeout):
    early_lines = []
    client.command(f"CARUSB {operation}", operation, on_line=early_lines.append)
    deadline = time.monotonic() + timeout

    def logged_lines():
        yield from early_lines
        while time.monotonic() < deadline:
            line = client.connection.readline()
            if line:
                client.log.write(line)
                client.log.flush()
                yield line

    for line in logged_lines():
        text = line.decode(errors="replace")
        if any(marker in text.lower() for marker in (
                "guru meditation", "stack overflow", "watchdog got triggered", "abort()", "rebooting")):
            raise RuntimeError(f"Board runtime fault during {operation}: {text.strip()}")
        if operation in text:
            print(text.strip(), flush=True)
            if f"{operation} END " in text:
                deadline = min(deadline, time.monotonic() + 15)
            yield text
    raise TimeoutError(f"{operation} did not complete or the material reader did not resume")


def verify_qoi(client, expected_frames):
    for text in qoi_lines(client, "QOICHECK", 240):
        fields = dict(re.findall(r"(\w+)=([^\s]+)", text))
        if "QOICHECK BEGIN " in text and int(fields["frames"]) != expected_frames:
            raise RuntimeError("Unexpected material frame count")
        if "QOICHECK END " in text:
            if (expected_frames <= 0 or int(fields["frames"]) != expected_frames or
                    fields["status"] != "complete" or
                    any(fields.get(key) != "1" for key in ("equal_rgb565", "dirty_coverage", "readonly"))):
                raise RuntimeError("Verification incomplete or pixels/dirty coverage differ")
            return fields


def write_check_result(log_path, result):
    log_path.with_suffix(".json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM4")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--expected-frames", type=int, default=720)
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("xb") as log:
        client = Installer(args.port, log)
        try:
            write_check_result(args.output, verify_qoi(client, args.expected_frames))
        finally:
            client.connection.close()


if __name__ == "__main__":
    main()
