#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "transports.hpp"
#include "config.hpp"

#include <commctrl.h>
#include <dbt.h>
#include <dwmapi.h>
#include <objidl.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace Gdiplus {
using std::max;
using std::min;
} // namespace Gdiplus
#include <gdiplus.h>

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

// Base 96-DPI layout metrics
constexpr int kBaseClientW = 488;
constexpr int kBaseClientH = 512;
constexpr int kBaseHeaderH = 148;

// Dark monochrome NOMI palette
constexpr COLORREF kColBg = RGB(11, 13, 16);             // #0B0D10
constexpr COLORREF kColCard = RGB(20, 24, 31);           // #14181F
constexpr COLORREF kColControl = RGB(22, 27, 34);        // #161B22
constexpr COLORREF kColControlHover = RGB(31, 38, 48);   // #1F2630
constexpr COLORREF kColControlPressed = RGB(16, 20, 26); // #10141A
constexpr COLORREF kColBorder = RGB(36, 43, 54);         // #242B36
constexpr COLORREF kColBorderControl = RGB(58, 69, 86);  // #3A4556
constexpr COLORREF kColAccent = RGB(96, 165, 250);       // #60A5FA
constexpr COLORREF kColText = RGB(234, 244, 255);        // #EAF4FF
constexpr COLORREF kColSub = RGB(138, 148, 166);         // #8A94A6
constexpr COLORREF kColOk = RGB(96, 224, 152);
constexpr COLORREF kColWarn = RGB(240, 176, 80);

template <typename Fn>
Fn getProcAddressTyped(HMODULE mod, const char* name) {
    if (!mod) return nullptr;
    FARPROC raw = GetProcAddress(mod, name);
    if (!raw) return nullptr;
    return reinterpret_cast<Fn>(reinterpret_cast<void*>(raw));
}

int scaleDpi(int px96, UINT dpi) {
    return MulDiv(px96, static_cast<int>(dpi), 96);
}

float scaleDpiF(float px96, UINT dpi) {
    return px96 * (static_cast<float>(dpi) / 96.0f);
}

void enablePerMonitorV2Dpi() {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    using FnSetProcessDpiAwarenessContext = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    auto pSetCtx = getProcAddressTyped<FnSetProcessDpiAwarenessContext>(hUser32, "SetProcessDpiAwarenessContext");
    if (pSetCtx) {
        if (pSetCtx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            return;
        }
        if (pSetCtx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE)) {
            return;
        }
    }
    using FnSetProcessDPIAware = BOOL(WINAPI*)();
    auto pSetAware = getProcAddressTyped<FnSetProcessDPIAware>(hUser32, "SetProcessDPIAware");
    if (pSetAware) {
        pSetAware();
    }
}

UINT getInitialDpi() {
    HDC hdc = GetDC(nullptr);
    UINT dpi = 96;
    if (hdc) {
        int px = GetDeviceCaps(hdc, LOGPIXELSX);
        if (px >= 96) dpi = static_cast<UINT>(px);
        ReleaseDC(nullptr, hdc);
    }
    return dpi;
}

UINT getWindowDpi(HWND hwnd) {
    if (hwnd) {
        HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
        using FnGetDpiForWindow = UINT(WINAPI*)(HWND);
        auto pGetDpi = getProcAddressTyped<FnGetDpiForWindow>(hUser32, "GetDpiForWindow");
        if (pGetDpi) {
            UINT d = pGetDpi(hwnd);
            if (d >= 96) return d;
        }
    }
    return getInitialDpi();
}

void adjustWindowRectForDpi(RECT& rc, DWORD style, DWORD exStyle, UINT dpi) {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    using FnAdjustForDpi = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    auto pAdjust = getProcAddressTyped<FnAdjustForDpi>(hUser32, "AdjustWindowRectExForDpi");
    if (pAdjust && pAdjust(&rc, style, FALSE, exStyle, dpi)) {
        return;
    }
    AdjustWindowRectEx(&rc, style, FALSE, exStyle);
}

void enableDarkModeForApp() {
    HMODULE hUxTheme = GetModuleHandleW(L"uxtheme.dll");
    if (!hUxTheme) {
        hUxTheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    if (!hUxTheme) return;

    using FnSetPreferredAppMode = int(WINAPI*)(int);
    using FnFlushMenuThemes = void(WINAPI*)();
    auto pSetPreferredAppMode = getProcAddressTyped<FnSetPreferredAppMode>(hUxTheme, MAKEINTRESOURCEA(135));
    auto pFlushMenuThemes = getProcAddressTyped<FnFlushMenuThemes>(hUxTheme, MAKEINTRESOURCEA(136));
    if (pSetPreferredAppMode) {
        pSetPreferredAppMode(2); // ForceDark (ensures dark menus/scrollbars even if system uses mixed theme)
    }
    if (pFlushMenuThemes) {
        pFlushMenuThemes();
    }
}

void enableDarkModeForWindow(HWND hwnd) {
    if (!hwnd) return;
    HMODULE hUxTheme = GetModuleHandleW(L"uxtheme.dll");
    if (!hUxTheme) return;
    using FnAllowDarkModeForWindow = BOOL(WINAPI*)(HWND, BOOL);
    auto pAllow = getProcAddressTyped<FnAllowDarkModeForWindow>(hUxTheme, MAKEINTRESOURCEA(133));
    if (pAllow) {
        pAllow(hwnd, TRUE);
    }
}

Gdiplus::Color toGpColor(COLORREF c, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

void addRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float radius) {
    if (w <= 0.0f || h <= 0.0f) return;
    float r = std::min(radius, std::min(w, h) * 0.5f);
    if (r <= 0.25f) {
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

struct HeaderGdiCache {
    HDC memDc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ oldBmp = nullptr;
    int width = 0;
    int height = 0;
};

struct ControlLayout {
    HWND hwnd = nullptr;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    bool boldFont = false;
    bool isCombo = false;
};

struct AppState {
    HWND hwnd = nullptr;
    HINSTANCE hInst = nullptr;
    UINT dpi = 96;
    bool gdiplusOk = false;
    HICON hIcon = nullptr;
    HFONT hFont = nullptr;
    HFONT hFontBold = nullptr;
    HFONT hFontSmall = nullptr;
    HBRUSH hBrBg = nullptr;
    HBRUSH hBrCard = nullptr;
    HBRUSH hBrControl = nullptr;
    HBRUSH hBrControlHover = nullptr;
    HeaderGdiCache headerGdi;
    NOTIFYICONDATAW nid{};
    bool trayAdded = false;
    bool uiVisible = true;
    bool quitting = false;

    nomi::NomiEngine engine;
    std::wstring configPath;
    nomi::AppConfig config;
    bool configDirty = false;
    std::wstring activeOutputId;
    std::wstring activeLoopbackId;
    std::wstring activeBtMac;
    uint64_t activeBtAddr = 0;

    std::vector<nomi::AudioDeviceInfo> outputs;
    std::vector<nomi::AudioDeviceInfo> loopbacks;
    std::vector<nomi::BtDeviceInfo> btDevices;

    nomi::EngineStatus lastStatus;
    float animPhase = 0.0f;
    float smoothMic = 0.0f;
    float smoothSpk = 0.0f;

    // Controls
    std::vector<ControlLayout> controls;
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

void saveConfig(AppState& app) {
    nomi::saveAppConfig(app.configPath, app.config);
    app.configDirty = false;
}

void flushDirtyConfig(AppState& app) {
    if (app.configDirty) {
        saveConfig(app);
    }
}

void applyConfigToEngine(AppState& app) {
    app.engine.setMode(app.config.mode);
    app.engine.setMicGain(app.config.micGain);
    app.engine.setSpeakerGain(app.config.speakerGain);
    app.engine.setNoiseGate(app.config.noiseGate);
    app.engine.setEchoInterlock(app.config.echoInterlock);
}

void showFirstTrayNotice(AppState& app) {
    if (!app.trayAdded || app.config.trayNoticeShown) return;
    NOTIFYICONDATAW info = app.nid;
    info.uFlags = NIF_INFO;
    info.dwInfoFlags = NIIF_INFO;
    wcscpy_s(info.szInfoTitle, L"Micwatch 已最小化到托盘");
    wcscpy_s(info.szInfo, L"应用仍在后台运行。单击托盘图标可重新打开窗口，右键托盘图标可选择退出。");
    Shell_NotifyIconW(NIM_MODIFY, &info);
    app.config.trayNoticeShown = true;
    saveConfig(app);
}

void populateDeviceCombos(AppState& app, bool startEngine) {
    std::wstring preferredOutId;
    std::wstring preferredLoopId;
    std::wstring preferredBtMac;

    if (startEngine) {
        preferredOutId = app.config.outputDeviceId;
        preferredLoopId = app.config.loopbackDeviceId;
        preferredBtMac = app.config.btMac;
    } else {
        int curOut = static_cast<int>(SendMessageW(app.cbOut, CB_GETCURSEL, 0, 0));
        if (curOut >= 0 && static_cast<size_t>(curOut) < app.outputs.size()) {
            preferredOutId = app.outputs[curOut].id;
        } else {
            preferredOutId = app.activeOutputId;
        }

        int curLoop = static_cast<int>(SendMessageW(app.cbLoop, CB_GETCURSEL, 0, 0));
        if (curLoop >= 0 && static_cast<size_t>(curLoop) < app.loopbacks.size()) {
            preferredLoopId = app.loopbacks[curLoop].id;
        } else {
            preferredLoopId = app.activeLoopbackId;
        }

        int curBt = static_cast<int>(SendMessageW(app.cbBt, CB_GETCURSEL, 0, 0));
        if (curBt >= 0 && static_cast<size_t>(curBt) < app.btDevices.size()) {
            preferredBtMac = app.btDevices[curBt].macStr;
        } else {
            preferredBtMac = app.activeBtMac;
        }
    }

    app.engine.refreshDevices(app.outputs, app.loopbacks, app.btDevices);

    // Output (Virtual Mic) combo
    SendMessageW(app.cbOut, CB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < app.outputs.size(); ++i) {
        SendMessageW(app.cbOut, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(app.outputs[i].name.c_str()));
    }
    int selOut = nomi::resolveOutputSelection(app.outputs, preferredOutId);
    if (selOut >= 0) {
        SendMessageW(app.cbOut, CB_SETCURSEL, selOut, 0);
    }

    // Loopback (PC Speaker -> Watch) combo
    SendMessageW(app.cbLoop, CB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < app.loopbacks.size(); ++i) {
        SendMessageW(app.cbLoop, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(app.loopbacks[i].name.c_str()));
    }
    int selLoop = nomi::resolveLoopbackSelection(app.loopbacks, preferredLoopId);
    if (selLoop >= 0) {
        SendMessageW(app.cbLoop, CB_SETCURSEL, selLoop, 0);
    }

    // Bluetooth devices combo
    SendMessageW(app.cbBt, CB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < app.btDevices.size(); ++i) {
        std::wstring label = app.btDevices[i].name + L"  [" + app.btDevices[i].macStr + L"]";
        SendMessageW(app.cbBt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }
    int selBt = nomi::resolveBluetoothSelection(app.btDevices, preferredBtMac);
    if (selBt >= 0) {
        SendMessageW(app.cbBt, CB_SETCURSEL, selBt, 0);
    } else {
        SendMessageW(app.cbBt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"(未检测到已配对蓝牙设备)"));
        SendMessageW(app.cbBt, CB_SETCURSEL, 0, 0);
    }

    std::wstring outId = (selOut >= 0) ? app.outputs[selOut].id : L"";
    std::wstring loopId = (selLoop >= 0) ? app.loopbacks[selLoop].id : L"";
    uint64_t btAddr = (selBt >= 0) ? app.btDevices[selBt].btAddr : 0;
    std::wstring btMac = (selBt >= 0) ? app.btDevices[selBt].macStr : L"";

    if (startEngine) {
        if (selBt >= 0) {
            app.engine.setBluetoothTarget(btAddr, btMac);
        }
        app.activeOutputId = outId;
        app.activeLoopbackId = loopId;
        app.activeBtAddr = btAddr;
        app.activeBtMac = btMac;
        app.engine.start(outId, loopId);
    } else {
        if (!nomi::detail::equalsInsensitive(btMac, app.activeBtMac) || btAddr != app.activeBtAddr) {
            app.activeBtAddr = btAddr;
            app.activeBtMac = btMac;
            app.engine.setBluetoothTarget(btAddr, btMac);
        }
        if (outId != app.activeOutputId) {
            app.activeOutputId = outId;
            app.engine.setOutputDevice(outId);
        }
        if (loopId != app.activeLoopbackId) {
            app.activeLoopbackId = loopId;
            app.engine.setLoopbackDevice(loopId);
        }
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

void releaseHeaderGdi(AppState& app) {
    auto& g = app.headerGdi;
    if (g.memDc) {
        if (g.oldBmp) {
            SelectObject(g.memDc, g.oldBmp);
            g.oldBmp = nullptr;
        }
        if (g.bmp) {
            DeleteObject(g.bmp);
            g.bmp = nullptr;
        }
        DeleteDC(g.memDc);
        g.memDc = nullptr;
    } else if (g.bmp) {
        DeleteObject(g.bmp);
        g.bmp = nullptr;
    }
    g.width = 0;
    g.height = 0;
}

void createFontsForDpi(AppState& app, UINT dpi, HFONT& outNormal, HFONT& outBold, HFONT& outSmall) {
    outNormal = CreateFontW(-scaleDpi(14, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    outBold = CreateFontW(-scaleDpi(15, dpi), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    outSmall = CreateFontW(-scaleDpi(12, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
}

void layoutControlsForDpi(AppState& app, UINT dpi) {
    HFONT newFont = nullptr;
    HFONT newFontBold = nullptr;
    HFONT newFontSmall = nullptr;
    createFontsForDpi(app, dpi, newFont, newFontBold, newFontSmall);

    HFONT oldFont = app.hFont;
    HFONT oldFontBold = app.hFontBold;
    HFONT oldFontSmall = app.hFontSmall;

    if (newFont) app.hFont = newFont;
    if (newFontBold) app.hFontBold = newFontBold;
    if (newFontSmall) app.hFontSmall = newFontSmall;

    if (!app.controls.empty()) {
        HDWP hdwp = BeginDeferWindowPos(static_cast<int>(app.controls.size()));
        for (const auto& c : app.controls) {
            if (!c.hwnd) continue;
            int sx = scaleDpi(c.x, dpi);
            int sy = scaleDpi(c.y, dpi);
            int sw = scaleDpi(c.w, dpi);
            int sh = scaleDpi(c.h, dpi);
            if (hdwp) {
                hdwp = DeferWindowPos(hdwp, c.hwnd, nullptr, sx, sy, sw, sh,
                                      SWP_NOZORDER | SWP_NOACTIVATE);
            } else {
                SetWindowPos(c.hwnd, nullptr, sx, sy, sw, sh, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            SendMessageW(c.hwnd, WM_SETFONT,
                         reinterpret_cast<WPARAM>(c.boldFont ? app.hFontBold : app.hFont), FALSE);
            if (c.isCombo) {
                SendMessageW(c.hwnd, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), scaleDpi(20, dpi));
                SendMessageW(c.hwnd, CB_SETITEMHEIGHT, 0, scaleDpi(24, dpi));
            }
        }
        if (hdwp) {
            EndDeferWindowPos(hdwp);
        }
    }

    if (oldFont && oldFont != app.hFont) DeleteObject(oldFont);
    if (oldFontBold && oldFontBold != app.hFontBold) DeleteObject(oldFontBold);
    if (oldFontSmall && oldFontSmall != app.hFontSmall) DeleteObject(oldFontSmall);
}

void drawStatusHeader(HDC hdc, const RECT& rc, AppState& app) {
    // Double-buffered top NOMI card (DPI-scaled from 96-DPI height 148)
    const UINT dpi = app.dpi;
    int w = rc.right - rc.left;
    int h = scaleDpi(kBaseHeaderH, dpi);
    if (!hdc || w <= 0 || h <= 0) return;

    auto& g = app.headerGdi;
    if (!g.memDc) {
        g.memDc = CreateCompatibleDC(hdc);
        if (!g.memDc) return;
    }
    if (!g.bmp || g.width != w || g.height != h) {
        if (g.bmp) {
            if (g.oldBmp) {
                SelectObject(g.memDc, g.oldBmp);
                g.oldBmp = nullptr;
            }
            DeleteObject(g.bmp);
            g.bmp = nullptr;
            g.width = 0;
            g.height = 0;
        }
        HBITMAP newBmp = CreateCompatibleBitmap(hdc, w, h);
        if (!newBmp) return;
        HGDIOBJ prevBmp = SelectObject(g.memDc, newBmp);
        if (!prevBmp || prevBmp == HGDI_ERROR) {
            DeleteObject(newBmp);
            return;
        }
        g.bmp = newBmp;
        g.oldBmp = prevBmp;
        g.width = w;
        g.height = h;
    }

    HDC mem = g.memDc;

    RECT full{0, 0, w, h};
    FillRect(mem, &full, app.hBrBg);

    const auto& st = app.lastStatus;

    float cardX = scaleDpiF(14.0f, dpi);
    float cardY = scaleDpiF(10.0f, dpi);
    float cardW = static_cast<float>(w) - scaleDpiF(28.0f, dpi);
    float cardH = static_cast<float>(h) - scaleDpiF(14.0f, dpi);
    float cardR = scaleDpiF(10.0f, dpi);

    float cx = scaleDpiF(74.0f, dpi);
    float cy = scaleDpiF(76.0f, dpi);
    float r = scaleDpiF(40.0f, dpi);

    float breath = 0.5f + 0.5f * std::sin(app.animPhase * 2.2f);
    int ringBright = st.connected
        ? static_cast<int>(185 + 65 * std::min(1.0f, app.smoothMic + app.smoothSpk + breath * 0.25f))
        : static_cast<int>(70 + 35 * breath);
    COLORREF ringCol = st.muted ? RGB(105, 112, 125) : RGB(ringBright, ringBright, std::min(255, ringBright + 10));
    COLORREF eyeCol = st.muted ? RGB(120, 128, 140) : (st.connected ? RGB(248, 252, 255) : RGB(145, 155, 170));
    COLORREF micBarCol = st.muted ? RGB(100, 108, 120) : RGB(230, 245, 255);
    COLORREF spkBarCol = RGB(140, 200, 255);

    if (app.gdiplusOk) {
        Gdiplus::Graphics gfx(mem);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        // Antialiased card background & subtle border
        Gdiplus::GraphicsPath cardPath;
        addRoundedRectPath(cardPath, cardX, cardY, cardW, cardH, cardR);
        Gdiplus::SolidBrush cardBrush(toGpColor(kColCard));
        Gdiplus::Pen cardPen(toGpColor(kColBorder), std::max(1.0f, scaleDpiF(1.0f, dpi)));
        gfx.FillPath(&cardBrush, &cardPath);
        gfx.DrawPath(&cardPen, &cardPath);

        // Antialiased NOMI face circle & glowing halo ring
        Gdiplus::SolidBrush faceBrush(Gdiplus::Color(255, 6, 7, 10));
        gfx.FillEllipse(&faceBrush, cx - r, cy - r, r * 2.0f, r * 2.0f);

        float ringW = scaleDpiF(st.connected ? 3.0f : 2.0f, dpi);
        Gdiplus::Pen ringPen(toGpColor(ringCol), ringW);
        gfx.DrawEllipse(&ringPen, cx - r, cy - r, r * 2.0f, r * 2.0f);

        // Antialiased NOMI eyes
        float eyeY = cy - scaleDpiF(2.0f, dpi);
        if (st.muted) {
            Gdiplus::Pen eyePen(toGpColor(eyeCol), scaleDpiF(2.4f, dpi));
            eyePen.SetStartCap(Gdiplus::LineCapRound);
            eyePen.SetEndCap(Gdiplus::LineCapRound);
            gfx.DrawLine(&eyePen, cx - scaleDpiF(18.0f, dpi), eyeY, cx - scaleDpiF(8.0f, dpi), eyeY);
            gfx.DrawLine(&eyePen, cx + scaleDpiF(8.0f, dpi), eyeY, cx + scaleDpiF(18.0f, dpi), eyeY);
        } else {
            float eyeH = scaleDpiF(10.0f + app.smoothMic * 7.0f, dpi);
            float eyeW = scaleDpiF(5.0f, dpi);
            float eyeOffX = scaleDpiF(14.0f, dpi);
            Gdiplus::SolidBrush eyeBrush(toGpColor(eyeCol));

            Gdiplus::GraphicsPath leftEye;
            addRoundedRectPath(leftEye, cx - eyeOffX - eyeW, eyeY - eyeH, eyeW * 2.0f, eyeH * 2.0f, eyeW);
            gfx.FillPath(&eyeBrush, &leftEye);

            Gdiplus::GraphicsPath rightEye;
            addRoundedRectPath(rightEye, cx + eyeOffX - eyeW, eyeY - eyeH, eyeW * 2.0f, eyeH * 2.0f, eyeW);
            gfx.FillPath(&eyeBrush, &rightEye);
        }

        // Antialiased rounded audio level meters
        auto drawMeter = [&](float y96, float level, COLORREF fillCol) {
            float bx0 = scaleDpiF(190.0f, dpi);
            float bx1 = static_cast<float>(w) - scaleDpiF(28.0f, dpi);
            float bw = std::max(0.0f, bx1 - bx0);
            float by = scaleDpiF(y96 + 2.5f, dpi);
            float bh = scaleDpiF(8.0f, dpi);
            float br = bh * 0.5f;

            Gdiplus::GraphicsPath trackPath;
            addRoundedRectPath(trackPath, bx0, by, bw, bh, br);
            Gdiplus::SolidBrush trackBrush(Gdiplus::Color(255, 30, 36, 46));
            gfx.FillPath(&trackBrush, &trackPath);

            float clamped = std::clamp(level, 0.0f, 1.0f);
            float fillW = clamped * bw;
            if (fillW > 0.5f) {
                float drawW = std::min(bw, std::max(fillW, bh));
                Gdiplus::GraphicsPath fillPath;
                addRoundedRectPath(fillPath, bx0, by, drawW, bh, br);
                Gdiplus::SolidBrush fillBrush(toGpColor(fillCol));
                gfx.FillPath(&fillBrush, &fillPath);
            }
        };

        drawMeter(78.0f, app.smoothMic, micBarCol);
        drawMeter(102.0f, app.smoothSpk, spkBarCol);
    }

    // Crisp ClearType text info on right side of NOMI face
    SetBkMode(mem, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(mem, app.hFontBold);
    SetTextColor(mem, st.connected ? kColOk : kColText);
    RECT rTitle{scaleDpi(132, dpi), scaleDpi(22, dpi), w - scaleDpi(26, dpi), scaleDpi(46, dpi)};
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
    RECT rSub{scaleDpi(132, dpi), scaleDpi(48, dpi), w - scaleDpi(26, dpi), scaleDpi(68, dpi)};
    DrawTextW(mem, subBuf, -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // Meter labels
    RECT rMicLbl{scaleDpi(132, dpi), scaleDpi(76, dpi), scaleDpi(186, dpi), scaleDpi(92, dpi)};
    DrawTextW(mem, L"手表麦", -1, &rMicLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT rSpkLbl{scaleDpi(132, dpi), scaleDpi(100, dpi), scaleDpi(186, dpi), scaleDpi(116, dpi)};
    DrawTextW(mem, L"外放流", -1, &rSpkLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Tiny footer line inside card: VB-Cable warning if missing
    if (!st.vbcableFound) {
        SetTextColor(mem, kColWarn);
        RECT rWarn{scaleDpi(132, dpi), scaleDpi(123, dpi), w - scaleDpi(26, dpi), scaleDpi(140, dpi)};
        DrawTextW(mem, L"提示: 未找到 VB-Cable Input，请确认虚拟声卡已安装", -1, &rWarn,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        SetTextColor(mem, RGB(96, 114, 132));
        RECT rFoot{scaleDpi(132, dpi), scaleDpi(123, dpi), w - scaleDpi(26, dpi), scaleDpi(140, dpi)};
        DrawTextW(mem, L"Native C++20 · Event WASAPI · 0 adb.exe 轮询 · 零拷贝", -1, &rFoot,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    if (oldFont && oldFont != HGDI_ERROR) SelectObject(mem, oldFont);
}

void createUiControls(HWND hwnd, AppState& app) {
    const UINT dpi = app.dpi;
    app.controls.clear();

    auto registerControl = [&](HWND ctl, int x, int y, int w, int h, bool boldFont = false, bool isCombo = false) {
        app.controls.push_back(ControlLayout{ctl, x, y, w, h, boldFont, isCombo});
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(boldFont ? app.hFontBold : app.hFont), TRUE);
        return ctl;
    };

    auto mkLabel = [&](int x, int y, int w, int h, const wchar_t* text, bool boldFont = false) {
        HWND ctl = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT,
                                   scaleDpi(x, dpi), scaleDpi(y, dpi), scaleDpi(w, dpi), scaleDpi(h, dpi),
                                   hwnd, nullptr, app.hInst, nullptr);
        return registerControl(ctl, x, y, w, h, boldFont, false);
    };

    auto mkButton = [&](int id, const wchar_t* text, DWORD style, int x, int y, int w, int h) {
        HWND ctl = CreateWindowExW(0, L"BUTTON", text, style,
                                   scaleDpi(x, dpi), scaleDpi(y, dpi), scaleDpi(w, dpi), scaleDpi(h, dpi),
                                   hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), app.hInst, nullptr);
        SetWindowTheme(ctl, L"DarkMode_Explorer", nullptr);
        return registerControl(ctl, x, y, w, h, false, false);
    };

    auto mkCombo = [&](int id, int x, int y, int w, int h) {
        HWND ctl = CreateWindowExW(0, L"COMBOBOX", nullptr,
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST |
                                       CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                                   scaleDpi(x, dpi), scaleDpi(y, dpi), scaleDpi(w, dpi), scaleDpi(h, dpi),
                                   hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), app.hInst, nullptr);
        SetWindowTheme(ctl, L"DarkMode_CFD", nullptr);
        SendMessageW(ctl, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), scaleDpi(20, dpi));
        SendMessageW(ctl, CB_SETITEMHEIGHT, 0, scaleDpi(24, dpi));
        return registerControl(ctl, x, y, w, h, false, true);
    };

    auto mkSlider = [&](int id, int x, int y, int w, int h) {
        HWND ctl = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                                   scaleDpi(x, dpi), scaleDpi(y, dpi), scaleDpi(w, dpi), scaleDpi(h, dpi),
                                   hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), app.hInst, nullptr);
        SetWindowTheme(ctl, L"DarkMode_Explorer", nullptr);
        return registerControl(ctl, x, y, w, h, false, false);
    };

    // Mode Section (y = 160)
    mkLabel(18, 160, 440, 20, L"连接模式", true);
    app.rbAuto = mkButton(ID_RADIO_AUTO, L"自动",
                          WS_CHILD | WS_VISIBLE | WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON,
                          16, 184, 54, 22);
    app.rbUsb = mkButton(ID_RADIO_USB, L"USB 有线",
                         WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                         74, 184, 82, 22);
    app.rbWifi = mkButton(ID_RADIO_WIFI, L"Wi-Fi 项链",
                          WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                          160, 184, 92, 22);
    app.rbWifiMic = mkButton(ID_RADIO_WIFI_MIC, L"Wi-Fi 无外放",
                             WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                             256, 184, 106, 22);
    app.rbBt = mkButton(ID_RADIO_BT, L"蓝牙纯麦",
                        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                        366, 184, 86, 22);

    HWND activeModeRb = app.rbAuto;
    switch (app.config.mode) {
    case nomi::ModePref::Auto:      activeModeRb = app.rbAuto; break;
    case nomi::ModePref::Usb:       activeModeRb = app.rbUsb; break;
    case nomi::ModePref::Wifi:      activeModeRb = app.rbWifi; break;
    case nomi::ModePref::WifiMic:   activeModeRb = app.rbWifiMic; break;
    case nomi::ModePref::Bluetooth: activeModeRb = app.rbBt; break;
    }
    SendMessageW(activeModeRb, BM_SETCHECK, BST_CHECKED, 0);

    // Bluetooth device selector (y = 214)
    mkLabel(18, 218, 96, 20, L"蓝牙手表设备:");
    app.cbBt = mkCombo(ID_COMBO_BT, 118, 214, 348, 200);

    // Audio routing section (y = 252)
    mkLabel(18, 252, 440, 20, L"音频路由 (原生 WASAPI)", true);

    mkLabel(18, 280, 96, 20, L"虚拟麦输出:");
    app.cbOut = mkCombo(ID_COMBO_OUT, 118, 276, 348, 240);

    mkLabel(18, 314, 96, 20, L"电脑内录源:");
    app.cbLoop = mkCombo(ID_COMBO_LOOP, 118, 310, 348, 240);

    // Gain sliders (y = 350)
    int micPos = nomi::micGainToSliderPos(app.config.micGain);
    app.config.micGain = micPos / 10.0f;
    wchar_t micBuf[16]{};
    swprintf_s(micBuf, L"%.1fx", app.config.micGain);

    mkLabel(18, 354, 96, 20, L"软件麦增益:");
    app.slMic = mkSlider(ID_SLIDER_MIC, 118, 350, 285, 26);
    SendMessageW(app.slMic, TBM_SETRANGE, TRUE, MAKELPARAM(nomi::kMicSliderMin, nomi::kMicSliderMax));
    SendMessageW(app.slMic, TBM_SETPOS, TRUE, micPos);
    app.lblMicVal = mkLabel(410, 354, 56, 20, micBuf);

    int spkPos = nomi::speakerGainToSliderPos(app.config.speakerGain);
    app.config.speakerGain = spkPos / 10.0f;
    wchar_t spkBuf[16]{};
    swprintf_s(spkBuf, L"%.1fx", app.config.speakerGain);

    mkLabel(18, 386, 96, 20, L"手表外放音量:");
    app.slSpk = mkSlider(ID_SLIDER_SPK, 118, 382, 285, 26);
    SendMessageW(app.slSpk, TBM_SETRANGE, TRUE, MAKELPARAM(nomi::kSpkSliderMin, nomi::kSpkSliderMax));
    SendMessageW(app.slSpk, TBM_SETPOS, TRUE, spkPos);
    app.lblSpkVal = mkLabel(410, 386, 56, 20, spkBuf);

    // Checkboxes (y = 422)
    app.chkGate = mkButton(ID_CHK_GATE, L"底噪门限",
                           WS_CHILD | WS_VISIBLE | WS_GROUP | WS_TABSTOP | BS_AUTOCHECKBOX,
                           18, 422, 110, 22);
    app.chkEcho = mkButton(ID_CHK_ECHO, L"防回声互锁 (Wi-Fi)",
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                           142, 422, 165, 22);
    app.chkAutostart = mkButton(ID_CHK_AUTOSTART, L"开机自启(静默托盘)",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                318, 422, 152, 22);

    if (app.config.noiseGate) {
        SendMessageW(app.chkGate, BM_SETCHECK, BST_CHECKED, 0);
    }
    if (app.config.echoInterlock) {
        SendMessageW(app.chkEcho, BM_SETCHECK, BST_CHECKED, 0);
    }
    if (isAutostartEnabled()) {
        SendMessageW(app.chkAutostart, BM_SETCHECK, BST_CHECKED, 0);
    }

    // Bottom buttons (y = 460)
    app.btnMute = mkButton(ID_BTN_MUTE, L"静音切换",
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                           18, 460, 140, 32);
    app.btnRefresh = mkButton(ID_BTN_REFRESH, L"刷新设备",
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                              172, 460, 140, 32);
    app.btnTray = mkButton(ID_BTN_TRAY, L"隐藏到托盘",
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                           326, 460, 140, 32);
}

LRESULT drawCustomPushButton(const NMCUSTOMDRAW& cd, AppState& app) {
    HDC hdc = cd.hdc;
    RECT rc = cd.rc;
    const UINT dpi = app.dpi;

    bool pressed = (cd.uItemState & CDIS_SELECTED) != 0;
    bool hot = (cd.uItemState & CDIS_HOT) != 0;
    bool focused = (cd.uItemState & CDIS_FOCUS) != 0;

    COLORREF bgCol = pressed ? kColControlPressed : (hot ? kColControlHover : kColCard);
    COLORREF borderCol = focused ? kColAccent : (hot ? kColBorderControl : kColBorder);

    FillRect(hdc, &rc, app.hBrBg);

    if (app.gdiplusOk) {
        Gdiplus::Graphics gfx(hdc);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        float inset = std::max(0.5f, scaleDpiF(0.5f, dpi));
        float rw = static_cast<float>(rc.right - rc.left) - inset * 2.0f;
        float rh = static_cast<float>(rc.bottom - rc.top) - inset * 2.0f;
        float radius = scaleDpiF(6.0f, dpi);

        Gdiplus::GraphicsPath path;
        addRoundedRectPath(path, static_cast<float>(rc.left) + inset, static_cast<float>(rc.top) + inset, rw, rh, radius);
        Gdiplus::SolidBrush fillBrush(toGpColor(bgCol));
        Gdiplus::Pen borderPen(toGpColor(borderCol), std::max(1.0f, scaleDpiF(1.0f, dpi)));
        gfx.FillPath(&fillBrush, &path);
        gfx.DrawPath(&borderPen, &path);
    } else {
        FillRect(hdc, &rc, app.hBrControl);
    }

    wchar_t text[128]{};
    GetWindowTextW(cd.hdr.hwndFrom, text, 128);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kColText);
    HGDIOBJ oldFont = SelectObject(hdc, app.hFont);
    DrawTextW(hdc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (oldFont && oldFont != HGDI_ERROR) SelectObject(hdc, oldFont);

    return CDRF_SKIPDEFAULT;
}

LRESULT drawCustomRadioOrCheck(const NMCUSTOMDRAW& cd, AppState& app, bool isRadio) {
    HDC hdc = cd.hdc;
    RECT rc = cd.rc;
    const UINT dpi = app.dpi;

    bool checked = (SendMessageW(cd.hdr.hwndFrom, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool hot = (cd.uItemState & CDIS_HOT) != 0;
    bool pressed = (cd.uItemState & CDIS_SELECTED) != 0;
    bool focused = (cd.uItemState & CDIS_FOCUS) != 0;

    FillRect(hdc, &rc, app.hBrBg);

    float boxSize = scaleDpiF(15.0f, dpi);
    float boxX = static_cast<float>(rc.left) + scaleDpiF(1.0f, dpi);
    float boxY = static_cast<float>(rc.top) + (static_cast<float>(rc.bottom - rc.top) - boxSize) * 0.5f;

    COLORREF fillCol = checked ? kColAccent : (pressed ? kColControlPressed : (hot ? kColControlHover : kColCard));
    COLORREF borderCol = checked ? kColAccent : ((focused || hot) ? kColAccent : kColBorderControl);

    if (app.gdiplusOk) {
        Gdiplus::Graphics gfx(hdc);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        float penW = std::max(1.25f, scaleDpiF(1.35f, dpi));
        if (isRadio) {
            Gdiplus::SolidBrush fillBr(toGpColor(fillCol));
            Gdiplus::Pen borderPen(toGpColor(borderCol), penW);
            gfx.FillEllipse(&fillBr, boxX, boxY, boxSize, boxSize);
            gfx.DrawEllipse(&borderPen, boxX, boxY, boxSize, boxSize);

            if (checked) {
                float dotSize = boxSize * 0.42f;
                float dotX = boxX + (boxSize - dotSize) * 0.5f;
                float dotY = boxY + (boxSize - dotSize) * 0.5f;
                Gdiplus::SolidBrush dotBr(toGpColor(kColBg));
                gfx.FillEllipse(&dotBr, dotX, dotY, dotSize, dotSize);
            }
        } else {
            float radius = scaleDpiF(3.5f, dpi);
            Gdiplus::GraphicsPath boxPath;
            addRoundedRectPath(boxPath, boxX, boxY, boxSize, boxSize, radius);
            Gdiplus::SolidBrush fillBr(toGpColor(fillCol));
            Gdiplus::Pen borderPen(toGpColor(borderCol), penW);
            gfx.FillPath(&fillBr, &boxPath);
            gfx.DrawPath(&borderPen, &boxPath);

            if (checked) {
                Gdiplus::Pen chkPen(toGpColor(kColBg), std::max(1.6f, scaleDpiF(1.8f, dpi)));
                chkPen.SetStartCap(Gdiplus::LineCapRound);
                chkPen.SetEndCap(Gdiplus::LineCapRound);
                chkPen.SetLineJoin(Gdiplus::LineJoinRound);
                Gdiplus::PointF pts[3] = {
                    {boxX + boxSize * 0.24f, boxY + boxSize * 0.52f},
                    {boxX + boxSize * 0.44f, boxY + boxSize * 0.72f},
                    {boxX + boxSize * 0.78f, boxY + boxSize * 0.30f},
                };
                gfx.DrawLines(&chkPen, pts, 3);
            }
        }
    }

    wchar_t text[128]{};
    GetWindowTextW(cd.hdr.hwndFrom, text, 128);
    RECT rText = rc;
    rText.left = static_cast<LONG>(boxX + boxSize + scaleDpiF(6.0f, dpi));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kColText);
    HGDIOBJ oldFont = SelectObject(hdc, app.hFont);
    DrawTextW(hdc, text, -1, &rText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (oldFont && oldFont != HGDI_ERROR) SelectObject(hdc, oldFont);

    if (focused && (cd.uItemState & CDIS_SHOWKEYBOARDCUES) == 0) {
        DrawFocusRect(hdc, &rText);
    }

    return CDRF_SKIPDEFAULT;
}

LRESULT drawCustomTrackbar(const NMCUSTOMDRAW& cd, AppState& app) {
    if (cd.dwDrawStage == CDDS_PREPAINT) {
        return CDRF_NOTIFYITEMDRAW;
    }
    if (cd.dwDrawStage != CDDS_ITEMPREPAINT) {
        return CDRF_DODEFAULT;
    }

    const UINT dpi = app.dpi;
    HDC hdc = cd.hdc;

    if (cd.dwItemSpec == TBCD_TICS) {
        return CDRF_SKIPDEFAULT;
    }

    if (cd.dwItemSpec == TBCD_CHANNEL) {
        RECT full{};
        GetClientRect(cd.hdr.hwndFrom, &full);
        FillRect(hdc, &full, app.hBrBg);

        RECT thumbRc{};
        SendMessageW(cd.hdr.hwndFrom, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumbRc));
        float thumbCenterX = static_cast<float>(thumbRc.left + thumbRc.right) * 0.5f;

        float trackH = scaleDpiF(4.0f, dpi);
        float trackY = static_cast<float>(cd.rc.top + cd.rc.bottom) * 0.5f - trackH * 0.5f;
        float trackX = static_cast<float>(cd.rc.left);
        float trackW = static_cast<float>(cd.rc.right - cd.rc.left);

        if (app.gdiplusOk && trackW > 0.0f) {
            Gdiplus::Graphics gfx(hdc);
            gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

            Gdiplus::GraphicsPath bgPath;
            addRoundedRectPath(bgPath, trackX, trackY, trackW, trackH, trackH * 0.5f);
            Gdiplus::SolidBrush bgBr(Gdiplus::Color(255, 36, 43, 54));
            gfx.FillPath(&bgBr, &bgPath);

            float activeW = std::clamp(thumbCenterX - trackX, 0.0f, trackW);
            if (activeW > 0.5f) {
                Gdiplus::GraphicsPath fgPath;
                addRoundedRectPath(fgPath, trackX, trackY, activeW, trackH, trackH * 0.5f);
                Gdiplus::SolidBrush fgBr(toGpColor(kColAccent));
                gfx.FillPath(&fgBr, &fgPath);
            }
        }
        return CDRF_SKIPDEFAULT;
    }

    if (cd.dwItemSpec == TBCD_THUMB) {
        bool hot = (cd.uItemState & CDIS_HOT) != 0;
        bool pressed = (cd.uItemState & CDIS_SELECTED) != 0;

        float cx = static_cast<float>(cd.rc.left + cd.rc.right) * 0.5f;
        float cy = static_cast<float>(cd.rc.top + cd.rc.bottom) * 0.5f;
        float outerR = scaleDpiF(pressed ? 7.5f : (hot ? 7.2f : 6.5f), dpi);
        float innerR = scaleDpiF(pressed ? 3.5f : 3.2f, dpi);

        if (app.gdiplusOk) {
            Gdiplus::Graphics gfx(hdc);
            gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

            Gdiplus::SolidBrush outerBr(toGpColor(kColCard));
            Gdiplus::Pen borderPen(toGpColor(hot || pressed ? kColText : kColAccent),
                                   std::max(1.5f, scaleDpiF(1.8f, dpi)));
            gfx.FillEllipse(&outerBr, cx - outerR, cy - outerR, outerR * 2.0f, outerR * 2.0f);
            gfx.DrawEllipse(&borderPen, cx - outerR, cy - outerR, outerR * 2.0f, outerR * 2.0f);

            Gdiplus::SolidBrush innerBr(toGpColor(kColText));
            gfx.FillEllipse(&innerBr, cx - innerR, cy - innerR, innerR * 2.0f, innerR * 2.0f);
        }
        return CDRF_SKIPDEFAULT;
    }

    return CDRF_DODEFAULT;
}

void showTrayMenu(AppState& app) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, ID_TRAY_SHOW, L"打开 Micwatch");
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
        // Enable dark title bar and dark control theming on Windows 10/11
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
        DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));
        enableDarkModeForWindow(hwnd);
        return 0;
    }

    case WM_DPICHANGED: {
        if (app) {
            UINT newDpi = HIWORD(wParam);
            if (newDpi >= 96) {
                app->dpi = newDpi;
                const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
                DWORD style = static_cast<DWORD>(GetWindowLongW(hwnd, GWL_STYLE));
                DWORD exStyle = static_cast<DWORD>(GetWindowLongW(hwnd, GWL_EXSTYLE));
                RECT wr{0, 0, scaleDpi(kBaseClientW, newDpi), scaleDpi(kBaseClientH, newDpi)};
                adjustWindowRectForDpi(wr, style, exStyle, newDpi);
                int winW = wr.right - wr.left;
                int winH = wr.bottom - wr.top;
                int x = suggested ? suggested->left : CW_USEDEFAULT;
                int y = suggested ? suggested->top : CW_USEDEFAULT;
                SetWindowPos(hwnd, nullptr, x, y, winW, winH, SWP_NOZORDER | SWP_NOACTIVATE);
                layoutControlsForDpi(*app, newDpi);
                InvalidateRect(hwnd, nullptr, TRUE);
            }
        }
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

    case WM_CTLCOLORBTN: {
        if (app && app->hBrBg) {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, kColText);
            SetBkColor(hdc, kColBg);
            return reinterpret_cast<LRESULT>(app->hBrBg);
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
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (dis && dis->CtlType == ODT_COMBOBOX) {
                HDC hdc = dis->hDC;
                RECT rc = dis->rcItem;
                bool selected = (dis->itemState & ODS_SELECTED) != 0;
                bool inEdit = (dis->itemState & ODS_COMBOBOXEDIT) != 0;
                HBRUSH br = (selected && !inEdit) ? app->hBrControlHover : app->hBrControl;
                if (br) {
                    FillRect(hdc, &rc, br);
                }

                if (dis->itemID != static_cast<UINT>(-1)) {
                    LRESULT len = SendMessageW(dis->hwndItem, CB_GETLBTEXTLEN, dis->itemID, 0);
                    if (len >= 0 && len < 1024) {
                        std::wstring text(static_cast<size_t>(len) + 1, L'\0');
                        SendMessageW(dis->hwndItem, CB_GETLBTEXT, dis->itemID,
                                     reinterpret_cast<LPARAM>(text.data()));
                        text.resize(static_cast<size_t>(len));

                        RECT rText = rc;
                        rText.left += scaleDpi(8, app->dpi);
                        rText.right -= scaleDpi(6, app->dpi);
                        SetBkMode(hdc, TRANSPARENT);
                        SetTextColor(hdc, kColText);
                        HGDIOBJ oldFont = SelectObject(hdc, app->hFont);
                        DrawTextW(hdc, text.c_str(), -1, &rText,
                                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                        if (oldFont && oldFont != HGDI_ERROR) SelectObject(hdc, oldFont);
                    }
                }
                if ((dis->itemState & ODS_FOCUS) && !inEdit) {
                    DrawFocusRect(hdc, &rc);
                }
                return TRUE;
            }
        }
        break;
    }

    case WM_NOTIFY: {
        if (app) {
            auto* nm = reinterpret_cast<NMHDR*>(lParam);
            if (nm && nm->code == NM_CUSTOMDRAW) {
                auto* cd = reinterpret_cast<NMCUSTOMDRAW*>(lParam);
                switch (nm->idFrom) {
                case ID_BTN_MUTE:
                case ID_BTN_REFRESH:
                case ID_BTN_TRAY:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app);
                    }
                    break;
                case ID_RADIO_AUTO:
                case ID_RADIO_USB:
                case ID_RADIO_WIFI:
                case ID_RADIO_WIFI_MIC:
                case ID_RADIO_BT:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomRadioOrCheck(*cd, *app, true);
                    }
                    break;
                case ID_CHK_GATE:
                case ID_CHK_ECHO:
                case ID_CHK_AUTOSTART:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomRadioOrCheck(*cd, *app, false);
                    }
                    break;
                case ID_SLIDER_MIC:
                case ID_SLIDER_SPK:
                    return drawCustomTrackbar(*cd, *app);
                default:
                    break;
                }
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
            RECT rc{};
            GetClientRect(hwnd, &rc);
            rc.bottom = scaleDpi(kBaseHeaderH + 4, app->dpi);
            InvalidateRect(hwnd, &rc, FALSE);
        }
        return 0;
    }

    case WM_HSCROLL: {
        if (!app) break;
        HWND src = reinterpret_cast<HWND>(lParam);
        UINT scrollCode = LOWORD(wParam);
        if (src == app->slMic) {
            int pos = static_cast<int>(SendMessageW(app->slMic, TBM_GETPOS, 0, 0));
            float val = pos / 10.0f;
            app->config.micGain = val;
            app->configDirty = true;
            app->engine.setMicGain(val);
            wchar_t buf[16];
            swprintf_s(buf, L"%.1fx", val);
            SetWindowTextW(app->lblMicVal, buf);
            if (scrollCode == TB_ENDTRACK) {
                saveConfig(*app);
            }
        } else if (src == app->slSpk) {
            int pos = static_cast<int>(SendMessageW(app->slSpk, TBM_GETPOS, 0, 0));
            float val = pos / 10.0f;
            app->config.speakerGain = val;
            app->configDirty = true;
            app->engine.setSpeakerGain(val);
            wchar_t buf[16];
            swprintf_s(buf, L"%.1fx", val);
            SetWindowTextW(app->lblSpkVal, buf);
            if (scrollCode == TB_ENDTRACK) {
                saveConfig(*app);
            }
        }
        return 0;
    }

    case WM_COMMAND: {
        if (!app) break;
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);

        switch (id) {
        case ID_RADIO_AUTO:
            if (code == BN_CLICKED) {
                app->config.mode = nomi::ModePref::Auto;
                app->engine.setMode(nomi::ModePref::Auto);
                saveConfig(*app);
            }
            break;
        case ID_RADIO_USB:
            if (code == BN_CLICKED) {
                app->config.mode = nomi::ModePref::Usb;
                app->engine.setMode(nomi::ModePref::Usb);
                saveConfig(*app);
            }
            break;
        case ID_RADIO_WIFI:
            if (code == BN_CLICKED) {
                app->config.mode = nomi::ModePref::Wifi;
                app->engine.setMode(nomi::ModePref::Wifi);
                saveConfig(*app);
            }
            break;
        case ID_RADIO_WIFI_MIC:
            if (code == BN_CLICKED) {
                app->config.mode = nomi::ModePref::WifiMic;
                app->engine.setMode(nomi::ModePref::WifiMic);
                saveConfig(*app);
            }
            break;
        case ID_RADIO_BT:
            if (code == BN_CLICKED) {
                app->config.mode = nomi::ModePref::Bluetooth;
                app->engine.setMode(nomi::ModePref::Bluetooth);
                saveConfig(*app);
            }
            break;

        case ID_COMBO_OUT:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbOut, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && static_cast<size_t>(sel) < app->outputs.size()) {
                    app->activeOutputId = app->outputs[sel].id;
                    app->config.outputDeviceId = app->outputs[sel].id;
                    app->engine.setOutputDevice(app->outputs[sel].id);
                    saveConfig(*app);
                }
            }
            break;

        case ID_COMBO_LOOP:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbLoop, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && static_cast<size_t>(sel) < app->loopbacks.size()) {
                    app->activeLoopbackId = app->loopbacks[sel].id;
                    app->config.loopbackDeviceId = app->loopbacks[sel].id;
                    app->engine.setLoopbackDevice(app->loopbacks[sel].id);
                    saveConfig(*app);
                }
            }
            break;

        case ID_COMBO_BT:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbBt, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && static_cast<size_t>(sel) < app->btDevices.size()) {
                    app->activeBtAddr = app->btDevices[sel].btAddr;
                    app->activeBtMac = app->btDevices[sel].macStr;
                    app->config.btMac = app->btDevices[sel].macStr;
                    app->engine.setBluetoothTarget(app->btDevices[sel].btAddr, app->btDevices[sel].macStr);
                    saveConfig(*app);
                }
            }
            break;

        case ID_CHK_GATE:
            if (code == BN_CLICKED) {
                bool en = (SendMessageW(app->chkGate, BM_GETCHECK, 0, 0) == BST_CHECKED);
                app->config.noiseGate = en;
                app->engine.setNoiseGate(en);
                saveConfig(*app);
            }
            break;
        case ID_CHK_ECHO:
            if (code == BN_CLICKED) {
                bool en = (SendMessageW(app->chkEcho, BM_GETCHECK, 0, 0) == BST_CHECKED);
                app->config.echoInterlock = en;
                app->engine.setEchoInterlock(en);
                saveConfig(*app);
            }
            break;
        case ID_CHK_AUTOSTART:
            if (code == BN_CLICKED) {
                setAutostartEnabled(SendMessageW(app->chkAutostart, BM_GETCHECK, 0, 0) == BST_CHECKED);
            }
            break;

        case ID_BTN_MUTE:
        case ID_TRAY_MUTE:
            app->engine.toggleWatchMute();
            break;
        case ID_BTN_REFRESH:
            populateDeviceCombos(*app, false);
            app->engine.reconnectUsb();
            break;
        case ID_BTN_TRAY:
            flushDirtyConfig(*app);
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
            showFirstTrayNotice(*app);
            flushDirtyConfig(*app);
            return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    }

    case WM_DESTROY: {
        if (app) {
            flushDirtyConfig(*app);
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
    // Restrict default DLL search order to System32 to prevent DLL hijacking
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);

    // Enable Per-Monitor V2 DPI awareness before any UI or metric calls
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
    Gdiplus::GdiplusStartupInput gdiplusStartupInput;
    bool gdiplusOk = (Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr) == Gdiplus::Ok);

    enableDarkModeForApp();

    AppState app;
    g_app = &app;
    app.hInst = hInst;
    app.dpi = getInitialDpi();
    app.gdiplusOk = gdiplusOk;
    app.hIcon = createNomiIcon();
    app.hBrBg = CreateSolidBrush(kColBg);
    app.hBrCard = CreateSolidBrush(kColCard);
    app.hBrControl = CreateSolidBrush(kColControl);
    app.hBrControlHover = CreateSolidBrush(kColControlHover);
    createFontsForDpi(app, app.dpi, app.hFont, app.hFontBold, app.hFontSmall);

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

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT wr{0, 0, scaleDpi(kBaseClientW, app.dpi), scaleDpi(kBaseClientH, app.dpi)};
    adjustWindowRectForDpi(wr, style, 0, app.dpi);

    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;
    RECT workArea{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    HMONITOR hMon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (hMon && GetMonitorInfoW(hMon, &mi)) {
        workArea = mi.rcWork;
    }
    int sx = workArea.left + ((workArea.right - workArea.left) - winW) / 2;
    int sy = workArea.top + ((workArea.bottom - workArea.top) - winH) / 2;

    app.hwnd = CreateWindowExW(
        0, kWindowClass, L"Micwatch",
        style, sx, sy, winW, winH,
        nullptr, nullptr, hInst, nullptr);

    // Sync with actual window DPI in case Windows placed it on a different monitor
    UINT actualDpi = getWindowDpi(app.hwnd);
    if (actualDpi != app.dpi) {
        app.dpi = actualDpi;
        RECT adjusted{0, 0, scaleDpi(kBaseClientW, app.dpi), scaleDpi(kBaseClientH, app.dpi)};
        adjustWindowRectForDpi(adjusted, style, 0, app.dpi);
        winW = adjusted.right - adjusted.left;
        winH = adjusted.bottom - adjusted.top;
        sx = workArea.left + ((workArea.right - workArea.left) - winW) / 2;
        sy = workArea.top + ((workArea.bottom - workArea.top) - winH) / 2;
        SetWindowPos(app.hwnd, nullptr, sx, sy, winW, winH, SWP_NOZORDER | SWP_NOACTIVATE);
        layoutControlsForDpi(app, app.dpi);
    }

    app.configPath = nomi::getConfigDir() + L"\\config.ini";
    app.config = nomi::loadAppConfig(app.configPath);

    createUiControls(app.hwnd, app);
    applyConfigToEngine(app);
    populateDeviceCombos(app, true);

    // Add system tray icon
    app.nid.cbSize = sizeof(app.nid);
    app.nid.hWnd = app.hwnd;
    app.nid.uID = 1;
    app.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    app.nid.uCallbackMessage = WM_TRAY_ICON;
    app.nid.hIcon = app.hIcon;
    wcscpy_s(app.nid.szTip, L"Micwatch");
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
        if (!IsDialogMessageW(app.hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    releaseHeaderGdi(app);
    DeleteObject(app.hFont);
    DeleteObject(app.hFontBold);
    DeleteObject(app.hFontSmall);
    DeleteObject(app.hBrBg);
    DeleteObject(app.hBrCard);
    DeleteObject(app.hBrControl);
    DeleteObject(app.hBrControlHover);
    DestroyIcon(app.hIcon);
    if (gdiplusOk) {
        Gdiplus::GdiplusShutdown(gdiplusToken);
    }
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
