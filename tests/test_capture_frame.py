import importlib.util
import json
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

SPEC = importlib.util.spec_from_file_location(
    "capture_frame", Path(__file__).resolve().parents[1] / "tools/capture_frame.py")
converter = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(converter)


class ConverterTests(unittest.TestCase):
    def test_known_colors_both_byte_orders(self):
        words = [0xffff, 0xffe0, 0x07ff, 0x07e0, 0xf81f, 0xf800, 0x001f, 0]
        expected = bytes([255, 255, 255, 255, 255, 0, 0, 255, 255, 0, 255, 0,
                          255, 0, 255, 255, 0, 0, 0, 0, 255, 0, 0, 0])
        for order in ("little", "big"):
            payload = b"".join(word.to_bytes(2, order) for word in words)
            self.assertEqual(converter.rgb565_to_rgb(payload, 8, 1, order), expected)

    def test_incorrect_lengths_and_arguments(self):
        for length in (0, 1, 38399, 38401, 38404):
            with self.assertRaises(ValueError):
                converter.rgb565_to_rgb(bytes(length), 160, 120, "little")
        for width, height, order in ((0, 1, "little"), (-1, 1, "little"),
                                      (1, 65536, "little"), (True, 1, "little"),
                                      (1, 1, None), (1, 1, "native"),
                                      (65535, 65535, "big")):
            with self.assertRaises(ValueError):
                converter.payload_length(width, height, order)

    def test_png_file_pixels_crc_and_sidecar(self):
        with tempfile.TemporaryDirectory() as directory:
            raw, png = Path(directory) / "frame.raw", Path(directory) / "frame.png"
            raw.write_bytes(bytes.fromhex("00f8e0071f00ffff"))
            sidecar = converter.convert(raw, png, 2, 2, "little")
            image = png.read_bytes()
            self.assertEqual(image[:8], b"\x89PNG\r\n\x1a\n")
            offset, compressed = 8, b""
            while offset < len(image):
                length = struct.unpack(">I", image[offset:offset + 4])[0]
                kind = image[offset + 4:offset + 8]
                data = image[offset + 8:offset + 8 + length]
                crc = struct.unpack(">I", image[offset + 8 + length:offset + 12 + length])[0]
                self.assertEqual(crc, zlib.crc32(kind + data) & 0xffffffff)
                if kind == b"IHDR":
                    self.assertEqual(struct.unpack(">IIBBBBB", data), (2, 2, 8, 2, 0, 0, 0))
                if kind == b"IDAT":
                    compressed += data
                offset += 12 + length
            self.assertEqual(zlib.decompress(compressed),
                             b"\0\xff\0\0\0\xff\0\0\0\0\xff\xff\xff\xff")
            self.assertEqual(len(json.loads(sidecar.read_text())["raw_sha256"]), 64)

    def test_metadata_rejects_failed_or_mismatched_frames(self):
        metadata = dict(schema_version=1, state=3, result=0, width=160, height=120,
                        payload_bytes=38400, stride_bytes=320, pixel_format=0,
                        byte_order=0, dma_words=9600, remaining_words=0, events=3,
                        dcmi_error=0, dma_error=0, guard_before_ok=1,
                        guard_after_ok=1, sequence=1, raw_sha256="abc")
        converter.validate_metadata(metadata, 160, 120, "little", "abc")
        for key in metadata:
            invalid = metadata.copy()
            invalid[key] = "invalid"
            with self.assertRaises(ValueError, msg=key):
                converter.validate_metadata(invalid, 160, 120, "little", "abc")
        with self.assertRaises(ValueError):
            converter.validate_metadata([], 160, 120, "little", "abc")

    def test_converter_does_not_write_on_malformed_input_or_overwrite_raw(self):
        with tempfile.TemporaryDirectory() as directory:
            raw, png = Path(directory) / "frame.raw", Path(directory) / "frame.png"
            raw.write_bytes(b"\0")
            with self.assertRaises(ValueError):
                converter.convert(raw, png, 1, 1, "little")
            self.assertFalse(png.exists())
            raw.write_bytes(b"\0\0")
            with self.assertRaises(ValueError):
                converter.convert(raw, raw, 1, 1, "little")


if __name__ == "__main__":
    unittest.main()
