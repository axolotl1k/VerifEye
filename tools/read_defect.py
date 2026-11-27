import argparse
from pathlib import Path
import re
import time

from capture_frame import png_bytes, rgb565_to_rgb

DEFAULT_OUTPUT = Path(__file__).resolve().parents[1] / "firmware/build/exports"
FILE_NAME = re.compile(r"(?:sim-)?([0-9a-f]{8})-([0-9a-f]{8})\.rgb565")
HEADER = re.compile(rb"VERIFEYE_RGB565_LE,1,(\d+),(\d+),(\d+),(\d+),(\d+),(\d+)\n")
PROMPT = re.compile(rb"(?:\r\n)?verifeye(?:-sim)?:/[^\r\n]*\$ ")
MAX_PAYLOAD = 320 * 240 * 2


def saved_frame(port, name, expected_sequence, expected_time):
    port.reset_input_buffer()
    port.write(b"\x1b\r\r")
    if not PROMPT.fullmatch(port.read_until(b"$ ", 128)):
        raise ValueError("No VerifEye prompt. Make sure the board is idle and check the UART port.")

    port.write(f"cat /defects/{name}\r".encode("ascii"))
    header = port.read_until(b"\n", 96)
    match = HEADER.fullmatch(header)
    if match is None:
        response = header.decode("ascii", errors="replace").strip()
        raise ValueError(f"Expected a saved frame header. Board response: {response or 'no response'}")

    sequence, captured_ms, width, height, stride, count = map(int, match.groups())
    if ((sequence, captured_ms) != (expected_sequence, expected_time) or
            not 1 <= width <= stride // 2 or height < 1 or
            not 0 < count <= MAX_PAYLOAD or count != stride * height):
        raise ValueError("Frame metadata does not match the filename or the RGB565 payload size.")

    payload = bytearray()
    deadline = time.monotonic() + 35
    while len(payload) < count and time.monotonic() < deadline:
        payload.extend(port.read(min(4096, count - len(payload))))
    if len(payload) != count:
        raise ValueError(f"Incomplete frame: received {len(payload)} of {count} bytes.")
    if not PROMPT.fullmatch(port.read_until(b"$ ", 128)):
        raise ValueError("The board did not confirm the end of the file.")

    row_bytes = width * 2
    packed = b"".join(payload[offset:offset + row_bytes] for offset in range(0, count, stride))
    return packed, width, height


def main():
    parser = argparse.ArgumentParser(description="Save a VerifEye LittleFS defect frame as PNG.")
    parser.add_argument("filename", help="name shown by ls /defects")
    parser.add_argument("--port", default="COM3", help="VerifEye USART2 port (default: COM3)")
    parser.add_argument("--output", type=Path, help="PNG path (default: firmware/build/exports)")
    args = parser.parse_args()

    match = FILE_NAME.fullmatch(args.filename)
    if match is None:
        parser.error("Pass the filename ending in .rgb565 as printed by ls /defects.")

    target = args.output or DEFAULT_OUTPUT / Path(args.filename).with_suffix(".png")
    if target.suffix.lower() != ".png":
        parser.error("The output filename must end in .png.")
    if target.exists():
        parser.error(f"Output already exists: {target.resolve()}")

    try:
        from serial import Serial, SerialException
    except ImportError:
        parser.exit(1, "Install pyserial with: python -m pip install pyserial\n")

    try:
        with Serial(args.port, 115200, timeout=0.5, write_timeout=2) as port:
            sequence, captured_ms = (int(value, 16) for value in match.groups())
            pixels, width, height = saved_frame(port, args.filename, sequence, captured_ms)
        image = png_bytes(rgb565_to_rgb(pixels, width, height, "little"), width, height)
        target.parent.mkdir(parents=True, exist_ok=True)
        with target.open("xb") as file:
            file.write(image)
    except SerialException as error:
        parser.exit(1, f"UART error on {args.port}: {error}\nClose the serial monitor and try again.\n")
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")

    print(f"{width} x {height} PNG: {target.resolve()}")


if __name__ == "__main__":
    main()
