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
constexpr COLORREF kColFocus = RGB(130, 210, 255);
constexpr UINT_PTR kFocusSubclassId = 1;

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
    float animPhase = 0.0f;
    float smoothMic = 0.0f;
    float smoothSpk = 0.0f;

    // Controls
    HWND rbAuto = nullptr, rbUsb = nullptr, rbWifi = nullptr, rbWifiMic = nullptr, rbBt = nullptr;
    HWND cbBt = nullptr, cbOut = nullptr, cbLoop = nullptr;
    HWND slMic = nullptr, slSpk = nullptr;
    HWND lblMicVal = nullptr, lblSpkVal = nullptr;
    HWND chkGate = nullptr, chkEcho = nullptr, chkAutostart = nullptr;
    HWND btnMute = nullptr, btnRefresh = nullptr, btnTray = nullptr;

    HWND lastFocus = nullptr;
    int lastMicPos = 10;
    int lastSpkPos = 10;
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

bool isFocusableChild(HWND parent, HWND ctl) {
    return parent && ctl && IsWindow(ctl) && IsChild(parent, ctl)
        && IsWindowVisible(ctl) && IsWindowEnabled(ctl);
}

bool getControlFocusRect(HWND parent, HWND ctl, RECT& out) {
    if (!parent || !ctl || !IsWindow(ctl)) return false;
    if (!GetWindowRect(ctl, &out)) return false;
    MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&out), 2);
    InflateRect(&out, 2, 2);
    return true;
}

void invalidateControlFocusRing(HWND parent, HWND ctl) {
    RECT rc{};
    if (getControlFocusRect(parent, ctl, rc)) {
        InflateRect(&rc, 2, 2);
        InvalidateRect(parent, &rc, TRUE);
    }
}

void showKeyboardFocusCues(HWND hwnd) {
    if (!hwnd) return;
    LRESULT uiState = SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0);
    if ((uiState & (UISF_HIDEFOCUS | UISF_HIDEACCEL)) != 0) {
        SendMessageW(hwnd, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS | UISF_HIDEACCEL), 0);
        HWND focused = GetFocus();
        if (focused && IsChild(hwnd, focused)) {
            invalidateControlFocusRing(hwnd, focused);
        }
    }
}

HWND resolveFocusTarget(const AppState& app) {
    if (isFocusableChild(app.hwnd, app.lastFocus)) {
        return app.lastFocus;
    }
    for (HWND rb : {app.rbAuto, app.rbUsb, app.rbWifi, app.rbWifiMic, app.rbBt}) {
        if (isFocusableChild(app.hwnd, rb) && SendMessageW(rb, BM_GETCHECK, 0, 0) == BST_CHECKED) {
            return rb;
        }
    }
    return isFocusableChild(app.hwnd, app.rbAuto) ? app.rbAuto : nullptr;
}

void restoreKeyboardFocus(AppState& app, bool showCues) {
    if (showCues) {
        showKeyboardFocusCues(app.hwnd);
    }
    HWND target = resolveFocusTarget(app);
    if (target) {
        app.lastFocus = target;
        SetFocus(target);
        invalidateControlFocusRing(app.hwnd, target);
    }
}

void drawFocusRing(HDC hdc, HWND hwnd, const AppState& app) {
    if (!app.uiVisible) return;
    if ((SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS) != 0) return;
    HWND focused = GetFocus();
    if (!focused || !IsChild(hwnd, focused)) return;

    RECT rc{};
    if (!getControlFocusRect(hwnd, focused, rc)) return;

    HPEN pen = CreatePen(PS_SOLID, 2, kColFocus);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(HOLLOW_BRUSH));
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, 6, 6);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);
}

LRESULT CALLBACK focusTrackSubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam,
                                        UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    auto* app = reinterpret_cast<AppState*>(dwRefData);
    if (uMsg == WM_SETFOCUS && app) {
        HWND prev = reinterpret_cast<HWND>(wParam);
        app->lastFocus = hWnd;
        if (prev && IsChild(app->hwnd, prev)) {
            invalidateControlFocusRing(app->hwnd, prev);
        }
        invalidateControlFocusRing(app->hwnd, hWnd);
    } else if (uMsg == WM_KILLFOCUS && app) {
        invalidateControlFocusRing(app->hwnd, hWnd);
    } else if (uMsg == WM_NCDESTROY) {
        RemoveWindowSubclass(hWnd, focusTrackSubclassProc, uIdSubclass);
    }
    return DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

void hideToTray(AppState& app) {
    HWND cur = GetFocus();
    if (cur && IsChild(app.hwnd, cur)) {
        app.lastFocus = cur;
    }
    // Zero-wakeup tray: kill the UI timer completely while hidden!
    KillTimer(app.hwnd, TIMER_UI);
    app.uiVisible = false;
    ShowWindow(app.hwnd, SW_HIDE);
}

void restoreFromTray(AppState& app) {
    ShowWindow(app.hwnd, SW_RESTORE);
    SetForegroundWindow(app.hwnd);
    app.uiVisible = true;
    restoreKeyboardFocus(app, true);
    SetTimer(app.hwnd, TIMER_UI, 60, nullptr);
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

void drawStatusHeader(HDC hdc, const RECT& rc, const AppState& app) {
    // Double-buffered top NOMI card (y: 12..148)
    int w = rc.right - rc.left;
    int h = 148;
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

    // Mini monochrome NOMI face on the left (center 74, 76, radius 42)
    int cx = 74, cy = 76;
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
        swprintf_s(subBuf, L"%s   |   电量 %d%%   |   缓冲 %.1f ms",
                   st.detail.c_str(), st.battery >= 0 ? st.battery : 0, st.bufferMs);
    } else {
        swprintf_s(subBuf, L"%s   |   VB-Cable: %s",
                   st.detail.c_str(), st.vbcableFound ? L"已就绪" : L"未检测到");
    }
    RECT rSub{132, 48, w - 26, 68};
    DrawTextW(mem, subBuf, -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // Mic & Speaker Level Bars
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

    drawBar(78, L"手表麦", app.smoothMic, st.muted ? RGB(100, 108, 120) : RGB(230, 245, 255));
    drawBar(102, L"外放流", app.smoothSpk, RGB(140, 200, 255));

    // Tiny footer line inside card: VB-Cable warning if missing
    if (!st.vbcableFound) {
        SetTextColor(mem, kColWarn);
        RECT rWarn{132, 123, w - 26, 140};
        DrawTextW(mem, L"提示: 未找到 VB-Cable Input，请确认虚拟声卡已安装", -1, &rWarn,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    } else {
        SetTextColor(mem, RGB(96, 114, 132));
        RECT rFoot{132, 123, w - 26, 140};
        DrawTextW(mem, L"Native C++20 · Event WASAPI · 0 adb.exe 轮询 · 零拷贝", -1, &rFoot,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void createUiControls(HWND hwnd, AppState& app) {
    auto mkLabel = [&](int x, int y, int w, int h, const wchar_t* text, HFONT font = nullptr) {
        HWND ctl = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT,
                                   x, y, w, h, hwnd, nullptr, app.hInst, nullptr);
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : app.hFont), TRUE);
        return ctl;
    };

    auto mkControl = [&](const wchar_t* cls, const wchar_t* text, DWORD extraStyle,
                         int x, int y, int w, int h, int id) {
        HWND ctl = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | extraStyle,
                                   x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                   app.hInst, nullptr);
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
        SetWindowSubclass(ctl, focusTrackSubclassProc, kFocusSubclassId, reinterpret_cast<DWORD_PTR>(&app));
        return ctl;
    };

    // Mode Section (y = 160)
    mkLabel(18, 160, 440, 20, L"连接模式", app.hFontBold);
    app.rbAuto = mkControl(L"BUTTON", L"自动(&A)",
        WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON, 16, 184, 74, 22, ID_RADIO_AUTO);
    app.rbUsb = mkControl(L"BUTTON", L"&USB 有线",
        BS_AUTORADIOBUTTON, 92, 184, 82, 22, ID_RADIO_USB);
    app.rbWifi = mkControl(L"BUTTON", L"&Wi-Fi 项链",
        BS_AUTORADIOBUTTON, 176, 184, 92, 22, ID_RADIO_WIFI);
    app.rbWifiMic = mkControl(L"BUTTON", L"W&i-Fi 无外放",
        BS_AUTORADIOBUTTON, 270, 184, 102, 22, ID_RADIO_WIFI_MIC);
    app.rbBt = mkControl(L"BUTTON", L"蓝牙纯麦(&B)",
        BS_AUTORADIOBUTTON, 374, 184, 102, 22, ID_RADIO_BT);

    for (HWND rb : {app.rbAuto, app.rbUsb, app.rbWifi, app.rbWifiMic, app.rbBt}) {
        SetWindowTheme(rb, L"", L"");
    }
    SendMessageW(app.rbAuto, BM_SETCHECK, BST_CHECKED, 0);

    // Bluetooth device selector (y = 214); WS_GROUP closes the mode radio group
    mkLabel(18, 218, 116, 20, L"蓝牙手表设备(&D):");
    app.cbBt = mkControl(L"COMBOBOX", nullptr,
        WS_GROUP | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 138, 214, 328, 200, ID_COMBO_BT);

    // Audio routing section (y = 254)
    mkLabel(18, 252, 440, 20, L"音频路由 (原生 WASAPI)", app.hFontBold);

    mkLabel(18, 280, 116, 20, L"虚拟麦输出(&O):");
    app.cbOut = mkControl(L"COMBOBOX", nullptr,
        WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 138, 276, 328, 240, ID_COMBO_OUT);

    mkLabel(18, 314, 116, 20, L"电脑内录源(&L):");
    app.cbLoop = mkControl(L"COMBOBOX", nullptr,
        WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 138, 310, 328, 240, ID_COMBO_LOOP);

    // Gain sliders (y = 352)
    mkLabel(18, 354, 116, 20, L"软件麦增益(&G):");
    app.slMic = mkControl(TRACKBAR_CLASSW, nullptr,
        WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, 138, 350, 266, 26, ID_SLIDER_MIC);
    SendMessageW(app.slMic, TBM_SETRANGE, TRUE, MAKELPARAM(5, 40));
    SendMessageW(app.slMic, TBM_SETPOS, TRUE, 10);
    app.lastMicPos = 10;
    app.lblMicVal = mkLabel(410, 354, 56, 20, L"1.0x");

    mkLabel(18, 386, 116, 20, L"手表外放音量(&V):");
    app.slSpk = mkControl(TRACKBAR_CLASSW, nullptr,
        WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, 138, 382, 266, 26, ID_SLIDER_SPK);
    SendMessageW(app.slSpk, TBM_SETRANGE, TRUE, MAKELPARAM(2, 20));
    SendMessageW(app.slSpk, TBM_SETPOS, TRUE, 10);
    app.lastSpkPos = 10;
    app.lblSpkVal = mkLabel(410, 386, 56, 20, L"1.0x");

    // Checkboxes (y = 422)
    app.chkGate = mkControl(L"BUTTON", L"底噪门限(&N)",
        WS_TABSTOP | BS_AUTOCHECKBOX, 18, 422, 114, 22, ID_CHK_GATE);
    app.chkEcho = mkControl(L"BUTTON", L"防回声互锁(&E)(Wi-Fi)",
        WS_TABSTOP | BS_AUTOCHECKBOX, 136, 422, 166, 22, ID_CHK_ECHO);
    app.chkAutostart = mkControl(L"BUTTON", L"开机自启(静默托盘)(&S)",
        WS_TABSTOP | BS_AUTOCHECKBOX, 306, 422, 172, 22, ID_CHK_AUTOSTART);

    for (HWND c : {app.chkGate, app.chkEcho, app.chkAutostart}) {
        SetWindowTheme(c, L"", L"");
    }
    SendMessageW(app.chkEcho, BM_SETCHECK, BST_CHECKED, 0);
    if (isAutostartEnabled()) {
        SendMessageW(app.chkAutostart, BM_SETCHECK, BST_CHECKED, 0);
    }

    // Bottom buttons (y = 462)
    app.btnMute = mkControl(L"BUTTON", L"静音切换(&M)",
        WS_TABSTOP | BS_PUSHBUTTON, 18, 460, 140, 32, ID_BTN_MUTE);
    app.btnRefresh = mkControl(L"BUTTON", L"刷新设备(&R)",
        WS_TABSTOP | BS_PUSHBUTTON, 172, 460, 140, 32, ID_BTN_REFRESH);
    app.btnTray = mkControl(L"BUTTON", L"隐藏到托盘(&H)",
        WS_TABSTOP | BS_PUSHBUTTON, 326, 460, 140, 32, ID_BTN_TRAY);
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
            if (st != BS_PUSHBUTTON && st != BS_DEFPUSHBUTTON) {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetTextColor(hdc, kColText);
                SetBkColor(hdc, kColBg);
                return reinterpret_cast<LRESULT>(app->hBrBg);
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
            drawFocusRing(hdc, hwnd, *app);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_ACTIVATE: {
        if (!app) break;
        if (LOWORD(wParam) == WA_INACTIVE) {
            HWND cur = GetFocus();
            if (cur && IsChild(hwnd, cur)) {
                app->lastFocus = cur;
            }
        } else if (app->uiVisible) {
            restoreKeyboardFocus(*app, false);
        }
        return 0;
    }

    case WM_SETFOCUS: {
        if (app && app->uiVisible) {
            restoreKeyboardFocus(*app, false);
        }
        return 0;
    }

    case WM_TIMER: {
        if (app && wParam == TIMER_UI && app->uiVisible) {
            app->lastStatus = app->engine.getStatus();
            app->animPhase += 0.06f;
            app->smoothMic += (app->lastStatus.micLevel - app->smoothMic) * 0.35f;
            app->smoothSpk += (app->lastStatus.spkLevel - app->smoothSpk) * 0.35f;
            RECT rc{};
            GetClientRect(hwnd, &rc);
            rc.bottom = 152;
            InvalidateRect(hwnd, &rc, FALSE);
        }
        return 0;
    }

    case WM_HSCROLL: {
        if (!app) break;
        HWND src = reinterpret_cast<HWND>(lParam);
        if (src == app->slMic) {
            int pos = static_cast<int>(SendMessageW(app->slMic, TBM_GETPOS, 0, 0));
            if (pos != app->lastMicPos) {
                app->lastMicPos = pos;
                float val = pos / 10.0f;
                app->engine.setMicGain(val);
                wchar_t buf[16];
                swprintf_s(buf, L"%.1fx", val);
                SetWindowTextW(app->lblMicVal, buf);
            }
        } else if (src == app->slSpk) {
            int pos = static_cast<int>(SendMessageW(app->slSpk, TBM_GETPOS, 0, 0));
            if (pos != app->lastSpkPos) {
                app->lastSpkPos = pos;
                float val = pos / 10.0f;
                app->engine.setSpeakerGain(val);
                wchar_t buf[16];
                swprintf_s(buf, L"%.1fx", val);
                SetWindowTextW(app->lblSpkVal, buf);
            }
        }
        return 0;
    }

    case WM_COMMAND: {
        if (!app) break;
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);

        switch (id) {
        case IDOK:
        case IDCANCEL:
            // Prevent IsDialogMessageW Enter/Escape default commands from dismissing the main window
            break;

        case ID_RADIO_AUTO:
            if (code == BN_CLICKED) app->engine.setMode(nomi::ModePref::Auto);
            break;
        case ID_RADIO_USB:
            if (code == BN_CLICKED) app->engine.setMode(nomi::ModePref::Usb);
            break;
        case ID_RADIO_WIFI:
            if (code == BN_CLICKED) app->engine.setMode(nomi::ModePref::Wifi);
            break;
        case ID_RADIO_WIFI_MIC:
            if (code == BN_CLICKED) app->engine.setMode(nomi::ModePref::WifiMic);
            break;
        case ID_RADIO_BT:
            if (code == BN_CLICKED) app->engine.setMode(nomi::ModePref::Bluetooth);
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
            if (code == BN_CLICKED) {
                app->engine.setNoiseGate(SendMessageW(app->chkGate, BM_GETCHECK, 0, 0) == BST_CHECKED);
            }
            break;
        case ID_CHK_ECHO:
            if (code == BN_CLICKED) {
                app->engine.setEchoInterlock(SendMessageW(app->chkEcho, BM_GETCHECK, 0, 0) == BST_CHECKED);
            }
            break;
        case ID_CHK_AUTOSTART:
            if (code == BN_CLICKED) {
                setAutostartEnabled(SendMessageW(app->chkAutostart, BM_GETCHECK, 0, 0) == BST_CHECKED);
            }
            break;

        case ID_BTN_MUTE:
        case ID_TRAY_MUTE:
            if (code == BN_CLICKED) app->engine.toggleWatchMute();
            break;
        case ID_BTN_REFRESH:
            if (code == BN_CLICKED) {
                populateDeviceCombos(*app, false);
                app->engine.reconnectUsb();
            }
            break;
        case ID_BTN_TRAY:
            if (code == BN_CLICKED) hideToTray(*app);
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
    RECT wr{0, 0, 488, 512};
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
        restoreKeyboardFocus(app, true);
        SetTimer(app.hwnd, TIMER_UI, 60, nullptr);
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (app.hwnd && (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN)) {
            showKeyboardFocusCues(app.hwnd);
        }
        bool comboDropped = false;
        if (msg.message == WM_KEYDOWN && (msg.wParam == VK_ESCAPE || msg.wParam == VK_RETURN)) {
            HWND focused = GetFocus();
            if (focused && (focused == app.cbBt || focused == app.cbOut || focused == app.cbLoop)) {
                comboDropped = (SendMessageW(focused, CB_GETDROPPEDSTATE, 0, 0) != 0);
            }
        }
        if (!comboDropped && app.hwnd && IsDialogMessageW(app.hwnd, &msg)) {
            continue;
        }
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
