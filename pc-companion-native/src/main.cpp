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
constexpr int kMinLogicalWidth = 320;
constexpr int kMinLogicalHeight = 260;
constexpr int kDefaultLogicalWidth = 488;
constexpr int kDefaultLogicalHeight = 512;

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

// Dark monochrome NOMI palette defaults
constexpr COLORREF kColBg = RGB(11, 13, 16);       // #0B0D10
constexpr COLORREF kColCard = RGB(20, 24, 31);     // #14181F
constexpr COLORREF kColBorder = RGB(36, 43, 54);   // #242B36
constexpr COLORREF kColText = RGB(234, 244, 255);  // #EAF4FF
constexpr COLORREF kColSub = RGB(138, 148, 166);   // #8A94A6
constexpr COLORREF kColOk = RGB(96, 224, 152);
constexpr COLORREF kColWarn = RGB(240, 176, 80);

struct ThemePalette {
    bool highContrast = false;
    COLORREF bg = kColBg;
    COLORREF card = kColCard;
    COLORREF border = kColBorder;
    COLORREF text = kColText;
    COLORREF sub = kColSub;
    COLORREF ok = kColOk;
    COLORREF warn = kColWarn;
    COLORREF footer = RGB(96, 114, 132);
    COLORREF faceBg = RGB(6, 7, 10);
    COLORREF trackBg = RGB(30, 36, 46);
    COLORREF micFill = RGB(230, 245, 255);
    COLORREF spkFill = RGB(140, 200, 255);
    COLORREF mutedFill = RGB(100, 108, 120);
};

bool isHighContrastActive() {
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0)) {
        return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }
    return false;
}

ThemePalette resolveThemePalette() {
    ThemePalette p{};
    p.highContrast = isHighContrastActive();
    if (!p.highContrast) {
        return p;
    }

    p.bg = GetSysColor(COLOR_WINDOW);
    p.card = GetSysColor(COLOR_WINDOW);
    p.border = GetSysColor(COLOR_WINDOWTEXT);
    p.text = GetSysColor(COLOR_WINDOWTEXT);
    p.sub = GetSysColor(COLOR_WINDOWTEXT);
    p.ok = GetSysColor(COLOR_HIGHLIGHT);
    p.warn = GetSysColor(COLOR_HIGHLIGHT);
    p.footer = GetSysColor(COLOR_WINDOWTEXT);
    p.faceBg = GetSysColor(COLOR_WINDOW);
    p.trackBg = GetSysColor(COLOR_WINDOW);
    p.micFill = GetSysColor(COLOR_HIGHLIGHT);
    p.spkFill = GetSysColor(COLOR_HIGHLIGHT);
    p.mutedFill = GetSysColor(COLOR_GRAYTEXT);
    return p;
}

void enableDpiAwareness() {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(void*);
        auto fnCtx = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
            GetProcAddress(hUser32, "SetProcessDpiAwarenessContext"));
        if (fnCtx) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (DPI_AWARENESS_CONTEXT)-4
            if (fnCtx(reinterpret_cast<void*>(static_cast<intptr_t>(-4)))) {
                return;
            }
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE = (DPI_AWARENESS_CONTEXT)-3
            if (fnCtx(reinterpret_cast<void*>(static_cast<intptr_t>(-3)))) {
                return;
            }
        }
    }

    HMODULE hShcore = LoadLibraryW(L"shcore.dll");
    if (hShcore) {
        using SetProcessDpiAwarenessFn = HRESULT(WINAPI*)(int);
        auto fnAware = reinterpret_cast<SetProcessDpiAwarenessFn>(
            GetProcAddress(hShcore, "SetProcessDpiAwareness"));
        if (fnAware) {
            // PROCESS_PER_MONITOR_DPI_AWARE = 2
            HRESULT hr = fnAware(2);
            if (SUCCEEDED(hr) || hr == E_ACCESSDENIED) {
                FreeLibrary(hShcore);
                return;
            }
        }
        FreeLibrary(hShcore);
    }

    if (hUser32) {
        using SetProcessDPIAwareFn = BOOL(WINAPI*)();
        auto fnLegacy = reinterpret_cast<SetProcessDPIAwareFn>(
            GetProcAddress(hUser32, "SetProcessDPIAware"));
        if (fnLegacy) {
            fnLegacy();
        }
    }
}

UINT getSystemDpi() {
    HDC hdc = GetDC(nullptr);
    UINT dpi = 96;
    if (hdc) {
        int px = GetDeviceCaps(hdc, LOGPIXELSX);
        if (px > 0) dpi = static_cast<UINT>(px);
        ReleaseDC(nullptr, hdc);
    }
    return dpi;
}

UINT getDpiForWindow(HWND hwnd) {
    if (hwnd) {
        HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
        if (hUser32) {
            using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
            auto fn = reinterpret_cast<GetDpiForWindowFn>(
                GetProcAddress(hUser32, "GetDpiForWindow"));
            if (fn) {
                UINT d = fn(hwnd);
                if (d > 0) return d;
            }
        }
    }
    return getSystemDpi();
}

BOOL adjustWindowRectExForDpi(LPRECT lpRect, DWORD dwStyle, BOOL bMenu, DWORD dwExStyle, UINT dpi) {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        using AdjustWindowRectExForDpiFn = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
        auto fn = reinterpret_cast<AdjustWindowRectExForDpiFn>(
            GetProcAddress(hUser32, "AdjustWindowRectExForDpi"));
        if (fn) {
            return fn(lpRect, dwStyle, bMenu, dwExStyle, dpi);
        }
    }
    return AdjustWindowRectEx(lpRect, dwStyle, bMenu, dwExStyle);
}

bool getNonClientMetricsForDpi(NONCLIENTMETRICSW& ncm, UINT dpi) {
    ncm = {};
    ncm.cbSize = sizeof(ncm);
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        using SystemParametersInfoForDpiFn = BOOL(WINAPI*)(UINT, UINT, PVOID, UINT, UINT);
        auto fn = reinterpret_cast<SystemParametersInfoForDpiFn>(
            GetProcAddress(hUser32, "SystemParametersInfoForDpi"));
        if (fn && fn(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi)) {
            return true;
        }
    }
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        UINT sysDpi = getSystemDpi();
        if (sysDpi > 0 && sysDpi != dpi && ncm.lfMessageFont.lfHeight != 0) {
            ncm.lfMessageFont.lfHeight = MulDiv(ncm.lfMessageFont.lfHeight, static_cast<int>(dpi), static_cast<int>(sysDpi));
        }
        return true;
    }
    return false;
}

int readWindowsTextScaleFactor() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Accessibility",
                      0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return 100;
    }
    DWORD val = 100;
    DWORD type = 0;
    DWORD len = sizeof(val);
    if (RegQueryValueExW(hKey, L"TextScaleFactor", nullptr, &type,
                         reinterpret_cast<BYTE*>(&val), &len) != ERROR_SUCCESS
        || type != REG_DWORD) {
        val = 100;
    }
    RegCloseKey(hKey);
    return std::clamp(static_cast<int>(val), 100, 250);
}

int scalePx(int px, UINT dpi) {
    return MulDiv(px, static_cast<int>(dpi), 96);
}

struct AppState {
    HWND hwnd = nullptr;
    HINSTANCE hInst = nullptr;
    HICON hIcon = nullptr;
    HFONT hFont = nullptr;
    HFONT hFontBold = nullptr;
    HFONT hFontSmall = nullptr;
    HBRUSH hBrBg = nullptr;
    HBRUSH hBrCard = nullptr;
    bool ownsBrushes = false;
    ThemePalette theme{};
    UINT dpi = 96;
    int textScalePct = 100;
    int lineH = 18;
    int boldLineH = 20;
    int smallLineH = 16;
    int headerHeight = 148;
    int scrollY = 0;
    int contentHeight = kDefaultLogicalHeight;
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

    // Controls (including all STATIC labels for DPI/font/layout updates)
    HWND lblModeTitle = nullptr, lblBt = nullptr, lblRouteTitle = nullptr;
    HWND lblOut = nullptr, lblLoop = nullptr, lblMic = nullptr, lblSpk = nullptr;
    HWND rbAuto = nullptr, rbUsb = nullptr, rbWifi = nullptr, rbWifiMic = nullptr, rbBt = nullptr;
    HWND cbBt = nullptr, cbOut = nullptr, cbLoop = nullptr;
    HWND slMic = nullptr, slSpk = nullptr;
    HWND lblMicVal = nullptr, lblSpkVal = nullptr;
    HWND chkGate = nullptr, chkEcho = nullptr, chkAutostart = nullptr;
    HWND btnMute = nullptr, btnRefresh = nullptr, btnTray = nullptr;
};

AppState* g_app = nullptr;

int measureFontHeight(HFONT font, int fallback) {
    HDC hdc = GetDC(nullptr);
    if (!hdc) return fallback;
    HGDIOBJ old = SelectObject(hdc, font);
    TEXTMETRICW tm{};
    int h = fallback;
    if (GetTextMetricsW(hdc, &tm)) {
        h = tm.tmHeight + tm.tmExternalLeading;
    }
    SelectObject(hdc, old);
    ReleaseDC(nullptr, hdc);
    return std::max(h, 12);
}

int measureTextWidth(HDC hdc, HFONT font, const wchar_t* text) {
    if (!hdc || !text || !*text) return 0;
    HGDIOBJ old = font ? SelectObject(hdc, font) : nullptr;
    SIZE sz{};
    GetTextExtentPoint32W(hdc, text, static_cast<int>(wcslen(text)), &sz);
    if (font) SelectObject(hdc, old);
    return sz.cx;
}

void applyFontsToControls(AppState& app) {
    auto setF = [](HWND ctl, HFONT f) {
        if (ctl && f) SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(f), FALSE);
    };
    setF(app.lblModeTitle, app.hFontBold);
    setF(app.lblRouteTitle, app.hFontBold);
    for (HWND ctl : {app.lblBt, app.lblOut, app.lblLoop, app.lblMic, app.lblSpk,
                     app.lblMicVal, app.lblSpkVal,
                     app.rbAuto, app.rbUsb, app.rbWifi, app.rbWifiMic, app.rbBt,
                     app.cbBt, app.cbOut, app.cbLoop,
                     app.chkGate, app.chkEcho, app.chkAutostart,
                     app.btnMute, app.btnRefresh, app.btnTray}) {
        setF(ctl, app.hFont);
    }
}

void rebuildFonts(AppState& app) {
    app.textScalePct = readWindowsTextScaleFactor();
    NONCLIENTMETRICSW ncm{};
    LOGFONTW lf{};
    if (getNonClientMetricsForDpi(ncm, app.dpi) && ncm.lfMessageFont.lfHeight != 0) {
        lf = ncm.lfMessageFont;
    } else {
        lf.lfHeight = -MulDiv(9, static_cast<int>(app.dpi), 72);
        lf.lfWeight = FW_NORMAL;
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfOutPrecision = OUT_DEFAULT_PRECIS;
        lf.lfClipPrecision = CLIP_DEFAULT_PRECIS;
        lf.lfPitchAndFamily = DEFAULT_PITCH | FF_SWISS;
        wcscpy_s(lf.lfFaceName, L"Microsoft YaHei UI");
    }

    lf.lfQuality = CLEARTYPE_QUALITY;
    int baseMag = std::abs(lf.lfHeight);
    int scaledMag = std::max(10, MulDiv(baseMag, app.textScalePct, 100));

    LOGFONTW lfNormal = lf;
    lfNormal.lfHeight = -scaledMag;
    lfNormal.lfWeight = FW_NORMAL;

    LOGFONTW lfBold = lf;
    lfBold.lfHeight = -std::max(scaledMag + 1, MulDiv(scaledMag, 15, 14));
    lfBold.lfWeight = FW_SEMIBOLD;

    LOGFONTW lfSmall = lf;
    lfSmall.lfHeight = -std::max(9, MulDiv(scaledMag, 12, 14));
    lfSmall.lfWeight = FW_NORMAL;

    HFONT newFont = CreateFontIndirectW(&lfNormal);
    HFONT newBold = CreateFontIndirectW(&lfBold);
    HFONT newSmall = CreateFontIndirectW(&lfSmall);

    HFONT oldFont = app.hFont;
    HFONT oldBold = app.hFontBold;
    HFONT oldSmall = app.hFontSmall;

    if (newFont) app.hFont = newFont;
    if (newBold) app.hFontBold = newBold;
    if (newSmall) app.hFontSmall = newSmall;

    app.lineH = measureFontHeight(app.hFont, scalePx(18, app.dpi));
    app.boldLineH = measureFontHeight(app.hFontBold, scalePx(20, app.dpi));
    app.smallLineH = measureFontHeight(app.hFontSmall, scalePx(16, app.dpi));

    applyFontsToControls(app);

    if (oldFont && oldFont != app.hFont) DeleteObject(oldFont);
    if (oldBold && oldBold != app.hFontBold) DeleteObject(oldBold);
    if (oldSmall && oldSmall != app.hFontSmall) DeleteObject(oldSmall);
}

void applyTitleBarTheme(HWND hwnd, bool highContrast, bool isCreate) {
    if (!hwnd) return;
    if (isCreate && highContrast) {
        // Skip forced dark title bar attributes when High Contrast is active.
        return;
    }
    BOOL dark = highContrast ? FALSE : TRUE;
    DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
    DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));
}

void applyControlVisualStyles(AppState& app) {
    const wchar_t* themeVal = app.theme.highContrast ? nullptr : L"";
    for (HWND ctl : {app.rbAuto, app.rbUsb, app.rbWifi, app.rbWifiMic, app.rbBt,
                     app.chkGate, app.chkEcho, app.chkAutostart}) {
        if (ctl) {
            SetWindowTheme(ctl, themeVal, themeVal);
        }
    }
}

void releaseThemeBrushes(AppState& app) {
    if (app.ownsBrushes) {
        if (app.hBrBg) DeleteObject(app.hBrBg);
        if (app.hBrCard) DeleteObject(app.hBrCard);
    }
    app.hBrBg = nullptr;
    app.hBrCard = nullptr;
    app.ownsBrushes = false;
}

void refreshTheme(AppState& app, bool updateWindowAndControls) {
    app.theme = resolveThemePalette();
    releaseThemeBrushes(app);
    if (app.theme.highContrast) {
        app.hBrBg = GetSysColorBrush(COLOR_WINDOW);
        app.hBrCard = GetSysColorBrush(COLOR_WINDOW);
        app.ownsBrushes = false;
    } else {
        app.hBrBg = CreateSolidBrush(app.theme.bg);
        app.hBrCard = CreateSolidBrush(app.theme.card);
        app.ownsBrushes = true;
    }
    if (updateWindowAndControls && app.hwnd) {
        applyTitleBarTheme(app.hwnd, app.theme.highContrast, false);
        applyControlVisualStyles(app);
    }
}

int computeHeaderHeight(const AppState& app) {
    int padTop = scalePx(10, app.dpi);
    int padBottom = scalePx(6, app.dpi);
    int innerTop = scalePx(10, app.dpi);
    int innerBot = scalePx(10, app.dpi);
    int rowGap = scalePx(4, app.dpi);
    int barRowH = std::max(app.smallLineH + scalePx(2, app.dpi), scalePx(18, app.dpi));
    int textStackH = app.boldLineH + rowGap
                   + app.smallLineH + rowGap * 2
                   + barRowH + rowGap
                   + barRowH + rowGap
                   + app.smallLineH;
    int minCardH = scalePx(124, app.dpi);
    int cardH = std::max(minCardH, innerTop + textStackH + innerBot);
    return padTop + cardH + padBottom;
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
    int w = rc.right - rc.left;
    int h = app.headerHeight;
    if (w <= 0 || h <= 0) return;
    if (h - app.scrollY <= 0) return;

    const ThemePalette& th = app.theme;
    const UINT dpi = app.dpi;

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    HBRUSH brBg = CreateSolidBrush(th.bg);
    RECT full{0, 0, w, h};
    FillRect(mem, &full, brBg);
    DeleteObject(brBg);

    int cardMarginX = scalePx(14, dpi);
    int cardTop = scalePx(10, dpi);
    int cardBottom = h - scalePx(6, dpi);
    int cardRadius = scalePx(14, dpi);

    // Card rounded rectangle
    HBRUSH brCard = CreateSolidBrush(th.card);
    HPEN penBorder = CreatePen(PS_SOLID, std::max(1, scalePx(1, dpi)), th.border);
    HGDIOBJ oldBr = SelectObject(mem, brCard);
    HGDIOBJ oldPen = SelectObject(mem, penBorder);
    RoundRect(mem, cardMarginX, cardTop, w - cardMarginX, cardBottom, cardRadius, cardRadius);
    SelectObject(mem, oldBr);
    SelectObject(mem, oldPen);
    DeleteObject(brCard);
    DeleteObject(penBorder);

    const auto& st = app.lastStatus;

    // Mini monochrome NOMI face on the left (scales with DPI and compacts on narrow widths)
    int cardInnerW = std::max(1, (w - cardMarginX * 2));
    int maxR = scalePx(38, dpi);
    int r = std::clamp(std::min(maxR, cardInnerW / 7), scalePx(20, dpi), maxR);
    int facePadLeft = scalePx(14, dpi);
    int cx = cardMarginX + facePadLeft + r;
    int cy = (cardTop + cardBottom) / 2;

    float breath = 0.5f + 0.5f * std::sin(app.animPhase * 2.2f);
    COLORREF ringCol;
    COLORREF eyeCol;
    if (th.highContrast) {
        ringCol = st.muted ? th.mutedFill : (st.connected ? th.ok : th.text);
        eyeCol = st.muted ? th.mutedFill : th.text;
    } else {
        int ringBright = st.connected
            ? static_cast<int>(185 + 65 * std::min(1.0f, app.smoothMic + app.smoothSpk + breath * 0.25f))
            : static_cast<int>(70 + 35 * breath);
        ringCol = st.muted ? RGB(105, 112, 125) : RGB(ringBright, ringBright, std::min(255, ringBright + 10));
        eyeCol = st.muted ? RGB(120, 128, 140) : (st.connected ? RGB(248, 252, 255) : RGB(145, 155, 170));
    }

    int ringWidth = std::max(1, scalePx(st.connected ? 3 : 2, dpi));
    HBRUSH brFace = CreateSolidBrush(th.faceBg);
    HPEN penRing = CreatePen(PS_SOLID, ringWidth, ringCol);
    oldBr = SelectObject(mem, brFace);
    oldPen = SelectObject(mem, penRing);
    Ellipse(mem, cx - r, cy - r, cx + r, cy + r);
    SelectObject(mem, oldBr);
    SelectObject(mem, oldPen);
    DeleteObject(brFace);
    DeleteObject(penRing);

    // NOMI eyes scaled proportionally to face radius
    HBRUSH brEye = CreateSolidBrush(eyeCol);
    HPEN penEye = CreatePen(PS_SOLID, std::max(1, scalePx(2, dpi)), eyeCol);
    oldBr = SelectObject(mem, brEye);
    oldPen = SelectObject(mem, penEye);

    int eyeOffsetX = std::max(4, MulDiv(r, 14, 40));
    int eyeW = std::max(2, MulDiv(r, 5, 40));
    int eyeH = st.muted
        ? std::max(1, scalePx(2, dpi))
        : std::max(3, static_cast<int>(MulDiv(r, 10, 40) + app.smoothMic * MulDiv(r, 7, 40)));
    int eyeY = cy - std::max(1, MulDiv(r, 2, 40));
    int eyeCorner = std::max(2, MulDiv(r, 8, 40));
    if (st.muted) {
        int lineHalf = std::max(3, MulDiv(r, 5, 40));
        MoveToEx(mem, cx - eyeOffsetX - lineHalf, eyeY, nullptr);
        LineTo(mem, cx - eyeOffsetX + lineHalf, eyeY);
        MoveToEx(mem, cx + eyeOffsetX - lineHalf, eyeY, nullptr);
        LineTo(mem, cx + eyeOffsetX + lineHalf, eyeY);
    } else {
        RoundRect(mem, cx - eyeOffsetX - eyeW, eyeY - eyeH, cx - eyeOffsetX + eyeW, eyeY + eyeH, eyeCorner, eyeCorner);
        RoundRect(mem, cx + eyeOffsetX - eyeW, eyeY - eyeH, cx + eyeOffsetX + eyeW, eyeY + eyeH, eyeCorner, eyeCorner);
    }
    SelectObject(mem, oldBr);
    SelectObject(mem, oldPen);
    DeleteObject(brEye);
    DeleteObject(penEye);

    // Text info on right side of NOMI face
    int textLeft = cx + r + scalePx(14, dpi);
    int textRight = w - cardMarginX - scalePx(12, dpi);
    int rowGap = scalePx(4, dpi);
    int curY = cardTop + scalePx(10, dpi);

    SetBkMode(mem, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(mem, app.hFontBold);
    SetTextColor(mem, st.connected ? th.ok : th.text);
    RECT rTitle{textLeft, curY, textRight, curY + app.boldLineH};
    std::wstring title = st.transport;
    if (st.muted) title += L"  [已静音]";
    DrawTextW(mem, title.c_str(), -1, &rTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    curY += app.boldLineH + rowGap;

    SelectObject(mem, app.hFontSmall);
    SetTextColor(mem, th.sub);
    wchar_t subBuf[256];
    if (st.connected) {
        swprintf_s(subBuf, L"%s   |   电量 %d%%   |   缓冲 %.1f ms",
                   st.detail.c_str(), st.battery >= 0 ? st.battery : 0, st.bufferMs);
    } else {
        swprintf_s(subBuf, L"%s   |   VB-Cable: %s",
                   st.detail.c_str(), st.vbcableFound ? L"已就绪" : L"未检测到");
    }
    RECT rSub{textLeft, curY, textRight, curY + app.smallLineH};
    DrawTextW(mem, subBuf, -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    curY += app.smallLineH + rowGap * 2;

    // Mic & Speaker Level Bars (label width measured from active font)
    int lblW1 = measureTextWidth(mem, app.hFontSmall, L"手表麦");
    int lblW2 = measureTextWidth(mem, app.hFontSmall, L"外放流");
    int barLabelW = std::max(lblW1, lblW2) + scalePx(8, dpi);
    int barRowH = std::max(app.smallLineH + scalePx(2, dpi), scalePx(18, dpi));
    int trackH = std::max(scalePx(8, dpi), barRowH / 2);

    auto drawBar = [&](int y, const wchar_t* label, float level, COLORREF fillCol) {
        RECT rLbl{textLeft, y, std::min(textRight, textLeft + barLabelW), y + barRowH};
        SetTextColor(mem, th.sub);
        DrawTextW(mem, label, -1, &rLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int bx0 = textLeft + barLabelW;
        int bx1 = textRight;
        int bw = bx1 - bx0;
        if (bw > scalePx(12, dpi)) {
            int ty0 = y + (barRowH - trackH) / 2;
            int ty1 = ty0 + trackH;
            RECT rTrack{bx0, ty0, bx1, ty1};
            HBRUSH brTr = CreateSolidBrush(th.trackBg);
            FillRect(mem, &rTrack, brTr);
            DeleteObject(brTr);

            int fillW = static_cast<int>(std::clamp(level, 0.0f, 1.0f) * bw);
            if (fillW > 0) {
                RECT rFill{bx0, ty0, bx0 + fillW, ty1};
                HBRUSH brFl = CreateSolidBrush(fillCol);
                FillRect(mem, &rFill, brFl);
                DeleteObject(brFl);
            }

            if (th.highContrast) {
                HBRUSH brFrame = CreateSolidBrush(th.border);
                FrameRect(mem, &rTrack, brFrame);
                DeleteObject(brFrame);
            }
        }
    };

    drawBar(curY, L"手表麦", app.smoothMic, st.muted ? th.mutedFill : th.micFill);
    curY += barRowH + rowGap;
    drawBar(curY, L"外放流", app.smoothSpk, th.spkFill);
    curY += barRowH + rowGap;

    // Tiny footer line inside card: VB-Cable warning if missing
    RECT rFoot{textLeft, curY, textRight, curY + app.smallLineH};
    if (!st.vbcableFound) {
        SetTextColor(mem, th.warn);
        DrawTextW(mem, L"提示: 未找到 VB-Cable Input，请确认虚拟声卡已安装", -1, &rFoot,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        SetTextColor(mem, th.footer);
        DrawTextW(mem, L"Native C++20 · Event WASAPI · 0 adb.exe 轮询 · 零拷贝", -1, &rFoot,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    SelectObject(mem, oldFont);

    BitBlt(hdc, 0, -app.scrollY, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void createUiControls(HWND hwnd, AppState& app) {
    auto mkLabel = [&](const wchar_t* text, HFONT font = nullptr) {
        HWND ctl = CreateWindowExW(0, L"STATIC", text,
                                   WS_CHILD | WS_VISIBLE | SS_LEFT | SS_ENDELLIPSIS | SS_CENTERIMAGE,
                                   0, 0, 10, 10, hwnd, nullptr, app.hInst, nullptr);
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : app.hFont), FALSE);
        return ctl;
    };

    // Mode Section
    app.lblModeTitle = mkLabel(L"连接模式", app.hFontBold);
    app.rbAuto = CreateWindowExW(0, L"BUTTON", L"自动",
        WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON,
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
    SendMessageW(app.rbAuto, BM_SETCHECK, BST_CHECKED, 0);

    // Bluetooth device selector
    app.lblBt = mkLabel(L"蓝牙手表设备:");
    app.cbBt = CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        0, 0, 10, 200, hwnd, reinterpret_cast<HMENU>(ID_COMBO_BT), app.hInst, nullptr);

    // Audio routing section
    app.lblRouteTitle = mkLabel(L"音频路由 (原生 WASAPI)", app.hFontBold);

    app.lblOut = mkLabel(L"虚拟麦输出:");
    app.cbOut = CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        0, 0, 10, 240, hwnd, reinterpret_cast<HMENU>(ID_COMBO_OUT), app.hInst, nullptr);

    app.lblLoop = mkLabel(L"电脑内录源:");
    app.cbLoop = CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        0, 0, 10, 240, hwnd, reinterpret_cast<HMENU>(ID_COMBO_LOOP), app.hInst, nullptr);

    // Gain sliders
    app.lblMic = mkLabel(L"软件麦增益:");
    app.slMic = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        0, 0, 10, 26, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_MIC), app.hInst, nullptr);
    SendMessageW(app.slMic, TBM_SETRANGE, TRUE, MAKELPARAM(5, 40));
    SendMessageW(app.slMic, TBM_SETPOS, TRUE, 10);
    app.lblMicVal = mkLabel(L"1.0x");

    app.lblSpk = mkLabel(L"手表外放音量:");
    app.slSpk = CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        0, 0, 10, 26, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_SPK), app.hInst, nullptr);
    SendMessageW(app.slSpk, TBM_SETRANGE, TRUE, MAKELPARAM(2, 20));
    SendMessageW(app.slSpk, TBM_SETPOS, TRUE, 10);
    app.lblSpkVal = mkLabel(L"1.0x");

    // Checkboxes
    app.chkGate = CreateWindowExW(0, L"BUTTON", L"底噪门限",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_CHK_GATE), app.hInst, nullptr);
    app.chkEcho = CreateWindowExW(0, L"BUTTON", L"防回声互锁 (Wi-Fi)",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_CHK_ECHO), app.hInst, nullptr);
    app.chkAutostart = CreateWindowExW(0, L"BUTTON", L"开机自启(静默托盘)",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_CHK_AUTOSTART), app.hInst, nullptr);

    SendMessageW(app.chkEcho, BM_SETCHECK, BST_CHECKED, 0);
    if (isAutostartEnabled()) {
        SendMessageW(app.chkAutostart, BM_SETCHECK, BST_CHECKED, 0);
    }

    // Bottom buttons
    app.btnMute = CreateWindowExW(0, L"BUTTON", L"静音切换",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_BTN_MUTE), app.hInst, nullptr);
    app.btnRefresh = CreateWindowExW(0, L"BUTTON", L"刷新设备",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_BTN_REFRESH), app.hInst, nullptr);
    app.btnTray = CreateWindowExW(0, L"BUTTON", L"隐藏到托盘",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(ID_BTN_TRAY), app.hInst, nullptr);

    applyFontsToControls(app);
    applyControlVisualStyles(app);
}

void updateScrollBar(AppState& app, int clientH) {
    int maxScroll = std::max(0, app.contentHeight - clientH);
    app.scrollY = std::clamp(app.scrollY, 0, maxScroll);

    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = std::max(0, app.contentHeight - 1);
    si.nPage = static_cast<UINT>(std::max(1, clientH));
    si.nPos = app.scrollY;
    SetScrollInfo(app.hwnd, SB_VERT, &si, TRUE);
}

void layoutControls(AppState& app) {
    if (!app.hwnd || !app.lblModeTitle) return;

    RECT rc{};
    GetClientRect(app.hwnd, &rc);
    int clientW = std::max(1, static_cast<int>(rc.right - rc.left));
    int clientH = std::max(1, static_cast<int>(rc.bottom - rc.top));

    const UINT dpi = app.dpi;
    app.headerHeight = computeHeaderHeight(app);

    int padX = scalePx(16, dpi);
    int availW = std::max(scalePx(120, dpi), clientW - padX * 2);
    int gapX = scalePx(8, dpi);
    int gapY = scalePx(6, dpi);
    int sectionGap = scalePx(12, dpi);

    int titleH = std::max(app.boldLineH + scalePx(2, dpi), scalePx(20, dpi));
    int labelH = std::max(app.lineH + scalePx(2, dpi), scalePx(20, dpi));
    int checkH = std::max(app.lineH + scalePx(4, dpi), scalePx(22, dpi));
    int sliderH = std::max(app.lineH + scalePx(8, dpi), scalePx(26, dpi));
    int btnH = std::max(app.lineH + scalePx(12, dpi), scalePx(32, dpi));
    int comboDropH = std::max(scalePx(220, dpi), app.lineH * 10);

    int comboClosedH = std::max(app.lineH + scalePx(8, dpi), scalePx(24, dpi));
    if (app.cbOut) {
        LRESULT itemH = SendMessageW(app.cbOut, CB_GETITEMHEIGHT, static_cast<WPARAM>(-1), 0);
        if (itemH > 0) {
            comboClosedH = std::max(comboClosedH, static_cast<int>(itemH) + scalePx(6, dpi));
        }
    }

    HDC hdc = GetDC(app.hwnd);
    auto measureBtn = [&](HWND ctl, int extraPx) {
        wchar_t buf[128]{};
        GetWindowTextW(ctl, buf, 128);
        return measureTextWidth(hdc, app.hFont, buf) + scalePx(extraPx, dpi);
    };

    int lblBtW = measureBtn(app.lblBt, 6);
    int lblOutW = measureBtn(app.lblOut, 6);
    int lblLoopW = measureBtn(app.lblLoop, 6);
    int lblMicW = measureBtn(app.lblMic, 6);
    int lblSpkW = measureBtn(app.lblSpk, 6);
    int maxFieldLblW = std::max({scalePx(96, dpi), lblBtW, lblOutW, lblLoopW, lblMicW, lblSpkW});
    int valLblW = std::max(scalePx(46, dpi), measureTextWidth(hdc, app.hFont, L"4.0x") + scalePx(8, dpi));

    // Stack labels above inputs when horizontal space is narrow (e.g. 320px logical width or 200% text scale)
    bool stackFieldRows = (availW < maxFieldLblW + gapX + scalePx(168, dpi));

    struct Placement {
        HWND hwnd;
        int x, y, w, h;
    };
    std::vector<Placement> items;
    items.reserve(28);

    int y = app.headerHeight + scalePx(10, dpi);

    // Section: Mode
    items.push_back({app.lblModeTitle, padX, y, availW, titleH});
    y += titleH + gapY;

    // Flow-wrap radio buttons
    {
        int x = padX;
        int rowTop = y;
        for (HWND rb : {app.rbAuto, app.rbUsb, app.rbWifi, app.rbWifiMic, app.rbBt}) {
            int itemW = std::min(availW, measureBtn(rb, 24));
            if (x > padX && x + itemW > padX + availW) {
                x = padX;
                rowTop += checkH + gapY;
            }
            items.push_back({rb, x, rowTop, itemW, checkH});
            x += itemW + gapX;
        }
        y = rowTop + checkH + gapY + scalePx(2, dpi);
    }

    auto placeComboRow = [&](HWND lbl, HWND cb) {
        if (stackFieldRows) {
            items.push_back({lbl, padX, y, availW, labelH});
            y += labelH + scalePx(2, dpi);
            items.push_back({cb, padX, y, availW, comboDropH});
            y += comboClosedH + gapY;
        } else {
            int rowH = std::max(labelH, comboClosedH);
            int lblY = y + (rowH - labelH) / 2;
            int cbY = y + (rowH - comboClosedH) / 2;
            int cbX = padX + maxFieldLblW + gapX;
            int cbW = std::max(scalePx(80, dpi), availW - maxFieldLblW - gapX);
            items.push_back({lbl, padX, lblY, maxFieldLblW, labelH});
            items.push_back({cb, cbX, cbY, cbW, comboDropH});
            y += rowH + gapY;
        }
    };

    auto placeSliderRow = [&](HWND lbl, HWND sl, HWND valLbl) {
        if (stackFieldRows) {
            items.push_back({lbl, padX, y, availW, labelH});
            y += labelH + scalePx(2, dpi);
            int slW = std::max(scalePx(80, dpi), availW - valLblW - gapX);
            int rowH = std::max(sliderH, labelH);
            items.push_back({sl, padX, y + (rowH - sliderH) / 2, slW, sliderH});
            items.push_back({valLbl, padX + slW + gapX, y + (rowH - labelH) / 2, valLblW, labelH});
            y += rowH + gapY;
        } else {
            int rowH = std::max(labelH, sliderH);
            int slX = padX + maxFieldLblW + gapX;
            int slW = std::max(scalePx(80, dpi), availW - maxFieldLblW - gapX - valLblW - gapX);
            items.push_back({lbl, padX, y + (rowH - labelH) / 2, maxFieldLblW, labelH});
            items.push_back({sl, slX, y + (rowH - sliderH) / 2, slW, sliderH});
            items.push_back({valLbl, slX + slW + gapX, y + (rowH - labelH) / 2, valLblW, labelH});
            y += rowH + gapY;
        }
    };

    // Bluetooth device selector
    placeComboRow(app.lblBt, app.cbBt);
    y += sectionGap - gapY;

    // Section: Audio Routing
    items.push_back({app.lblRouteTitle, padX, y, availW, titleH});
    y += titleH + gapY;

    placeComboRow(app.lblOut, app.cbOut);
    placeComboRow(app.lblLoop, app.cbLoop);
    y += scalePx(4, dpi);

    // Gain sliders
    placeSliderRow(app.lblMic, app.slMic, app.lblMicVal);
    placeSliderRow(app.lblSpk, app.slSpk, app.lblSpkVal);
    y += scalePx(4, dpi);

    // Flow-wrap checkboxes
    {
        int x = padX;
        int rowTop = y;
        for (HWND chk : {app.chkGate, app.chkEcho, app.chkAutostart}) {
            int itemW = std::min(availW, measureBtn(chk, 26));
            if (x > padX && x + itemW > padX + availW) {
                x = padX;
                rowTop += checkH + gapY;
            }
            items.push_back({chk, x, rowTop, itemW, checkH});
            x += itemW + gapX;
        }
        y = rowTop + checkH + sectionGap;
    }

    // Bottom buttons: 3 equal buttons if they fit on one row, else wrap cleanly
    {
        HWND btns[3] = {app.btnMute, app.btnRefresh, app.btnTray};
        int minBtnW = 0;
        for (HWND b : btns) {
            minBtnW = std::max(minBtnW, measureBtn(b, 22));
        }
        int threeColW = (availW - gapX * 2) / 3;
        if (threeColW >= minBtnW) {
            for (int i = 0; i < 3; ++i) {
                int bx = padX + i * (threeColW + gapX);
                int bw = (i == 2) ? (padX + availW - bx) : threeColW;
                items.push_back({btns[i], bx, y, bw, btnH});
            }
            y += btnH;
        } else {
            int twoColW = (availW - gapX) / 2;
            if (twoColW >= minBtnW) {
                items.push_back({btns[0], padX, y, twoColW, btnH});
                items.push_back({btns[1], padX + twoColW + gapX, y, availW - twoColW - gapX, btnH});
                y += btnH + gapY;
                items.push_back({btns[2], padX, y, availW, btnH});
                y += btnH;
            } else {
                for (int i = 0; i < 3; ++i) {
                    items.push_back({btns[i], padX, y, availW, btnH});
                    y += btnH + (i < 2 ? gapY : 0);
                }
            }
        }
    }

    if (hdc) ReleaseDC(app.hwnd, hdc);

    app.contentHeight = y + scalePx(14, dpi);
    updateScrollBar(app, clientH);

    HDWP hdwp = BeginDeferWindowPos(static_cast<int>(items.size()));
    for (const auto& it : items) {
        if (!it.hwnd) continue;
        int scrolledY = it.y - app.scrollY;
        if (hdwp) {
            hdwp = DeferWindowPos(hdwp, it.hwnd, nullptr, it.x, scrolledY, it.w, it.h,
                                  SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            MoveWindow(it.hwnd, it.x, scrolledY, it.w, it.h, FALSE);
        }
    }
    if (hdwp) {
        EndDeferWindowPos(hdwp);
    }
}

void scrollTo(AppState& app, int newScrollY) {
    RECT rc{};
    GetClientRect(app.hwnd, &rc);
    int clientH = std::max(1, static_cast<int>(rc.bottom - rc.top));
    int maxScroll = std::max(0, app.contentHeight - clientH);
    int clamped = std::clamp(newScrollY, 0, maxScroll);
    if (clamped == app.scrollY) return;
    app.scrollY = clamped;
    layoutControls(app);
    RedrawWindow(app.hwnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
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
        bool hc = app ? app->theme.highContrast : isHighContrastActive();
        applyTitleBarTheme(hwnd, hc, true);
        return 0;
    }

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        if (mmi) {
            UINT dpi = app ? app->dpi : getDpiForWindow(hwnd);
            DWORD style = static_cast<DWORD>(GetWindowLongW(hwnd, GWL_STYLE));
            if (style == 0) style = WS_OVERLAPPEDWINDOW | WS_VSCROLL | WS_CLIPCHILDREN;
            DWORD exStyle = static_cast<DWORD>(GetWindowLongW(hwnd, GWL_EXSTYLE));
            RECT minRc{0, 0, scalePx(kMinLogicalWidth, dpi), scalePx(kMinLogicalHeight, dpi)};
            adjustWindowRectExForDpi(&minRc, style, FALSE, exStyle, dpi);
            mmi->ptMinTrackSize.x = minRc.right - minRc.left;
            mmi->ptMinTrackSize.y = minRc.bottom - minRc.top;
            return 0;
        }
        break;
    }

    case WM_SIZE: {
        if (app && wParam != SIZE_MINIMIZED) {
            layoutControls(*app);
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        return 0;
    }

    case WM_VSCROLL: {
        if (!app) break;
        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, SB_VERT, &si);

        int pos = app->scrollY;
        int lineStep = std::max(app->lineH, scalePx(20, app->dpi));
        switch (LOWORD(wParam)) {
        case SB_TOP:          pos = si.nMin; break;
        case SB_BOTTOM:       pos = si.nMax; break;
        case SB_LINEUP:       pos -= lineStep; break;
        case SB_LINEDOWN:     pos += lineStep; break;
        case SB_PAGEUP:       pos -= static_cast<int>(si.nPage); break;
        case SB_PAGEDOWN:     pos += static_cast<int>(si.nPage); break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION:
            pos = si.nTrackPos;
            break;
        default:
            break;
        }
        scrollTo(*app, pos);
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (!app) break;
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        int lineStep = std::max(app->lineH, scalePx(20, app->dpi));
        int step = -MulDiv(delta, lineStep * 3, WHEEL_DELTA);
        scrollTo(*app, app->scrollY + step);
        return 0;
    }

    case WM_DPICHANGED: {
        if (app) {
            UINT newDpi = HIWORD(wParam);
            if (newDpi > 0) {
                app->dpi = newDpi;
            }
            rebuildFonts(*app);
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested) {
                SetWindowPos(hwnd, nullptr,
                             suggested->left, suggested->top,
                             suggested->right - suggested->left,
                             suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            layoutControls(*app);
            RedrawWindow(hwnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
        }
        return 0;
    }

    case WM_SETTINGCHANGE: {
        if (app) {
            refreshTheme(*app, true);
            rebuildFonts(*app);
            layoutControls(*app);
            RedrawWindow(hwnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
        }
        return 0;
    }

    case WM_SYSCOLORCHANGE: {
        if (app) {
            refreshTheme(*app, true);
            RedrawWindow(hwnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
        }
        return 0;
    }

    case WM_ERASEBKGND: {
        if (app) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            HBRUSH br = app->theme.highContrast ? GetSysColorBrush(COLOR_WINDOW) : app->hBrBg;
            if (br) {
                FillRect(reinterpret_cast<HDC>(wParam), &rc, br);
                return 1;
            }
        }
        break;
    }

    case WM_CTLCOLORSTATIC: {
        if (app) {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            if (app->theme.highContrast) {
                SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
                SetBkColor(hdc, GetSysColor(COLOR_WINDOW));
                return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
            }
            SetTextColor(hdc, app->theme.text);
            SetBkColor(hdc, app->theme.bg);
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
                if (app->theme.highContrast) {
                    SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
                    SetBkColor(hdc, GetSysColor(COLOR_WINDOW));
                    return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
                }
                SetTextColor(hdc, app->theme.text);
                SetBkColor(hdc, app->theme.bg);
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
            int headerBottom = app->headerHeight - app->scrollY;
            if (headerBottom > 0) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                rc.bottom = std::min(static_cast<int>(rc.bottom), headerBottom + scalePx(4, app->dpi));
                InvalidateRect(hwnd, &rc, FALSE);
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
    // Enable Per-Monitor V2 DPI awareness before any UI or GDI calls
    enableDpiAwareness();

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
    app.dpi = getSystemDpi();
    app.hIcon = createNomiIcon();
    refreshTheme(app, false);
    rebuildFonts(app);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hInst;
    wc.hIcon = app.hIcon;
    wc.hIconSm = app.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPEDWINDOW | WS_VSCROLL | WS_CLIPCHILDREN;
    RECT wr{0, 0, scalePx(kDefaultLogicalWidth, app.dpi), scalePx(kDefaultLogicalHeight, app.dpi)};
    adjustWindowRectExForDpi(&wr, style, FALSE, 0, app.dpi);

    RECT workArea{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    int workW = std::max(1, static_cast<int>(workArea.right - workArea.left));
    int workH = std::max(1, static_cast<int>(workArea.bottom - workArea.top));

    int winW = std::min(static_cast<int>(wr.right - wr.left), workW);
    int winH = std::min(static_cast<int>(wr.bottom - wr.top), workH);
    int sx = workArea.left + (workW - winW) / 2;
    int sy = workArea.top + (workH - winH) / 2;

    app.hwnd = CreateWindowExW(
        0, kWindowClass, L"Micwatch · Nomi Watch Mic",
        style, sx, sy, winW, winH,
        nullptr, nullptr, hInst, nullptr);

    UINT actualDpi = getDpiForWindow(app.hwnd);
    if (actualDpi != app.dpi) {
        app.dpi = actualDpi;
        rebuildFonts(app);
    }

    createUiControls(app.hwnd, app);
    layoutControls(app);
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

    if (app.hFont) DeleteObject(app.hFont);
    if (app.hFontBold) DeleteObject(app.hFontBold);
    if (app.hFontSmall) DeleteObject(app.hFontSmall);
    releaseThemeBrushes(app);
    DestroyIcon(app.hIcon);
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
