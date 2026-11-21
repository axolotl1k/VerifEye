"""Capture fresh VerifEye frames in one debugger session; never flash or reset."""
import argparse
from collections import deque
from contextlib import ExitStack, contextmanager
import hashlib
import json
import math
import os
from pathlib import Path
import queue
import re
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
import uuid

from capture_frame import convert, validate_metadata

ROOT = Path(__file__).resolve().parents[1]
FIELDS = ('schema_version state result sequence buffer_address payload_bytes width height '
          'stride_bytes pixel_format byte_order color_bars dma_words remaining_words events '
          'dcmi_error dma_error guard_before_ok guard_after_ok dcache_enabled sensor_error '
          'failed_register expected_register_value observed_register_value timestamp_resolution_us '
          'capture_elapsed_us started_at_us captured_at_us processed_at_us command').split()
FLAGS = subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0


class CaptureError(Exception):
    pass


def class_label(value):
    if (not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,63}', value) or
            re.fullmatch(r'CON|PRN|AUX|NUL|(?:COM|LPT)[1-9]', value, re.I)):
        raise argparse.ArgumentTypeError(
            'use 1–64 ASCII letters, digits, underscores or hyphens, starting with a '
            'letter or digit and avoiding reserved Windows device names')
    return value


def positive_count(value):
    try:
        count = int(value)
    except ValueError:
        raise argparse.ArgumentTypeError('count must be a positive integer') from None
    if count < 1:
        raise argparse.ArgumentTypeError('count must be a positive integer')
    return count


def capture_interval(value):
    try:
        interval = float(value)
    except ValueError:
        raise argparse.ArgumentTypeError('interval must be a finite number of seconds, at least 0') from None
    if not math.isfinite(interval) or interval < 0:
        raise argparse.ArgumentTypeError('interval must be a finite number of seconds, at least 0')
    return interval


def countdown(seconds, next_frame, count):
    deadline = time.monotonic() + seconds
    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        print(f'\rNext frame {next_frame}/{count} in {math.ceil(remaining)} s...   ',
              end='', flush=True)
        time.sleep(min(1, remaining))
    if seconds:
        print('\r' + ' ' * 72 + '\r', end='', flush=True)


def capture_series(session, directory, elf_hash, label, count, interval):
    for index in range(1, count + 1):
        print(f'[{index}/{count}] Capturing...', flush=True)
        png, metadata = session.capture(directory, elf_hash, label)
        print(f"Captured frame {metadata['sequence']}: {metadata['width']}x{metadata['height']}, "
              f"{metadata['capture_elapsed_us'] / 1000:g} ms\nSaved: {png}", flush=True)
        if index < count:
            session.release(metadata)
            session.safe = False
            session.mi.cmd('-exec-continue')
            countdown(interval, index + 1, count)
            session.entry(interrupt=True)
    return png, metadata


@contextmanager
def reserve_output(directory, label=None):
    suffixes = ('.rgb565', '.json', '.png', '.png.json')
    if label is not None:
        class_label(label)
        pattern = re.compile(re.escape(label) + r'_([0-9]+)\.(?:rgb565|json|png(?:\.json)?)$', re.I)
        indices = (int(match[1]) for p in directory.iterdir() if (match := pattern.fullmatch(p.name)))
        index = max(indices, default=0) + 1
    while True:
        if label is None:
            stem = time.strftime('%Y%m%d-%H%M%S') + '-' + uuid.uuid4().hex[:8]
        else:
            stem = f'{label}_{index:03d}'
            index += 1
        out = directory / stem
        with ExitStack() as rollback:
            try:
                for suffix in suffixes:
                    path = out.with_suffix(suffix)
                    path.touch(exist_ok=False)
                    rollback.callback(path.unlink, missing_ok=True)
            except FileExistsError:
                continue
            yield out
            out.with_suffix('.png.json').unlink()
            rollback.pop_all()
            return


def validate_layout(m):
    width, height = m['width'], m['height']
    if (width, height) not in ((160, 120), (320, 240)):
        raise CaptureError('Unsupported camera dimensions.')
    stride = width * 2
    size = stride * height
    if (m['pixel_format'] != 0 or m['byte_order'] != 0 or
            m['stride_bytes'] != stride or m['payload_bytes'] != size or
            m['dma_words'] != size // 4):
        raise CaptureError('Invalid packed RGB565 frame layout.')
    address = m['buffer_address']
    if address % 32 or not 0x20000020 <= address <= 0x20080000 - 32 - size:
        raise CaptureError('Invalid DMA buffer address or guard range.')


def camera_error(m):
    return (f"Camera state={m['state']} result={m['result']} dcmi={m['dcmi_error']} "
            f"dma={m['dma_error']} sensor={m['sensor_error']} reg=0x{m['failed_register']:04x}. "
            'Check camera power/wiring; retain diagnostics before manual recovery.')


def discover(name):
    found = shutil.which(name)
    if found:
        return found
    found = sorted(Path('C:/ST').glob('STM32CubeIDE*/STM32CubeIDE/plugins/**/' + name))
    if not found:
        raise CaptureError(f'Missing {name}. Install STM32CubeIDE or add its tools to PATH.')
    return str(found[-1])


def select_port(ports, probe):
    candidates = [p for p in ports if p.vid == 0x0483 and p.serial_number
                  and ('STLINK' in p.description.upper().replace('-', '') or p.pid in (0x374B, 0x374E, 0x374F))]
    if probe:
        candidates = [p for p in candidates if p.serial_number == probe]
    if len(candidates) != 1:
        raise CaptureError('No unique ST-LINK VCP. Connect the board; select with '
                           '--probe SERIAL (make camera-capture CAMERA_CAPTURE_ARGS="--probe SERIAL"). '
                           'Found: ' + ', '.join(p.serial_number for p in candidates))
    return candidates[0]


def flash_segments(elf):
    data = elf.read_bytes()
    if data[:6] != b'\x7fELF\x01\x01' or struct.unpack_from('<H', data, 18)[0] != 40:
        raise CaptureError('Expected an ARM ELF32 little-endian firmware ELF.')
    offset = struct.unpack_from('<I', data, 28)[0]
    size, count = struct.unpack_from('<HH', data, 42)
    segments = []
    for i in range(count):
        kind, pos, _, address, length, _, _, _ = struct.unpack_from('<8I', data, offset + i * size)
        if kind == 1 and length and 0x08000000 <= address < address + length <= 0x08200000:
            segment = data[pos:pos + length]
            if len(segment) != length:
                raise CaptureError('Truncated ELF.')
            segments.append((address, segment))
    if not segments:
        raise CaptureError('ELF has no STM32 flash load segments.')
    return segments


class MI:
    def __init__(self, gdb, elf, log):
        self.log, self.lines, self.token = log, queue.Queue(), 0
        self.stops = deque()
        self.p = subprocess.Popen([gdb, '--quiet', '--nx', '--interpreter=mi2', str(elf)],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                  text=True, encoding='utf-8', errors='replace', creationflags=FLAGS)
        def read():
            for line in self.p.stdout:
                self.log.append(line.rstrip())
                self.lines.put(line.rstrip())
            self.lines.put('EOF')
        self.reader = threading.Thread(target=read, daemon=True)
        self.reader.start()

    def wait(self, predicate, timeout=15):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                line = self.lines.get(timeout=max(.01, deadline - time.monotonic()))
            except queue.Empty:
                break
            if line == 'EOF':
                raise CaptureError('GDB exited. Check ST-LINK connection and competing debugger sessions.')
            if predicate(line):
                return line
        raise CaptureError('Debugger timeout. Check power/connection; close other debugger sessions.')

    def cmd(self, command):
        self.token += 1
        prefix = str(self.token)
        self.p.stdin.write(prefix + command + '\n')
        self.p.stdin.flush()
        def response(line):
            if line.startswith('*stopped'):
                self.stops.append(line)
            return line.startswith(prefix + '^')
        result = self.wait(response)
        if '^error' in result:
            raise CaptureError('GDB: ' + result.split('^error', 1)[1])
        return result

    def stopped(self):
        return self.stops.popleft() if self.stops else self.wait(lambda s: s.startswith('*stopped'))

    def value(self, expression):
        result = self.cmd('-data-evaluate-expression ' + json.dumps(expression))
        return int(json.loads(re.search(r'value=("(?:[^"\\]|\\.)*")', result)[1]), 0)

    def memory(self, address, length):
        result = self.cmd(f'-data-read-memory-bytes {address} {length}')
        match = re.search(r'contents="([0-9a-fA-F]+)"', result)
        if not match or len(match[1]) != length * 2:
            raise CaptureError('Incomplete debugger memory read.')
        return bytes.fromhex(match[1])

    def close(self):
        if self.p.poll() is None:
            try:
                self.cmd('-gdb-exit')
                self.p.wait(timeout=3)
            except Exception:
                self.p.terminate()
                try:
                    self.p.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    self.p.kill()
        self.reader.join(timeout=2)
        self.p.stdin.close()
        self.p.stdout.close()


class Session:
    def __init__(self, mi, serial, log):
        self.mi, self.serial, self.log = mi, serial, log
        self.attached = self.safe = False
        self.breakpoint = None
        self.verified = False
        self.mailbox_valid = False

    def observe(self, pattern=None, timeout=8):
        deadline, statuses = time.monotonic() + timeout, 0
        while time.monotonic() < deadline:
            line = self.serial.readline().decode('utf-8', 'replace').strip()
            if line:
                self.log.append('UART ' + line)
            if pattern and re.search(pattern, line):
                return line
            if not pattern:
                if line.startswith('CAMERA DONE '):
                    return line
                if line.startswith('=== SYSTEM STATUS'):
                    statuses += 1
                    if statuses == 2:
                        return line  # Two live loops span the firmware's 1 s capture bound.
        raise CaptureError('No completed camera operation on ST-LINK UART. Check power and compatible firmware; inspect failure log.')

    def entry(self, interrupt=False):
        if interrupt:
            self.mi.stops.clear()
            self.mi.cmd('-exec-interrupt')
            self.mi.stopped()
        result = self.mi.cmd('-break-insert -t app_process')
        self.breakpoint = re.search(r'number="(\d+)"', result)[1]
        self.mi.stops.clear()
        self.mi.cmd('-exec-continue')
        stopped = self.mi.stopped()
        if f'bkptno="{self.breakpoint}"' not in stopped:
            raise CaptureError('Unexpected target stop; inspect failure log.')
        self.breakpoint = None
        self.safe = True

    def metadata(self):
        return {key: self.mi.value('g_camera_debug.' + key) for key in FIELDS}

    def write(self, field, value):
        self.mi.value(f'(g_camera_debug.{field} = {value})')

    def release(self, metadata):
        if metadata['state'] == 3:
            self.write('release_sequence', metadata['sequence'])
            self.write('command', 2)
            self.safe = False
            self.entry()  # Release only; no capture can start in this loop.
            if self.mi.value('g_camera_debug.state') != 1:
                raise CaptureError('Frame release failed; inspect camera diagnostics.')

    def capture(self, directory, elf_hash, label=None):
        self.mailbox_valid = False
        metadata = self.metadata()
        self.log.append('METADATA ' + json.dumps(metadata))
        validate_layout(metadata)
        if metadata['schema_version'] != 1 or metadata['command'] != 0:
            raise CaptureError('Incompatible schema or pending debugger command. Use matching firmware and retry.')
        self.mailbox_valid = True
        if metadata['state'] not in (1, 3):
            raise CaptureError(camera_error(metadata))
        self.release(metadata)
        old = metadata['sequence']
        self.serial.reset_input_buffer()
        self.write('command', 1)
        self.safe = False
        self.mi.cmd('-exec-continue')
        self.observe(r'^CAMERA DONE .*seq=\d+\b')
        self.entry(interrupt=True)
        metadata = self.metadata()
        self.log.append('METADATA ' + json.dumps(metadata))
        if metadata['sequence'] == old or metadata['sequence'] == 0:
            raise CaptureError('Frame sequence did not advance as expected.')
        validate_layout(metadata)
        width, height = metadata['width'], metadata['height']
        try:
            validate_metadata(metadata, width, height, 'little', '')
        except ValueError as error:
            raise CaptureError(f'{camera_error(metadata)} {error}') from error
        address = metadata['buffer_address']
        started = time.monotonic()
        size = metadata['payload_bytes']
        raw = self.mi.memory(address, size)
        if len(raw) != size:
            raise CaptureError('Incomplete frame read.')
        metadata.update(raw_sha256=hashlib.sha256(raw).hexdigest(), elf_sha256=elf_hash,
                        flash_verified=True, extraction_seconds=time.monotonic() - started)
        if label is not None:
            metadata['label'] = label
        with reserve_output(directory, label) as out:
            out.with_suffix('.rgb565').write_bytes(raw)
            out.with_suffix('.json').write_text(json.dumps(metadata, indent=2) + '\n', encoding='utf-8')
            convert(out.with_suffix('.rgb565'), out.with_suffix('.png'), width, height, 'little', out.with_suffix('.json'))
        return out.with_suffix('.png'), metadata

    def cleanup(self):
        if self.attached:
            try:
                if self.safe and self.verified and self.mailbox_valid:
                    self.release(self.metadata())
            finally:
                try:
                    if self.breakpoint:
                        self.mi.cmd('-break-delete ' + self.breakpoint)
                finally:
                    self.mi.cmd('-target-detach')


def run(args, log):
    elf = ROOT / 'firmware/build/firmware.elf'
    if not elf.is_file():
        raise CaptureError('Missing firmware/build/firmware.elf. Build and flash matching firmware yourself first.')
    segments = flash_segments(elf)
    gdb, server, programmer = (discover(n) for n in
                               ('arm-none-eabi-gdb.exe', 'ST-LINK_gdbserver.exe', 'STM32_Programmer_CLI.exe'))
    try:
        import serial
        from serial.tools.list_ports import comports
    except ImportError as error:
        raise CaptureError('Install the small serial dependency: python -m pip install pyserial') from error
    port = select_port(comports(), args.probe)
    try:
        connection = serial.Serial(port.device, 115200, timeout=.2)
    except serial.SerialException as error:
        raise CaptureError('Close the ST-LINK serial monitor and retry. ' + str(error)) from error
    mi = session = process = reader = None
    try:
        connection.reset_input_buffer()
        Session(None, connection, log).observe()
        with socket.socket() as sock:
            sock.bind(('127.0.0.1', 0))
            tcp = sock.getsockname()[1]
        process = subprocess.Popen([server, '-d', '-g', '-p', str(tcp), '-i', port.serial_number,
                                    '-cp', str(Path(programmer).parent)], stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, text=True, errors='replace', creationflags=FLAGS)
        ready = threading.Event()
        def server_output():
            for line in process.stdout:
                log.append('SERVER ' + line.rstrip())
                if 'Waiting for debugger connection' in line:
                    ready.set()
        reader = threading.Thread(target=server_output, daemon=True)
        reader.start()
        if not ready.wait(12) or process.poll() is not None:
            raise CaptureError('ST-LINK server unavailable. Close the other debugger session; check probe and power.')
        mi = MI(gdb, elf, log)
        session = Session(mi, connection, log)
        mi.cmd('-gdb-set mi-async on')
        session.attached = True
        mi.cmd(f'-target-select remote localhost:{tcp}')
        for address, data in segments:
            for pos in range(0, len(data), 8192):
                part = data[pos:pos + 8192]
                if mi.memory(address + pos, len(part)) != part:
                    raise CaptureError('Running flash differs from ELF. Flash the matching normal build yourself, then retry.')
        session.verified = True
        session.entry()
        outdir = ROOT / 'tests/results/camera-captures'
        outdir.mkdir(parents=True, exist_ok=True)
        return capture_series(session, outdir, hashlib.sha256(elf.read_bytes()).hexdigest(),
                              args.label, args.count, args.interval)
    finally:
        original = sys.exc_info()[0] is not None
        cleanup_error = None
        try:
            if session:
                session.cleanup()
        except Exception as error:
            log.append('CLEANUP ' + str(error))
            cleanup_error = error
        finally:
            def attempt(action):
                nonlocal cleanup_error
                try:
                    action()
                except Exception as error:
                    log.append('CLEANUP ' + str(error))
                    cleanup_error = cleanup_error or error
            if mi:
                attempt(mi.close)
            if process:
                def stop_server():
                    if process.poll() is None:
                        process.terminate()
                        try:
                            process.wait(timeout=3)
                        except subprocess.TimeoutExpired:
                            process.kill()
                            process.wait(timeout=3)
                    if reader:
                        reader.join(timeout=2)
                    process.stdout.close()
                attempt(stop_server)
            attempt(connection.close)
        if cleanup_error and not original:
            raise CaptureError('Frame saved, but detach/release failed; inspect diagnostics.') from cleanup_error


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--probe', help='ST-LINK serial number')
    parser.add_argument('--label', nargs='?', const=os.environ.get('VERIFEYE_CAPTURE_LABEL', ''),
                        type=class_label, help='class name for numbered capture files')
    parser.add_argument('--no-open', action='store_true')
    parser.add_argument('--count', type=positive_count, default=1,
                        help='number of fresh frames per connection (default: 1)')
    parser.add_argument('--interval', type=capture_interval, default=5,
                        help='repositioning pause in seconds after saving each frame (default: 5)')
    args = parser.parse_args()
    log = deque(maxlen=2000)
    try:
        png, metadata = run(args, log)
    except KeyboardInterrupt:
        print('\nCapture stopped. Previously saved frames are retained.', file=sys.stderr)
        return 130
    except Exception as error:
        folder = ROOT / 'tests/results/camera-captures'
        folder.mkdir(parents=True, exist_ok=True)
        path = folder / ('failure-' + uuid.uuid4().hex[:8] + '.log')
        path.write_text(str(error) + '\n' + '\n'.join(log), encoding='utf-8')
        print(f'Camera: {error}\nDiagnostics: {path}', file=sys.stderr)
        return 1
    print(f'Done: {args.count} frame(s) saved.', flush=True)
    if not args.no_open and os.name == 'nt':
        try:
            os.startfile(str(png))
        except OSError:
            print('Viewer unavailable; open the saved PNG manually.', file=sys.stderr)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
