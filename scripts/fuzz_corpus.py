#!/usr/bin/env python3
"""Write reproducible payload and framed seeds for libFuzzer."""

import argparse
import io
import struct
from pathlib import Path

from generate import generate


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    capture = io.BytesIO()
    generate(capture, 150, 7)
    data = capture.getvalue()
    offset = 0
    seen = set()
    while offset < len(data):
        length = struct.unpack_from(">H", data, offset)[0]
        end = offset + 2 + length
        tag = chr(data[offset + 2])
        if tag not in seen:
            (args.directory / f"{tag}-frame").write_bytes(data[offset:end])
            (args.directory / f"{tag}-payload").write_bytes(data[offset + 2:end])
            seen.add(tag)
        offset = end


if __name__ == "__main__":
    main()
