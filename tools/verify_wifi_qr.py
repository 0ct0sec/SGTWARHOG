#!/usr/bin/env python3
"""Decode production Canvas fixtures with an independent QR reader.

Run wifi_qr_tests <directory> first, then this script with that directory.
Dependencies: Pillow and zxing-cpp (verified with zxing-cpp 2.3.0).
No fixture contains actual saved credentials; all are synthetic test networks.
"""

import argparse
import csv
from pathlib import Path

from PIL import Image
import zxingcpp


def parse_wifi(text: str) -> dict[str, str]:
    """Parse backslash escapes and semicolon fields without interpreting quotes."""
    assert text.startswith("WIFI:") and text.endswith(";;")
    fields = {}
    current = ""
    escaped = False
    for ch in text[5:]:
        if escaped:
            current += ch
            escaped = False
        elif ch == "\\":
            escaped = True
        elif ch == ";":
            if current:
                key, value = current.split(":", 1)
                assert key not in fields, f"duplicate field: {key}"
                fields[key] = value
            current = ""
        else:
            current += ch
    assert not escaped and not current
    return fields


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fixtures", type=Path)
    args = parser.parse_args()
    count = 0
    with (args.fixtures / "fixtures.tsv").open(encoding="utf-8", newline="") as source:
        for row in csv.DictReader(source, delimiter="\t"):
            pixels = Image.open(args.fixtures / (row["name"] + ".ppm"))
            assert pixels.size == (320, 240)
            result = zxingcpp.read_barcode(pixels, formats=zxingcpp.BarcodeFormat.QRCode)
            assert result is not None and result.valid, f"no QR decoded: {row['name']}"
            expected_bytes = bytes.fromhex(row["payload_hex"])
            assert result.bytes == expected_bytes, f"decoded bytes differ: {row['name']}"
            assert result.text == expected_bytes.decode("utf-8"), f"Unicode text differs: {row['name']}"
            fields = parse_wifi(result.text)
            assert fields["S"] == bytes.fromhex(row["ssid_hex"]).decode("utf-8")
            assert fields.get("P", "") == bytes.fromhex(row["password_hex"]).decode("utf-8")
            assert fields["T"] == row["security"]
            assert (fields.get("H", "false") == "true") == (row["hidden"] == "1")
            count += 1
            print(f"PASS {row['name']}: native 320x240 pixels, {row['modules']} modules")
    assert count >= 10, "fixture set is incomplete"
    print(f"Decoded {count} production-rendered QR fixtures; physical phone scan/join remains a hardware check.")


if __name__ == "__main__":
    main()
