"""Unit tests for PCM buffer alignment and Wi-Fi uplink error handling in audio_engine."""

from __future__ import annotations

import array
import importlib
import math
import os
import queue
import socket
import struct
import sys
import tempfile
import threading
import types
import unittest
from unittest import mock

PC_COMPANION_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
if PC_COMPANION_DIR not in sys.path:
    sys.path.insert(0, PC_COMPANION_DIR)


def _install_stub_modules():
    """Install minimal stubs for Windows-only or optional dependencies when absent."""
    if "winreg" not in sys.modules:
        winreg_stub = types.ModuleType("winreg")
        winreg_stub.HKEY_LOCAL_MACHINE = 0
        winreg_stub.OpenKey = mock.MagicMock()
        winreg_stub.EnumKey = mock.MagicMock()
        winreg_stub.QueryValueEx = mock.MagicMock()
        sys.modules["winreg"] = winreg_stub

    if "pyaudiowpatch" not in sys.modules:
        pa_stub = types.ModuleType("pyaudiowpatch")
        pa_stub.paInt16 = 8
        pa_stub.paWASAPI = 13
        pa_stub.PyAudio = mock.MagicMock
        sys.modules["pyaudiowpatch"] = pa_stub

    if "numpy" not in sys.modules:
        try:
            importlib.import_module("numpy")
        except ImportError:
            sys.modules["numpy"] = _build_numpy_shim()


def _build_numpy_shim() -> types.ModuleType:
    """Minimal NumPy shim matching real NumPy int16 frombuffer alignment semantics."""
    np_mod = types.ModuleType("numpy")
    np_mod.int16 = "int16"
    np_mod.float32 = "float32"

    class _FakeArray:
        def __init__(self, data, dtype="float32"):
            self._data = list(data)
            self.dtype = dtype

        def __len__(self):
            return len(self._data)

        def __iter__(self):
            return iter(self._data)

        def __getitem__(self, item):
            return self._data[item]

        def __setitem__(self, key, value):
            if isinstance(key, slice):
                indices = range(*key.indices(len(self._data)))
                for idx in indices:
                    self._data[idx] = float(value) if self.dtype == "float32" else int(value)
            else:
                self._data[key] = value

        def astype(self, dtype):
            if dtype == "float32":
                return _FakeArray([float(v) for v in self._data], dtype="float32")
            if dtype == "int16":
                return _FakeArray([max(-32768, min(32767, int(v))) for v in self._data], dtype="int16")
            return _FakeArray(self._data, dtype=dtype)

        def __truediv__(self, other):
            return _FakeArray([v / other for v in self._data], dtype="float32")

        def __mul__(self, other):
            return _FakeArray([v * other for v in self._data], dtype="float32")

        def __imul__(self, other):
            self._data = [v * other for v in self._data]
            return self

        def __pow__(self, power):
            return _FakeArray([v ** power for v in self._data], dtype="float32")

        def reshape(self, *_args):
            return self

        def tobytes(self):
            if self.dtype == "int16":
                arr = array.array("h", [max(-32768, min(32767, int(v))) for v in self._data])
                return arr.tobytes()
            raise NotImplementedError(f"tobytes unsupported for dtype={self.dtype}")

    def frombuffer(buf, dtype="int16"):
        if dtype != "int16":
            raise NotImplementedError(f"frombuffer unsupported for dtype={dtype}")
        if len(buf) % 2 != 0:
            raise ValueError("buffer size must be a multiple of element size")
        arr = array.array("h")
        arr.frombytes(buf)
        return _FakeArray(arr, dtype="int16")

    def clip(a, a_min, a_max, out=None):
        clipped = [max(a_min, min(a_max, v)) for v in a]
        if out is not None:
            out._data = clipped
            return out
        return _FakeArray(clipped, dtype=a.dtype)

    def mean(a):
        return sum(a) / len(a) if len(a) else 0.0

    def sqrt(v):
        return math.sqrt(v)

    def tanh(a):
        return _FakeArray([math.tanh(v) for v in a], dtype="float32")

    def linspace(start, stop, num, endpoint=True):
        if num <= 0:
            return _FakeArray([], dtype="float32")
        if endpoint:
            step = (stop - start) / (num - 1) if num > 1 else 0.0
        else:
            step = (stop - start) / num
        return _FakeArray([start + i * step for i in range(num)], dtype="float32")

    def interp(x, xp, fp):
        if not len(xp):
            return _FakeArray([], dtype="float32")
        out = []
        for xv in x:
            if xv <= xp[0]:
                out.append(fp[0])
            elif xv >= xp[-1]:
                out.append(fp[-1])
            else:
                for idx in range(len(xp) - 1):
                    if xp[idx] <= xv <= xp[idx + 1]:
                        t = (xv - xp[idx]) / (xp[idx + 1] - xp[idx])
                        out.append(fp[idx] + t * (fp[idx + 1] - fp[idx]))
                        break
        return _FakeArray(out, dtype="float32")

    def column_stack(tup):
        a, b = tup
        interleaved = []
        for va, vb in zip(a, b):
            interleaved.append(va)
            interleaved.append(vb)
        return _FakeArray(interleaved, dtype=a.dtype)

    np_mod.ndarray = _FakeArray
    np_mod.frombuffer = frombuffer
    np_mod.clip = clip
    np_mod.mean = mean
    np_mod.sqrt = sqrt
    np_mod.tanh = tanh
    np_mod.linspace = linspace
    np_mod.interp = interp
    np_mod.column_stack = column_stack
    return np_mod


_install_stub_modules()

import audio_engine  # noqa: E402
import protocol as P  # noqa: E402


class _FakeUdpSocket:
    """In-memory UDP socket feeding a scripted sequence of datagrams to _wifi_uplink_worker."""

    def __init__(self, packets, drained_event: threading.Event):
        self._packets = list(packets)
        self._index = 0
        self._drained_event = drained_event
        self.closed = False

    def setsockopt(self, *_args, **_kwargs):
        pass

    def bind(self, _addr):
        pass

    def settimeout(self, _timeout):
        pass

    def recvfrom(self, _bufsize):
        if self._index < len(self._packets):
            pkt = self._packets[self._index]
            self._index += 1
            return pkt, ("192.168.1.55", 50000)
        self._drained_event.set()
        raise socket.timeout()

    def close(self):
        self.closed = True


class AudioEnginePcmAndUplinkTests(unittest.TestCase):
    def setUp(self):
        self._tmp_dir = tempfile.TemporaryDirectory()
        self._env_patch = mock.patch.dict(os.environ, {"APPDATA": self._tmp_dir.name})
        self._env_patch.start()
        self.engine = audio_engine.NomiAudioEngine()
        self.engine._out_rate = 16000
        self.engine._out_channels = 1

    def tearDown(self):
        self.engine._running = False
        self._env_patch.stop()
        self._tmp_dir.cleanup()

    def test_push_mic_pcm_ignores_empty_and_single_byte_payloads(self):
        with mock.patch.object(audio_engine.np, "frombuffer", wraps=audio_engine.np.frombuffer) as frombuf_spy, \
             mock.patch.object(audio_engine, "resample_int16_mono", wraps=audio_engine.resample_int16_mono) as resample_spy:
            self.engine._push_mic_pcm(b"", 16000, False)
            self.engine._push_mic_pcm(b"\x7f", 16000, False)

            frombuf_spy.assert_not_called()
            resample_spy.assert_not_called()
            self.assertTrue(self.engine._out_queue.empty())
            self.assertEqual(self.engine.status.sample_rate, 0)

    def test_push_mic_pcm_truncates_odd_length_payload_to_even_alignment(self):
        # 2 valid int16 samples (4 bytes) + 1 trailing odd byte = 5 bytes total
        valid_pcm = struct.pack("<hh", 1000, -1000)
        odd_pcm = valid_pcm + b"\xaa"

        self.engine._push_mic_pcm(odd_pcm, 16000, False)

        queued = self.engine._out_queue.get_nowait()
        self.assertEqual(queued, valid_pcm)
        self.assertEqual(self.engine.status.sample_rate, 16000)
        self.assertGreater(self.engine.status.mic_level, 0.0)

    def test_push_mic_pcm_valid_even_payload_decodes_identically(self):
        valid_pcm = struct.pack("<hhh", 500, -500, 1500)

        self.engine._push_mic_pcm(valid_pcm, 16000, False)

        queued = self.engine._out_queue.get_nowait()
        self.assertEqual(queued, valid_pcm)
        self.assertEqual(self.engine.status.sample_rate, 16000)
        self.assertFalse(self.engine.status.muted)

    def test_wifi_uplink_worker_survives_malformed_and_odd_datagrams(self):
        valid_pcm = struct.pack("<hh", 2000, -2000)
        odd_header = struct.pack("!BBBBH", P.TYPE_MIC_AUDIO, P.FLAG_DUPLEX, 85, 16, 1)
        valid_header = struct.pack("!BBBBH", P.TYPE_MIC_AUDIO, P.FLAG_DUPLEX, 86, 16, 2)

        packets = [
            b"",                          # 0-byte datagram
            b"\x01",                      # 1-byte datagram
            odd_header + b"\xff",         # 7-byte datagram (6-byte header + 1-byte odd payload)
            odd_header + valid_pcm + b"\x01",  # 11-byte datagram (odd PCM payload >= 3 bytes)
            valid_header + valid_pcm,     # valid even-length TYPE_MIC_AUDIO datagram
        ]

        drained = threading.Event()
        fake_sock = _FakeUdpSocket(packets, drained)
        self.engine._running = True

        with mock.patch.object(audio_engine.socket, "socket", return_value=fake_sock):
            worker = threading.Thread(target=self.engine._wifi_uplink_worker, name="WiFiUpTest", daemon=True)
            worker.start()

            self.assertTrue(drained.wait(timeout=2.0), "Worker did not drain all scripted packets")
            self.assertTrue(worker.is_alive(), "WiFiUp worker thread died on malformed/odd packets")

            self.engine._running = False
            worker.join(timeout=2.0)

        self.assertFalse(worker.is_alive())
        queued_chunks = []
        while True:
            try:
                queued_chunks.append(self.engine._out_queue.get_nowait())
            except queue.Empty:
                break

        # The 11-byte packet (aligned to 4 bytes) and the valid 10-byte packet should both be enqueued
        self.assertEqual(queued_chunks, [valid_pcm, valid_pcm])
        self.assertEqual(self.engine.status.battery, 86)
        self.assertTrue(self.engine.status.connected)

    def test_wifi_uplink_worker_catches_value_error_and_struct_error_and_continues(self):
        valid_pcm = struct.pack("<hh", 1234, -1234)
        hdr1 = struct.pack("!BBBBH", P.TYPE_MIC_AUDIO, 0, 70, 16, 1)
        hdr2 = struct.pack("!BBBBH", P.TYPE_MIC_AUDIO, 0, 71, 16, 2)
        hdr3 = struct.pack("!BBBBH", P.TYPE_MIC_AUDIO, 0, 72, 16, 3)

        packets = [
            hdr1 + valid_pcm,
            hdr2 + valid_pcm,
            hdr3 + valid_pcm,
        ]

        drained = threading.Event()
        fake_sock = _FakeUdpSocket(packets, drained)
        self.engine._running = True

        real_push = self.engine._push_mic_pcm
        call_count = 0

        def flaky_push(pcm_bytes, sr, muted):
            nonlocal call_count
            call_count += 1
            if call_count == 1:
                raise ValueError("simulated alignment error")
            if call_count == 2:
                raise struct.error("simulated unpack error")
            return real_push(pcm_bytes, sr, muted)

        with mock.patch.object(audio_engine.socket, "socket", return_value=fake_sock), \
             mock.patch.object(self.engine, "_push_mic_pcm", side_effect=flaky_push):
            worker = threading.Thread(target=self.engine._wifi_uplink_worker, name="WiFiUpErrTest", daemon=True)
            worker.start()

            self.assertTrue(drained.wait(timeout=2.0), "Worker did not drain all scripted packets")
            self.assertTrue(worker.is_alive(), "WiFiUp worker thread died after ValueError/struct.error")

            self.engine._running = False
            worker.join(timeout=2.0)

        self.assertEqual(call_count, 3)
        self.assertEqual(self.engine._out_queue.get_nowait(), valid_pcm)
        self.assertEqual(self.engine.status.battery, 72)


if __name__ == "__main__":
    unittest.main()
