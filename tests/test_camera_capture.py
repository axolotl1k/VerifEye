import collections
import importlib
from pathlib import Path
import queue
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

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
    def test_capture_converts_fresh_frame_and_releases_detaches(self):
        s = self.session()
        with tempfile.TemporaryDirectory() as d:
            out = Path(d) / 'frame'
            m = s.capture(out, 'elf-hash')
            self.assertEqual(m['sequence'], 11)
            self.assertTrue(out.with_suffix('.png').read_bytes().startswith(b'\x89PNG'))
            self.assertEqual(len(out.with_suffix('.rgb565').read_bytes()), 153600)
            self.assertEqual(len(list(Path(d).iterdir())), 3)
            self.assertEqual(m['elf_sha256'], 'elf-hash')
        s.cleanup()
        self.assertEqual(s.mi.m['state'], 1)
        self.assertEqual(s.mi.calls[-1], '-target-detach')
    def test_failed_camera_does_not_request_capture(self):
        s = self.session()
        s.mi.m.update(state=4, result=4, failed_register=0x5584)
        with self.assertRaisesRegex(c.CaptureError, '5584'):
            s.capture(Path('unused'), '')
        s.cleanup()
        self.assertNotIn('-exec-continue', s.mi.calls)
        self.assertEqual(s.mi.calls[-1], '-target-detach')
    def test_invalid_schema_and_format(self):
        for key in ('schema_version', 'width', 'byte_order', 'command'):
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
