#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "transports.hpp"

#include <commctrl.h>
#include <dbt.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kWindowClass[] = L"NomiWatchMicNativeWindowClass";
constexpr wchar_t kMutexName[] = L"Local\\NomiWatchMic_Native_SingleInstance_v2";
constexpr UINT WM_TRAY_ICON = WM_APP + 1;
constexpr UINT WM_WAKE_EXISTING = WM_APP + 2;
constexpr UINT_PTR TIMER_UI = 1;

enum ControlIds : int {
    ID_RADIO_AUTO = 101,
    ID_RADIO_USB = 102,
    ID_RADIO_WIFI = 103,
    ID_RADIO_WIFI_MIC = 118,
    ID_RADIO_BT = 104,
    ID_COMBO_BT = 105,
    ID_COMBO_OUT = 106,
    ID_COMBO_LOOP = 107,
    ID_SLIDER_MIC = 108,
    ID_SLIDER_SPK = 109,
    ID_LABEL_MIC_VAL = 110,
    ID_LABEL_SPK_VAL = 111,
    ID_CHK_GATE = 112,
    ID_CHK_ECHO = 113,
    ID_CHK_AUTOSTART = 114,
    ID_BTN_MUTE = 115,
    ID_BTN_REFRESH = 116,
    ID_BTN_TRAY = 117,
    ID_TRAY_SHOW = 201,
    ID_TRAY_MUTE = 202,
    ID_TRAY_EXIT = 203
};

// Dark monochrome NOMI palette
constexpr COLORREF kColBg = RGB(11, 13, 16);       // #0B0D10
constexpr COLORREF kColCard = RGB(20, 24, 31);     // #14181F
constexpr COLORREF kColBorder = RGB(36, 43, 54);   // #242B36
constexpr COLORREF kColText = RGB(234, 244, 255);  // #EAF4FF
constexpr COLORREF kColSub = RGB(138, 148, 166);   // #8A94A6
constexpr COLORREF kColOk = RGB(96, 224, 152);
constexpr COLORREF kColWarn = RGB(240, 176, 80);

// Action button palette
constexpr COLORREF kColBtnBg = RGB(28, 30, 36);
constexpr COLORREF kColBtnPressed = RGB(38, 41, 50);
constexpr COLORREF kColBtnBorder = RGB(50, 54, 64);
constexpr COLORREF kColBtnText = RGB(209, 213, 219);
constexpr COLORREF kColBtnDisabledBg = RGB(22, 24, 30);
constexpr COLORREF kColBtnDisabledBorder = RGB(38, 42, 50);
constexpr COLORREF kColBtnDisabledText = RGB(110, 118, 130);
constexpr COLORREF kColBtnLiveBg = RGB(28, 33, 40);
constexpr COLORREF kColBtnLivePressed = RGB(38, 46, 56);
constexpr COLORREF kColBtnLiveBorder = RGB(52, 211, 153);
constexpr COLORREF kColBtnLiveText = RGB(243, 244, 246);
constexpr COLORREF kColBtnMutedBg = RGB(75, 40, 44);
constexpr COLORREF kColBtnMutedPressed = RGB(96, 49, 54);
constexpr COLORREF kColBtnMutedBorder = RGB(248, 113, 113);
constexpr COLORREF kColBtnMutedText = RGB(254, 226, 226);

constexpr int kClientWidth = 488;
constexpr int kCardHeightCompact = 132;
constexpr int kCardHeightDuplex = 148;

struct AppState {
    HWND hwnd = nullptr;
    HINSTANCE hInst = nullptr;
    HICON hIcon = nullptr;
    HFONT hFont = nullptr;
    HFONT hFontBold = nullptr;
    HFONT hFontSmall = nullptr;
    HBRUSH hBrBg = nullptr;
    HBRUSH hBrCard = nullptr;
    NOTIFYICONDATAW nid{};
    bool trayAdded = false;
    bool uiVisible = true;
    bool quitting = false;

    nomi::NomiEngine engine;
    std::vector<nomi::AudioDeviceInfo> outputs;
    std::vector<nomi::AudioDeviceInfo> loopbacks;
    std::vector<nomi::BtDeviceInfo> btDevices;
    bool vbCableFound = false;

    nomi::EngineStatus lastStatus;
    nomi::ModePref selectedMode = nomi::ModePref::Auto;
    bool layoutInitialized = false;
    bool layoutShowBt = false;
    bool layoutShowWifiDuplex = false;
    int cardHeight = kCardHeightCompact;
    int currentClientHeight = 0;
    bool muteUiInitialized = false;
    bool lastMuteConnected = false;
    bool lastMuteMuted = false;

    float animPhase = 0.0f;
    float smoothMic = 0.0f;
    float smoothSpk = 0.0f;

    // Controls
    HWND hTooltip = nullptr;
    HWND lblMode = nullptr, lblBt = nullptr, lblAudio = nullptr;
    HWND lblOut = nullptr, lblLoop = nullptr, lblMic = nullptr, lblSpk = nullptr;
    HWND rbAuto = nullptr, rbUsb = nullptr, rbWifi = nullptr, rbWifiMic = nullptr, rbBt = nullptr;
    HWND cbBt = nullptr, cbOut = nullptr, cbLoop = nullptr;
    HWND slMic = nullptr, slSpk = nullptr;
    HWND lblMicVal = nullptr, lblSpkVal = nullptr;
    HWND chkGate = nullptr, chkEcho = nullptr, chkAutostart = nullptr;
    HWND btnMute = nullptr, btnRefresh = nullptr, btnTray = nullptr;
};

AppState* g_app = nullptr;

// Programmatic monochrome NOMI 32x32 ARGB icon (zero Pillow / zero .ico file!)
HICON createNomiIcon() {
    constexpr int W = 32, H = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = W;
    bi.bV5Height = -H;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    uint32_t* px = nullptr;
    HDC hdc = GetDC(nullptr);
    HBITMAP hColor = CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS,
                                      reinterpret_cast<void**>(&px), nullptr, 0);
    HBITMAP hMask = CreateBitmap(W, H, 1, 1, nullptr);
    ReleaseDC(nullptr, hdc);
    if (!hColor || !px) return LoadIconW(nullptr, IDI_APPLICATION);

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            float dx = (x + 0.5f) - 16.0f;
            float dy = (y + 0.5f) - 16.0f;
            float r = std::sqrt(dx * dx + dy * dy);
            uint32_t col = 0x00000000;
            if (r <= 15.0f) {
                col = 0xFF0B0D10; // Deep OLED black background circle
                if (r >= 12.2f && r <= 14.3f) {
                    col = 0xFFEAF4FF; // Glowing monochrome halo ring
                }
                // Left & right NOMI capsule eyes
                bool leftEye = (std::fabs(dx + 4.5f) <= 1.8f && std::fabs(dy + 0.5f) <= 3.6f);
                bool rightEye = (std::fabs(dx - 4.5f) <= 1.8f && std::fabs(dy + 0.5f) <= 3.6f);
                if (leftEye || rightEye) {
                    col = 0xFFFFFFFF;
                }
            }
            px[y * W + x] = col;
        }
    }

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = hMask;
    ii.hbmColor = hColor;
    HICON hIcon = CreateIconIndirect(&ii);
    DeleteObject(hColor);
    DeleteObject(hMask);
    return hIcon ? hIcon : LoadIconW(nullptr, IDI_APPLICATION);
}

bool isAutostartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, len = 0;
    bool exists = (RegQueryValueExW(hKey, L"NomiWatchMic", nullptr, &type, nullptr, &len) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return exists;
}

void setAutostartEnabled(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_WRITE, &hKey) != ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        wchar_t exePath[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
            std::wstring val = L"\"" + std::wstring(exePath) + L"\" --minimized";
            RegSetValueExW(hKey, L"NomiWatchMic", 0, REG_SZ,
                           reinterpret_cast<const BYTE*>(val.c_str()),
                           static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
        }
    } else {
        RegDeleteValueW(hKey, L"NomiWatchMic");
    }
    RegCloseKey(hKey);
}

void populateDeviceCombos(AppState& app, bool startEngine) {
    app.engine.refreshDevices(app.outputs, app.loopbacks, app.btDevices, app.vbCableFound);

    // Output (Virtual Mic) combo
    SendMessageW(app.cbOut, CB_RESETCONTENT, 0, 0);
    int selOut = 0;
    for (size_t i = 0; i < app.outputs.size(); ++i) {
        SendMessageW(app.cbOut, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(app.outputs[i].name.c_str()));
        if (nomi::containsInsensitive(app.outputs[i].name, L"cable input")) {
            selOut = static_cast<int>(i);
        }
    }
    if (!app.outputs.empty()) {
        SendMessageW(app.cbOut, CB_SETCURSEL, selOut, 0);
    }

    // Loopback (PC Speaker -> Watch) combo
    SendMessageW(app.cbLoop, CB_RESETCONTENT, 0, 0);
    int selLoop = 0;
    for (size_t i = 0; i < app.loopbacks.size(); ++i) {
        SendMessageW(app.cbLoop, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(app.loopbacks[i].name.c_str()));
        if (app.loopbacks[i].isDefault) selLoop = static_cast<int>(i);
    }
    if (!app.loopbacks.empty()) {
        SendMessageW(app.cbLoop, CB_SETCURSEL, selLoop, 0);
    }

    // Bluetooth devices combo
    SendMessageW(app.cbBt, CB_RESETCONTENT, 0, 0);
    int selBt = 0;
    for (size_t i = 0; i < app.btDevices.size(); ++i) {
        std::wstring label = app.btDevices[i].name + L"  [" + app.btDevices[i].macStr + L"]";
        SendMessageW(app.cbBt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        if (nomi::containsInsensitive(app.btDevices[i].name, L"watch")
            || nomi::containsInsensitive(app.btDevices[i].name, L"mi")
            || nomi::containsInsensitive(app.btDevices[i].name, L"xiaomi")) {
            selBt = static_cast<int>(i);
        }
    }
    if (!app.btDevices.empty()) {
        SendMessageW(app.cbBt, CB_SETCURSEL, selBt, 0);
        app.engine.setBluetoothTarget(app.btDevices[selBt].btAddr, app.btDevices[selBt].macStr);
    } else {
        SendMessageW(app.cbBt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"(未检测到已配对蓝牙设备)"));
        SendMessageW(app.cbBt, CB_SETCURSEL, 0, 0);
    }

    std::wstring outId = (!app.outputs.empty()) ? app.outputs[selOut].id : L"";
    std::wstring loopId = (!app.loopbacks.empty()) ? app.loopbacks[selLoop].id : L"";
    if (startEngine) {
        app.engine.start(outId, loopId);
    } else {
        app.engine.setOutputDevice(outId);
        app.engine.setLoopbackDevice(loopId);
    }
}

void hideToTray(AppState& app) {
    // Zero-wakeup tray: kill the UI timer completely while hidden!
    KillTimer(app.hwnd, TIMER_UI);
    app.uiVisible = false;
    ShowWindow(app.hwnd, SW_HIDE);
}

void syncModeLayout(AppState& app, bool force = false);
void syncMuteButton(AppState& app, bool force = false);

void restoreFromTray(AppState& app) {
    app.lastStatus = app.engine.getStatus();
    syncModeLayout(app);
    syncMuteButton(app);
    ShowWindow(app.hwnd, SW_RESTORE);
    SetForegroundWindow(app.hwnd);
    app.uiVisible = true;
    SetTimer(app.hwnd, TIMER_UI, 60, nullptr);
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

void addTooltip(HWND hTooltip, HWND parent, HWND target, const wchar_t* text) {
    if (!hTooltip || !target) return;
    TTTOOLINFOW ti{};
    ti.cbSize = TTTOOLINFOW_V1_SIZE;
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = parent;
    ti.uId = reinterpret_cast<UINT_PTR>(target);
    ti.lpszText = const_cast<LPWSTR>(text);
    SendMessageW(hTooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
}

void syncMuteButton(AppState& app, bool force) {
    if (!app.btnMute) return;
    bool connected = app.lastStatus.connected;
    bool muted = app.lastStatus.muted;
    if (!force && app.muteUiInitialized
        && connected == app.lastMuteConnected
        && muted == app.lastMuteMuted) {
        return;
    }
    app.muteUiInitialized = true;
    app.lastMuteConnected = connected;
    app.lastMuteMuted = muted;

    EnableWindow(app.btnMute, connected ? TRUE : FALSE);
    const wchar_t* label = !connected ? L"未连接" : (muted ? L"取消静音" : L"静音麦克风");
    SetWindowTextW(app.btnMute, label);
    InvalidateRect(app.btnMute, nullptr, FALSE);
}

void syncModeLayout(AppState& app, bool force) {
    if (!app.hwnd || !app.lblMode) return;

    bool showBt = (app.selectedMode == nomi::ModePref::Bluetooth);
    bool showWifiDuplex = (app.selectedMode == nomi::ModePref::Wifi)
        || (app.selectedMode == nomi::ModePref::Auto && app.lastStatus.connected && app.lastStatus.wifiDuplex);

    if (!force && app.layoutInitialized
        && showBt == app.layoutShowBt
        && showWifiDuplex == app.layoutShowWifiDuplex) {
        return;
    }

    app.layoutInitialized = true;
    app.layoutShowBt = showBt;
    app.layoutShowWifiDuplex = showWifiDuplex;
    app.cardHeight = showWifiDuplex ? kCardHeightDuplex : kCardHeightCompact;

    bool visible = (IsWindowVisible(app.hwnd) != FALSE);
    if (visible) {
        SendMessageW(app.hwnd, WM_SETREDRAW, FALSE, 0);
    }

    auto setVisibleEnabled = [](HWND ctl, bool vis) {
        if (!ctl) return;
        ShowWindow(ctl, vis ? SW_SHOW : SW_HIDE);
        EnableWindow(ctl, vis ? TRUE : FALSE);
    };

    setVisibleEnabled(app.lblBt, showBt);
    setVisibleEnabled(app.cbBt, showBt);
    setVisibleEnabled(app.lblLoop, showWifiDuplex);
    setVisibleEnabled(app.cbLoop, showWifiDuplex);
    setVisibleEnabled(app.lblSpk, showWifiDuplex);
    setVisibleEnabled(app.slSpk, showWifiDuplex);
    setVisibleEnabled(app.lblSpkVal, showWifiDuplex);
    setVisibleEnabled(app.chkEcho, showWifiDuplex);

    HDWP hdwp = BeginDeferWindowPos(24);
    auto place = [&](HWND ctl, int x, int y, int w, int h, bool keepSize = false) {
        if (!ctl) return;
        UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | (keepSize ? SWP_NOSIZE : 0);
        if (hdwp) {
            HDWP next = DeferWindowPos(hdwp, ctl, nullptr, x, y, w, h, flags);
            if (next) {
                hdwp = next;
                return;
            }
            hdwp = nullptr;
        }
        SetWindowPos(ctl, nullptr, x, y, w, h, flags);
    };

    int y = app.cardHeight + 12;

    // Connection mode section
    place(app.lblMode, 18, y, 440, 20);
    int radioY = y + 24;
    place(app.rbAuto, 16, radioY, 54, 22);
    place(app.rbUsb, 74, radioY, 82, 22);
    place(app.rbWifi, 160, radioY, 92, 22);
    place(app.rbWifiMic, 256, radioY, 106, 22);
    place(app.rbBt, 366, radioY, 86, 22);
    y += 54;

    // Bluetooth watch selector (Bluetooth mode only)
    if (showBt) {
        place(app.lblBt, 18, y + 4, 96, 20);
        place(app.cbBt, 118, y, 348, 200, true);
        y += 38;
    }

    // Audio settings section
    place(app.lblAudio, 18, y, 440, 20);
    y += 28;

    // Virtual mic output
    place(app.lblOut, 18, y + 4, 96, 20);
    place(app.cbOut, 118, y, 348, 240, true);
    y += 34;

    // PC loopback source (Wi-Fi duplex only)
    if (showWifiDuplex) {
        place(app.lblLoop, 18, y + 4, 96, 20);
        place(app.cbLoop, 118, y, 348, 240, true);
        y += 34;
    }

    // Software mic gain
    place(app.lblMic, 18, y + 4, 96, 20);
    place(app.slMic, 118, y, 285, 26);
    place(app.lblMicVal, 410, y + 4, 56, 20);
    y += 34;

    // Watch speaker volume (Wi-Fi duplex only)
    if (showWifiDuplex) {
        place(app.lblSpk, 18, y + 4, 96, 20);
        place(app.slSpk, 118, y, 285, 26);
        place(app.lblSpkVal, 410, y + 4, 56, 20);
        y += 34;
    }

    // Checkboxes row
    y += 4;
    place(app.chkGate, 18, y, 110, 22);
    if (showWifiDuplex) {
        place(app.chkEcho, 142, y, 148, 22);
        place(app.chkAutostart, 308, y, 160, 22);
    } else {
        place(app.chkAutostart, 142, y, 160, 22);
    }
    y += 38;

    // Bottom action bar
    place(app.btnMute, 18, y, 140, 32);
    place(app.btnRefresh, 172, y, 140, 32);
    place(app.btnTray, 326, y, 140, 32);
    y += 32 + 20;

    if (hdwp) {
        EndDeferWindowPos(hdwp);
    }

    if (y != app.currentClientHeight) {
        app.currentClientHeight = y;
        DWORD style = static_cast<DWORD>(GetWindowLongW(app.hwnd, GWL_STYLE));
        DWORD exStyle = static_cast<DWORD>(GetWindowLongW(app.hwnd, GWL_EXSTYLE));
        RECT wr{0, 0, kClientWidth, y};
        AdjustWindowRectEx(&wr, style, FALSE, exStyle);
        SetWindowPos(app.hwnd, nullptr, 0, 0, wr.right - wr.left, wr.bottom - wr.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    if (visible) {
        SendMessageW(app.hwnd, WM_SETREDRAW, TRUE, 0);
        RedrawWindow(app.hwnd, nullptr, nullptr,
                     RDW_ERASE | RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
}

void drawOwnerButton(const DRAWITEMSTRUCT& dis, const AppState& app) {
    HDC hdc = dis.hDC;
    RECT rc = dis.rcItem;
    bool pressed = (dis.itemState & ODS_SELECTED) != 0;
    bool disabled = (dis.itemState & ODS_DISABLED) != 0;
    bool focused = (dis.itemState & ODS_FOCUS) != 0;

    COLORREF bgCol = pressed ? kColBtnPressed : kColBtnBg;
    COLORREF borderCol = kColBtnBorder;
    COLORREF textCol = kColBtnText;

    if (dis.CtlID == ID_BTN_MUTE) {
        if (disabled || !app.lastStatus.connected) {
            bgCol = kColBtnDisabledBg;
            borderCol = kColBtnDisabledBorder;
            textCol = kColBtnDisabledText;
        } else if (app.lastStatus.muted) {
            bgCol = pressed ? kColBtnMutedPressed : kColBtnMutedBg;
            borderCol = kColBtnMutedBorder;
            textCol = kColBtnMutedText;
        } else {
            bgCol = pressed ? kColBtnLivePressed : kColBtnLiveBg;
            borderCol = kColBtnLiveBorder;
            textCol = kColBtnLiveText;
        }
    }

    FillRect(hdc, &rc, app.hBrBg);

    HBRUSH brFill = CreateSolidBrush(bgCol);
    HPEN penBorder = CreatePen(PS_SOLID, 1, borderCol);
    HGDIOBJ oldBr = SelectObject(hdc, brFill);
    HGDIOBJ oldPen = SelectObject(hdc, penBorder);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, 8, 8);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(brFill);
    DeleteObject(penBorder);

    if (focused && !disabled) {
        RECT focusRc = rc;
        InflateRect(&focusRc, -3, -3);
        DrawFocusRect(hdc, &focusRc);
    }

    wchar_t text[64]{};
    GetWindowTextW(dis.hwndItem, text, static_cast<int>(sizeof(text) / sizeof(text[0])));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, textCol);
    HGDIOBJ oldFont = SelectObject(hdc, app.hFont);
    RECT textRc = rc;
    if (pressed) OffsetRect(&textRc, 0, 1);
    DrawTextW(hdc, text, -1, &textRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldFont);
}

void drawStatusHeader(HDC hdc, const RECT& rc, const AppState& app) {
    // Double-buffered top NOMI card
    int w = rc.right - rc.left;
    int h = app.cardHeight;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    HBRUSH brBg = CreateSolidBrush(kColBg);
    RECT full{0, 0, w, h};
    FillRect(mem, &full, brBg);
    DeleteObject(brBg);

    // Card rounded rectangle
    HBRUSH brCard = CreateSolidBrush(kColCard);
    HPEN penBorder = CreatePen(PS_SOLID, 1, kColBorder);
    HGDIOBJ oldBr = SelectObject(mem, brCard);
    HGDIOBJ oldPen = SelectObject(mem, penBorder);
    RoundRect(mem, 14, 10, w - 14, h - 4, 14, 14);
    SelectObject(mem, oldBr);
    SelectObject(mem, oldPen);
    DeleteObject(brCard);
    DeleteObject(penBorder);

    const auto& st = app.lastStatus;

    // Mini monochrome NOMI face on the left
    int cx = 74;
    int cy = app.layoutShowWifiDuplex ? 76 : 69;
    int r = 40;
    float breath = 0.5f + 0.5f * std::sin(app.animPhase * 2.2f);
    int ringBright = st.connected
        ? static_cast<int>(185 + 65 * std::min(1.0f, app.smoothMic + app.smoothSpk + breath * 0.25f))
        : static_cast<int>(70 + 35 * breath);
    COLORREF ringCol = st.muted ? RGB(105, 112, 125) : RGB(ringBright, ringBright, std::min(255, ringBright + 10));

    HBRUSH brFace = CreateSolidBrush(RGB(6, 7, 10));
    HPEN penRing = CreatePen(PS_SOLID, st.connected ? 3 : 2, ringCol);
    SelectObject(mem, brFace);
    SelectObject(mem, penRing);
    Ellipse(mem, cx - r, cy - r, cx + r, cy + r);
    DeleteObject(brFace);
    DeleteObject(penRing);

    // NOMI eyes
    COLORREF eyeCol = st.muted ? RGB(120, 128, 140) : (st.connected ? RGB(248, 252, 255) : RGB(145, 155, 170));
    HBRUSH brEye = CreateSolidBrush(eyeCol);
    HPEN penEye = CreatePen(PS_SOLID, 2, eyeCol);
    SelectObject(mem, brEye);
    SelectObject(mem, penEye);

    int eyeH = st.muted ? 2 : static_cast<int>(10 + app.smoothMic * 7);
    int eyeW = 5;
    int eyeY = cy - 2;
    if (st.muted) {
        MoveToEx(mem, cx - 18, eyeY, nullptr); LineTo(mem, cx - 8, eyeY);
        MoveToEx(mem, cx + 8, eyeY, nullptr); LineTo(mem, cx + 18, eyeY);
    } else {
        RoundRect(mem, cx - 14 - eyeW, eyeY - eyeH, cx - 14 + eyeW, eyeY + eyeH, 8, 8);
        RoundRect(mem, cx + 14 - eyeW, eyeY - eyeH, cx + 14 + eyeW, eyeY + eyeH, 8, 8);
    }
    DeleteObject(brEye);
    DeleteObject(penEye);

    // Text info on right side of NOMI face
    SetBkMode(mem, TRANSPARENT);
    SelectObject(mem, app.hFontBold);
    SetTextColor(mem, st.connected ? kColOk : kColText);
    RECT rTitle{132, 22, w - 26, 46};
    std::wstring title = st.transport;
    if (st.muted) title += L"  [已静音]";
    DrawTextW(mem, title.c_str(), -1, &rTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    SelectObject(mem, app.hFontSmall);
    SetTextColor(mem, kColSub);
    wchar_t subBuf[256];
    if (st.connected) {
        if (st.battery >= 0) {
            swprintf_s(subBuf, L"%s   |   电量 %d%%", st.detail.c_str(), st.battery);
        } else {
            swprintf_s(subBuf, L"%s", st.detail.c_str());
        }
    } else {
        swprintf_s(subBuf, L"%s   |   VB-Cable: %s",
                   st.detail.c_str(), st.vbcableFound ? L"已就绪" : L"未检测到");
    }
    RECT rSub{132, 48, w - 26, 68};
    DrawTextW(mem, subBuf, -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // Mic & optional Speaker Level Bars
    auto drawBar = [&](int y, const wchar_t* label, float level, COLORREF fillCol) {
        RECT rLbl{132, y - 2, 186, y + 14};
        SetTextColor(mem, kColSub);
        DrawTextW(mem, label, -1, &rLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int bx0 = 190, bx1 = w - 28;
        int bw = bx1 - bx0;
        RECT rTrack{bx0, y + 2, bx1, y + 11};
        HBRUSH brTr = CreateSolidBrush(RGB(30, 36, 46));
        FillRect(mem, &rTrack, brTr);
        DeleteObject(brTr);

        int fillW = static_cast<int>(std::clamp(level, 0.0f, 1.0f) * bw);
        if (fillW > 0) {
            RECT rFill{bx0, y + 2, bx0 + fillW, y + 11};
            HBRUSH brFl = CreateSolidBrush(fillCol);
            FillRect(mem, &rFill, brFl);
            DeleteObject(brFl);
        }
    };

    drawBar(app.layoutShowWifiDuplex ? 78 : 76, L"手表麦", app.smoothMic,
            st.muted ? RGB(100, 108, 120) : RGB(230, 245, 255));
    if (app.layoutShowWifiDuplex) {
        drawBar(102, L"外放流", app.smoothSpk, RGB(140, 200, 255));
    }

    // Tiny footer line inside card: readiness status or VB-Cable warning
    int footY = app.layoutShowWifiDuplex ? 123 : 103;
    RECT rFoot{132, footY, w - 26, footY + 17};
    if (!st.vbcableFound) {
        SetTextColor(mem, kColWarn);
        DrawTextW(mem, L"提示: 未找到 VB-Cable Input，请确认虚拟声卡已安装", -1, &rFoot,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    } else {
        SetTextColor(mem, RGB(124, 130, 141));
        DrawTextW(mem, L"虚拟麦克风已就绪", -1, &rFoot,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void createUiControls(HWND hwnd, AppState& app) {
    auto mkLabel = [&](int x, int y, int w, int h, const wchar_t* text,
                       HFONT font = nullptr, DWORD extraStyle = 0) {
        HWND ctl = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT | extraStyle,
                                   x, y, w, h, hwnd, nullptr, app.hInst, nullptr);
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : app.hFont), TRUE);
        return ctl;
    };

    // Mode Section
    app.lblMode = mkLabel(18, 160, 440, 20, L"连接模式", app.hFontBold);
    app.rbAuto = CreateWindowExW(0, L"BUTTON", L"自动",
        WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON,
        16, 184, 54, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_AUTO), app.hInst, nullptr);
    app.rbUsb = CreateWindowExW(0, L"BUTTON", L"USB 有线",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        74, 184, 82, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_USB), app.hInst, nullptr);
    app.rbWifi = CreateWindowExW(0, L"BUTTON", L"Wi-Fi 项链",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        160, 184, 92, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_WIFI), app.hInst, nullptr);
    app.rbWifiMic = CreateWindowExW(0, L"BUTTON", L"Wi-Fi 无外放",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        256, 184, 106, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_WIFI_MIC), app.hInst, nullptr);
    app.rbBt = CreateWindowExW(0, L"BUTTON", L"蓝牙纯麦",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        366, 184, 86, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_BT), app.hInst, nullptr);

    for (HWND rb : {app.rbAuto, app.rbUsb, app.rbWifi, app.rbWifiMic, app.rbBt}) {
        SendMessageW(rb, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
        SetWindowTheme(rb, L"", L"");
    }
    SendMessageW(app.rbAuto, BM_SETCHECK, BST_CHECKED, 0);

    // Bluetooth device selector
    app.lblBt = mkLabel(18, 218, 96, 20, L"蓝牙手表设备:");
    app.cbBt = CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        118, 214, 348, 200, hwnd, reinterpret_cast<HMENU>(ID_COMBO_BT), app.hInst, nullptr);
    SendMessageW(app.cbBt, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);

    // Audio settings section
    app.lblAudio = mkLabel(18, 252, 440, 20, L"音频设置", app.hFontBold);

    app.lblOut = mkLabel(18, 280, 96, 20, L"虚拟麦输出:", nullptr, SS_NOTIFY);
    app.cbOut = CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        118, 276, 348, 240, hwnd, reinterpret_cast<HMENU>(ID_COMBO_OUT), app.hInst, nullptr);
    SendMessageW(app.cbOut, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);

    app.lblLoop = mkLabel(18, 314, 96, 20, L"电脑内录源:", nullptr, SS_NOTIFY);
    app.cbLoop = CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        118, 310, 348, 240, hwnd, reinterpret_cast<HMENU>(ID_COMBO_LOOP), app.hInst, nullptr);
    SendMessageW(app.cbLoop, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);

    // Gain sliders
    app.lblMic = mkLabel(18, 354, 96, 20, L"软件麦增益:");
    app.slMic = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        118, 350, 285, 26, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_MIC), app.hInst, nullptr);
    SendMessageW(app.slMic, TBM_SETRANGE, TRUE, MAKELPARAM(5, 40));
    SendMessageW(app.slMic, TBM_SETPOS, TRUE, 10);
    app.lblMicVal = mkLabel(410, 354, 56, 20, L"1.0x");

    app.lblSpk = mkLabel(18, 386, 96, 20, L"手表外放音量:");
    app.slSpk = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        118, 382, 285, 26, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_SPK), app.hInst, nullptr);
    SendMessageW(app.slSpk, TBM_SETRANGE, TRUE, MAKELPARAM(2, 20));
    SendMessageW(app.slSpk, TBM_SETPOS, TRUE, 10);
    app.lblSpkVal = mkLabel(410, 386, 56, 20, L"1.0x");

    // Checkboxes
    app.chkGate = CreateWindowExW(0, L"BUTTON", L"底噪门限",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        18, 422, 110, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_GATE), app.hInst, nullptr);
    app.chkEcho = CreateWindowExW(0, L"BUTTON", L"防回声互锁",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        142, 422, 148, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_ECHO), app.hInst, nullptr);
    app.chkAutostart = CreateWindowExW(0, L"BUTTON", L"开机自启(静默托盘)",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        308, 422, 160, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_AUTOSTART), app.hInst, nullptr);

    for (HWND c : {app.chkGate, app.chkEcho, app.chkAutostart}) {
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
        SetWindowTheme(c, L"", L"");
    }
    SendMessageW(app.chkEcho, BM_SETCHECK, BST_CHECKED, 0);
    if (isAutostartEnabled()) {
        SendMessageW(app.chkAutostart, BM_SETCHECK, BST_CHECKED, 0);
    }

    // Bottom buttons (owner-drawn for crisp dark styling and distinct mute state feedback)
    app.btnMute = CreateWindowExW(0, L"BUTTON", L"未连接",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        18, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_MUTE), app.hInst, nullptr);
    app.btnRefresh = CreateWindowExW(0, L"BUTTON", L"刷新设备",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        172, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_REFRESH), app.hInst, nullptr);
    app.btnTray = CreateWindowExW(0, L"BUTTON", L"隐藏到托盘",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        326, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_TRAY), app.hInst, nullptr);

    for (HWND b : {app.btnMute, app.btnRefresh, app.btnTray}) {
        SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
    }

    // Native Win32 tooltips for audio controls
    app.hTooltip = CreateWindowExW(
        WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        hwnd, nullptr, app.hInst, nullptr);
    if (app.hTooltip) {
        SetWindowPos(app.hTooltip, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SendMessageW(app.hTooltip, TTM_SETMAXTIPWIDTH, 0, 280);
        SetWindowTheme(app.hTooltip, L"DarkMode_Explorer", nullptr);

        constexpr wchar_t kTipGate[] = L"自动过滤安静时的环境背景底噪";
        constexpr wchar_t kTipEcho[] = L"手表外放声音时自动暂停收音，避免通话产生回声";
        constexpr wchar_t kTipOut[] = L"选择将手表麦克风音频输出到的虚拟麦克风设备";
        constexpr wchar_t kTipLoop[] = L"选择要转发到手表扬声器播放的电脑声音设备";

        addTooltip(app.hTooltip, hwnd, app.chkGate, kTipGate);
        addTooltip(app.hTooltip, hwnd, app.chkEcho, kTipEcho);
        addTooltip(app.hTooltip, hwnd, app.cbOut, kTipOut);
        addTooltip(app.hTooltip, hwnd, app.lblOut, kTipOut);
        addTooltip(app.hTooltip, hwnd, app.cbLoop, kTipLoop);
        addTooltip(app.hTooltip, hwnd, app.lblLoop, kTipLoop);
    }

    syncModeLayout(app, true);
    syncMuteButton(app, true);
}

void showTrayMenu(AppState& app) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, ID_TRAY_SHOW, L"打开 Nomi Watch Mic");
    AppendMenuW(menu, MF_STRING, ID_TRAY_MUTE, app.lastStatus.muted ? L"取消静音" : L"静音麦克风");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"退出");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(app.hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, app.hwnd, nullptr);
    DestroyMenu(menu);
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppState* app = g_app;

    switch (msg) {
    case WM_CREATE: {
        // Enable dark title bar on Windows 10/11
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
        DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));
        return 0;
    }

    case WM_ERASEBKGND: {
        if (app && app->hBrBg) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wParam), &rc, app->hBrBg);
            return 1;
        }
        break;
    }

    case WM_CTLCOLORSTATIC: {
        if (app) {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, kColText);
            SetBkColor(hdc, kColBg);
            return reinterpret_cast<LRESULT>(app->hBrBg);
        }
        break;
    }

    case WM_CTLCOLORBTN: {
        if (app) {
            HWND ctl = reinterpret_cast<HWND>(lParam);
            LONG st = GetWindowLongW(ctl, GWL_STYLE) & BS_TYPEMASK;
            if (st != BS_PUSHBUTTON && st != BS_DEFPUSHBUTTON && st != BS_OWNERDRAW) {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetTextColor(hdc, kColText);
                SetBkColor(hdc, kColBg);
                return reinterpret_cast<LRESULT>(app->hBrBg);
            }
        }
        break;
    }

    case WM_DRAWITEM: {
        if (app && lParam) {
            const auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            if (dis->CtlType == ODT_BUTTON) {
                drawOwnerButton(*dis, *app);
                return TRUE;
            }
        }
        break;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        if (app) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            drawStatusHeader(hdc, rc, *app);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_TIMER: {
        if (app && wParam == TIMER_UI && app->uiVisible) {
            app->lastStatus = app->engine.getStatus();
            app->animPhase += 0.06f;
            app->smoothMic += (app->lastStatus.micLevel - app->smoothMic) * 0.35f;
            app->smoothSpk += (app->lastStatus.spkLevel - app->smoothSpk) * 0.35f;
            syncModeLayout(*app);
            syncMuteButton(*app);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            rc.bottom = app->cardHeight + 4;
            InvalidateRect(hwnd, &rc, FALSE);
        }
        return 0;
    }

    case WM_HSCROLL: {
        if (!app) break;
        HWND src = reinterpret_cast<HWND>(lParam);
        if (src == app->slMic) {
            int pos = static_cast<int>(SendMessageW(app->slMic, TBM_GETPOS, 0, 0));
            float val = pos / 10.0f;
            app->engine.setMicGain(val);
            wchar_t buf[16];
            swprintf_s(buf, L"%.1fx", val);
            SetWindowTextW(app->lblMicVal, buf);
        } else if (src == app->slSpk) {
            int pos = static_cast<int>(SendMessageW(app->slSpk, TBM_GETPOS, 0, 0));
            float val = pos / 10.0f;
            app->engine.setSpeakerGain(val);
            wchar_t buf[16];
            swprintf_s(buf, L"%.1fx", val);
            SetWindowTextW(app->lblSpkVal, buf);
        }
        return 0;
    }

    case WM_COMMAND: {
        if (!app) break;
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);

        switch (id) {
        case ID_RADIO_AUTO:
            app->selectedMode = nomi::ModePref::Auto;
            app->engine.setMode(app->selectedMode);
            syncModeLayout(*app);
            break;
        case ID_RADIO_USB:
            app->selectedMode = nomi::ModePref::Usb;
            app->engine.setMode(app->selectedMode);
            syncModeLayout(*app);
            break;
        case ID_RADIO_WIFI:
            app->selectedMode = nomi::ModePref::Wifi;
            app->engine.setMode(app->selectedMode);
            syncModeLayout(*app);
            break;
        case ID_RADIO_WIFI_MIC:
            app->selectedMode = nomi::ModePref::WifiMic;
            app->engine.setMode(app->selectedMode);
            syncModeLayout(*app);
            break;
        case ID_RADIO_BT:
            app->selectedMode = nomi::ModePref::Bluetooth;
            app->engine.setMode(app->selectedMode);
            syncModeLayout(*app);
            break;

        case ID_COMBO_OUT:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbOut, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && static_cast<size_t>(sel) < app->outputs.size()) {
                    app->engine.setOutputDevice(app->outputs[sel].id);
                }
            }
            break;

        case ID_COMBO_LOOP:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbLoop, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && static_cast<size_t>(sel) < app->loopbacks.size()) {
                    app->engine.setLoopbackDevice(app->loopbacks[sel].id);
                }
            }
            break;

        case ID_COMBO_BT:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbBt, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && static_cast<size_t>(sel) < app->btDevices.size()) {
                    app->engine.setBluetoothTarget(app->btDevices[sel].btAddr, app->btDevices[sel].macStr);
                }
            }
            break;

        case ID_CHK_GATE:
            app->engine.setNoiseGate(SendMessageW(app->chkGate, BM_GETCHECK, 0, 0) == BST_CHECKED);
            break;
        case ID_CHK_ECHO:
            app->engine.setEchoInterlock(SendMessageW(app->chkEcho, BM_GETCHECK, 0, 0) == BST_CHECKED);
            break;
        case ID_CHK_AUTOSTART:
            setAutostartEnabled(SendMessageW(app->chkAutostart, BM_GETCHECK, 0, 0) == BST_CHECKED);
            break;

        case ID_BTN_MUTE:
        case ID_TRAY_MUTE:
            app->engine.toggleWatchMute();
            app->lastStatus = app->engine.getStatus();
            syncMuteButton(*app);
            if (app->uiVisible) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                rc.bottom = app->cardHeight + 4;
                InvalidateRect(hwnd, &rc, FALSE);
            }
            break;
        case ID_BTN_REFRESH:
            populateDeviceCombos(*app, false);
            app->engine.reconnectUsb();
            break;
        case ID_BTN_TRAY:
            hideToTray(*app);
            break;
        case ID_TRAY_SHOW:
            restoreFromTray(*app);
            break;
        case ID_TRAY_EXIT:
            app->quitting = true;
            DestroyWindow(hwnd);
            break;
        }
        return 0;
    }

    case WM_TRAY_ICON: {
        if (!app) break;
        if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK) {
            restoreFromTray(*app);
        } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
            showTrayMenu(*app);
        }
        return 0;
    }

    case WM_WAKE_EXISTING: {
        if (app) restoreFromTray(*app);
        return 0;
    }

    case WM_DEVICECHANGE: {
        if (app && (wParam == DBT_DEVICEARRIVAL || wParam == DBT_DEVNODES_CHANGED || wParam == DBT_DEVICEREMOVECOMPLETE)) {
            app->engine.onSystemUsbOrPowerEvent();
        }
        return TRUE;
    }

    case WM_POWERBROADCAST: {
        if (app && (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND)) {
            app->engine.onSystemUsbOrPowerEvent();
        }
        return TRUE;
    }

    case WM_CLOSE: {
        if (app && !app->quitting) {
            hideToTray(*app);
            return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    }

    case WM_DESTROY: {
        if (app) {
            KillTimer(hwnd, TIMER_UI);
            if (app->trayAdded) {
                Shell_NotifyIconW(NIM_DELETE, &app->nid);
                app->trayAdded = false;
            }
            app->engine.stop();
        }
        PostQuitMessage(0);
        return 0;
    }
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int nCmdShow) {
    // Single-instance check: wake existing window and exit immediately
    HANDLE hMutex = CreateMutexW(nullptr, FALSE, kMutexName);
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(kWindowClass, nullptr);
        if (existing) {
            PostMessageW(existing, WM_WAKE_EXISTING, 0, 0);
        }
        CloseHandle(hMutex);
        return 0;
    }

    bool startMinimized = (lpCmdLine && wcsstr(lpCmdLine, L"--minimized") != nullptr);

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    AppState app;
    g_app = &app;
    app.hInst = hInst;
    app.hIcon = createNomiIcon();
    app.hBrBg = CreateSolidBrush(kColBg);
    app.hBrCard = CreateSolidBrush(kColCard);
    app.hFont = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    app.hFontBold = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    app.hFontSmall = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hInst;
    wc.hIcon = app.hIcon;
    wc.hIconSm = app.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = app.hBrBg;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr{0, 0, kClientWidth, 388};
    AdjustWindowRect(&wr, style, FALSE);

    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    app.hwnd = CreateWindowExW(
        0, kWindowClass, L"Micwatch · Nomi Watch Mic",
        style, sx, sy, winW, winH,
        nullptr, nullptr, hInst, nullptr);

    createUiControls(app.hwnd, app);
    populateDeviceCombos(app, true);

    // Add system tray icon
    app.nid.cbSize = sizeof(app.nid);
    app.nid.hWnd = app.hwnd;
    app.nid.uID = 1;
    app.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    app.nid.uCallbackMessage = WM_TRAY_ICON;
    app.nid.hIcon = app.hIcon;
    wcscpy_s(app.nid.szTip, L"Micwatch · Nomi Watch Mic");
    app.trayAdded = (Shell_NotifyIconW(NIM_ADD, &app.nid) == TRUE);

    if (startMinimized) {
        hideToTray(app);
    } else {
        ShowWindow(app.hwnd, nCmdShow);
        UpdateWindow(app.hwnd);
        app.uiVisible = true;
        SetTimer(app.hwnd, TIMER_UI, 60, nullptr);
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    DeleteObject(app.hFont);
    DeleteObject(app.hFontBold);
    DeleteObject(app.hFontSmall);
    DeleteObject(app.hBrBg);
    DeleteObject(app.hBrCard);
    DestroyIcon(app.hIcon);
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
