"""NomiWatchMic Windows Companion: Monochrome dark control panel + system tray."""

from __future__ import annotations

import math
import os
import socket
import sys
import threading
import tkinter as tk
from tkinter import ttk
import webbrowser
import winreg
from typing import Dict, List, Tuple

from PIL import Image, ImageDraw
import pystray

from audio_engine import AudioDevice, EngineStatus, NomiAudioEngine, list_paired_bt_devices


BG = "#0B0D10"
CARD = "#14181F"
FG = "#EAF4FF"
SUB = "#8A98A8"
ACCENT = "#EAF4FF"
MUTED_C = "#6A7480"

RUN_REG_PATH = r"Software\Microsoft\Windows\CurrentVersion\Run"
APP_REG_NAME = "NomiWatchMic"


def format_meter_percent(level: float) -> str:
    """Clamp an audio meter level to [0.0, 1.0] and format as an integer percentage."""
    if math.isnan(level):
        clamped = 0.0
    else:
        clamped = max(0.0, min(1.0, float(level)))
    return f"{int(round(clamped * 100))}%"


def describe_nomi_state(connected: bool, muted: bool, mic: float, spk: float) -> str:
    """Return a concise text equivalent for the visual state drawn on face_canvas."""
    if muted:
        return "状态: 已静音"
    if not connected:
        return "状态: 未连接"
    if spk > 0.06:
        return "状态: 发声中"
    if mic > 0.06:
        return "状态: 收音中"
    return "状态: 待机中"


def create_nomi_icon_image(size: int = 64, active: bool = True) -> Image.Image:
    img = Image.new("RGBA", (size, size), (0, 0, 0, 255))
    d = ImageDraw.Draw(img)
    color = (234, 244, 255, 255) if active else (110, 122, 136, 255)
    pad = max(2, size // 16)
    d.ellipse([pad, pad, size - pad, size - pad], outline=color, width=max(2, size // 24))
    # Minimalist monochrome NOMI eyes
    ew = int(size * 0.14)
    eh = int(size * 0.28)
    cy = int(size * 0.48)
    lx = int(size * 0.34)
    rx = int(size * 0.66)
    d.rounded_rectangle([lx - ew // 2, cy - eh // 2, lx + ew // 2, cy + eh // 2], radius=ew // 2, fill=color)
    d.rounded_rectangle([rx - ew // 2, cy - eh // 2, rx + ew // 2, cy + eh // 2], radius=ew // 2, fill=color)
    return img


def get_autostart_enabled() -> bool:
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_REG_PATH, 0, winreg.KEY_READ) as k:
            winreg.QueryValueEx(k, APP_REG_NAME)
            return True
    except OSError:
        return False


def set_autostart(enabled: bool):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN_REG_PATH, 0, winreg.KEY_SET_VALUE) as k:
            if enabled:
                if getattr(sys, "frozen", False):
                    cmd = f'"{sys.executable}"'
                else:
                    cmd = f'"{sys.executable}" "{os.path.abspath(__file__)}"'
                winreg.SetValueEx(k, APP_REG_NAME, 0, winreg.REG_SZ, cmd)
            else:
                try:
                    winreg.DeleteValue(k, APP_REG_NAME)
                except OSError:
                    pass
    except OSError:
        pass


class NomiCompanionApp:
    def __init__(self):
        self.root = tk.Tk()
        self.root.title("NOMI Watch Mic · 三模手表伴侣")
        self.root.geometry("460x710")
        self.root.minsize(450, 690)
        self.root.resizable(False, True)
        self.root.configure(bg=BG)
        self.root.option_add("*TCombobox*Listbox.background", "#1B222C")
        self.root.option_add("*TCombobox*Listbox.foreground", FG)
        self.root.option_add("*TCombobox*Listbox.selectBackground", "#2E3B4E")
        self.root.option_add("*TCombobox*Listbox.selectForeground", FG)
        self.root.protocol("WM_DELETE_WINDOW", self.hide_to_tray)

        self.engine = NomiAudioEngine(on_status=self._on_engine_status)
        self.outputs: List[AudioDevice] = []
        self.loopbacks: List[AudioDevice] = []
        self.bt_devices = []
        self.out_map: Dict[str, int] = {}
        self.lb_map: Dict[str, int] = {}
        self.bt_map: Dict[str, str] = {}

        self._latest_status = EngineStatus()
        self._tray: pystray.Icon | None = None
        self._wakeup_sock: socket.socket | None = None
        self._build_ui()
        self._reload_devices()
        self.engine.start()
        self._start_tray()
        self._start_single_instance_listener()
        self.root.after(80, self._poll_ui)

    def _build_ui(self):
        style = ttk.Style()
        style.theme_use("clam")
        style.configure(
            "TCombobox",
            fieldbackground="#1B222C",
            background="#1B222C",
            foreground=FG,
            arrowcolor=FG,
            bordercolor="#2C3542",
            lightcolor="#1B222C",
            darkcolor="#1B222C",
        )
        style.map(
            "TCombobox",
            fieldbackground=[
                ("readonly focus", "#243040"),
                ("focus", "#243040"),
                ("readonly", "#1B222C"),
            ],
            foreground=[
                ("readonly focus", FG),
                ("focus", FG),
                ("readonly", FG),
            ],
            selectbackground=[
                ("readonly focus", "#243040"),
                ("focus", "#243040"),
                ("readonly", "#1B222C"),
            ],
            selectforeground=[
                ("readonly focus", FG),
                ("focus", FG),
                ("readonly", FG),
            ],
            bordercolor=[
                ("readonly focus", ACCENT),
                ("focus", ACCENT),
                ("readonly", "#2C3542"),
            ],
            lightcolor=[
                ("readonly focus", ACCENT),
                ("focus", ACCENT),
                ("readonly", "#1B222C"),
            ],
            darkcolor=[
                ("readonly focus", ACCENT),
                ("focus", ACCENT),
                ("readonly", "#1B222C"),
            ],
            background=[
                ("readonly focus", "#2E3B4E"),
                ("active", "#2E3B4E"),
                ("readonly", "#242D3A"),
            ],
        )

        # Header + mini NOMI canvas
        top = tk.Frame(self.root, bg=BG)
        top.pack(fill="x", padx=20, pady=(16, 8))

        self.face_canvas = tk.Canvas(top, width=64, height=64, bg="#000000", highlightthickness=1, highlightbackground="#252C36")
        self.face_canvas.pack(side="left", padx=(0, 14))

        info_col = tk.Frame(top, bg=BG)
        info_col.pack(side="left", fill="x", expand=True)

        self.lbl_mode = tk.Label(info_col, text="等待手表连接", font=("Microsoft YaHei UI", 13, "bold"), fg=FG, bg=BG, anchor="w")
        self.lbl_mode.pack(fill="x")
        self.lbl_detail = tk.Label(info_col, text="插上 USB 或在手表选择 Wi-Fi / 蓝牙模式", font=("Microsoft YaHei UI", 9), fg=SUB, bg=BG, anchor="w")
        self.lbl_detail.pack(fill="x", pady=(2, 0))
        self.lbl_batt = tk.Label(info_col, text="电量: --   采样率: --", font=("Microsoft YaHei UI", 9), fg=SUB, bg=BG, anchor="w")
        self.lbl_batt.pack(fill="x", pady=(2, 0))
        self._last_face_status = describe_nomi_state(False, False, 0.0, 0.0)
        self.lbl_face_status = tk.Label(info_col, text=self._last_face_status, font=("Microsoft YaHei UI", 9), fg=SUB, bg=BG, anchor="w")
        self.lbl_face_status.pack(fill="x", pady=(2, 0))
        self._draw_mini_nomi(False, False, 0.0, 0.0)

        # VB-Cable alert banner (hidden if VB-Cable detected)
        self.vb_banner = tk.Frame(self.root, bg="#1B222C", highlightbackground="#364252", highlightthickness=1)
        tk.Label(
            self.vb_banner,
            text="未检测到 VB-Cable 虚拟声卡（安装后所有软件即可直接选用手表麦）",
            font=("Microsoft YaHei UI", 9),
            fg=FG,
            bg="#1B222C",
            wraplength=290,
            justify="left",
        ).pack(side="left", padx=10, pady=7)
        tk.Button(
            self.vb_banner,
            text="去下载",
            command=lambda: webbrowser.open("https://vb-audio.com/Cable/"),
            bg=FG,
            fg="#000000",
            relief="flat",
            font=("Microsoft YaHei UI", 9, "bold"),
            padx=8,
            pady=3,
        ).pack(side="right", padx=8, pady=7)

        # Mode selector card
        mode_card = self._card("连接模式")
        self.mode_var = tk.StringVar(value="AUTO")
        mode_row = tk.Frame(mode_card, bg=CARD)
        mode_row.pack(fill="x", pady=(4, 2))
        for val, text in [
            ("AUTO", "自动"),
            ("USB", "仅 USB"),
            ("WIFI", "Wi-Fi 项链"),
            ("WIFI_MIC", "Wi-Fi 无外放"),
            ("BT", "蓝牙纯麦"),
        ]:
            rb = tk.Radiobutton(
                mode_row,
                text=text,
                value=val,
                variable=self.mode_var,
                command=self._on_mode_change,
                bg=CARD,
                fg=FG,
                selectcolor="#26303D",
                activebackground=CARD,
                activeforeground=FG,
                font=("Microsoft YaHei UI", 9),
            )
            rb.pack(side="left", padx=(0, 6))

        # Bluetooth device picker row
        bt_row = tk.Frame(mode_card, bg=CARD)
        bt_row.pack(fill="x", pady=(6, 0))
        tk.Label(bt_row, text="蓝牙手表:", font=("Microsoft YaHei UI", 9), fg=SUB, bg=CARD).pack(side="left")
        self.bt_combo = ttk.Combobox(bt_row, state="readonly", width=28)
        self.bt_combo.pack(side="left", padx=6, fill="x", expand=True)
        self.bt_combo.bind("<<ComboboxSelected>>", self._on_bt_selected)

        # Level meters card
        meter_card = self._card("实时音频状态")
        self.mic_bar, self.mic_val_lbl = self._meter_row(meter_card, "手表收音 (听)")
        self.spk_bar, self.spk_val_lbl = self._meter_row(meter_card, "项链发声 (说)")

        # Audio routing card
        route_card = self._card("音频路由配置")
        tk.Label(route_card, text="虚拟麦克风输出（选 CABLE Input 供微信/AI/游戏使用）:", font=("Microsoft YaHei UI", 9), fg=SUB, bg=CARD, anchor="w").pack(fill="x")
        self.out_combo = ttk.Combobox(route_card, state="readonly")
        self.out_combo.pack(fill="x", pady=(3, 8))
        self.out_combo.bind("<<ComboboxSelected>>", self._on_out_selected)

        tk.Label(route_card, text="Wi-Fi 项链扬声器捕获源（抓取哪路电脑声音传给手表）:", font=("Microsoft YaHei UI", 9), fg=SUB, bg=CARD, anchor="w").pack(fill="x")
        self.lb_combo = ttk.Combobox(route_card, state="readonly")
        self.lb_combo.pack(fill="x", pady=(3, 4))
        self.lb_combo.bind("<<ComboboxSelected>>", self._on_lb_selected)

        # Controls card
        ctrl_card = self._card("控制与选项")
        gain_row = tk.Frame(ctrl_card, bg=CARD)
        gain_row.pack(fill="x", pady=(0, 6))
        self.lbl_gain = tk.Label(gain_row, text="电脑端附加增益: 1.0x", font=("Microsoft YaHei UI", 9), fg=FG, bg=CARD, width=18, anchor="w")
        self.lbl_gain.pack(side="left")
        self.gain_scale = tk.Scale(
            gain_row,
            from_=0.5,
            to=4.0,
            resolution=0.1,
            orient="horizontal",
            showvalue=False,
            command=self._on_gain_change,
            bg=CARD,
            fg=FG,
            troughcolor="#0B0D10",
            highlightthickness=2,
            highlightbackground=CARD,
            highlightcolor=ACCENT,
            activebackground=FG,
        )
        self.gain_scale.set(1.0)
        self.engine.mic_boost = 1.0
        self.gain_scale.pack(side="left", fill="x", expand=True)

        btn_row = tk.Frame(ctrl_card, bg=CARD)
        btn_row.pack(fill="x", pady=(2, 6))

        self.btn_mute = tk.Button(
            btn_row,
            text="一键静音",
            command=self._toggle_mute,
            bg="#252E3A",
            fg=FG,
            relief="flat",
            font=("Microsoft YaHei UI", 10, "bold"),
            padx=14,
            pady=6,
        )
        self.btn_mute.pack(side="left", padx=(0, 8))

        tk.Button(
            btn_row,
            text="刷新设备",
            command=self._reload_devices,
            bg="#1E2530",
            fg=FG,
            relief="flat",
            font=("Microsoft YaHei UI", 9),
            padx=10,
            pady=6,
        ).pack(side="left", padx=(0, 8))

        tk.Button(
            btn_row,
            text="隐藏到托盘",
            command=self.hide_to_tray,
            bg="#1E2530",
            fg=SUB,
            relief="flat",
            font=("Microsoft YaHei UI", 9),
            padx=10,
            pady=6,
        ).pack(side="right")

        opt_row = tk.Frame(ctrl_card, bg=CARD)
        opt_row.pack(fill="x")
        self.gate_var = tk.BooleanVar(value=False)
        tk.Checkbutton(
            opt_row,
            text="底噪门限",
            variable=self.gate_var,
            command=lambda: setattr(self.engine, "noise_gate_enabled", self.gate_var.get()),
            bg=CARD,
            fg=FG,
            selectcolor="#26303D",
            activebackground=CARD,
            activeforeground=FG,
            font=("Microsoft YaHei UI", 9),
        ).pack(side="left", padx=(0, 8))

        self.echo_var = tk.BooleanVar(value=True)
        tk.Checkbutton(
            opt_row,
            text="Wi-Fi防回声互锁",
            variable=self.echo_var,
            command=lambda: setattr(self.engine, "echo_interlock_enabled", self.echo_var.get()),
            bg=CARD,
            fg=FG,
            selectcolor="#26303D",
            activebackground=CARD,
            activeforeground=FG,
            font=("Microsoft YaHei UI", 9),
        ).pack(side="left")

        self.auto_var = tk.BooleanVar(value=get_autostart_enabled())
        tk.Checkbutton(
            opt_row,
            text="开机自启",
            variable=self.auto_var,
            command=lambda: set_autostart(self.auto_var.get()),
            bg=CARD,
            fg=FG,
            selectcolor="#26303D",
            activebackground=CARD,
            activeforeground=FG,
            font=("Microsoft YaHei UI", 9),
        ).pack(side="right")

    def _card(self, title: str) -> tk.Frame:
        outer = tk.Frame(self.root, bg=CARD, highlightbackground="#222933", highlightthickness=1)
        outer.pack(fill="x", padx=20, pady=6)
        tk.Label(outer, text=title, font=("Microsoft YaHei UI", 9, "bold"), fg=SUB, bg=CARD, anchor="w").pack(fill="x", padx=12, pady=(8, 4))
        inner = tk.Frame(outer, bg=CARD)
        inner.pack(fill="x", padx=12, pady=(0, 10))
        return inner

    def _meter_row(self, parent: tk.Frame, label: str) -> Tuple[tk.Canvas, tk.Label]:
        row = tk.Frame(parent, bg=CARD)
        row.pack(fill="x", pady=3)
        tk.Label(row, text=label, width=13, font=("Microsoft YaHei UI", 9), fg=FG, bg=CARD, anchor="w").pack(side="left")
        val_lbl = tk.Label(row, text="0%", width=5, font=("Microsoft YaHei UI", 9), fg=SUB, bg=CARD, anchor="e")
        val_lbl.pack(side="right", padx=(6, 0))
        c = tk.Canvas(row, width=1, height=10, bg="#090B0E", highlightthickness=0)
        c.pack(side="left", fill="x", expand=True)
        return c, val_lbl

    def _reload_devices(self):
        self.outputs, self.loopbacks = self.engine.refresh_devices()
        self.out_map = {d.name: d.index for d in self.outputs}
        self.lb_map = {d.name: d.index for d in self.loopbacks}

        self.out_combo["values"] = list(self.out_map.keys())
        for name, idx in self.out_map.items():
            if idx == self.engine.output_device_index:
                self.out_combo.set(name)
                break

        self.lb_combo["values"] = list(self.lb_map.keys())
        for name, idx in self.lb_map.items():
            if idx == self.engine.loopback_device_index:
                self.lb_combo.set(name)
                break

        self.bt_devices = list_paired_bt_devices()
        self.bt_map = {f"{n} ({m})": m for n, m in self.bt_devices}
        self.bt_combo["values"] = list(self.bt_map.keys()) or ["(未找到已配对设备)"]
        if self.bt_map:
            first_key = next(iter(self.bt_map.keys()))
            self.bt_combo.set(first_key)
            self.engine.bt_target_mac = self.bt_map[first_key]
        else:
            self.bt_combo.set("(未找到已配对设备)")

        if not self.engine.status.vbcable_found:
            self.vb_banner.pack(fill="x", padx=20, pady=(0, 4), before=self.root.winfo_children()[1])
        else:
            self.vb_banner.pack_forget()

    def _on_mode_change(self):
        self.engine.set_mode_preference(self.mode_var.get())

    def _on_out_selected(self, _e=None):
        idx = self.out_map.get(self.out_combo.get())
        if idx is not None:
            self.engine.set_output_device(idx)

    def _on_lb_selected(self, _e=None):
        idx = self.lb_map.get(self.lb_combo.get())
        if idx is not None:
            self.engine.set_loopback_device(idx)

    def _on_bt_selected(self, _e=None):
        mac = self.bt_map.get(self.bt_combo.get())
        if mac:
            self.engine.bt_target_mac = mac

    def _toggle_mute(self):
        self.engine.send_remote_mute(not self._latest_status.muted)

    def _on_gain_change(self, val: str):
        v = float(val)
        self.engine.mic_boost = v
        self.lbl_gain.config(text=f"电脑端附加增益: {v:.1f}x")

    def _on_engine_status(self, st: EngineStatus):
        self._latest_status = st

    def _poll_ui(self):
        st = self._latest_status
        mode_text = f"{st.active_transport} · {'已连接' if st.connected else '等待中'}"
        self.lbl_mode.config(text=mode_text)
        self.lbl_detail.config(text=st.detail)
        batt_str = f"{st.battery}%" if st.battery >= 0 else "--"
        sr_str = f"{st.sample_rate // 1000}kHz" if st.sample_rate > 0 else "--"
        self.lbl_batt.config(text=f"手表电量: {batt_str}   采样率: {sr_str}")

        self.btn_mute.config(
            text="取消静音" if st.muted else "一键静音",
            bg="#4B282C" if st.muted else "#252E3A",
        )

        self._draw_bar(self.mic_bar, 0.0 if st.muted else st.mic_level, self.mic_val_lbl)
        self._draw_bar(self.spk_bar, st.spk_level, self.spk_val_lbl)
        self._draw_mini_nomi(st.connected, st.muted, st.mic_level, st.spk_level)

        self.root.after(70, self._poll_ui)

    def _draw_bar(self, canvas: tk.Canvas, level: float, label: tk.Label | None = None):
        canvas.delete("all")
        w = max(1, canvas.winfo_width())
        h = max(1, canvas.winfo_height())
        clamped = 0.0 if math.isnan(level) else max(0.0, min(1.0, float(level)))
        fill_w = int(w * clamped)
        if fill_w > 0:
            canvas.create_rectangle(0, 0, fill_w, h, fill=FG, outline="")
        if label is not None:
            pct_text = format_meter_percent(clamped)
            if label.cget("text") != pct_text:
                label.config(text=pct_text)

    def _draw_mini_nomi(self, connected: bool, muted: bool, mic: float, spk: float):
        status_text = describe_nomi_state(connected, muted, mic, spk)
        if status_text != self._last_face_status:
            self._last_face_status = status_text
            self.lbl_face_status.config(text=status_text)

        c = self.face_canvas
        c.delete("all")
        color = FG if connected else MUTED_C
        if muted:
            c.create_line(17, 30, 27, 30, fill=color, width=3, capstyle="round")
            c.create_line(37, 30, 47, 30, fill=color, width=3, capstyle="round")
            c.create_line(27, 45, 37, 39, fill=MUTED_C, width=2)
            return
        eh = 15 + int(min(4, mic * 8))
        c.create_oval(19, 30 - eh // 2, 26, 30 + eh // 2, fill=color, outline="")
        c.create_oval(38, 30 - eh // 2, 45, 30 + eh // 2, fill=color, outline="")
        if spk > 0.06:
            mh = 3 + int(min(10, spk * 16))
            c.create_line(32, 46 - mh // 2, 32, 46 + mh // 2, fill=color, width=3, capstyle="round")
        elif mic > 0.06:
            c.create_oval(6, 6, 58, 58, outline=color, width=1)

    # ==================== SYSTEM TRAY ====================

    def _start_tray(self):
        menu = pystray.Menu(
            pystray.MenuItem("打开 NOMI 伴侣", lambda: self.root.after(0, self.show_window), default=True),
            pystray.MenuItem("切换静音", lambda: self.root.after(0, self._toggle_mute)),
            pystray.MenuItem("退出", lambda: self.root.after(0, self.quit_app)),
        )
        self._tray = pystray.Icon("NomiWatchMic", create_nomi_icon_image(64, True), "NOMI Watch Mic", menu)
        threading.Thread(target=self._tray.run, daemon=True).start()

    def hide_to_tray(self):
        self.root.withdraw()

    def show_window(self):
        self.root.deiconify()
        self.root.lift()
        self.root.focus_force()

    def _start_single_instance_listener(self):
        try:
            s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            s.bind(("127.0.0.1", 19682))
            s.listen(2)
            s.settimeout(1.0)
            self._wakeup_sock = s

            def loop():
                while self._wakeup_sock is not None:
                    try:
                        conn, _ = s.accept()
                        conn.close()
                        self.root.after(0, self.show_window)
                    except socket.timeout:
                        continue
                    except OSError:
                        break

            threading.Thread(target=loop, daemon=True).start()
        except OSError:
            pass

    def quit_app(self):
        if self._wakeup_sock:
            try:
                self._wakeup_sock.close()
            except Exception:
                pass
            self._wakeup_sock = None
        if self._tray:
            try:
                self._tray.stop()
            except Exception:
                pass
        self.engine.stop()
        self.root.destroy()

    def run(self):
        self.root.mainloop()


def wake_existing_instance() -> bool:
    """If an instance is already listening on 127.0.0.1:19682, wake its window and return True."""
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.settimeout(0.6)
        s.connect(("127.0.0.1", 19682))
        s.close()
        return True
    except OSError:
        return False


if __name__ == "__main__":
    if wake_existing_instance():
        sys.exit(0)
    NomiCompanionApp().run()
