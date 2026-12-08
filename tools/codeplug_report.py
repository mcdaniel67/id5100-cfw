#!/usr/bin/env python3
"""Fingerprint RT Systems ID-5100 programming-data files without exposing data."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import struct
from typing import Any


MAGIC = b"^Icom D51"
HEADER_SIZE = 0x5E
MODEL_OFFSET = 0x26
MODEL_SIZE = 8
CHANNEL_COUNT_OFFSET = 0x34
CHANNEL_STRIDE = 0x127
CHANNEL_NAME_OFFSET = 0x0F
CHANNEL_NAME_BYTES = 32


def _sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _channel_name(record: bytes) -> str:
    raw = record[CHANNEL_NAME_OFFSET:CHANNEL_NAME_OFFSET + CHANNEL_NAME_BYTES]
    try:
        return raw.decode("utf-16le").split("\0", 1)[0]
    except UnicodeDecodeError:
        return ""


def inspect(path: Path) -> tuple[dict[str, Any], list[str]]:
    data = path.read_bytes()
    if len(data) < HEADER_SIZE or not data.startswith(MAGIC):
        raise ValueError("not an RT Systems ID-5100 data file")
    model = data[MODEL_OFFSET:MODEL_OFFSET + MODEL_SIZE]
    try:
        model_text = model.decode("ascii")
    except UnicodeDecodeError as exc:
        raise ValueError("invalid model identifier") from exc
    count = struct.unpack_from("<I", data, CHANNEL_COUNT_OFFSET)[0]
    channel_end = HEADER_SIZE + count * CHANNEL_STRIDE
    if channel_end > len(data):
        raise ValueError(
            f"channel table exceeds file: {count} records end at {channel_end:#x}"
        )
    records = [
        data[HEADER_SIZE + i * CHANNEL_STRIDE:HEADER_SIZE + (i + 1) * CHANNEL_STRIDE]
        for i in range(count)
    ]
    names = [_channel_name(record) for record in records]
    report = {
        "path": str(path),
        "size": len(data),
        "sha256": _sha(data),
        "format": {
            "magic": MAGIC.decode("ascii"),
            "model": model_text,
            "header_size": HEADER_SIZE,
            "channel_count": count,
            "channel_stride": CHANNEL_STRIDE,
            "channel_table_end": channel_end,
        },
        "privacy_safe_summary": {
            "named_channel_records": sum(bool(name) for name in names),
            "unique_channel_names": len({name for name in names if name}),
        },
        "regions": {
            "header_sha256": _sha(data[:HEADER_SIZE]),
            "channels_sha256": _sha(data[HEADER_SIZE:channel_end]),
            "post_channels_sha256": _sha(data[channel_end:]),
            "post_channels_size": len(data) - channel_end,
        },
    }
    return report, [_sha(record) for record in records]


def compare(before: Path, after: Path) -> dict[str, Any]:
    left, left_records = inspect(before)
    right, right_records = inspect(after)
    if left["format"] != right["format"]:
        raise ValueError("file layouts differ")
    changed = [
        index for index, (old, new) in enumerate(zip(left_records, right_records))
        if old != new
    ]
    return {
        "before": left,
        "after": right,
        "identical": left["sha256"] == right["sha256"],
        "changed_channel_records": changed,
        "header_changed": (
            left["regions"]["header_sha256"] != right["regions"]["header_sha256"]
        ),
        "post_channels_changed": (
            left["regions"]["post_channels_sha256"] !=
            right["regions"]["post_channels_sha256"]
        ),
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="command", required=True)
    report_parser = sub.add_parser("report")
    report_parser.add_argument("file", type=Path)
    compare_parser = sub.add_parser("compare")
    compare_parser.add_argument("before", type=Path)
    compare_parser.add_argument("after", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "report":
            result = inspect(args.file)[0]
        else:
            result = compare(args.before, args.after)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    print(json.dumps(result, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
