"""Multi-mode audio bridge engine for NomiWatchMic (USB ADB / Wi-Fi Duplex / BT SPP)."""

from __future__ import annotations

import os
import queue
import shutil
import socket
import struct
import subprocess
import threading
import time
import winreg
from dataclasses import dataclass
from typing import Callable, List, Optional, Tuple

import numpy as np
import pyaudiowpatch as pyaudio

import protocol as P
import wifi_crypto as WC


@dataclass
class AudioDevice:
    index: int
    name: str
    sample_rate: int
    channels: int
    is_loopback: bool = False


@dataclass
class EngineStatus:
    connected: bool = False
    active_transport: str = "未连接"  # USB / Wi-Fi / BT
    detail: str = "等待手表连接..."
    battery: int = -1
    muted: bool = False
    mic_level: float = 0.0
    spk_level: float = 0.0
    sample_rate: int = 0
    vbcable_found: bool = False


def find_adb() -> Optional[str]:
    adb = shutil.which("adb")
    if adb:
        return adb
    candidates = [
        os.path.expandvars(r"%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe"),
        r"C:\platform-tools\adb.exe",
    ]
    for c in candidates:
        if os.path.isfile(c):
            return c
    return None


def list_paired_bt_devices() -> List[Tuple[str, str]]:
    """Return list of (name, AA:BB:CC:DD:EE:FF) from Windows Bluetooth registry."""
    devices: List[Tuple[str, str]] = []
    key_path = r"SYSTEM\CurrentControlSet\Services\BTHPORT\Parameters\Devices"
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, key_path) as root:
            idx = 0
            while True:
                try:
                    sub_name = winreg.EnumKey(root, idx)
                    idx += 1
                except OSError:
                    break
                if len(sub_name) != 12:
                    continue
                mac = ":".join(sub_name[i : i + 2].upper() for i in range(0, 12, 2))
                friendly = mac
                try:
                    with winreg.OpenKey(root, sub_name) as dev_key:
                        raw, _ = winreg.QueryValueEx(dev_key, "Name")
                        if isinstance(raw, bytes):
                            friendly = raw.rstrip(b"\x00").decode("utf-8", errors="ignore") or mac
                        elif isinstance(raw, str):
                            friendly = raw
                except OSError:
                    pass
                devices.append((friendly, mac))
    except OSError:
        pass
    # Put Mi Watch first if present
    devices.sort(key=lambda item: (0 if "watch" in item[0].lower() or "mi" in item[0].lower() else 1, item[0]))
    return devices


def resample_int16_mono(samples: np.ndarray, src_rate: int, dst_rate: int) -> np.ndarray:
    if src_rate == dst_rate or len(samples) == 0:
        return samples
    dst_len = max(1, int(round(len(samples) * dst_rate / float(src_rate))))
    x_old = np.linspace(0.0, 1.0, len(samples), endpoint=False)
    x_new = np.linspace(0.0, 1.0, dst_len, endpoint=False)
    out = np.interp(x_new, x_old, samples.astype(np.float32))
    return np.clip(out, -32768, 32767).astype(np.int16)


class NomiAudioEngine:
    """Bridges Watch audio (USB / Wi-Fi / BT) with Windows virtual mic & WASAPI loopback."""

    def __init__(self, on_status: Optional[Callable[[EngineStatus], None]] = None):
        self.on_status = on_status
        self.status = EngineStatus()
        self._lock = threading.Lock()
        self._running = False

        # User settings
        self.mode_preference = "AUTO"  # AUTO (USB+Wi-Fi), USB, WIFI, BT
        self.output_device_index: Optional[int] = None  # Virtual mic sink (e.g. CABLE Input)
        self.loopback_device_index: Optional[int] = None  # PC audio source -> Watch speaker
        self.noise_gate_enabled = False
        self.echo_interlock_enabled = True  # Prevent Wi-Fi watch speaker -> watch mic feedback loop
        self.mic_boost = 1.0
        self.spk_volume = 1.0
        self.bt_target_mac: Optional[str] = None
        self._last_downlink_ts = 0.0

        # PyAudio
        self._pa: Optional[pyaudio.PyAudio] = None
        self._out_stream = None
        self._out_rate = 48000
        self._out_channels = 1
        self._out_queue: "queue.Queue[bytes]" = queue.Queue(maxsize=20)
        self._play_thread: Optional[threading.Thread] = None

        # Transport workers
        self._threads: List[threading.Thread] = []
        self._usb_sock: Optional[socket.socket] = None
        self._bt_sock: Optional[socket.socket] = None
        self._udp_disc_sock: Optional[socket.socket] = None
        self._udp_up_sock: Optional[socket.socket] = None
        self._udp_down_sock: Optional[socket.socket] = None
        self._wifi_peer_ip: Optional[str] = None
        self._wifi_duplex_active = True
        self._last_known_ip: Optional[str] = self._load_last_ip()
        self._wifi_last_seen = 0.0
        self._usb_active = False
        self._bt_active = False
        self._usb_reset_seq = 0

        # Paired Wi-Fi PSK and authenticated session state
        self._wifi_session_lock = threading.Lock()
        self._wifi_psk: Optional[bytes] = WC.load_wifi_psk_dpapi()
        self._wifi_session_id: int = 0
        self._wifi_w2p_key: Optional[bytes] = None
        self._wifi_p2w_key: Optional[bytes] = None
        self._wifi_tx_counter: int = 0
        self._wifi_rx_replay = WC.ReplayWindow()
        self._wifi_pending_hs: Optional[dict] = None

        # Noise gate state
        self._gate_gain = 1.0

    # ==================== DEVICE ENUMERATION ====================

    def refresh_devices(self) -> Tuple[List[AudioDevice], List[AudioDevice]]:
        pa = self._ensure_pa()
        outputs: List[AudioDevice] = []
        loopbacks: List[AudioDevice] = []
        vbcable_idx: Optional[int] = None
        default_lb_idx: Optional[int] = None

        # Default WASAPI speaker for default loopback selection
        default_spk_name = ""
        try:
            wasapi_info = pa.get_host_api_info_by_type(pyaudio.paWASAPI)
            default_spk = pa.get_device_info_by_index(wasapi_info["defaultOutputDevice"])
            default_spk_name = default_spk.get("name", "")
        except Exception:
            pass

        for i in range(pa.get_device_count()):
            try:
                info = pa.get_device_info_by_index(i)
            except Exception:
                continue
            name = info.get("name", f"Device {i}")
            rate = int(info.get("defaultSampleRate", 48000))
            if info.get("isLoopbackDevice", False):
                ch = max(1, int(info.get("maxInputChannels", 2)))
                # Exclude VB-Cable from loopback choices to prevent accidental mic->speaker feedback loop
                if "vb-audio" not in name.lower() and "cable input" not in name.lower():
                    loopbacks.append(AudioDevice(i, name, rate, ch, is_loopback=True))
                    if default_spk_name and default_spk_name in name and default_lb_idx is None:
                        default_lb_idx = i
            elif int(info.get("maxOutputChannels", 0)) > 0:
                host_api = pa.get_host_api_info_by_index(info["hostApi"]).get("name", "")
                if "WASAPI" in host_api or "MME" in host_api or "DirectSound" in host_api:
                    ch = min(2, int(info.get("maxOutputChannels", 1)))
                    # Prefer WASAPI / MME clean entries
                    if "MME" in host_api or "WASAPI" in host_api:
                        outputs.append(AudioDevice(i, f"{name} [{host_api}]", rate, ch))
                        if "cable input" in name.lower():
                            if vbcable_idx is None or "WASAPI" in host_api:
                                vbcable_idx = i

        self.status.vbcable_found = vbcable_idx is not None
        if self.output_device_index is None:
            if vbcable_idx is not None:
                self.output_device_index = vbcable_idx
            elif outputs:
                self.output_device_index = outputs[0].index
        if self.loopback_device_index is None:
            if default_lb_idx is not None:
                self.loopback_device_index = default_lb_idx
            elif loopbacks:
                self.loopback_device_index = loopbacks[0].index

        return outputs, loopbacks

    def _ensure_pa(self) -> pyaudio.PyAudio:
        if self._pa is None:
            self._pa = pyaudio.PyAudio()
        return self._pa

    # ==================== LIFECYCLE ====================

    def start(self):
        if self._running:
            return
        self._running = True
        self._ensure_pa()
        self.refresh_devices()
        self._open_output_stream()

        self._play_thread = threading.Thread(target=self._output_writer_loop, name="OutWriter", daemon=True)
        self._play_thread.start()

        self._threads = [
            threading.Thread(target=self._usb_worker, name="USBWorker", daemon=True),
            threading.Thread(target=self._wifi_discovery_worker, name="WiFiDisc", daemon=True),
            threading.Thread(target=self._wifi_uplink_worker, name="WiFiUp", daemon=True),
            threading.Thread(target=self._wifi_downlink_worker, name="WiFiDown", daemon=True),
            threading.Thread(target=self._bt_worker, name="BTWorker", daemon=True),
        ]
        for t in self._threads:
            t.start()

    def stop(self):
        self._running = False
        self._close_sockets()
        try:
            self._out_queue.put_nowait(b"")
        except Exception:
            pass
        for t in self._threads:
            t.join(timeout=1.0)
        if self._play_thread:
            self._play_thread.join(timeout=1.0)
        self._close_output_stream()
        if self._pa is not None:
            try:
                self._pa.terminate()
            except Exception:
                pass
            self._pa = None

    def set_mode_preference(self, mode: str):
        self.mode_preference = mode
        # Reset non-selected active connections
        if mode != "USB" and mode != "AUTO" and self._usb_sock:
            self._safe_close(self._usb_sock)
        if mode in ("USB", "AUTO"):
            self._usb_reset_seq += 1
        if mode != "BT" and self._bt_sock:
            self._safe_close(self._bt_sock)
        if mode not in ("WIFI", "WIFI_MIC", "AUTO"):
            self._clear_wifi_session()
        elif mode == "WIFI_MIC":
            self._wifi_duplex_active = False

    def set_output_device(self, device_index: int):
        self.output_device_index = device_index
        if self._running:
            self._open_output_stream()

    def set_loopback_device(self, device_index: int):
        self.loopback_device_index = device_index

    def send_remote_mute(self, mute: bool):
        flags = P.FLAG_MUTED if mute else 0
        self.status.muted = mute
        self._emit_status()
        # Send over whichever transport is active
        if self._usb_sock:
            try:
                pkt = P.MAGIC + struct.pack("!BBBBH", P.TYPE_CTRL, flags, 0, 0, 0)
                self._usb_sock.sendall(pkt)
            except Exception:
                pass
        if self._bt_sock:
            try:
                pkt = P.MAGIC + struct.pack("!BBBBH", P.TYPE_CTRL, flags, 0, 0, 0)
                self._bt_sock.sendall(pkt)
            except Exception:
                pass
        if self._wifi_peer_ip and self._udp_down_sock:
            self._send_wifi_aead(P.TYPE_CTRL, flags, b"")

    # ==================== VIRTUAL MIC OUTPUT STREAM ====================

    def _open_output_stream(self):
        with self._lock:
            self._close_output_stream_unlocked()
            if self.output_device_index is None or self._pa is None:
                return
            try:
                info = self._pa.get_device_info_by_index(self.output_device_index)
                self._out_rate = int(info.get("defaultSampleRate", 48000))
                self._out_channels = min(2, max(1, int(info.get("maxOutputChannels", 1))))
                self._out_stream = self._pa.open(
                    format=pyaudio.paInt16,
                    channels=self._out_channels,
                    rate=self._out_rate,
                    output=True,
                    output_device_index=self.output_device_index,
                    frames_per_buffer=int(self._out_rate / 25),  # 40ms HAL buffer to prevent WASAPI underruns
                )
            except Exception as e:
                self.status.detail = f"音频输出打开失败: {e}"
                self._emit_status()

    def _close_output_stream(self):
        with self._lock:
            self._close_output_stream_unlocked()

    def _close_output_stream_unlocked(self):
        if self._out_stream is not None:
            try:
                self._out_stream.stop_stream()
                self._out_stream.close()
            except Exception:
                pass
            self._out_stream = None

    def _push_mic_pcm(self, pcm_bytes: bytes, src_rate: int, muted: bool):
        if not pcm_bytes:
            return
        # Belt-and-suspenders round-trip echo interlock in Wi-Fi necklace duplex mode
        echo_muted = (
            self.echo_interlock_enabled
            and self._wifi_duplex_active
            and self.status.active_transport == "Wi-Fi 项链"
            and (time.monotonic() - self._last_downlink_ts) < 0.42
        )
        samples = np.frombuffer(pcm_bytes, dtype=np.int16).astype(np.float32)
        if muted or echo_muted:
            rms = 0.0
            samples[:] = 0.0
        else:
            if abs(self.mic_boost - 1.0) > 0.02:
                samples = np.tanh((samples / 32768.0) * self.mic_boost) * 32767.0
            rms = float(np.sqrt(np.mean((samples / 32768.0) ** 2))) if len(samples) else 0.0
            # Soft noise gate to suppress fan/desk hum when idle
            if self.noise_gate_enabled:
                target_g = 1.0 if rms > 0.015 else 0.08
                self._gate_gain += (target_g - self._gate_gain) * (0.55 if target_g > self._gate_gain else 0.10)
                samples *= self._gate_gain
            np.clip(samples, -32768, 32767, out=samples)

        self.status.mic_level = min(1.0, rms * 3.5)
        self.status.muted = muted
        self.status.sample_rate = src_rate

        mono = samples.astype(np.int16)
        if src_rate != self._out_rate:
            mono = resample_int16_mono(mono, src_rate, self._out_rate)
        if self._out_channels == 2:
            out_data = np.column_stack((mono, mono)).reshape(-1).tobytes()
        else:
            out_data = mono.tobytes()

        try:
            # Keep bounded low-latency jitter buffer (max ~160ms = 8 frames)
            while self._out_queue.qsize() >= 8:
                self._out_queue.get_nowait()
            self._out_queue.put_nowait(out_data)
        except Exception:
            pass

    def _output_writer_loop(self):
        primed = False
        while self._running:
            if not primed:
                # Pre-buffer 3 frames (60ms) so minor USB/Wi-Fi jitter never causes WASAPI chopping
                if self._out_queue.qsize() < 3:
                    time.sleep(0.01)
                    continue
                primed = True
            try:
                chunk = self._out_queue.get(timeout=0.08)
            except queue.Empty:
                primed = False
                continue
            if not chunk:
                continue
            with self._lock:
                stream = self._out_stream
                if stream is not None:
                    try:
                        stream.write(chunk)
                    except Exception:
                        pass

    # ==================== MODE 1: USB ADB TUNNEL ====================

    def _usb_worker(self):
        adb_path = find_adb()
        forwarded_serial = None
        last_reset_seq = self._usb_reset_seq
        offline_attempts = 0
        last_offline_recover_ts = 0.0
        while self._running:
            if self.mode_preference not in ("AUTO", "USB"):
                forwarded_serial = None
                time.sleep(0.3)
                continue
            if self._usb_reset_seq != last_reset_seq:
                last_reset_seq = self._usb_reset_seq
                forwarded_serial = None
                offline_attempts = 0
            if not adb_path:
                adb_path = find_adb()
                if self.mode_preference == "USB":
                    self._update_detail("未找到 adb.exe，请检查环境变量")
                time.sleep(2.0)
                continue
            try:
                creationflags = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0
                res = subprocess.run(
                    [adb_path, "devices"],
                    capture_output=True,
                    text=True,
                    timeout=10,
                    creationflags=creationflags,
                )
                # Only treat physical USB devices (ignore IP:port and mDNS ._tcp wireless ADB)
                device_lines = []
                offline_lines = []
                unauth_lines = []
                for ln in res.stdout.splitlines()[1:]:
                    parts = ln.strip().split("\t")
                    if len(parts) < 2:
                        continue
                    ser, st = parts[0].strip(), parts[1].strip()
                    if not ser or ":" in ser or "._tcp" in ser:
                        continue
                    if st == "device":
                        device_lines.append(ser)
                    elif st == "offline":
                        offline_lines.append(ser)
                    elif st == "unauthorized":
                        unauth_lines.append(ser)

                if not device_lines:
                    forwarded_serial = None
                    now_m = time.monotonic()
                    if offline_lines:
                        if not self.status.connected:
                            if offline_attempts >= 2:
                                self._update_detail("手表 ADB 离线(无响应)，请重插底座或在手表重开「ADB调试」/重启手表")
                            else:
                                self._update_detail("USB 设备离线，正在尝试自动恢复...")
                        if now_m - last_offline_recover_ts >= (25.0 if offline_attempts >= 2 else 6.0):
                            last_offline_recover_ts = now_m
                            if offline_attempts == 0:
                                offline_attempts = 1
                                subprocess.run([adb_path, "reconnect", "offline"], capture_output=True, timeout=8, creationflags=creationflags)
                            elif offline_attempts == 1:
                                offline_attempts = 2
                                subprocess.run([adb_path, "kill-server"], capture_output=True, timeout=8, creationflags=creationflags)
                                subprocess.run([adb_path, "start-server"], capture_output=True, timeout=10, creationflags=creationflags)
                            else:
                                subprocess.run([adb_path, "reconnect", "offline"], capture_output=True, timeout=8, creationflags=creationflags)
                    elif unauth_lines:
                        offline_attempts = 0
                        if not self.status.connected:
                            self._update_detail("USB 设备未授权，请在手表上允许 USB 调试")
                    else:
                        offline_attempts = 0
                        if self.mode_preference == "USB" and not self.status.connected:
                            self._update_detail("未检测到 USB 手表，请连接数据线并开启调试")
                    time.sleep(1.2)
                    continue

                offline_attempts = 0

                connected_sock = None
                for serial in device_lines:
                    if not self._running or self.mode_preference not in ("AUTO", "USB"):
                        break
                    if forwarded_serial != serial:
                        subprocess.run(
                            [adb_path, "-s", serial, "forward", f"tcp:{P.TCP_USB_PORT}", f"tcp:{P.TCP_USB_PORT}"],
                            capture_output=True,
                            timeout=8,
                            creationflags=creationflags,
                        )
                        forwarded_serial = serial

                    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                    sock.settimeout(1.5)
                    try:
                        sock.connect(("127.0.0.1", P.TCP_USB_PORT))
                        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                        # Send lightweight keepalive so watch confirms fresh PC connection immediately
                        try:
                            hb = P.MAGIC + struct.pack("!BBBBH", P.TYPE_HEARTBEAT, 0, 0, 48, 0)
                            sock.sendall(hb)
                        except Exception:
                            pass
                        # Verify watch actually streams NOMI magic bytes before claiming USB active!
                        probe = self._recv_exact(sock, 2, timeout_s=1.8)
                        if probe == P.MAGIC:
                            connected_sock = sock
                            break
                    except Exception:
                        forwarded_serial = None
                    self._safe_close(sock)

                if connected_sock is None:
                    forwarded_serial = None
                    if self.mode_preference == "USB" and not self.status.connected:
                        self._update_detail("已识别 USB 手表，请在手表端选择「USB 麦克风」模式")
                    time.sleep(2.0 if self._wifi_peer_ip else 0.9)
                    continue

                self._usb_sock = connected_sock
                self._usb_active = True
                self._clear_wifi_session()
                self._provision_wifi_psk_over_usb(connected_sock)
                self._set_connected(True, "USB 有线", "USB 48kHz 超低延迟已连接")
                self._read_framed_stream(connected_sock, "USB 有线", preconsumed_magic=True, send_keepalive=True)
            except Exception:
                forwarded_serial = None
            finally:
                forwarded_serial = None
                self._safe_close(self._usb_sock)
                self._usb_sock = None
                if self._usb_active:
                    self._usb_active = False
                    self._set_connected(False, "未连接", "USB 已断开，等待重连...")
                time.sleep(0.6)

    # ==================== MODE 3: BLUETOOTH PURE MIC (SPP) ====================

    def _bt_worker(self):
        while self._running:
            if self.mode_preference != "BT":
                time.sleep(0.5)
                continue
            mac = self.bt_target_mac
            if not mac:
                paired = list_paired_bt_devices()
                if paired:
                    mac = paired[0][1]
                    self.bt_target_mac = mac
                else:
                    self._update_detail("未检测到已配对蓝牙手表，请先在 Windows 蓝牙中配对 Mi Watch")
                    time.sleep(2.0)
                    continue

            connected_sock = None
            self._update_detail(f"正在通过蓝牙连接 {mac} ...")
            # Probe RFCOMM channels (SPP usually resides on channel 1..10)
            for ch in list(range(1, 16)) + list(range(16, 31)):
                if not self._running or self.mode_preference != "BT":
                    break
                s = None
                try:
                    s = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_STREAM, socket.BTPROTO_RFCOMM)
                    s.settimeout(2.0)
                    s.connect((mac, ch))
                    # Verify stream actually sends NOMI magic header
                    s.settimeout(2.5)
                    probe = s.recv(2)
                    if probe == P.MAGIC:
                        connected_sock = s
                        break
                    s.close()
                except Exception:
                    if s:
                        self._safe_close(s)

            if connected_sock is not None:
                try:
                    self._bt_sock = connected_sock
                    self._bt_active = True
                    self._set_connected(True, "蓝牙纯麦", f"蓝牙 SPP 已连接 ({mac})")
                    # First 2 magic bytes already consumed on first packet
                    self._read_framed_stream(connected_sock, "蓝牙纯麦", preconsumed_magic=True)
                except Exception:
                    pass
                finally:
                    self._safe_close(self._bt_sock)
                    self._bt_sock = None
                    self._bt_active = False
                    self._set_connected(False, "未连接", "蓝牙已断开，等待手表进入蓝牙模式...")
            time.sleep(1.8)

    def _read_framed_stream(
        self,
        sock: socket.socket,
        label: str,
        preconsumed_magic: bool = False,
        send_keepalive: bool = False,
    ):
        sock.settimeout(5.0)
        last_ui = 0.0
        last_hb = time.monotonic()
        hb_pkt = P.MAGIC + struct.pack("!BBBBH", P.TYPE_HEARTBEAT, 0, 0, 48, 0)
        first = preconsumed_magic
        while self._running:
            if not first:
                m0 = self._recv_exact(sock, 1, timeout_s=5.0)
                if not m0:
                    break
                if m0[0] != P.MAGIC[0]:
                    continue
                m1 = self._recv_exact(sock, 1, timeout_s=5.0)
                if not m1:
                    break
                if m1[0] != P.MAGIC[1]:
                    continue
            first = False

            hdr = self._recv_exact(sock, 6, timeout_s=5.0)
            if not hdr:
                break
            pkt_type, flags, battery, sr_khz, payload_len = struct.unpack("!BBBBH", hdr)
            if payload_len > 8192:
                break
            payload = self._recv_exact(sock, payload_len, timeout_s=5.0) if payload_len > 0 else b""
            if payload is None:
                break

            now = time.monotonic()
            if send_keepalive and (now - last_hb) >= 1.0:
                last_hb = now
                try:
                    sock.sendall(hb_pkt)
                except OSError:
                    break

            self.status.battery = battery
            if pkt_type == P.TYPE_MIC_AUDIO:
                sr = max(8000, sr_khz * 1000)
                muted = bool(flags & P.FLAG_MUTED)
                self._push_mic_pcm(payload, sr, muted)

            if now - last_ui >= 0.06:
                last_ui = now
                self._emit_status()

    def _recv_exact(self, sock: socket.socket, n: int, timeout_s: float = 3.0) -> Optional[bytes]:
        buf = bytearray()
        deadline = time.monotonic() + timeout_s
        while len(buf) < n and self._running:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                return None
            try:
                sock.settimeout(min(1.0, remaining))
                chunk = sock.recv(n - len(buf))
            except socket.timeout:
                continue
            except OSError:
                return None
            if not chunk:
                return None
            buf.extend(chunk)
        return bytes(buf) if len(buf) == n else None

    # ==================== MODE 2: WI-FI AUTHENTICATED AEAD FULL-DUPLEX / MIC-ONLY ====================

    def _provision_wifi_psk_over_usb(self, sock: socket.socket):
        with self._wifi_session_lock:
            if not self._wifi_psk:
                psk = os.urandom(P.WIFI_PSK_LEN)
                if not WC.save_wifi_psk_dpapi(psk):
                    return
                self._wifi_psk = psk
            psk = self._wifi_psk
        try:
            pkt = P.MAGIC + struct.pack("!BBBBH", P.TYPE_PAIR_PSK, 0, 0, 48, len(psk)) + psk
            sock.sendall(pkt)
        except Exception:
            pass

    def _clear_wifi_session(self):
        with self._wifi_session_lock:
            self._wifi_peer_ip = None
            self._wifi_session_id = 0
            self._wifi_w2p_key = None
            self._wifi_p2w_key = None
            self._wifi_tx_counter = 0
            self._wifi_rx_replay.reset()
            self._wifi_pending_hs = None

    def _send_wifi_aead(self, pkt_type: int, flags: int, plaintext: bytes) -> bool:
        sock = self._udp_down_sock
        if sock is None:
            return False
        with self._wifi_session_lock:
            peer = self._wifi_peer_ip
            sid = self._wifi_session_id
            key = self._wifi_p2w_key
            if not peer or sid == 0 or not key:
                return False
            self._wifi_tx_counter += 1
            ctr = self._wifi_tx_counter
        try:
            pkt = WC.seal_aead_packet(key, sid, ctr, pkt_type, flags, 0, 16, plaintext)
            sock.sendto(pkt, (peer, P.UDP_DOWNLINK_PORT))
            return True
        except Exception:
            return False

    def _wifi_discovery_worker(self):
        try:
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
            sock.bind(("", P.UDP_DISCOVERY_PORT))
            sock.settimeout(0.8)
            self._udp_disc_sock = sock
        except Exception as e:
            self._update_detail(f"Wi-Fi 发现端口占用: {e}")
            return

        beacon_body = f"{P.DISCOVER_PC_PREFIX}{P.UDP_UPLINK_PORT}:{P.UDP_DOWNLINK_PORT}"
        last_bcast = 0.0

        while self._running:
            with self._wifi_session_lock:
                psk = self._wifi_psk
                has_active = self._wifi_session_id != 0 and self._wifi_peer_ip is not None

            if self.mode_preference not in ("AUTO", "WIFI", "WIFI_MIC") or self._usb_active or self._bt_active:
                time.sleep(0.4)
                continue

            # Fail closed: disable Wi-Fi discovery when no paired PSK is provisioned
            if not psk:
                if self.mode_preference in ("WIFI", "WIFI_MIC") and not self.status.connected:
                    self._update_detail("Wi-Fi 未配对：请先通过 USB 连接手表完成配对")
                time.sleep(0.5)
                continue

            if has_active:
                if self._wifi_peer_ip and (time.monotonic() - self._wifi_last_seen > 6.5):
                    self._clear_wifi_session()
                    if self.status.active_transport in ("Wi-Fi 项链", "Wi-Fi 无外放"):
                        self._set_connected(False, "未连接", "Wi-Fi 手表信号超时，等待重连...")
                time.sleep(0.25)
                continue

            now = time.monotonic()
            if now - last_bcast >= 1.5:
                last_bcast = now
                beacon = WC.build_authenticated_discovery(psk, beacon_body)
                for target_ip in self._get_broadcast_targets():
                    try:
                        sock.sendto(beacon, (target_ip, P.UDP_DISCOVERY_PORT))
                    except Exception:
                        pass

            try:
                data, addr = sock.recvfrom(512)
                text = data.decode("utf-8", errors="ignore")
                if WC.verify_authenticated_discovery(psk, text, P.DISCOVER_WATCH_PREFIX):
                    # Reply with authenticated unicast probe; NEVER overwrite _wifi_peer_ip or last_ip.txt here!
                    reply = WC.build_authenticated_discovery(psk, beacon_body)
                    sock.sendto(reply, (addr[0], P.UDP_DISCOVERY_PORT))
            except socket.timeout:
                pass
            except OSError:
                if not self._running:
                    break

    def _wifi_uplink_worker(self):
        try:
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            sock.bind(("", P.UDP_UPLINK_PORT))
            sock.settimeout(0.5)
            self._udp_up_sock = sock
        except Exception:
            return

        last_ui = 0.0
        while self._running:
            try:
                data, addr = sock.recvfrom(4096)
            except socket.timeout:
                continue
            except OSError:
                if not self._running:
                    break
                continue

            if self.mode_preference not in ("AUTO", "WIFI", "WIFI_MIC") or self._usb_active or self._bt_active:
                continue
            with self._wifi_session_lock:
                psk = self._wifi_psk
            if not psk or len(data) < 2:
                continue

            pkt_type = data[0]

            # 1) Handshake message 1 (TYPE_HS_INIT): never disrupts an active session until HS_FIN
            if pkt_type == P.TYPE_HS_INIT:
                parsed = WC.verify_hs_init(psk, data)
                if parsed is None:
                    continue
                sid, watch_nonce = parsed
                pc_nonce = os.urandom(P.WIFI_NONCE_LEN)
                keys = WC.derive_session_keys(psk, sid, watch_nonce, pc_nonce)
                resp_pkt = WC.build_hs_resp(keys.hs_auth_key, sid, watch_nonce, pc_nonce)
                with self._wifi_session_lock:
                    self._wifi_pending_hs = {
                        "session_id": sid,
                        "watch_nonce": watch_nonce,
                        "pc_nonce": pc_nonce,
                        "keys": keys,
                        "created": time.monotonic(),
                    }
                dl_sock = self._udp_down_sock
                if dl_sock is not None:
                    try:
                        dl_sock.sendto(resp_pkt, (addr[0], P.UDP_DOWNLINK_PORT))
                    except Exception:
                        pass
                continue

            # 2) Handshake message 3 (TYPE_HS_FIN): promotes pending session to active
            if pkt_type == P.TYPE_HS_FIN:
                promoted = False
                with self._wifi_session_lock:
                    pend = self._wifi_pending_hs
                    if (
                        pend is not None
                        and (time.monotonic() - pend["created"]) <= 10.0
                        and WC.verify_hs_fin(
                            pend["keys"].hs_auth_key,
                            pend["session_id"],
                            pend["watch_nonce"],
                            pend["pc_nonce"],
                            data,
                        )
                    ):
                        self._wifi_session_id = pend["session_id"]
                        self._wifi_w2p_key = pend["keys"].watch_to_pc_key
                        self._wifi_p2w_key = pend["keys"].pc_to_watch_key
                        self._wifi_tx_counter = 0
                        self._wifi_rx_replay.reset()
                        self._wifi_peer_ip = addr[0]
                        self._wifi_pending_hs = None
                        promoted = True
                if promoted:
                    self._save_last_ip(addr[0])
                    self._wifi_last_seen = time.monotonic()
                    self._send_wifi_aead(P.TYPE_HEARTBEAT, 0, b"")
                continue

            # 3) Require authenticated AEAD packet for all audio and heartbeat datagrams
            if len(data) < P.WIFI_AEAD_MIN_PACKET_LEN:
                continue
            if pkt_type not in (P.TYPE_MIC_AUDIO, P.TYPE_HEARTBEAT):
                continue

            pkt_sid, pkt_counter = struct.unpack("!IQ", data[4:16])
            with self._wifi_session_lock:
                if (
                    self._wifi_session_id == 0
                    or pkt_sid != self._wifi_session_id
                    or not self._wifi_w2p_key
                    or not self._wifi_rx_replay.check(pkt_counter)
                ):
                    continue
                rx_key = self._wifi_w2p_key

            opened = WC.open_aead_packet(rx_key, data)
            if opened is None:
                continue

            with self._wifi_session_lock:
                if self._wifi_session_id != pkt_sid or not self._wifi_rx_replay.check(pkt_counter):
                    continue
                self._wifi_rx_replay.accept(pkt_counter)
                self._wifi_peer_ip = addr[0]

            _, flags, battery, sr_khz, _, _, plaintext = opened
            want_duplex = (self.mode_preference != "WIFI_MIC") and bool(flags & P.FLAG_DUPLEX)
            self._wifi_duplex_active = want_duplex
            self._save_last_ip(addr[0])
            self._wifi_last_seen = time.monotonic()
            target_label = "Wi-Fi 项链" if want_duplex else "Wi-Fi 无外放"
            if not self.status.connected or self.status.active_transport != target_label:
                detail = f"Wi-Fi 双向已连接 ({addr[0]})" if want_duplex else f"Wi-Fi 仅收音(无外放)已连接 ({addr[0]})"
                self._set_connected(True, target_label, detail)

            self.status.battery = battery
            if pkt_type == P.TYPE_MIC_AUDIO and plaintext:
                sr = max(8000, sr_khz * 1000)
                muted = bool(flags & P.FLAG_MUTED)
                self._push_mic_pcm(plaintext, sr, muted)

            now = time.monotonic()
            if now - last_ui >= 0.06:
                last_ui = now
                self._emit_status()

    def _wifi_downlink_worker(self):
        """Captures selected Windows WASAPI loopback audio and streams AEAD-protected 16kHz PCM to watch speaker."""
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self._udp_down_sock = sock

        while self._running:
            with self._wifi_session_lock:
                peer = self._wifi_peer_ip
                active_sid = self._wifi_session_id
            if (
                not peer
                or active_sid == 0
                or self.mode_preference not in ("AUTO", "WIFI", "WIFI_MIC")
                or self._usb_active
                or self._bt_active
            ):
                self.status.spk_level = 0.0
                time.sleep(0.25)
                continue

            # In Wi-Fi no-speaker mode, skip WASAPI loopback capture completely and send only 1.2s keepalive heartbeats
            if not self._wifi_duplex_active or self.mode_preference == "WIFI_MIC" or self.loopback_device_index is None:
                self.status.spk_level = 0.0
                self._send_wifi_aead(P.TYPE_HEARTBEAT, 0, b"")
                time.sleep(1.2)
                continue

            lb_idx = self.loopback_device_index
            stream = None
            try:
                pa = self._ensure_pa()
                info = pa.get_device_info_by_index(lb_idx)
                lb_rate = int(info.get("defaultSampleRate", 48000))
                lb_ch = max(1, int(info.get("maxInputChannels", 2)))
                chunk_frames = max(160, int(lb_rate / 50))  # 20ms

                stream = pa.open(
                    format=pyaudio.paInt16,
                    channels=lb_ch,
                    rate=lb_rate,
                    input=True,
                    input_device_index=lb_idx,
                    frames_per_buffer=chunk_frames,
                )

                last_hb = 0.0
                while (
                    self._running
                    and self._wifi_peer_ip == peer
                    and self._wifi_session_id == active_sid
                    and self.loopback_device_index == lb_idx
                    and self.mode_preference in ("AUTO", "WIFI")
                    and self._wifi_duplex_active
                    and not self._usb_active
                    and not self._bt_active
                ):
                    avail = stream.get_read_available()
                    if avail < chunk_frames:
                        # Send lightweight AEAD heartbeat when PC is completely silent
                        now = time.monotonic()
                        if now - last_hb >= 0.4:
                            last_hb = now
                            self.status.spk_level = 0.0
                            self._send_wifi_aead(P.TYPE_HEARTBEAT, 0, b"")
                        time.sleep(0.015)
                        continue

                    raw = stream.read(chunk_frames, exception_on_overflow=False)
                    arr = np.frombuffer(raw, dtype=np.int16)
                    if lb_ch > 1:
                        arr = arr.reshape(-1, lb_ch).mean(axis=1).astype(np.int16)

                    if abs(self.spk_volume - 1.0) > 0.02:
                        arr = np.clip(arr.astype(np.float32) * self.spk_volume, -32768, 32767).astype(np.int16)

                    mono16k = resample_int16_mono(arr, lb_rate, 16000)
                    rms = float(np.sqrt(np.mean((mono16k.astype(np.float32) / 32768.0) ** 2))) if len(mono16k) else 0.0
                    self.status.spk_level = min(1.0, rms * 3.5)

                    # Only stream audible frames to keep watch speaker crisp & NOMI accurate
                    if rms > 0.005:
                        self._last_downlink_ts = time.monotonic()
                        self._send_wifi_aead(P.TYPE_SPK_AUDIO, 0, mono16k.tobytes())
                        last_hb = time.monotonic()
                    else:
                        now = time.monotonic()
                        if now - last_hb >= 0.4:
                            last_hb = now
                            self._send_wifi_aead(P.TYPE_HEARTBEAT, 0, b"")
            except Exception:
                time.sleep(0.5)
            finally:
                if stream is not None:
                    try:
                        stream.stop_stream()
                        stream.close()
                    except Exception:
                        pass

    # ==================== HELPERS ====================

    def _set_connected(self, conn: bool, transport: str, detail: str):
        self.status.connected = conn
        self.status.active_transport = transport
        self.status.detail = detail
        if not conn:
            self.status.mic_level = 0.0
            self.status.spk_level = 0.0
        self._emit_status()

    def _update_detail(self, detail: str):
        self.status.detail = detail
        self._emit_status()

    def _emit_status(self):
        if self.on_status:
            try:
                self.on_status(EngineStatus(**self.status.__dict__))
            except Exception:
                pass

    def _close_sockets(self):
        for s in (self._usb_sock, self._bt_sock, self._udp_disc_sock, self._udp_up_sock, self._udp_down_sock):
            self._safe_close(s)

    def _get_broadcast_targets(self) -> List[str]:
        targets = ["255.255.255.255"]
        if self._last_known_ip and self._last_known_ip not in targets:
            targets.append(self._last_known_ip)
        try:
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.connect(("8.8.8.8", 80))
            local_ip = s.getsockname()[0]
            s.close()
            parts = local_ip.split(".")
            if len(parts) == 4:
                bcast = f"{parts[0]}.{parts[1]}.{parts[2]}.255"
                if bcast not in targets:
                    targets.append(bcast)
        except Exception:
            pass
        return targets

    @staticmethod
    def _last_ip_path() -> str:
        base = os.environ.get("APPDATA") or os.path.expanduser("~")
        d = os.path.join(base, "NomiWatchMic")
        os.makedirs(d, exist_ok=True)
        return os.path.join(d, "last_ip.txt")

    def _load_last_ip(self) -> Optional[str]:
        try:
            with open(self._last_ip_path(), "r", encoding="utf-8") as f:
                ip = f.read().strip()
                return ip if ip.count(".") == 3 else None
        except Exception:
            return None

    def _save_last_ip(self, ip: str):
        if ip == self._last_known_ip:
            return
        self._last_known_ip = ip
        try:
            with open(self._last_ip_path(), "w", encoding="utf-8") as f:
                f.write(ip)
        except Exception:
            pass

    @staticmethod
    def _safe_close(s: Optional[socket.socket]):
        if s is not None:
            try:
                s.close()
            except Exception:
                pass
