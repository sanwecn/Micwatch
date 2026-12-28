"""NomiWatchMic Windows Companion: Monochrome dark control panel + system tray."""

from __future__ import annotations

import ctypes
from dataclasses import dataclass
import os
import socket
import sys
import threading
import tkinter as tk
from tkinter import ttk
import webbrowser
import winreg
from typing import Dict, List, Optional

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

SPI_GETHIGHCONTRAST = 0x0042
HCF_HIGHCONTRASTON = 0x00000001
COLOR_WINDOW = 5
COLOR_WINDOWFRAME = 6
COLOR_WINDOWTEXT = 8
COLOR_HIGHLIGHT = 13
COLOR_HIGHLIGHTTEXT = 14
COLOR_BTNFACE = 15
COLOR_GRAYTEXT = 17
COLOR_BTNTEXT = 18


class _HIGHCONTRASTW(ctypes.Structure):
    _fields_ = [
        ("cbSize", ctypes.c_uint),
        ("dwFlags", ctypes.c_uint),
        ("lpszDefaultScheme", ctypes.c_void_p),
    ]


@dataclass(frozen=True)
class ThemePalette:
    high_contrast: bool
    bg: str
    card: str
    card_border: str
    fg: str
    sub: str
    accent: str
    muted: str
    banner_bg: str
    banner_border: str
    input_bg: str
    input_border: str
    input_active_bg: str
    select_bg: str
    select_fg: str
    btn_primary_bg: str
    btn_primary_fg: str
    btn_secondary_bg: str
    btn_secondary_fg: str
    btn_tray_fg: str
    btn_download_bg: str
    btn_download_fg: str
    mute_active_bg: str
    mute_active_fg: str
    meter_bg: str
    face_bg: str
    face_border: str
    trough_bg: str
    check_select_bg: str


def enable_windows_dpi_awareness() -> None:
    """Enable Per-Monitor V2 DPI awareness on Windows before creating Tk windows."""
    if sys.platform != "win32":
        return
    try:
        user32 = ctypes.windll.user32
        fn_ctx = getattr(user32, "SetProcessDpiAwarenessContext", None)
        if fn_ctx is not None:
            fn_ctx.argtypes = [ctypes.c_void_p]
            fn_ctx.restype = ctypes.c_int
            # DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = -4, PER_MONITOR_AWARE = -3
            if fn_ctx(ctypes.c_void_p(-4)) or fn_ctx(ctypes.c_void_p(-3)):
                return
    except Exception:
        pass
    try:
        shcore = ctypes.windll.shcore
        # PROCESS_PER_MONITOR_DPI_AWARE = 2
        if shcore.SetProcessDpiAwareness(2) == 0:
            return
    except Exception:
        pass
    try:
        ctypes.windll.user32.SetProcessDPIAware()
    except Exception:
        pass


def is_windows_high_contrast() -> bool:
    """Query Windows SPI_GETHIGHCONTRAST (HCF_HIGHCONTRASTON)."""
    if sys.platform != "win32":
        return False
    try:
        hc = _HIGHCONTRASTW()
        hc.cbSize = ctypes.sizeof(_HIGHCONTRASTW)
        ok = ctypes.windll.user32.SystemParametersInfoW(
            SPI_GETHIGHCONTRAST, hc.cbSize, ctypes.byref(hc), 0
        )
        return bool(ok and (hc.dwFlags & HCF_HIGHCONTRASTON))
    except Exception:
        return False


def _win_sys_color_hex(index: int, fallback: str) -> str:
    if sys.platform != "win32":
        return fallback
    try:
        col = int(ctypes.windll.user32.GetSysColor(index))
        r = col & 0xFF
        g = (col >> 8) & 0xFF
        b = (col >> 16) & 0xFF
        return f"#{r:02X}{g:02X}{b:02X}"
    except Exception:
        return fallback


def get_theme_palette(high_contrast: Optional[bool] = None) -> ThemePalette:
    """Shared theme palette resolver for dark monochrome and Windows High Contrast."""
    hc = is_windows_high_contrast() if high_contrast is None else bool(high_contrast)
    if not hc:
        return ThemePalette(
            high_contrast=False,
            bg=BG,
            card=CARD,
            card_border="#222933",
            fg=FG,
            sub=SUB,
            accent=ACCENT,
            muted=MUTED_C,
            banner_bg="#1B222C",
            banner_border="#364252",
            input_bg="#1B222C",
            input_border="#2C3542",
            input_active_bg="#2E3B4E",
            select_bg="#2E3B4E",
            select_fg=FG,
            btn_primary_bg="#252E3A",
            btn_primary_fg=FG,
            btn_secondary_bg="#1E2530",
            btn_secondary_fg=FG,
            btn_tray_fg=SUB,
            btn_download_bg=FG,
            btn_download_fg="#000000",
            mute_active_bg="#4B282C",
            mute_active_fg=FG,
            meter_bg="#090B0E",
            face_bg="#000000",
            face_border="#252C36",
            trough_bg="#0B0D10",
            check_select_bg="#26303D",
        )

    win_bg = _win_sys_color_hex(COLOR_WINDOW, "#000000")
    win_fg = _win_sys_color_hex(COLOR_WINDOWTEXT, "#FFFFFF")
    btn_bg = _win_sys_color_hex(COLOR_BTNFACE, "#000000")
    btn_fg = _win_sys_color_hex(COLOR_BTNTEXT, "#FFFFFF")
    hi_bg = _win_sys_color_hex(COLOR_HIGHLIGHT, "#1AEBFF")
    hi_fg = _win_sys_color_hex(COLOR_HIGHLIGHTTEXT, "#000000")
    gray_fg = _win_sys_color_hex(COLOR_GRAYTEXT, "#3FF23F")
    frame_c = _win_sys_color_hex(COLOR_WINDOWFRAME, "#FFFFFF")

    return ThemePalette(
        high_contrast=True,
        bg=win_bg,
        card=win_bg,
        card_border=win_fg,
        fg=win_fg,
        sub=win_fg,
        accent=hi_bg,
        muted=gray_fg,
        banner_bg=win_bg,
        banner_border=hi_bg,
        input_bg=win_bg,
        input_border=frame_c,
        input_active_bg=hi_bg,
        select_bg=hi_bg,
        select_fg=hi_fg,
        btn_primary_bg=btn_bg,
        btn_primary_fg=btn_fg,
        btn_secondary_bg=btn_bg,
        btn_secondary_fg=btn_fg,
        btn_tray_fg=btn_fg,
        btn_download_bg=hi_bg,
        btn_download_fg=hi_fg,
        mute_active_bg=hi_bg,
        mute_active_fg=hi_fg,
        meter_bg=win_bg,
        face_bg=win_bg,
        face_border=win_fg,
        trough_bg=win_bg,
        check_select_bg=win_bg,
    )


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
        enable_windows_dpi_awareness()
        self.palette = get_theme_palette()
        self._theme_poll_counter = 0
        self._last_layout_width = 0

        self.root = tk.Tk()
        self.root.title("NOMI Watch Mic · 三模手表伴侣")
        self.root.geometry("460x710")
        self.root.minsize(320, 360)
        self.root.resizable(True, True)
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

        self._card_outers: List[tk.Frame] = []
        self._card_inners: List[tk.Frame] = []
        self._card_titles: List[tk.Label] = []
        self._sub_labels: List[tk.Label] = []
        self._fg_labels: List[tk.Label] = []
        self._meter_rows: List[tk.Frame] = []
        self._radio_buttons: List[tk.Radiobutton] = []
        self._check_buttons: List[tk.Checkbutton] = []
        self._action_buttons: List[tk.Button] = []

        self._build_ui()
        self._apply_theme(self.palette)
        self._reload_devices()
        self.engine.start()
        self._start_tray()
        self._start_single_instance_listener()
        self.root.after(80, self._poll_ui)

    def _build_ui(self):
        p = self.palette
        self.style = ttk.Style()
        self.style.theme_use("clam")

        # Vertically scrollable main viewport (single-axis vertical scrolling, no horizontal overflow)
        self.scroll_container = tk.Frame(self.root, bg=p.bg)
        self.scroll_container.pack(fill="both", expand=True)

        self.scroll_canvas = tk.Canvas(
            self.scroll_container,
            bg=p.bg,
            highlightthickness=0,
            bd=0,
        )
        self.v_scroll = ttk.Scrollbar(
            self.scroll_container,
            orient="vertical",
            command=self.scroll_canvas.yview,
        )
        self.scroll_canvas.configure(yscrollcommand=self.v_scroll.set)
        self.v_scroll.pack(side="right", fill="y")
        self.scroll_canvas.pack(side="left", fill="both", expand=True)

        self.content_frame = tk.Frame(self.scroll_canvas, bg=p.bg)
        self._content_window_id = self.scroll_canvas.create_window(
            (0, 0), window=self.content_frame, anchor="nw"
        )
        self.content_frame.bind("<Configure>", self._on_content_configure)
        self.scroll_canvas.bind("<Configure>", self._on_canvas_configure)
        self.root.bind_all("<MouseWheel>", self._on_mousewheel)
        self.root.bind_all("<Button-4>", self._on_mousewheel)
        self.root.bind_all("<Button-5>", self._on_mousewheel)

        # Header + mini NOMI canvas
        self.top_frame = tk.Frame(self.content_frame, bg=p.bg)
        self.top_frame.pack(fill="x", padx=16, pady=(14, 8))

        self.face_canvas = tk.Canvas(
            self.top_frame,
            width=64,
            height=64,
            bg=p.face_bg,
            highlightthickness=1,
            highlightbackground=p.face_border,
        )
        self.face_canvas.pack(side="left", padx=(0, 12))
        self._draw_mini_nomi(False, False, 0.0, 0.0)

        self.info_col = tk.Frame(self.top_frame, bg=p.bg)
        self.info_col.pack(side="left", fill="x", expand=True)

        self.lbl_mode = tk.Label(
            self.info_col,
            text="等待手表连接",
            font=("Microsoft YaHei UI", 13, "bold"),
            fg=p.fg,
            bg=p.bg,
            anchor="w",
            justify="left",
        )
        self.lbl_mode.pack(fill="x")
        self.lbl_detail = tk.Label(
            self.info_col,
            text="插上 USB 或在手表选择 Wi-Fi / 蓝牙模式",
            font=("Microsoft YaHei UI", 9),
            fg=p.sub,
            bg=p.bg,
            anchor="w",
            justify="left",
        )
        self.lbl_detail.pack(fill="x", pady=(2, 0))
        self.lbl_batt = tk.Label(
            self.info_col,
            text="电量: --   采样率: --",
            font=("Microsoft YaHei UI", 9),
            fg=p.sub,
            bg=p.bg,
            anchor="w",
            justify="left",
        )
        self.lbl_batt.pack(fill="x", pady=(2, 0))

        # VB-Cable alert banner (hidden if VB-Cable detected)
        self.vb_banner = tk.Frame(
            self.content_frame,
            bg=p.banner_bg,
            highlightbackground=p.banner_border,
            highlightthickness=1,
        )
        self.lbl_vb_warn = tk.Label(
            self.vb_banner,
            text="未检测到 VB-Cable 虚拟声卡（安装后所有软件即可直接选用手表麦）",
            font=("Microsoft YaHei UI", 9),
            fg=p.fg,
            bg=p.banner_bg,
            wraplength=260,
            justify="left",
            anchor="w",
        )
        self.btn_vb_download = tk.Button(
            self.vb_banner,
            text="去下载",
            command=lambda: webbrowser.open("https://vb-audio.com/Cable/"),
            bg=p.btn_download_bg,
            fg=p.btn_download_fg,
            relief="flat",
            font=("Microsoft YaHei UI", 9, "bold"),
            padx=8,
            pady=3,
        )
        self._reflow_vb_banner(420)

        # Mode selector card
        mode_card, self.mode_card_outer = self._card("连接模式")
        self.mode_var = tk.StringVar(value="AUTO")
        self.mode_row = tk.Frame(mode_card, bg=p.card)
        self.mode_row.pack(fill="x", pady=(4, 2))
        for val, text in [
            ("AUTO", "自动"),
            ("USB", "仅 USB"),
            ("WIFI", "Wi-Fi 项链"),
            ("WIFI_MIC", "Wi-Fi 无外放"),
            ("BT", "蓝牙纯麦"),
        ]:
            rb = tk.Radiobutton(
                self.mode_row,
                text=text,
                value=val,
                variable=self.mode_var,
                command=self._on_mode_change,
                bg=p.card,
                fg=p.fg,
                selectcolor=p.check_select_bg,
                activebackground=p.card,
                activeforeground=p.fg,
                font=("Microsoft YaHei UI", 9),
            )
            self._radio_buttons.append(rb)

        # Bluetooth device picker row
        self.bt_row = tk.Frame(mode_card, bg=p.card)
        self.bt_row.pack(fill="x", pady=(6, 0))
        self.lbl_bt = tk.Label(
            self.bt_row,
            text="蓝牙手表:",
            font=("Microsoft YaHei UI", 9),
            fg=p.sub,
            bg=p.card,
            anchor="w",
        )
        self._sub_labels.append(self.lbl_bt)
        self.bt_combo = ttk.Combobox(self.bt_row, state="readonly", width=12)
        self.bt_combo.bind("<<ComboboxSelected>>", self._on_bt_selected)

        # Level meters card
        meter_card, _ = self._card("实时音频状态")
        self.mic_bar = self._meter_row(meter_card, "手表收音 (听)")
        self.spk_bar = self._meter_row(meter_card, "项链发声 (说)")

        # Audio routing card
        route_card, _ = self._card("音频路由配置")
        self.lbl_out_title = tk.Label(
            route_card,
            text="虚拟麦克风输出（选 CABLE Input 供微信/AI/游戏使用）:",
            font=("Microsoft YaHei UI", 9),
            fg=p.sub,
            bg=p.card,
            anchor="w",
            justify="left",
        )
        self.lbl_out_title.pack(fill="x")
        self._sub_labels.append(self.lbl_out_title)
        self.out_combo = ttk.Combobox(route_card, state="readonly", width=12)
        self.out_combo.pack(fill="x", pady=(3, 8))
        self.out_combo.bind("<<ComboboxSelected>>", self._on_out_selected)

        self.lbl_lb_title = tk.Label(
            route_card,
            text="Wi-Fi 项链扬声器捕获源（抓取哪路电脑声音传给手表）:",
            font=("Microsoft YaHei UI", 9),
            fg=p.sub,
            bg=p.card,
            anchor="w",
            justify="left",
        )
        self.lbl_lb_title.pack(fill="x")
        self._sub_labels.append(self.lbl_lb_title)
        self.lb_combo = ttk.Combobox(route_card, state="readonly", width=12)
        self.lb_combo.pack(fill="x", pady=(3, 4))
        self.lb_combo.bind("<<ComboboxSelected>>", self._on_lb_selected)

        # Controls card
        ctrl_card, _ = self._card("控制与选项")
        self.gain_row = tk.Frame(ctrl_card, bg=p.card)
        self.gain_row.pack(fill="x", pady=(0, 6))
        self.lbl_gain = tk.Label(
            self.gain_row,
            text="电脑端附加增益: 1.0x",
            font=("Microsoft YaHei UI", 9),
            fg=p.fg,
            bg=p.card,
            anchor="w",
        )
        self._fg_labels.append(self.lbl_gain)
        self.gain_scale = tk.Scale(
            self.gain_row,
            from_=0.5,
            to=4.0,
            resolution=0.1,
            orient="horizontal",
            showvalue=False,
            command=self._on_gain_change,
            bg=p.card,
            fg=p.fg,
            troughcolor=p.trough_bg,
            highlightthickness=0,
            activebackground=p.fg,
        )
        self.gain_scale.set(1.0)
        self.engine.mic_boost = 1.0

        self.btn_row = tk.Frame(ctrl_card, bg=p.card)
        self.btn_row.pack(fill="x", pady=(2, 6))

        self.btn_mute = tk.Button(
            self.btn_row,
            text="一键静音",
            command=self._toggle_mute,
            bg=p.btn_primary_bg,
            fg=p.btn_primary_fg,
            relief="flat",
            font=("Microsoft YaHei UI", 10, "bold"),
            padx=12,
            pady=6,
        )
        self.btn_refresh = tk.Button(
            self.btn_row,
            text="刷新设备",
            command=self._reload_devices,
            bg=p.btn_secondary_bg,
            fg=p.btn_secondary_fg,
            relief="flat",
            font=("Microsoft YaHei UI", 9),
            padx=10,
            pady=6,
        )
        self.btn_tray = tk.Button(
            self.btn_row,
            text="隐藏到托盘",
            command=self.hide_to_tray,
            bg=p.btn_secondary_bg,
            fg=p.btn_tray_fg,
            relief="flat",
            font=("Microsoft YaHei UI", 9),
            padx=10,
            pady=6,
        )
        self._action_buttons = [self.btn_mute, self.btn_refresh, self.btn_tray]

        self.opt_row = tk.Frame(ctrl_card, bg=p.card)
        self.opt_row.pack(fill="x")
        self.gate_var = tk.BooleanVar(value=False)
        self.chk_gate = tk.Checkbutton(
            self.opt_row,
            text="底噪门限",
            variable=self.gate_var,
            command=lambda: setattr(self.engine, "noise_gate_enabled", self.gate_var.get()),
            bg=p.card,
            fg=p.fg,
            selectcolor=p.check_select_bg,
            activebackground=p.card,
            activeforeground=p.fg,
            font=("Microsoft YaHei UI", 9),
        )
        self.echo_var = tk.BooleanVar(value=True)
        self.chk_echo = tk.Checkbutton(
            self.opt_row,
            text="Wi-Fi防回声互锁",
            variable=self.echo_var,
            command=lambda: setattr(self.engine, "echo_interlock_enabled", self.echo_var.get()),
            bg=p.card,
            fg=p.fg,
            selectcolor=p.check_select_bg,
            activebackground=p.card,
            activeforeground=p.fg,
            font=("Microsoft YaHei UI", 9),
        )
        self.auto_var = tk.BooleanVar(value=get_autostart_enabled())
        self.chk_auto = tk.Checkbutton(
            self.opt_row,
            text="开机自启",
            variable=self.auto_var,
            command=lambda: set_autostart(self.auto_var.get()),
            bg=p.card,
            fg=p.fg,
            selectcolor=p.check_select_bg,
            activebackground=p.card,
            activeforeground=p.fg,
            font=("Microsoft YaHei UI", 9),
        )
        self._check_buttons = [self.chk_gate, self.chk_echo, self.chk_auto]

        self._on_layout_width_change(440)

    def _card(self, title: str):
        p = self.palette
        outer = tk.Frame(
            self.content_frame,
            bg=p.card,
            highlightbackground=p.card_border,
            highlightthickness=1,
        )
        outer.pack(fill="x", padx=16, pady=6)
        lbl = tk.Label(
            outer,
            text=title,
            font=("Microsoft YaHei UI", 9, "bold"),
            fg=p.sub,
            bg=p.card,
            anchor="w",
        )
        lbl.pack(fill="x", padx=12, pady=(8, 4))
        inner = tk.Frame(outer, bg=p.card)
        inner.pack(fill="x", padx=12, pady=(0, 10))
        self._card_outers.append(outer)
        self._card_inners.append(inner)
        self._card_titles.append(lbl)
        return inner, outer

    def _meter_row(self, parent: tk.Frame, label: str) -> tk.Canvas:
        p = self.palette
        row = tk.Frame(parent, bg=p.card)
        row.pack(fill="x", pady=3)
        lbl = tk.Label(
            row,
            text=label,
            width=12,
            font=("Microsoft YaHei UI", 9),
            fg=p.fg,
            bg=p.card,
            anchor="w",
        )
        lbl.pack(side="left")
        c = tk.Canvas(
            row,
            width=1,
            height=10,
            bg=p.meter_bg,
            highlightthickness=1 if p.high_contrast else 0,
            highlightbackground=p.card_border,
        )
        c.pack(side="left", fill="x", expand=True)
        self._meter_rows.append(row)
        self._fg_labels.append(lbl)
        return c

    def _on_content_configure(self, _event=None):
        self.scroll_canvas.configure(scrollregion=self.scroll_canvas.bbox("all"))

    def _on_canvas_configure(self, event):
        canvas_w = max(240, int(event.width))
        self.scroll_canvas.itemconfigure(self._content_window_id, width=canvas_w)
        if abs(canvas_w - self._last_layout_width) >= 2:
            self._on_layout_width_change(canvas_w)

    def _on_mousewheel(self, event):
        bbox = self.scroll_canvas.bbox("all")
        if not bbox:
            return
        content_h = bbox[3] - bbox[1]
        canvas_h = self.scroll_canvas.winfo_height()
        if content_h <= canvas_h:
            return
        if getattr(event, "num", None) == 4:
            self.scroll_canvas.yview_scroll(-3, "units")
        elif getattr(event, "num", None) == 5:
            self.scroll_canvas.yview_scroll(3, "units")
        elif getattr(event, "delta", 0) != 0:
            step = -1 if event.delta > 0 else 1
            self.scroll_canvas.yview_scroll(step * 3, "units")

    def _reflow_row(self, container: tk.Frame, widgets: List[tk.Widget], avail_width: int, pad_x: int = 6, pad_y: int = 3):
        """Lay out widgets left-to-right and wrap onto new rows when width narrows."""
        for child in list(container.winfo_children()):
            child.grid_forget()
            child.pack_forget()
        avail = max(120, avail_width)
        row_frame = None
        used_w = 0
        row_idx = 0
        for w in widgets:
            req_w = max(w.winfo_reqwidth(), 40)
            if row_frame is None or (used_w > 0 and used_w + req_w + pad_x > avail):
                row_frame = tk.Frame(container, bg=self.palette.card)
                row_frame.grid(row=row_idx, column=0, sticky="w", pady=(0 if row_idx == 0 else pad_y, 0))
                row_idx += 1
                used_w = 0
            w.pack(in_=row_frame, side="left", padx=(0, pad_x))
            w.lift()
            used_w += req_w + pad_x

        # Clean up any empty helper frames from previous reflows
        for child in list(container.winfo_children()):
            if isinstance(child, tk.Frame) and not child.pack_slaves():
                child.destroy()

    def _reflow_vb_banner(self, canvas_w: int):
        self.lbl_vb_warn.pack_forget()
        self.btn_vb_download.pack_forget()
        inner_w = max(160, canvas_w - 56)
        if canvas_w < 380:
            self.lbl_vb_warn.configure(wraplength=inner_w)
            self.lbl_vb_warn.pack(side="top", fill="x", padx=10, pady=(7, 4))
            self.btn_vb_download.pack(side="top", anchor="w", padx=10, pady=(0, 7))
        else:
            self.lbl_vb_warn.configure(wraplength=max(160, inner_w - 90))
            self.lbl_vb_warn.pack(side="left", fill="x", expand=True, padx=10, pady=7)
            self.btn_vb_download.pack(side="right", padx=8, pady=7)

    def _reflow_bt_row(self, card_inner_w: int):
        self.lbl_bt.pack_forget()
        self.bt_combo.pack_forget()
        if card_inner_w < 290:
            self.lbl_bt.pack(side="top", anchor="w", fill="x")
            self.bt_combo.pack(side="top", fill="x", pady=(3, 0))
        else:
            self.lbl_bt.pack(side="left")
            self.bt_combo.pack(side="left", padx=(6, 0), fill="x", expand=True)

    def _reflow_gain_row(self, card_inner_w: int):
        self.lbl_gain.pack_forget()
        self.gain_scale.pack_forget()
        if card_inner_w < 310:
            self.lbl_gain.pack(side="top", anchor="w", fill="x")
            self.gain_scale.pack(side="top", fill="x", pady=(2, 0))
        else:
            self.lbl_gain.pack(side="left", padx=(0, 8))
            self.gain_scale.pack(side="left", fill="x", expand=True)

    def _on_layout_width_change(self, canvas_w: int):
        self._last_layout_width = canvas_w
        header_text_w = max(120, canvas_w - 32 - 64 - 16)
        card_inner_w = max(180, canvas_w - 32 - 26)

        self.lbl_mode.configure(wraplength=header_text_w)
        self.lbl_detail.configure(wraplength=header_text_w)
        self.lbl_batt.configure(wraplength=header_text_w)
        self.lbl_out_title.configure(wraplength=card_inner_w)
        self.lbl_lb_title.configure(wraplength=card_inner_w)

        self._reflow_vb_banner(canvas_w)
        self._reflow_row(self.mode_row, self._radio_buttons, card_inner_w, pad_x=6, pad_y=3)
        self._reflow_bt_row(card_inner_w)
        self._reflow_gain_row(card_inner_w)
        self._reflow_row(self.btn_row, self._action_buttons, card_inner_w, pad_x=8, pad_y=6)
        self._reflow_row(self.opt_row, self._check_buttons, card_inner_w, pad_x=8, pad_y=3)
        self.scroll_canvas.configure(scrollregion=self.scroll_canvas.bbox("all"))

    def _apply_theme(self, palette: ThemePalette):
        self.palette = palette
        p = palette
        hc = p.high_contrast

        self.root.configure(bg=p.bg)
        self.root.option_add("*TCombobox*Listbox.background", p.input_bg)
        self.root.option_add("*TCombobox*Listbox.foreground", p.fg)
        self.root.option_add("*TCombobox*Listbox.selectBackground", p.select_bg)
        self.root.option_add("*TCombobox*Listbox.selectForeground", p.select_fg)

        self.style.configure(
            "TCombobox",
            fieldbackground=p.input_bg,
            background=p.input_bg,
            foreground=p.fg,
            arrowcolor=p.fg,
            bordercolor=p.input_border,
            lightcolor=p.input_border if hc else p.input_bg,
            darkcolor=p.input_border if hc else p.input_bg,
        )
        self.style.map(
            "TCombobox",
            fieldbackground=[("readonly", p.input_bg), ("focus", p.input_bg)],
            foreground=[("readonly", p.fg), ("focus", p.fg)],
            selectbackground=[("readonly", p.select_bg if hc else p.input_bg)],
            selectforeground=[("readonly", p.select_fg if hc else p.fg)],
            background=[("readonly", p.btn_secondary_bg), ("active", p.input_active_bg)],
        )
        self.style.configure(
            "Vertical.TScrollbar",
            background=p.btn_secondary_bg,
            troughcolor=p.bg,
            bordercolor=p.card_border,
            arrowcolor=p.fg,
        )

        self.scroll_container.configure(bg=p.bg)
        self.scroll_canvas.configure(bg=p.bg)
        self.content_frame.configure(bg=p.bg)
        self.top_frame.configure(bg=p.bg)
        self.info_col.configure(bg=p.bg)
        self.face_canvas.configure(bg=p.face_bg, highlightbackground=p.face_border)

        self.lbl_mode.configure(fg=p.fg, bg=p.bg)
        self.lbl_detail.configure(fg=p.sub, bg=p.bg)
        self.lbl_batt.configure(fg=p.sub, bg=p.bg)

        self.vb_banner.configure(bg=p.banner_bg, highlightbackground=p.banner_border)
        self.lbl_vb_warn.configure(fg=p.fg, bg=p.banner_bg)
        self.btn_vb_download.configure(
            bg=p.btn_download_bg,
            fg=p.btn_download_fg,
            relief="solid" if hc else "flat",
            bd=1 if hc else 0,
        )

        for outer in self._card_outers:
            outer.configure(bg=p.card, highlightbackground=p.card_border)
        for inner in self._card_inners:
            inner.configure(bg=p.card)
        for lbl in self._card_titles:
            lbl.configure(fg=p.sub, bg=p.card)
        for lbl in self._sub_labels:
            lbl.configure(fg=p.sub, bg=p.card)
        for lbl in self._fg_labels:
            lbl.configure(fg=p.fg, bg=p.card)
        for row in self._meter_rows:
            row.configure(bg=p.card)

        for container in (self.mode_row, self.bt_row, self.gain_row, self.btn_row, self.opt_row):
            container.configure(bg=p.card)
            for child in container.winfo_children():
                if isinstance(child, tk.Frame):
                    child.configure(bg=p.card)

        for rb in self._radio_buttons:
            rb.configure(
                bg=p.card,
                fg=p.fg,
                selectcolor=p.check_select_bg,
                activebackground=p.select_bg if hc else p.card,
                activeforeground=p.select_fg if hc else p.fg,
            )
        for chk in self._check_buttons:
            chk.configure(
                bg=p.card,
                fg=p.fg,
                selectcolor=p.check_select_bg,
                activebackground=p.select_bg if hc else p.card,
                activeforeground=p.select_fg if hc else p.fg,
            )

        self.gain_scale.configure(
            bg=p.card,
            fg=p.fg,
            troughcolor=p.trough_bg,
            activebackground=p.accent,
            highlightthickness=1 if hc else 0,
            highlightbackground=p.card_border,
        )

        btn_relief = "solid" if hc else "flat"
        btn_bd = 1 if hc else 0
        self.btn_mute.configure(
            bg=p.mute_active_bg if self._latest_status.muted else p.btn_primary_bg,
            fg=p.mute_active_fg if self._latest_status.muted else p.btn_primary_fg,
            activebackground=p.select_bg if hc else p.btn_primary_bg,
            activeforeground=p.select_fg if hc else p.btn_primary_fg,
            relief=btn_relief,
            bd=btn_bd,
        )
        self.btn_refresh.configure(
            bg=p.btn_secondary_bg,
            fg=p.btn_secondary_fg,
            activebackground=p.select_bg if hc else p.btn_secondary_bg,
            activeforeground=p.select_fg if hc else p.btn_secondary_fg,
            relief=btn_relief,
            bd=btn_bd,
        )
        self.btn_tray.configure(
            bg=p.btn_secondary_bg,
            fg=p.btn_tray_fg,
            activebackground=p.select_bg if hc else p.btn_secondary_bg,
            activeforeground=p.select_fg if hc else p.btn_tray_fg,
            relief=btn_relief,
            bd=btn_bd,
        )

        for bar in (self.mic_bar, self.spk_bar):
            bar.configure(
                bg=p.meter_bg,
                highlightthickness=1 if hc else 0,
                highlightbackground=p.card_border,
            )

        st = self._latest_status
        self._draw_bar(self.mic_bar, 0.0 if st.muted else st.mic_level)
        self._draw_bar(self.spk_bar, st.spk_level)
        self._draw_mini_nomi(st.connected, st.muted, st.mic_level, st.spk_level)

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
            self.vb_banner.pack(fill="x", padx=16, pady=(0, 4), before=self.mode_card_outer)
        else:
            self.vb_banner.pack_forget()
        self.scroll_canvas.configure(scrollregion=self.scroll_canvas.bbox("all"))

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
        self._theme_poll_counter += 1
        if self._theme_poll_counter >= 8:
            self._theme_poll_counter = 0
            latest_palette = get_theme_palette()
            if latest_palette != self.palette:
                self._apply_theme(latest_palette)

        st = self._latest_status
        p = self.palette
        mode_text = f"{st.active_transport} · {'已连接' if st.connected else '等待中'}"
        self.lbl_mode.config(text=mode_text)
        self.lbl_detail.config(text=st.detail)
        batt_str = f"{st.battery}%" if st.battery >= 0 else "--"
        sr_str = f"{st.sample_rate // 1000}kHz" if st.sample_rate > 0 else "--"
        self.lbl_batt.config(text=f"手表电量: {batt_str}   采样率: {sr_str}")

        self.btn_mute.config(
            text="取消静音" if st.muted else "一键静音",
            bg=p.mute_active_bg if st.muted else p.btn_primary_bg,
            fg=p.mute_active_fg if st.muted else p.btn_primary_fg,
        )

        self._draw_bar(self.mic_bar, 0.0 if st.muted else st.mic_level)
        self._draw_bar(self.spk_bar, st.spk_level)
        self._draw_mini_nomi(st.connected, st.muted, st.mic_level, st.spk_level)

        self.root.after(70, self._poll_ui)

    def _draw_bar(self, canvas: tk.Canvas, level: float):
        canvas.delete("all")
        w = max(1, canvas.winfo_width())
        h = max(1, canvas.winfo_height())
        fill_w = int(w * max(0.0, min(1.0, level)))
        if fill_w > 0:
            canvas.create_rectangle(0, 0, fill_w, h, fill=self.palette.accent, outline="")

    def _draw_mini_nomi(self, connected: bool, muted: bool, mic: float, spk: float):
        c = self.face_canvas
        p = self.palette
        c.delete("all")
        color = p.accent if connected else (p.fg if p.high_contrast else p.muted)
        if muted:
            c.create_line(17, 30, 27, 30, fill=color, width=3, capstyle="round")
            c.create_line(37, 30, 47, 30, fill=color, width=3, capstyle="round")
            c.create_line(27, 45, 37, 39, fill=p.muted, width=2)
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
