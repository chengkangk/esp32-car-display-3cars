"""Build a QOI companion on-device and optionally verify it in the same USB session."""
import argparse
from contextlib import nullcontext
import json
import re
from pathlib import Path

from install_s3_sd_material import Installer
from verify_s3_qoi import qoi_lines, verify_qoi, write_check_result


def prepare_qoi(client, manifest=None):
    matched_source = False
    completed = False
    for text in qoi_lines(client, "QOIPREP", 900):
        fields = dict(re.findall(r"(\w+)=([^\s]+)", text))
        if manifest is not None and "QOIPREP BEGIN " in text:
            if (int(fields["frames"]) != manifest["frame_count"] or
                    fields["original_header_crc"].lower() != manifest["header_crc32"].lower()):
                raise RuntimeError("QOI source does not match the prepared JPEG manifest")
            matched_source = True
        if "QOIPREP END " in text:
            if (fields["status"] != "complete" or
                    any(fields.get(key) != "1" for key in ("all_rgb565_equal", "readback_verified"))):
                raise RuntimeError("QOI conversion cancelled or verification failed")
            if manifest is None:
                return
            if not matched_source or int(fields["frames"]) != manifest["frame_count"]:
                raise RuntimeError("QOI conversion did not confirm the expected JPEG source and frame count")
            completed = True
        if "QOIPREP READY" in text and completed:
            return


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM4")
    parser.add_argument("--slot", type=int, default=1, help="1-based Car Display app index")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--prepared", type=Path, help="Prepared JPEG pack directory for combined verification")
    parser.add_argument("--check-output", type=Path, help="Separate QOICHECK log for combined verification")
    args = parser.parse_args()
    if args.slot < 1:
        parser.error("slot must be at least 1")
    if (args.prepared is None) != (args.check_output is None):
        parser.error("--prepared and --check-output must be used together")
    manifest = None
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if args.prepared is not None:
        manifest = json.loads((args.prepared / "manifest.json").read_text(encoding="utf-8"))
        if (not isinstance(manifest.get("frame_count"), int) or manifest["frame_count"] <= 0 or
                not re.fullmatch(r"[0-9a-fA-F]{8}", manifest.get("header_crc32", ""))):
            parser.error("JPEG manifest must contain a valid frame_count and header_crc32")
        args.check_output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("xb") as log:
        check_log = args.check_output.open("xb") if args.check_output is not None else nullcontext()
        with check_log as verification_log:
            client = Installer(args.port, log)
            try:
                client.command(f"CARUSB SELECT {args.slot}", "SELECT", args.slot)
                prepare_qoi(client, manifest)
                if manifest is not None:
                    client.log = verification_log
                    write_check_result(args.check_output, verify_qoi(client, manifest["frame_count"]))
            finally:
                client.connection.close()


if __name__ == "__main__":
    main()
