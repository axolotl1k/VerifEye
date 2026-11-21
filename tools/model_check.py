"""Send one live model check over the ST-LINK serial port."""

import argparse
import re
import sys
import time

from camera_capture import CaptureError, select_port

RESULT = re.compile(
    r"MODEL CHECK OK seq=(\d+) class=\d+ name=(\w+) score_permille=(\d+) "
    r"capture_us=(\d+) preprocess_us=(\d+) invoke_us=(\d+) total_ms=(\d+)"
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe", help="ST-LINK serial number")
    args = parser.parse_args()
    try:
        import serial
        from serial.tools.list_ports import comports
    except ImportError:
        print("Install pyserial with python -m pip install pyserial.", file=sys.stderr)
        return 1

    try:
        port = select_port(comports(), args.probe)
        with serial.Serial(port.device, 115200, timeout=0.2, write_timeout=1) as monitor:
            monitor.reset_input_buffer()
            print("Checking one camera frame...", flush=True)
            monitor.write(b"infer\r")
            deadline = time.monotonic() + 5
            while time.monotonic() < deadline:
                line = monitor.readline().decode("ascii", errors="replace").strip()
                if match := RESULT.fullmatch(line):
                    sequence, label, score, capture, preprocess, invoke, total = match.groups()
                    print(f"Frame {sequence}: {label} (score {int(score) / 1000:.3f})")
                    print(f"Capture {int(capture) / 1000:g} ms | Preparation {int(preprocess) / 1000:.1f} ms "
                          f"| Inference {int(invoke) / 1000:.1f} ms | Total {total} ms")
                    return 0
                if line.startswith("MODEL CHECK ERROR "):
                    print(line, file=sys.stderr)
                    return 1
            raise CaptureError("No model result. Flash firmware built with INFERENCE_LIVE=1.")
    except (CaptureError, serial.SerialException) as error:
        print(f"Model check: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
