import collections
from concurrent.futures import ThreadPoolExecutor
import importlib
import io
import json
from pathlib import Path
import queue
import struct
import sys
import tempfile
import threading
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
c = importlib.import_module('camera_capture')


def metadata():
    m = dict.fromkeys(c.FIELDS, 0)
    m.update(schema_version=1, state=3, sequence=10, buffer_address=0x20000800,
             payload_bytes=153600, width=320, height=240, stride_bytes=640,
             dma_words=38400, events=3, guard_before_ok=1, guard_after_ok=1,
             capture_elapsed_us=128000)
    return m


class Debugger:
    def __init__(self):
        self.m, self.calls, self.stops = metadata(), [], collections.deque()
    def value(self, expression):
        if '=' in expression:
            key, value = expression.strip('()').split(' = ')
            self.m[key.split('.')[-1]] = int(value)
            return int(value)
        return self.m[expression.split('.')[-1]]
    def cmd(self, cmd):
        self.calls.append(cmd)
        if cmd == '-exec-continue':
            command = self.m.get('command')
            if command == 2:
                self.m['state'] = 1
            if command == 1:
                self.m.update(state=3, sequence=self.m['sequence'] + 1)
            self.m['command'] = 0
        return '^done,bkpt={number="1"}'
    def stopped(self):
        return '*stopped,bkptno="1"'
    def memory(self, address, size):
        return b'\x00\xf8' * (size // 2)


class Serial:
    def __init__(self, lines=()):
        self.lines = iter(lines)
    def readline(self):
        return next(self.lines, b'')
    def reset_input_buffer(self):
        pass


class CaptureTests(unittest.TestCase):
    def session(self):
        mi = Debugger()
        s = c.Session(mi, Serial([b'CAMERA DONE state=3 result=0 seq=11\n']), [])
        s.safe = s.attached = s.verified = True
        s.mailbox_valid = True
        return s
    def test_series_uses_same_session_and_releases_between_frames(self):
        s = self.session()
        s.serial = Serial([f'CAMERA DONE state=3 result=0 seq={i}\n'.encode()
                           for i in (11, 12, 13)])
        def pause(seconds, next_frame, count):
            self.assertEqual((seconds, count), (5, 3))
            self.assertIn(next_frame, (2, 3))
            self.assertEqual(s.mi.m['state'], 1)
            self.assertFalse(s.safe)
            self.assertEqual(s.mi.calls[-1], '-exec-continue')
        with tempfile.TemporaryDirectory() as d, patch.object(c, 'countdown', side_effect=pause) as wait, \
             patch('sys.stdout', new_callable=io.StringIO) as output:
            png, m = c.capture_series(s, Path(d), 'hash', 'pink_cross', 3, 5)
            self.assertEqual(png.name, 'pink_cross_003.png')
            self.assertEqual(m['sequence'], 13)
            self.assertEqual(wait.call_count, 2)
            self.assertEqual(len(list(Path(d).iterdir())), 9)
            for i in (1, 2, 3):
                saved = json.loads((Path(d) / f'pink_cross_{i:03d}.json').read_text())
                self.assertEqual(saved['sequence'], 10 + i)
            self.assertNotIn('-target-detach', s.mi.calls)
            self.assertIn('[3/3] Capturing', output.getvalue())
            s.cleanup()
            self.assertEqual(s.mi.m['state'], 1)
            self.assertEqual(s.mi.calls.count('-target-detach'), 1)

    def test_series_failure_or_interrupt_keeps_completed_frames(self):
        for interrupted in (False, True):
            s = self.session()
            if interrupted:
                wait_effect = KeyboardInterrupt()
            else:
                wait_effect = None
                s.observe = Mock(side_effect=[None, c.CaptureError('timeout')])
            with self.subTest(interrupted=interrupted), tempfile.TemporaryDirectory() as d, \
                 patch.object(c, 'countdown', side_effect=wait_effect), patch('sys.stdout', new_callable=io.StringIO):
                with self.assertRaises(KeyboardInterrupt if interrupted else c.CaptureError):
                    c.capture_series(s, Path(d), 'hash', 'pink_cross', 3, 5)
                self.assertEqual(sorted(p.name for p in Path(d).iterdir()),
                                 ['pink_cross_001.json', 'pink_cross_001.png', 'pink_cross_001.rgb565'])
                s.cleanup()
                self.assertEqual(s.mi.calls[-1], '-target-detach')

    def test_countdown_uses_elapsed_time_and_reports_remaining_seconds(self):
        clock = [0.0]
        with patch.object(c.time, 'monotonic', side_effect=lambda: clock[0]), \
             patch.object(c.time, 'sleep', side_effect=lambda seconds: clock.__setitem__(0, clock[0] + seconds)), \
             patch('sys.stdout', new_callable=io.StringIO) as output:
            c.countdown(2.5, 2, 25)
        self.assertEqual(clock[0], 2.5)
        for seconds in (3, 2, 1):
            self.assertIn(f'Next frame 2/25 in {seconds} s', output.getvalue())

    def test_invalid_series_arguments(self):
        for value in ('0', '-1', '1.5', 'abc'):
            with self.assertRaises(c.argparse.ArgumentTypeError):
                c.positive_count(value)
        for value in ('-1', 'nan', 'inf', 'abc'):
            with self.assertRaises(c.argparse.ArgumentTypeError):
                c.capture_interval(value)
        self.assertEqual(c.positive_count('25'), 25)
        self.assertEqual(c.capture_interval('0'), 0)
        self.assertEqual(c.capture_interval('2.5'), 2.5)

    def test_capture_converts_fresh_frame_and_releases_detaches(self):
        for width, height in ((320, 240), (160, 120)):
            with self.subTest(mode=(width, height)), tempfile.TemporaryDirectory() as d:
                s = self.session()
                size = width * height * 2
                s.mi.m.update(width=width, height=height, stride_bytes=width * 2,
                              payload_bytes=size, dma_words=size // 4)
                out, m = s.capture(Path(d), 'elf-hash')
                self.assertRegex(out.name, r'^\d{8}-\d{6}-[0-9a-f]{8}\.png$')
                self.assertNotIn('label', m)
                self.assertEqual(m['sequence'], 11)
                png = out.with_suffix('.png').read_bytes()
                self.assertTrue(png.startswith(b'\x89PNG'))
                self.assertEqual(struct.unpack_from('>II', png, 16), (width, height))
                self.assertEqual(len(out.with_suffix('.rgb565').read_bytes()), size)
                self.assertEqual(len(list(Path(d).iterdir())), 3)
                self.assertEqual(m['elf_sha256'], 'elf-hash')
                s.cleanup()
                self.assertEqual(s.mi.m['state'], 1)
                self.assertEqual(s.mi.calls[-1], '-target-detach')

    def test_labeled_capture_saves_shared_stem_and_metadata(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            for index in (1, 2):
                png, metadata = self.session().capture(folder, 'elf-hash', 'red_circle')
                self.assertEqual(png.name, f'red_circle_{index:03d}.png')
                self.assertEqual(json.loads(png.with_suffix('.json').read_text()), metadata)
                self.assertEqual(metadata['label'], 'red_circle')
                self.assertEqual(png.with_suffix('.rgb565').stat().st_size, 153600)
            self.assertEqual(len(list(folder.iterdir())), 6)

    def test_partial_sets_reserve_indices_and_rollback_only_owned_files(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            for suffix in ('.json', '.rgb565', '.png', '.png.json'):
                path = folder / ('shape_007' + suffix)
                path.write_bytes(b'evidence')
                with self.assertRaisesRegex(RuntimeError, 'conversion failed'):
                    with c.reserve_output(folder, 'shape') as out:
                        self.assertEqual(out.name, 'shape_008')
                        raise RuntimeError('conversion failed')
                self.assertEqual(list(folder.iterdir()), [path])
                self.assertEqual(path.read_bytes(), b'evidence')
                path.unlink()

    def test_concurrent_writers_have_exclusive_stems(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            barrier = threading.Barrier(4)
            def writer(value):
                barrier.wait(timeout=5)
                with c.reserve_output(folder, 'red_circle') as out:
                    out.with_suffix('.json').write_text(str(value))
                return out
            with ThreadPoolExecutor(max_workers=4) as pool:
                outputs = list(pool.map(writer, range(4)))
            self.assertEqual(sorted(out.name for out in outputs),
                             [f'red_circle_{i:03d}' for i in range(1, 5)])
            for i, out in enumerate(outputs):
                self.assertEqual(out.with_suffix('.json').read_text(), str(i))

    def test_invalid_labels(self):
        for label in ('', '../test', 'a/b', 'a\\b', 'a b', 'AUX', 'com1', 'a.', '-x',
                      'a&b', 'two\nlines', 'a' * 65):
            with self.subTest(label=label), self.assertRaises(c.argparse.ArgumentTypeError):
                c.class_label(label)

    def test_qvga_buffer_and_guards_must_fit_in_ram(self):
        m = metadata()
        last = 0x20080000 - 32 - m['payload_bytes']
        for address in (0x20000020, last):
            c.validate_layout(dict(m, buffer_address=address))
        for address in (0x20000000, last + 32, last - 1):
            with self.assertRaises(c.CaptureError):
                c.validate_layout(dict(m, buffer_address=address))

    def test_short_memory_read_produces_no_files(self):
        s = self.session()
        s.mi.memory = lambda address, size: bytes(size - 1)
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaisesRegex(c.CaptureError, 'Incomplete frame'):
                s.capture(Path(d) / 'frame', 'elf-hash')
            self.assertEqual(list(Path(d).iterdir()), [])

    def test_failed_camera_does_not_request_capture(self):
        s = self.session()
        s.mi.m.update(state=4, result=4, failed_register=0x5584)
        with self.assertRaisesRegex(c.CaptureError, '5584'):
            s.capture(Path('unused'), '')
        s.cleanup()
        self.assertNotIn('-exec-continue', s.mi.calls)
        self.assertEqual(s.mi.calls[-1], '-target-detach')
    def test_invalid_schema_and_format(self):
        for key in ('schema_version', 'width', 'height', 'byte_order', 'pixel_format', 'command',
                    'stride_bytes', 'payload_bytes', 'dma_words'):
            s = self.session()
            s.mi.m[key] = 99
            with self.assertRaises(c.CaptureError):
                s.capture(Path('unused'), '')
    def test_bad_completion_and_timeout_cleanup(self):
        for timeout in (False, True):
            s = self.session()
            if timeout:
                s.observe = lambda *a, **k: (_ for _ in ()).throw(c.CaptureError('timeout'))
            else:
                s.mi.m['guard_after_ok'] = 0
            with self.assertRaises(c.CaptureError):
                s.capture(Path('unused'), '')
            s.cleanup()
            self.assertEqual(s.mi.calls[-1], '-target-detach')
            if timeout:
                self.assertNotIn('-exec-interrupt', s.mi.calls)
    def test_serial_wait_is_bounded_and_two_live_statuses(self):
        s = c.Session(None, Serial(), [])
        with self.assertRaises(c.CaptureError):
            s.observe(timeout=.001)
        s.serial = Serial([b'=== SYSTEM STATUS 1', b'=== SYSTEM STATUS 2'])
        s.observe(timeout=.1)
    def test_probe_ambiguity_and_selection_excludes_ft232(self):
        ports = [SimpleNamespace(vid=0x0483, pid=0x374b, description='STLink', serial_number=x) for x in ('A', 'B')]
        ports.append(SimpleNamespace(vid=0x0403, pid=0x6001, description='FT232', serial_number='C'))
        with self.assertRaises(c.CaptureError):
            c.select_port(ports, None)
        self.assertEqual(c.select_port(ports, 'B').serial_number, 'B')
        with self.assertRaises(c.CaptureError):
            c.select_port(ports, 'C')
    def test_missing_elf_and_tools(self):
        with tempfile.TemporaryDirectory() as d, patch.object(c, 'ROOT', Path(d)):
            with self.assertRaisesRegex(c.CaptureError, 'Missing.*elf'):
                c.run(SimpleNamespace(probe=None), [])
        with patch.object(c.shutil, 'which', return_value=None), patch.object(c.Path, 'glob', return_value=[]):
            with self.assertRaisesRegex(c.CaptureError, 'Missing'):
                c.discover('missing.exe')
    def test_serial_and_server_conflicts_close_resources(self):
        from unittest.mock import Mock
        import io
        port = SimpleNamespace(vid=0x0483, pid=0x374b, description='STLink', serial_number='A', device='COM42')
        for conflict in ('serial', 'server'):
            connection = Mock()
            serial_module = SimpleNamespace(SerialException=OSError, Serial=Mock(return_value=connection))
            if conflict == 'serial':
                serial_module.Serial.side_effect = OSError('busy')
            process = SimpleNamespace(stdout=io.StringIO('probe busy'), poll=lambda: 1)
            with tempfile.TemporaryDirectory() as d:
                root = Path(d)
                (root / 'firmware/build').mkdir(parents=True)
                (root / 'firmware/build/firmware.elf').write_bytes(b'elf')
                with patch.object(c, 'ROOT', root), patch.object(c, 'flash_segments', return_value=[]), \
                     patch.object(c, 'discover', return_value='tool.exe'), \
                     patch.dict(sys.modules, {'serial': serial_module, 'serial.tools': SimpleNamespace(),
                         'serial.tools.list_ports': SimpleNamespace(comports=lambda: [port])}), \
                     patch.object(c.Session, 'observe'), patch.object(c.subprocess, 'Popen', return_value=process), \
                     patch.object(c.threading.Event, 'wait', return_value=False), patch.object(c.threading, 'Thread'):
                    with self.assertRaisesRegex(c.CaptureError, 'Close the ST-LINK serial monitor' if conflict == 'serial' else 'other debugger'):
                        c.run(SimpleNamespace(probe=None), [])
            if conflict == 'server':
                connection.close.assert_called_once()
                self.assertTrue(process.stdout.closed)

    def test_mi_error_timeout_and_early_stop(self):
        mi = c.MI.__new__(c.MI)
        mi.lines, mi.stops, mi.token = queue.Queue(), collections.deque(), 0
        mi.p = SimpleNamespace(stdin=__import__('io').StringIO())
        mi.lines.put('*stopped,bkptno="1"')
        mi.lines.put('1^done')
        mi.cmd('-exec-interrupt')
        self.assertIn('bkptno', mi.stopped())
        mi.lines.put('2^error,msg="probe busy"')
        with self.assertRaisesRegex(c.CaptureError, 'probe busy'):
            mi.cmd('-target-select remote localhost:1')
        with self.assertRaisesRegex(c.CaptureError, 'timeout'):
            mi.wait(lambda x: False, timeout=.001)
    def test_cleanup_removes_only_owned_breakpoint_even_if_release_fails(self):
        s = self.session()
        s.breakpoint = '7'
        s.release = lambda m: (_ for _ in ()).throw(c.CaptureError('release'))
        with self.assertRaisesRegex(c.CaptureError, 'release'):
            s.cleanup()
        self.assertEqual(s.mi.calls[-2:], ['-break-delete 7', '-target-detach'])


if __name__ == '__main__':
    unittest.main()
