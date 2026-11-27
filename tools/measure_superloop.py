#!/usr/bin/env python3
"""Collect one VerifEye S1–S3 run over FT232 (USART2) and ST-LINK (USART3)."""

import argparse
from contextlib import nullcontext
from pathlib import Path
import sys
import time


def capture(cli, monitor, output, scenario, seconds, flood_hz):
    banner = f"MEASURE BEGIN scenario={scenario} ".encode("ascii")
    end = f"MEASURE END scenario={scenario}\r\n".encode("ascii")
    tail = b""

    def receive(marker=None):
        nonlocal tail
        data = monitor.read(4096)
        if data:
            output.write(data)
            output.flush()
            joined = tail + data
            tail = joined[-80:]
            return marker is not None and marker in joined
        return False

    monitor.reset_input_buffer()
    cli.reset_input_buffer()
    cli.write(f"measure start {scenario}\r".encode("ascii"))
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        if receive(banner):
            break
        cli.read(cli.in_waiting)
    else:
        raise RuntimeError("No MEASURE BEGIN on ST-LINK. Check the ports and stop any previous run.")

    command = b"echo s3\r" if scenario == "S3" else b"status\r"
    interval = 1.0 / flood_hz if scenario == "S3" else 2.0
    deadline = time.monotonic() + seconds
    next_command = time.monotonic()
    sent = 0
    try:
        while time.monotonic() < deadline:
            now = time.monotonic()
            if scenario != "S1" and now >= next_command:
                cli.write(command)
                sent += 1
                next_command = now + interval
            receive()
            cli.read(cli.in_waiting)
    except KeyboardInterrupt:
        pass

    deadline = time.monotonic() + 30
    next_stop = time.monotonic()
    while time.monotonic() < deadline:
        now = time.monotonic()
        if now >= next_stop:
            cli.write(b"measure stop\r")
            next_stop = now + 1.0
        if receive(end):
            print(f"{scenario} complete. UART load commands sent: {sent}", file=sys.stderr)
            return
        cli.read(cli.in_waiting)
    raise RuntimeError("No MEASURE END on ST-LINK. Check the board and run 'measure stop' on FT232.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scenario", choices=("S1", "S2", "S3"))
    parser.add_argument("--cli", required=True, help="FT232 COM port (USART2)")
    parser.add_argument("--log", required=True, help="ST-LINK COM port (USART3)")
    parser.add_argument("--seconds", type=int, default=30)
    parser.add_argument("--flood-hz", type=int, default=100, help="Maximum S3 commands per second")
    parser.add_argument("--out", type=Path, help="Save the USART3 log to this file")
    args = parser.parse_args()
    if args.cli.casefold() == args.log.casefold():
        parser.error("--cli and --log must be different ports")
    if args.seconds < 1 or not 1 <= args.flood_hz <= 500:
        parser.error("--seconds must be positive and --flood-hz must be between 1 and 500")

    try:
        import serial
    except ImportError:
        parser.error("Install pyserial in the Python environment used to run this script.")

    try:
        with serial.Serial(args.cli, 115200, timeout=0, write_timeout=0.5) as cli, \
             serial.Serial(args.log, 115200, timeout=0.002) as monitor, \
             (args.out.open("xb") if args.out else nullcontext(sys.stdout.buffer)) as output:
            capture(cli, monitor, output, args.scenario, args.seconds, args.flood_hz)
    except (OSError, RuntimeError, serial.SerialException) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
