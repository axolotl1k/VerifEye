#!/usr/bin/env python3
"""Strict packed RGB565 -> RGB PNG conversion (Python 3.9+, stdlib only)."""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib


def payload_length(width, height, byte_order):
    if (type(width) is not int or type(height) is not int or
            not 1 <= width <= 65535 or not 1 <= height <= 65535):
        raise ValueError("width and height must be integers in 1..65535")
    if byte_order not in ("little", "big"):
        raise ValueError("byte order must be explicitly 'little' or 'big'")
    size = width * height * 2
    if size > 128 * 1024 * 1024:
        raise ValueError("payload exceeds the converter's 128 MiB limit")
    return size


def rgb565_to_rgb(payload, width, height, byte_order):
    expected = payload_length(width, height, byte_order)
    if len(payload) != expected:
        raise ValueError(f"expected exactly {expected} bytes, got {len(payload)}")
    rgb = bytearray(width * height * 3)
    for index in range(width * height):
        offset = index * 2
        word = int.from_bytes(payload[offset:offset + 2], byte_order)
        red, green, blue = (word >> 11) & 31, (word >> 5) & 63, word & 31
        rgb[index * 3:index * 3 + 3] = bytes((
            (red << 3) | (red >> 2), (green << 2) | (green >> 4),
            (blue << 3) | (blue >> 2)))
    return bytes(rgb)


def png_bytes(rgb, width, height):
    if len(rgb) != width * height * 3:
        raise ValueError("RGB length does not match dimensions")

    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data +
                struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff))

    scanlines = b"".join(b"\0" + rgb[row * width * 3:(row + 1) * width * 3]
                         for row in range(height))
    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(scanlines)) + chunk(b"IEND", b""))


def validate_metadata(metadata, width, height, byte_order, digest):
    if not isinstance(metadata, dict):
        raise ValueError("metadata must be a JSON object")
    required = {
        "schema_version": 1, "state": 3, "result": 0,
        "width": width, "height": height, "payload_bytes": width * height * 2,
        "stride_bytes": width * 2, "pixel_format": 0,
        "byte_order": 0 if byte_order == "little" else 1,
        "dma_words": width * height * 2 // 4, "remaining_words": 0,
        "events": 3, "dcmi_error": 0, "dma_error": 0,
        "guard_before_ok": 1, "guard_after_ok": 1,
    }
    for key, value in required.items():
        if type(metadata.get(key)) is not int or metadata[key] != value:
            raise ValueError(f"metadata {key}: expected {value!r}, got {metadata.get(key)!r}")
    if type(metadata.get("sequence")) is not int or metadata["sequence"] <= 0:
        raise ValueError("metadata requires a positive frame sequence")
    if "raw_sha256" in metadata and metadata["raw_sha256"] != digest:
        raise ValueError("raw payload SHA-256 does not match metadata")


def convert(raw_path, output_path, width, height, byte_order, metadata_path=None):
    raw_path, output_path = Path(raw_path), Path(output_path)
    sidecar = output_path.with_suffix(output_path.suffix + ".json")
    if len({raw_path.resolve(), output_path.resolve(), sidecar.resolve()}) != 3:
        raise ValueError("raw input, PNG output, and output sidecar must be different files")
    if metadata_path and Path(metadata_path).resolve() in (output_path.resolve(), sidecar.resolve()):
        raise ValueError("output must not overwrite source metadata")
    expected = payload_length(width, height, byte_order)
    actual = raw_path.stat().st_size
    if actual != expected:
        raise ValueError(f"expected exactly {expected} bytes, got {actual}")
    payload = raw_path.read_bytes()
    digest = hashlib.sha256(payload).hexdigest()
    metadata = {}
    if metadata_path is not None:
        metadata = json.loads(Path(metadata_path).read_text(encoding="utf-8"))
        validate_metadata(metadata, width, height, byte_order, digest)
    rgb = rgb565_to_rgb(payload, width, height, byte_order)
    output_path.write_bytes(png_bytes(rgb, width, height))
    metadata.update({"raw_sha256": digest, "raw_file": raw_path.name,
                     "png_file": output_path.name, "conversion_width": width,
                     "conversion_height": height, "conversion_byte_order": byte_order,
                     "conversion_format": "RGB565:R5G6B5"})
    sidecar.write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    return sidecar


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("raw", type=Path)
    parser.add_argument("png", type=Path)
    parser.add_argument("--width", type=int, required=True)
    parser.add_argument("--height", type=int, required=True)
    parser.add_argument("--byte-order", choices=("little", "big"), required=True)
    parser.add_argument("--metadata", type=Path,
                        help="validate a completed frame's debugger JSON metadata")
    args = parser.parse_args(argv)
    try:
        sidecar = convert(args.raw, args.png, args.width, args.height,
                          args.byte_order, args.metadata)
    except (ValueError, OSError) as error:
        parser.error(str(error))
    print(f"PNG: {args.png}; metadata: {sidecar}")


if __name__ == "__main__":
    main()
