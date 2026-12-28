#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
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
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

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

// Logical 96-DPI window geometry
constexpr int kLogicalWidth = 520;
constexpr int kLogicalHeight = 526;
constexpr int kLogicalHeaderHeight = 154;

// Dark monochrome NOMI palette
constexpr COLORREF kColBg = RGB(11, 13, 16);            // #0B0D10
constexpr COLORREF kColCard = RGB(20, 24, 31);          // #14181F
constexpr COLORREF kColBorder = RGB(36, 43, 54);        // #242B36
constexpr COLORREF kColText = RGB(234, 244, 255);       // #EAF4FF
constexpr COLORREF kColSub = RGB(138, 148, 166);        // #8A94A6
constexpr COLORREF kColOk = RGB(96, 224, 152);
constexpr COLORREF kColWarn = RGB(240, 176, 80);
constexpr COLORREF kColControl = RGB(31, 36, 45);       // #1F242D
constexpr COLORREF kColControlHover = RGB(42, 49, 61);  // #2A313D
constexpr COLORREF kColControlPress = RGB(24, 28, 35);  // #181C23
constexpr COLORREF kColControlBorder = RGB(54, 63, 78); // #363F4E
constexpr COLORREF kColFocusRing = RGB(160, 196, 232);  // #A0C4E8
constexpr COLORREF kColMuteBg = RGB(78, 30, 38);
constexpr COLORREF kColMuteHover = RGB(96, 38, 48);
constexpr COLORREF kColMutePress = RGB(62, 23, 30);
constexpr COLORREF kColMuteBorder = RGB(204, 88, 102);
constexpr COLORREF kColMuteText = RGB(255, 234, 238);
constexpr COLORREF kColTrackBg = RGB(38, 44, 54);
constexpr COLORREF kColTrackActive = RGB(228, 236, 246);
constexpr COLORREF kColThumb = RGB(234, 244, 255);
constexpr COLORREF kColThumbHot = RGB(255, 255, 255);

int scaleDpi(int px, UINT dpi) {
    return MulDiv(px, static_cast<int>(dpi ? dpi : 96), 96);
}

float scaleDpiF(float px, UINT dpi) {
    return px * (static_cast<float>(dpi ? dpi : 96) / 96.0f);
}

void enablePerMonitorV2Dpi() {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        using FnSetProcessDpiAwarenessContext = BOOL(WINAPI*)(HANDLE);
        auto pSetCtx = reinterpret_cast<FnSetProcessDpiAwarenessContext>(
            reinterpret_cast<void*>(GetProcAddress(hUser32, "SetProcessDpiAwarenessContext")));
        if (pSetCtx) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 == (DPI_AWARENESS_CONTEXT)-4
            if (pSetCtx(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) {
                return;
            }
        }
        using FnSetProcessDPIAware = BOOL(WINAPI*)();
        auto pSetAware = reinterpret_cast<FnSetProcessDPIAware>(
            reinterpret_cast<void*>(GetProcAddress(hUser32, "SetProcessDPIAware")));
        if (pSetAware) {
            pSetAware();
        }
    }
}

UINT querySystemDpi() {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        using FnGetDpiForSystem = UINT(WINAPI*)();
        auto pGetSys = reinterpret_cast<FnGetDpiForSystem>(
            reinterpret_cast<void*>(GetProcAddress(hUser32, "GetDpiForSystem")));
        if (pGetSys) {
            UINT d = pGetSys();
            if (d > 0) return d;
        }
    }
    HDC hdc = GetDC(nullptr);
    UINT dpi = 96;
    if (hdc) {
        int lx = GetDeviceCaps(hdc, LOGPIXELSX);
        if (lx > 0) dpi = static_cast<UINT>(lx);
        ReleaseDC(nullptr, hdc);
    }
    return dpi;
}

UINT queryWindowDpi(HWND hwnd) {
    if (hwnd) {
        HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
        if (hUser32) {
            using FnGetDpiForWindow = UINT(WINAPI*)(HWND);
            auto pGetWin = reinterpret_cast<FnGetDpiForWindow>(
                reinterpret_cast<void*>(GetProcAddress(hUser32, "GetDpiForWindow")));
            if (pGetWin) {
                UINT d = pGetWin(hwnd);
                if (d > 0) return d;
            }
        }
    }
    return querySystemDpi();
}

BOOL adjustWindowRectForDpi(RECT* rc, DWORD style, BOOL hasMenu, DWORD exStyle, UINT dpi) {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        using FnAdjustForDpi = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
        auto pAdjust = reinterpret_cast<FnAdjustForDpi>(
            reinterpret_cast<void*>(GetProcAddress(hUser32, "AdjustWindowRectExForDpi")));
        if (pAdjust) {
            return pAdjust(rc, style, hasMenu, exStyle, dpi ? dpi : 96);
        }
    }
    return AdjustWindowRectEx(rc, style, hasMenu, exStyle);
}

Gdiplus::Color toGdipColor(COLORREF c, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

void addRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float radius) {
    if (w <= 0.0f || h <= 0.0f) return;
    float r = std::clamp(radius, 0.0f, std::min(w, h) * 0.5f);
    if (r <= 0.1f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    float d = r * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

struct AppState {
    HWND hwnd = nullptr;
    HINSTANCE hInst = nullptr;
    HICON hIcon = nullptr;
    UINT dpi = 96;
    bool darkCfdSupported = false;
    HWND hoveredBtn = nullptr;
    HFONT hFont = nullptr;
    HFONT hFontBold = nullptr;
    HFONT hFontTitle = nullptr;
    HFONT hFontSmall = nullptr;
    HBRUSH hBrBg = nullptr;
    HBRUSH hBrCard = nullptr;
    HBRUSH hBrControl = nullptr;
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

    // Labels
    HWND lblModeTitle = nullptr;
    HWND lblBtDev = nullptr;
    HWND lblAudioTitle = nullptr;
    HWND lblOutDev = nullptr;
    HWND lblLoopDev = nullptr;
    HWND lblMicGain = nullptr;
    HWND lblSpkVol = nullptr;

    // Controls
    HWND rbAuto = nullptr, rbUsb = nullptr, rbWifi = nullptr, rbWifiMic = nullptr, rbBt = nullptr;
    HWND cbBt = nullptr, cbOut = nullptr, cbLoop = nullptr;
    HWND slMic = nullptr, slSpk = nullptr;
    HWND lblMicVal = nullptr, lblSpkVal = nullptr;
    HWND chkGate = nullptr, chkEcho = nullptr, chkAutostart = nullptr;
    HWND btnMute = nullptr, btnRefresh = nullptr, btnTray = nullptr;
};

AppState* g_app = nullptr;

void recreateFonts(AppState& app) {
    if (app.hFont) DeleteObject(app.hFont);
    if (app.hFontBold) DeleteObject(app.hFontBold);
    if (app.hFontTitle) DeleteObject(app.hFontTitle);
    if (app.hFontSmall) DeleteObject(app.hFontSmall);

    app.hFont = CreateFontW(scaleDpi(-14, app.dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    app.hFontBold = CreateFontW(scaleDpi(-14, app.dpi), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    app.hFontTitle = CreateFontW(scaleDpi(-16, app.dpi), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    app.hFontSmall = CreateFontW(scaleDpi(-12, app.dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
}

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

void restoreFromTray(AppState& app) {
    ShowWindow(app.hwnd, SW_RESTORE);
    SetForegroundWindow(app.hwnd);
    app.uiVisible = true;
    SetTimer(app.hwnd, TIMER_UI, 60, nullptr);
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

void drawStatusHeader(HDC hdc, const RECT& rc, const AppState& app) {
    // Double-buffered top NOMI card with GDI+ anti-aliasing
    const UINT dpi = app.dpi;
    int w = rc.right - rc.left;
    int h = scaleDpi(kLogicalHeaderHeight, dpi);
    if (w <= 0 || h <= 0) return;

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    RECT full{0, 0, w, h};
    FillRect(mem, &full, app.hBrBg);

    const auto& st = app.lastStatus;

    {
        Gdiplus::Graphics g(mem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        // Card rounded rectangle
        float cardX = scaleDpiF(20.0f, dpi);
        float cardY = scaleDpiF(14.0f, dpi);
        float cardW = static_cast<float>(w) - scaleDpiF(40.0f, dpi);
        float cardH = static_cast<float>(h) - scaleDpiF(18.0f, dpi);
        float cardR = scaleDpiF(12.0f, dpi);

        Gdiplus::GraphicsPath cardPath;
        addRoundedRectPath(cardPath, cardX, cardY, cardW, cardH, cardR);
        Gdiplus::SolidBrush brCard(toGdipColor(kColCard));
        Gdiplus::Pen penBorder(toGdipColor(kColBorder), std::max(1.0f, scaleDpiF(1.0f, dpi)));
        g.FillPath(&brCard, &cardPath);
        g.DrawPath(&penBorder, &cardPath);

        // Mini monochrome NOMI face on the left
        float cx = scaleDpiF(78.0f, dpi);
        float cy = cardY + cardH * 0.5f;
        float r = scaleDpiF(39.0f, dpi);
        float breath = 0.5f + 0.5f * std::sin(app.animPhase * 2.2f);
        int ringBright = st.connected
            ? static_cast<int>(190 + 60 * std::min(1.0f, app.smoothMic + app.smoothSpk + breath * 0.25f))
            : static_cast<int>(76 + 34 * breath);
        COLORREF ringCol = st.muted ? RGB(105, 112, 125)
                                    : RGB(ringBright, ringBright, std::min(255, ringBright + 10));

        Gdiplus::SolidBrush brFace(Gdiplus::Color(255, 10, 12, 16));
        Gdiplus::Pen penRing(toGdipColor(ringCol), scaleDpiF(st.connected ? 3.2f : 2.2f, dpi));
        g.FillEllipse(&brFace, cx - r, cy - r, r * 2.0f, r * 2.0f);
        g.DrawEllipse(&penRing, cx - r, cy - r, r * 2.0f, r * 2.0f);

        // NOMI capsule eyes
        COLORREF eyeCol = st.muted ? RGB(120, 128, 140)
                                   : (st.connected ? RGB(248, 252, 255) : RGB(150, 160, 175));
        float eyeY = cy - scaleDpiF(1.0f, dpi);
        if (st.muted) {
            Gdiplus::Pen penMutedEye(toGdipColor(eyeCol), scaleDpiF(2.8f, dpi));
            penMutedEye.SetStartCap(Gdiplus::LineCapRound);
            penMutedEye.SetEndCap(Gdiplus::LineCapRound);
            g.DrawLine(&penMutedEye, cx - scaleDpiF(17.0f, dpi), eyeY, cx - scaleDpiF(7.0f, dpi), eyeY);
            g.DrawLine(&penMutedEye, cx + scaleDpiF(7.0f, dpi), eyeY, cx + scaleDpiF(17.0f, dpi), eyeY);
        } else {
            Gdiplus::SolidBrush brEye(toGdipColor(eyeCol));
            float eyeW = scaleDpiF(9.5f, dpi);
            float eyeH = scaleDpiF(19.0f + app.smoothMic * 11.0f, dpi);
            float eyeOffset = scaleDpiF(11.5f, dpi);
            float eyeR = eyeW * 0.5f;

            Gdiplus::GraphicsPath leftEye;
            addRoundedRectPath(leftEye, cx - eyeOffset - eyeW * 0.5f, eyeY - eyeH * 0.5f, eyeW, eyeH, eyeR);
            g.FillPath(&brEye, &leftEye);

            Gdiplus::GraphicsPath rightEye;
            addRoundedRectPath(rightEye, cx + eyeOffset - eyeW * 0.5f, eyeY - eyeH * 0.5f, eyeW, eyeH, eyeR);
            g.FillPath(&brEye, &rightEye);
        }

        // Rounded audio level meter bars (tracks + active fills)
        auto drawMeterBar = [&](float yLogical, float level, COLORREF fillCol) {
            float bx0 = scaleDpiF(194.0f, dpi);
            float bx1 = static_cast<float>(w) - scaleDpiF(36.0f, dpi);
            float bw = std::max(0.0f, bx1 - bx0);
            float bh = scaleDpiF(8.0f, dpi);
            float by = scaleDpiF(yLogical, dpi);
            float br = bh * 0.5f;

            Gdiplus::GraphicsPath trackPath;
            addRoundedRectPath(trackPath, bx0, by, bw, bh, br);
            Gdiplus::SolidBrush brTrack(toGdipColor(RGB(30, 36, 46)));
            Gdiplus::Pen penTrack(toGdipColor(RGB(48, 56, 68)), 1.0f);
            g.FillPath(&brTrack, &trackPath);
            g.DrawPath(&penTrack, &trackPath);

            float clamped = std::clamp(level, 0.0f, 1.0f);
            if (clamped > 0.005f && bw > 0.0f) {
                float fillW = std::min(bw, std::max(bh, clamped * bw));
                Gdiplus::GraphicsPath fillPath;
                addRoundedRectPath(fillPath, bx0, by, fillW, bh, br);
                Gdiplus::SolidBrush brFill(toGdipColor(fillCol));
                g.FillPath(&brFill, &fillPath);
            }
        };

        drawMeterBar(84.0f, app.smoothMic, st.muted ? RGB(100, 108, 120) : kColOk);
        drawMeterBar(106.0f, app.smoothSpk, RGB(140, 200, 255));
    }

    // Crisp native ClearType text on right side of NOMI face
    SetBkMode(mem, TRANSPARENT);
    int textLeft = scaleDpi(138, dpi);
    int textRight = w - scaleDpi(34, dpi);

    HGDIOBJ oldFont = SelectObject(mem, app.hFontTitle);
    SetTextColor(mem, st.connected ? kColOk : kColText);
    RECT rTitle{textLeft, scaleDpi(26, dpi), textRight, scaleDpi(50, dpi)};
    std::wstring title = st.transport;
    if (st.muted) title += L"  [已静音]";
    DrawTextW(mem, title.c_str(), -1, &rTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    SelectObject(mem, app.hFontSmall);
    SetTextColor(mem, kColSub);
    wchar_t subBuf[256];
    if (st.connected) {
        swprintf_s(subBuf, L"%s  |  电量 %d%%  |  缓冲 %.1f ms",
                   st.detail.c_str(), st.battery >= 0 ? st.battery : 0, st.bufferMs);
    } else {
        swprintf_s(subBuf, L"%s  |  VB-Cable: %s",
                   st.detail.c_str(), st.vbcableFound ? L"已就绪" : L"未检测到");
    }
    RECT rSub{textLeft, scaleDpi(52, dpi), textRight, scaleDpi(72, dpi)};
    DrawTextW(mem, subBuf, -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    RECT rMicLbl{textLeft, scaleDpi(78, dpi), scaleDpi(190, dpi), scaleDpi(96, dpi)};
    DrawTextW(mem, L"手表麦", -1, &rMicLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT rSpkLbl{textLeft, scaleDpi(100, dpi), scaleDpi(190, dpi), scaleDpi(118, dpi)};
    DrawTextW(mem, L"外放流", -1, &rSpkLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    if (!st.vbcableFound) {
        SetTextColor(mem, kColWarn);
        RECT rWarn{textLeft, scaleDpi(124, dpi), textRight, scaleDpi(144, dpi)};
        DrawTextW(mem, L"提示: 未找到 VB-Cable Input，请确认虚拟声卡已安装", -1, &rWarn,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        SetTextColor(mem, RGB(112, 126, 144));
        RECT rFoot{textLeft, scaleDpi(124, dpi), textRight, scaleDpi(144, dpi)};
        DrawTextW(mem, L"Native C++20 · Event WASAPI · 0 adb.exe 轮询 · 零拷贝", -1, &rFoot,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    SelectObject(mem, oldFont);
    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

LRESULT CALLBACK actionButtonSubclassProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
    UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    auto* app = reinterpret_cast<AppState*>(dwRefData);
    switch (msg) {
    case WM_MOUSEMOVE:
        if (app && app->hoveredBtn != hwnd) {
            app->hoveredBtn = hwnd;
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    case WM_MOUSELEAVE:
        if (app && app->hoveredBtn == hwnd) {
            app->hoveredBtn = nullptr;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    case WM_NCDESTROY:
        if (app && app->hoveredBtn == hwnd) {
            app->hoveredBtn = nullptr;
        }
        RemoveWindowSubclass(hwnd, actionButtonSubclassProc, uIdSubclass);
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void applyFontsAndLayout(HWND hwnd, AppState& app) {
    const UINT dpi = app.dpi;
    auto S = [dpi](int v) { return scaleDpi(v, dpi); };

    auto setPos = [&](HWND ctl, int x, int y, int w, int h) {
        if (ctl) {
            SetWindowPos(ctl, nullptr, S(x), S(y), S(w), S(h), SWP_NOZORDER | SWP_NOACTIVATE);
        }
    };
    auto setFont = [&](HWND ctl, HFONT font) {
        if (ctl && font) {
            SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        }
    };

    // Fonts
    setFont(app.lblModeTitle, app.hFontBold);
    setFont(app.lblAudioTitle, app.hFontBold);
    for (HWND ctl : {app.lblBtDev, app.lblOutDev, app.lblLoopDev,
                     app.lblMicGain, app.lblSpkVol, app.lblMicVal, app.lblSpkVal,
                     app.rbAuto, app.rbUsb, app.rbWifi, app.rbWifiMic, app.rbBt,
                     app.cbBt, app.cbOut, app.cbLoop,
                     app.chkGate, app.chkEcho, app.chkAutostart,
                     app.btnMute, app.btnRefresh, app.btnTray}) {
        setFont(ctl, app.hFont);
    }

    // Connection mode section (x: 20..500 inside 520px logical client)
    setPos(app.lblModeTitle, 20, 166, 480, 20);
    setPos(app.rbAuto,       20, 192,  64, 22);
    setPos(app.rbUsb,        92, 192,  88, 22);
    setPos(app.rbWifi,      188, 192,  96, 22);
    setPos(app.rbWifiMic,   292, 192, 112, 22);
    setPos(app.rbBt,        412, 192,  88, 22);

    // Bluetooth device selector
    setPos(app.lblBtDev,     20, 228, 102, 22);
    setPos(app.cbBt,        128, 224, 372, 220);

    // Audio routing section
    setPos(app.lblAudioTitle, 20, 264, 480, 20);
    setPos(app.lblOutDev,     20, 294, 102, 22);
    setPos(app.cbOut,        128, 290, 372, 240);
    setPos(app.lblLoopDev,    20, 330, 102, 22);
    setPos(app.cbLoop,       128, 326, 372, 240);

    // Scale combobox item heights cleanly across DPI changes
    for (HWND cb : {app.cbBt, app.cbOut, app.cbLoop}) {
        if (cb) {
            SendMessageW(cb, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), S(22));
            SendMessageW(cb, CB_SETITEMHEIGHT, 0, S(24));
        }
    }

    // Gain sliders
    setPos(app.lblMicGain,    20, 368, 102, 22);
    setPos(app.slMic,        128, 364, 320, 28);
    setPos(app.lblMicVal,    454, 368,  46, 22);

    setPos(app.lblSpkVol,     20, 402, 102, 22);
    setPos(app.slSpk,        128, 398, 320, 28);
    setPos(app.lblSpkVal,    454, 402,  46, 22);

    // Feature checkboxes
    setPos(app.chkGate,       20, 438, 106, 22);
    setPos(app.chkEcho,      148, 438, 166, 22);
    setPos(app.chkAutostart, 336, 438, 164, 22);

    // Bottom action buttons (3 equal 152px buttons with 12px gaps across x: 20..500)
    setPos(app.btnMute,       20, 474, 152, 34);
    setPos(app.btnRefresh,   184, 474, 152, 34);
    setPos(app.btnTray,      348, 474, 152, 34);

    (void)hwnd;
}

void createUiControls(HWND hwnd, AppState& app) {
    auto mkLabel = [&](const wchar_t* text, DWORD extraStyle = SS_LEFT) {
        return CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | extraStyle,
                               0, 0, 10, 10, hwnd, nullptr, app.hInst, nullptr);
    };

    // Probe whether Windows supports DarkMode_CFD for comboboxes
    HTHEME hTestCfd = OpenThemeData(hwnd, L"DarkMode_CFD::Combobox");
    if (hTestCfd) {
        CloseThemeData(hTestCfd);
        app.darkCfdSupported = true;
    } else {
        app.darkCfdSupported = false;
    }

    // Mode Section
    app.lblModeTitle = mkLabel(L"连接模式");
    app.rbAuto = CreateWindowExW(0, L"BUTTON", L"自动",
        WS_CHILD | WS_VISIBLE | WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_RADIO_AUTO), app.hInst, nullptr);
    app.rbUsb = CreateWindowExW(0, L"BUTTON", L"USB 有线",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_RADIO_USB), app.hInst, nullptr);
    app.rbWifi = CreateWindowExW(0, L"BUTTON", L"Wi-Fi 项链",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_RADIO_WIFI), app.hInst, nullptr);
    app.rbWifiMic = CreateWindowExW(0, L"BUTTON", L"Wi-Fi 无外放",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_RADIO_WIFI_MIC), app.hInst, nullptr);
    app.rbBt = CreateWindowExW(0, L"BUTTON", L"蓝牙纯麦",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_RADIO_BT), app.hInst, nullptr);

    for (HWND rb : {app.rbAuto, app.rbUsb, app.rbWifi, app.rbWifiMic, app.rbBt}) {
        SetWindowTheme(rb, L"DarkMode_Explorer", nullptr);
    }
    SendMessageW(app.rbAuto, BM_SETCHECK, BST_CHECKED, 0);

    DWORD comboStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL;
    if (!app.darkCfdSupported) {
        comboStyle |= CBS_OWNERDRAWFIXED | CBS_HASSTRINGS;
    }

    // Bluetooth device selector
    app.lblBtDev = mkLabel(L"蓝牙手表设备:");
    app.cbBt = CreateWindowExW(0, L"COMBOBOX", nullptr, comboStyle,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_COMBO_BT), app.hInst, nullptr);

    // Audio routing section
    app.lblAudioTitle = mkLabel(L"音频路由 (原生 WASAPI)");

    app.lblOutDev = mkLabel(L"虚拟麦输出:");
    app.cbOut = CreateWindowExW(0, L"COMBOBOX", nullptr, comboStyle,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_COMBO_OUT), app.hInst, nullptr);

    app.lblLoopDev = mkLabel(L"电脑内录源:");
    app.cbLoop = CreateWindowExW(0, L"COMBOBOX", nullptr, comboStyle,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_COMBO_LOOP), app.hInst, nullptr);

    for (HWND cb : {app.cbBt, app.cbOut, app.cbLoop}) {
        if (app.darkCfdSupported) {
            SetWindowTheme(cb, L"DarkMode_CFD", nullptr);
        }
        COMBOBOXINFO cbi{};
        cbi.cbSize = sizeof(cbi);
        if (GetComboBoxInfo(cb, &cbi) && cbi.hwndList) {
            SetWindowTheme(cbi.hwndList, L"DarkMode_Explorer", nullptr);
        }
    }

    // Gain sliders
    app.lblMicGain = mkLabel(L"软件麦增益:");
    app.slMic = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_MIC), app.hInst, nullptr);
    SetWindowTheme(app.slMic, L"DarkMode_Explorer", nullptr);
    SendMessageW(app.slMic, TBM_SETRANGE, TRUE, MAKELPARAM(5, 40));
    SendMessageW(app.slMic, TBM_SETPOS, TRUE, 10);
    app.lblMicVal = mkLabel(L"1.0x", SS_RIGHT);

    app.lblSpkVol = mkLabel(L"手表外放音量:");
    app.slSpk = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_SPK), app.hInst, nullptr);
    SetWindowTheme(app.slSpk, L"DarkMode_Explorer", nullptr);
    SendMessageW(app.slSpk, TBM_SETRANGE, TRUE, MAKELPARAM(2, 20));
    SendMessageW(app.slSpk, TBM_SETPOS, TRUE, 10);
    app.lblSpkVal = mkLabel(L"1.0x", SS_RIGHT);

    // Checkboxes
    app.chkGate = CreateWindowExW(0, L"BUTTON", L"底噪门限",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_CHK_GATE), app.hInst, nullptr);
    app.chkEcho = CreateWindowExW(0, L"BUTTON", L"防回声互锁 (Wi-Fi)",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_CHK_ECHO), app.hInst, nullptr);
    app.chkAutostart = CreateWindowExW(0, L"BUTTON", L"开机自启(静默托盘)",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_CHK_AUTOSTART), app.hInst, nullptr);

    for (HWND c : {app.chkGate, app.chkEcho, app.chkAutostart}) {
        SetWindowTheme(c, L"DarkMode_Explorer", nullptr);
    }
    SendMessageW(app.chkEcho, BM_SETCHECK, BST_CHECKED, 0);
    if (isAutostartEnabled()) {
        SendMessageW(app.chkAutostart, BM_SETCHECK, BST_CHECKED, 0);
    }

    // Bottom owner-drawn dark action buttons
    app.btnMute = CreateWindowExW(0, L"BUTTON", L"静音切换",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_BTN_MUTE), app.hInst, nullptr);
    app.btnRefresh = CreateWindowExW(0, L"BUTTON", L"刷新设备",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_BTN_REFRESH), app.hInst, nullptr);
    app.btnTray = CreateWindowExW(0, L"BUTTON", L"隐藏到托盘",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_BTN_TRAY), app.hInst, nullptr);

    for (HWND b : {app.btnMute, app.btnRefresh, app.btnTray}) {
        SetWindowSubclass(b, actionButtonSubclassProc, 1, reinterpret_cast<DWORD_PTR>(&app));
    }

    applyFontsAndLayout(hwnd, app);
}

void drawOwnerDrawButton(const DRAWITEMSTRUCT* dis, const AppState& app) {
    const UINT dpi = app.dpi;
    RECT rc = dis->rcItem;
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    bool focused = (dis->itemState & ODS_FOCUS) != 0;
    bool hovered = (app.hoveredBtn == dis->hwndItem);
    bool isMuteActive = (dis->CtlID == ID_BTN_MUTE && app.lastStatus.muted);

    COLORREF bgCol = kColControl;
    COLORREF borderCol = kColControlBorder;
    COLORREF textCol = kColText;

    if (isMuteActive) {
        bgCol = pressed ? kColMutePress : (hovered ? kColMuteHover : kColMuteBg);
        borderCol = kColMuteBorder;
        textCol = kColMuteText;
    } else if (pressed) {
        bgCol = kColControlPress;
        borderCol = RGB(84, 96, 114);
    } else if (hovered) {
        bgCol = kColControlHover;
        borderCol = RGB(74, 85, 104);
    }

    HDC mem = CreateCompatibleDC(dis->hDC);
    HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    RECT localRc{0, 0, w, h};
    FillRect(mem, &localRc, app.hBrBg);

    {
        Gdiplus::Graphics g(mem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        float rad = scaleDpiF(6.0f, dpi);
        Gdiplus::GraphicsPath path;
        addRoundedRectPath(path, 0.5f, 0.5f, static_cast<float>(w) - 1.0f, static_cast<float>(h) - 1.0f, rad);
        Gdiplus::SolidBrush brFill(toGdipColor(bgCol));
        Gdiplus::Pen penBorder(toGdipColor(borderCol), 1.0f);
        g.FillPath(&brFill, &path);
        g.DrawPath(&penBorder, &path);

        if (focused) {
            float inset = scaleDpiF(2.0f, dpi);
            Gdiplus::GraphicsPath focusPath;
            addRoundedRectPath(focusPath, inset, inset,
                               static_cast<float>(w) - inset * 2.0f,
                               static_cast<float>(h) - inset * 2.0f,
                               std::max(2.0f, rad - inset * 0.5f));
            Gdiplus::Pen penFocus(toGdipColor(kColFocusRing, 180), std::max(1.0f, scaleDpiF(1.2f, dpi)));
            g.DrawPath(&penFocus, &focusPath);
        }
    }

    wchar_t text[64]{};
    GetWindowTextW(dis->hwndItem, text, 64);
    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, textCol);
    HGDIOBJ oldFont = SelectObject(mem, app.hFont);
    if (pressed) {
        localRc.top += scaleDpi(1, dpi);
    }
    DrawTextW(mem, text, -1, &localRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(mem, oldFont);

    BitBlt(dis->hDC, rc.left, rc.top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void drawOwnerDrawComboItem(const DRAWITEMSTRUCT* dis, const AppState& app) {
    const UINT dpi = app.dpi;
    RECT rc = dis->rcItem;
    bool selected = (dis->itemState & ODS_SELECTED) != 0;
    bool focused = (dis->itemState & ODS_FOCUS) != 0;

    COLORREF bg = selected ? kColControlHover : kColControl;
    HBRUSH br = CreateSolidBrush(bg);
    FillRect(dis->hDC, &rc, br);
    DeleteObject(br);

    if (dis->itemID != static_cast<UINT>(-1)) {
        int len = static_cast<int>(SendMessageW(dis->hwndItem, CB_GETLBTEXTLEN, dis->itemID, 0));
        if (len >= 0) {
            std::wstring text(static_cast<size_t>(len) + 1, L'\0');
            SendMessageW(dis->hwndItem, CB_GETLBTEXT, dis->itemID, reinterpret_cast<LPARAM>(text.data()));
            text.resize(static_cast<size_t>(len));

            RECT textRc = rc;
            textRc.left += scaleDpi(6, dpi);
            textRc.right -= scaleDpi(6, dpi);
            SetBkMode(dis->hDC, TRANSPARENT);
            SetTextColor(dis->hDC, kColText);
            HGDIOBJ oldFont = SelectObject(dis->hDC, app.hFont);
            DrawTextW(dis->hDC, text.c_str(), -1, &textRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            SelectObject(dis->hDC, oldFont);
        }
    }

    if (focused) {
        HPEN pen = CreatePen(PS_SOLID, 1, kColFocusRing);
        HGDIOBJ oldPen = SelectObject(dis->hDC, pen);
        HGDIOBJ oldBr = SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
        Rectangle(dis->hDC, rc.left, rc.top, rc.right, rc.bottom);
        SelectObject(dis->hDC, oldBr);
        SelectObject(dis->hDC, oldPen);
        DeleteObject(pen);
    }
}

LRESULT handleTrackbarCustomDraw(NMCUSTOMDRAW* cd, const AppState& app) {
    const UINT dpi = app.dpi;
    switch (cd->dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        if (cd->dwItemSpec == TBCD_TICS) {
            return CDRF_SKIPDEFAULT;
        }
        if (cd->dwItemSpec == TBCD_CHANNEL) {
            RECT clientRc{};
            GetClientRect(cd->hdr.hwndFrom, &clientRc);
            FillRect(cd->hdc, &clientRc, app.hBrBg);

            RECT thumbRc{};
            SendMessageW(cd->hdr.hwndFrom, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumbRc));
            float thumbCenterX = (thumbRc.left + thumbRc.right) * 0.5f;

            float trackX = static_cast<float>(cd->rc.left);
            float trackW = static_cast<float>(cd->rc.right - cd->rc.left);
            float trackH = scaleDpiF(4.0f, dpi);
            float trackY = (cd->rc.top + cd->rc.bottom - trackH) * 0.5f;
            float trackR = trackH * 0.5f;

            Gdiplus::Graphics g(cd->hdc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

            Gdiplus::GraphicsPath bgPath;
            addRoundedRectPath(bgPath, trackX, trackY, trackW, trackH, trackR);
            Gdiplus::SolidBrush brTrack(toGdipColor(kColTrackBg));
            g.FillPath(&brTrack, &bgPath);

            float activeW = std::clamp(thumbCenterX - trackX, 0.0f, trackW);
            if (activeW > 0.5f) {
                Gdiplus::GraphicsPath activePath;
                addRoundedRectPath(activePath, trackX, trackY, activeW, trackH, trackR);
                Gdiplus::SolidBrush brActive(toGdipColor(kColTrackActive));
                g.FillPath(&brActive, &activePath);
            }
            return CDRF_SKIPDEFAULT;
        }
        if (cd->dwItemSpec == TBCD_THUMB) {
            float cx = (cd->rc.left + cd->rc.right) * 0.5f;
            float cy = (cd->rc.top + cd->rc.bottom) * 0.5f;
            bool hot = (cd->uItemState & (CDIS_HOT | CDIS_SELECTED)) != 0;
            float diam = scaleDpiF(hot ? 16.0f : 15.0f, dpi);
            float r = diam * 0.5f;

            Gdiplus::Graphics g(cd->hdc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

            Gdiplus::SolidBrush brThumb(toGdipColor(hot ? kColThumbHot : kColThumb));
            Gdiplus::Pen penThumb(toGdipColor(kColControl), scaleDpiF(2.0f, dpi));
            g.FillEllipse(&brThumb, cx - r, cy - r, diam, diam);
            g.DrawEllipse(&penThumb, cx - r, cy - r, diam, diam);
            return CDRF_SKIPDEFAULT;
        }
        break;
    }
    return CDRF_DODEFAULT;
}

LRESULT handleChoiceButtonCustomDraw(NMCUSTOMDRAW* cd, const AppState& app, bool isRadio) {
    if (cd->dwDrawStage != CDDS_PREPAINT) {
        return CDRF_DODEFAULT;
    }

    const UINT dpi = app.dpi;
    RECT rc = cd->rc;
    FillRect(cd->hdc, &rc, app.hBrBg);

    bool checked = (SendMessageW(cd->hdr.hwndFrom, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool hot = (cd->uItemState & CDIS_HOT) != 0;
    bool focused = (cd->uItemState & CDIS_FOCUS) != 0;

    float boxSize = scaleDpiF(15.0f, dpi);
    float bx = static_cast<float>(rc.left) + scaleDpiF(1.0f, dpi);
    float by = (rc.top + rc.bottom - boxSize) * 0.5f;

    {
        Gdiplus::Graphics g(cd->hdc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        COLORREF borderCol = checked ? kColText : (hot ? RGB(164, 176, 194) : RGB(104, 114, 130));
        COLORREF fillCol = checked ? kColControlHover : kColBg;
        if (!isRadio && !checked) {
            fillCol = kColControl;
        }

        if (isRadio) {
            Gdiplus::SolidBrush brBg(toGdipColor(fillCol));
            Gdiplus::Pen penBorder(toGdipColor(borderCol), scaleDpiF(1.5f, dpi));
            g.FillEllipse(&brBg, bx, by, boxSize, boxSize);
            g.DrawEllipse(&penBorder, bx, by, boxSize, boxSize);

            if (checked) {
                float dotSize = scaleDpiF(7.0f, dpi);
                float dx = bx + (boxSize - dotSize) * 0.5f;
                float dy = by + (boxSize - dotSize) * 0.5f;
                Gdiplus::SolidBrush brDot(toGdipColor(kColText));
                g.FillEllipse(&brDot, dx, dy, dotSize, dotSize);
            }
        } else {
            Gdiplus::GraphicsPath boxPath;
            addRoundedRectPath(boxPath, bx, by, boxSize, boxSize, scaleDpiF(3.5f, dpi));
            Gdiplus::SolidBrush brBg(toGdipColor(fillCol));
            Gdiplus::Pen penBorder(toGdipColor(borderCol), scaleDpiF(1.4f, dpi));
            g.FillPath(&brBg, &boxPath);
            g.DrawPath(&penBorder, &boxPath);

            if (checked) {
                Gdiplus::Pen penCheck(toGdipColor(kColText), scaleDpiF(1.8f, dpi));
                penCheck.SetStartCap(Gdiplus::LineCapRound);
                penCheck.SetEndCap(Gdiplus::LineCapRound);
                penCheck.SetLineJoin(Gdiplus::LineJoinRound);
                Gdiplus::PointF pts[3] = {
                    {bx + boxSize * 0.24f, by + boxSize * 0.52f},
                    {bx + boxSize * 0.43f, by + boxSize * 0.72f},
                    {bx + boxSize * 0.77f, by + boxSize * 0.30f}
                };
                g.DrawLines(&penCheck, pts, 3);
            }
        }
    }

    wchar_t text[128]{};
    GetWindowTextW(cd->hdr.hwndFrom, text, 128);
    RECT textRc = rc;
    textRc.left += scaleDpi(22, dpi);
    SetBkMode(cd->hdc, TRANSPARENT);
    SetTextColor(cd->hdc, checked || hot ? kColText : RGB(212, 222, 236));
    HGDIOBJ oldFont = SelectObject(cd->hdc, app.hFont);
    DrawTextW(cd->hdc, text, -1, &textRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(cd->hdc, oldFont);

    if (focused) {
        RECT focusRc = textRc;
        focusRc.left = std::max(rc.left, textRc.left - scaleDpi(2, dpi));
        focusRc.right = std::min(rc.right, focusRc.right);
        DrawFocusRect(cd->hdc, &focusRc);
    }

    return CDRF_SKIPDEFAULT;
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
            if (st != BS_OWNERDRAW && st != BS_PUSHBUTTON && st != BS_DEFPUSHBUTTON) {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                SetTextColor(hdc, kColText);
                SetBkColor(hdc, kColBg);
                return reinterpret_cast<LRESULT>(app->hBrBg);
            }
        }
        break;
    }

    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT: {
        if (app && app->hBrControl) {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, kColText);
            SetBkColor(hdc, kColControl);
            return reinterpret_cast<LRESULT>(app->hBrControl);
        }
        break;
    }

    case WM_MEASUREITEM: {
        if (app) {
            auto* mis = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
            if (mis && mis->CtlType == ODT_COMBOBOX) {
                mis->itemHeight = static_cast<UINT>(scaleDpi(24, app->dpi));
                return TRUE;
            }
        }
        break;
    }

    case WM_DRAWITEM: {
        if (app) {
            auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            if (dis && dis->CtlType == ODT_BUTTON) {
                drawOwnerDrawButton(dis, *app);
                return TRUE;
            }
            if (dis && dis->CtlType == ODT_COMBOBOX) {
                drawOwnerDrawComboItem(dis, *app);
                return TRUE;
            }
        }
        break;
    }

    case WM_NOTIFY: {
        if (app) {
            auto* hdr = reinterpret_cast<NMHDR*>(lParam);
            if (hdr && hdr->code == NM_CUSTOMDRAW) {
                auto* cd = reinterpret_cast<NMCUSTOMDRAW*>(lParam);
                if (hdr->hwndFrom == app->slMic || hdr->hwndFrom == app->slSpk) {
                    return handleTrackbarCustomDraw(cd, *app);
                }
                if (hdr->hwndFrom == app->rbAuto || hdr->hwndFrom == app->rbUsb ||
                    hdr->hwndFrom == app->rbWifi || hdr->hwndFrom == app->rbWifiMic ||
                    hdr->hwndFrom == app->rbBt) {
                    return handleChoiceButtonCustomDraw(cd, *app, true);
                }
                if (hdr->hwndFrom == app->chkGate || hdr->hwndFrom == app->chkEcho ||
                    hdr->hwndFrom == app->chkAutostart) {
                    return handleChoiceButtonCustomDraw(cd, *app, false);
                }
            }
        }
        break;
    }

    case WM_DPICHANGED: {
        if (app) {
            UINT newDpi = HIWORD(wParam);
            app->dpi = newDpi ? newDpi : 96;
            recreateFonts(*app);

            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            DWORD style = static_cast<DWORD>(GetWindowLongW(hwnd, GWL_STYLE));
            DWORD exStyle = static_cast<DWORD>(GetWindowLongW(hwnd, GWL_EXSTYLE));
            RECT wr{0, 0, scaleDpi(kLogicalWidth, app->dpi), scaleDpi(kLogicalHeight, app->dpi)};
            adjustWindowRectForDpi(&wr, style, FALSE, exStyle, app->dpi);
            int winW = wr.right - wr.left;
            int winH = wr.bottom - wr.top;
            int left = suggested ? suggested->left : 0;
            int top = suggested ? suggested->top : 0;

            SetWindowPos(hwnd, nullptr, left, top, winW, winH,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            applyFontsAndLayout(hwnd, *app);
            RedrawWindow(hwnd, nullptr, nullptr,
                         RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
            return 0;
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
            bool prevMuted = app->lastStatus.muted;
            app->lastStatus = app->engine.getStatus();
            app->animPhase += 0.06f;
            app->smoothMic += (app->lastStatus.micLevel - app->smoothMic) * 0.35f;
            app->smoothSpk += (app->lastStatus.spkLevel - app->smoothSpk) * 0.35f;
            RECT rc{};
            GetClientRect(hwnd, &rc);
            rc.bottom = scaleDpi(kLogicalHeaderHeight + 2, app->dpi);
            InvalidateRect(hwnd, &rc, FALSE);
            if (prevMuted != app->lastStatus.muted && app->btnMute) {
                InvalidateRect(app->btnMute, nullptr, FALSE);
            }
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
            InvalidateRect(app->slMic, nullptr, FALSE);
        } else if (src == app->slSpk) {
            int pos = static_cast<int>(SendMessageW(app->slSpk, TBM_GETPOS, 0, 0));
            float val = pos / 10.0f;
            app->engine.setSpeakerGain(val);
            wchar_t buf[16];
            swprintf_s(buf, L"%.1fx", val);
            SetWindowTextW(app->lblSpkVal, buf);
            InvalidateRect(app->slSpk, nullptr, FALSE);
        }
        return 0;
    }

    case WM_COMMAND: {
        if (!app) break;
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);

        switch (id) {
        case ID_RADIO_AUTO:     app->engine.setMode(nomi::ModePref::Auto); break;
        case ID_RADIO_USB:      app->engine.setMode(nomi::ModePref::Usb); break;
        case ID_RADIO_WIFI:     app->engine.setMode(nomi::ModePref::Wifi); break;
        case ID_RADIO_WIFI_MIC: app->engine.setMode(nomi::ModePref::WifiMic); break;
        case ID_RADIO_BT:       app->engine.setMode(nomi::ModePref::Bluetooth); break;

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
            if (app->btnMute) InvalidateRect(app->btnMute, nullptr, FALSE);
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
    // Enable PerMonitorV2 DPI awareness before creating fonts or windows
    enablePerMonitorV2Dpi();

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

    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartupInput gdipIn;
    bool gdipOk = (Gdiplus::GdiplusStartup(&gdiplusToken, &gdipIn, nullptr) == Gdiplus::Ok);

    AppState app;
    g_app = &app;
    app.hInst = hInst;
    app.dpi = querySystemDpi();
    app.hIcon = createNomiIcon();
    app.hBrBg = CreateSolidBrush(kColBg);
    app.hBrCard = CreateSolidBrush(kColCard);
    app.hBrControl = CreateSolidBrush(kColControl);
    recreateFonts(app);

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
    RECT wr{0, 0, scaleDpi(kLogicalWidth, app.dpi), scaleDpi(kLogicalHeight, app.dpi)};
    adjustWindowRectForDpi(&wr, style, FALSE, 0, app.dpi);

    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    app.hwnd = CreateWindowExW(
        0, kWindowClass, L"Micwatch · Nomi Watch Mic",
        style, sx, sy, winW, winH,
        nullptr, nullptr, hInst, nullptr);

    UINT actualDpi = queryWindowDpi(app.hwnd);
    if (actualDpi != app.dpi) {
        app.dpi = actualDpi;
        recreateFonts(app);
        RECT wr2{0, 0, scaleDpi(kLogicalWidth, app.dpi), scaleDpi(kLogicalHeight, app.dpi)};
        adjustWindowRectForDpi(&wr2, style, FALSE, 0, app.dpi);
        int w2 = wr2.right - wr2.left;
        int h2 = wr2.bottom - wr2.top;
        int sx2 = (GetSystemMetrics(SM_CXSCREEN) - w2) / 2;
        int sy2 = (GetSystemMetrics(SM_CYSCREEN) - h2) / 2;
        SetWindowPos(app.hwnd, nullptr, sx2, sy2, w2, h2, SWP_NOZORDER | SWP_NOACTIVATE);
    }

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
        if (IsDialogMessageW(app.hwnd, &msg)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (app.hFont) DeleteObject(app.hFont);
    if (app.hFontBold) DeleteObject(app.hFontBold);
    if (app.hFontTitle) DeleteObject(app.hFontTitle);
    if (app.hFontSmall) DeleteObject(app.hFontSmall);
    if (app.hBrBg) DeleteObject(app.hBrBg);
    if (app.hBrCard) DeleteObject(app.hBrCard);
    if (app.hBrControl) DeleteObject(app.hBrControl);
    if (app.hIcon) DestroyIcon(app.hIcon);
    if (gdipOk) Gdiplus::GdiplusShutdown(gdiplusToken);
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
