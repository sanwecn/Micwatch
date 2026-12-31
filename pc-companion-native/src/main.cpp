#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "transports.hpp"
#include "config.hpp"
#include "alert_policy.hpp"
#include "desk_alert.hpp"
#include "diagnostics.hpp"
#include "door_sentinel.hpp"
#include "presence_wake.hpp"
#include "render_cache.hpp"
#include "setup_logic.hpp"
#include "theme_palette.hpp"
#include "ui_layout.hpp"
#include "ui_timer_policy.hpp"
#include "win32_text_file_utils.hpp"

#include <commctrl.h>
#include <dbt.h>
#include <dwmapi.h>
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#include <objidl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <optional>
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
constexpr UINT WM_APP_STATE_CHANGED = WM_APP + 3;
constexpr UINT WM_APP_AUDIO_DEVICES_CHANGED = WM_APP + 4;
constexpr UINT WM_APP_DEVICES_REFRESHED = WM_APP + 5;
constexpr UINT WM_APP_TELEMETRY_CONTEXT_ID = WM_APP + 6;
constexpr UINT WM_APP_TELEMETRY_MANUAL_DONE = WM_APP + 7;
constexpr UINT WM_APP_PRESENCE_WAKE = WM_APP + 8;
constexpr UINT WM_APP_DOOR_EVENT = WM_APP + 9;
constexpr UINT WM_APP_DESK_ALERT = WM_APP + 10;
constexpr UINT WM_APP_ROOM_CALIBRATION = WM_APP + 11;
constexpr UINT WM_APP_DOOR_MUSIC_DONE = WM_APP + 12;
constexpr GUID kGuidConsoleDisplayState = {
    0x6fe69556, 0x704a, 0x47a0, {0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47}};
constexpr UINT_PTR TIMER_UI = 1;
constexpr UINT_PTR TIMER_AUDIO_DEBOUNCE = 2;
constexpr UINT_PTR TIMER_USB_DEBOUNCE = 3;
constexpr UINT_PTR TIMER_ROOM_TIMEOUT = 4;
constexpr UINT kAudioDeviceDebounceMs = 300;
constexpr UINT kUsbDeviceDebounceMs = 200;
constexpr int HOTKEY_ID_MUTE = 1;
constexpr UINT_PTR kHotkeyEditSubclassId = 1;
#ifndef MOD_NOREPEAT
constexpr UINT MOD_NOREPEAT = 0x4000;
#endif
constexpr wchar_t kVbCableDownloadUrl[] = L"https://vb-audio.com/Cable/";
constexpr wchar_t kAdbDownloadUrl[] = L"https://developer.android.com/tools/releases/platform-tools";

enum ControlIds : int {
    ID_RADIO_AUTO = 101,
    ID_RADIO_USB = 102,
    ID_RADIO_WIFI = 103,
    ID_RADIO_BT = 104,
    ID_COMBO_BT = 105,
    ID_COMBO_OUT = 106,
    ID_COMBO_LOOP = 107,
    ID_SLIDER_MIC = 108,
    ID_SLIDER_SPK = 109,
    ID_BTN_CONNECT = 110,
    ID_COMBO_NOISE_SUPP = 112,
    ID_SLIDER_NOISE_LEVEL = 153,
    ID_CHK_ECHO = 113,
    ID_CHK_AUTOSTART = 114,
    ID_BTN_MUTE = 115,
    ID_BTN_REFRESH = 116,
    ID_BTN_TRAY = 117,
    ID_RADIO_WIFI_MIC = 118,
    ID_COMBO_BUFFER_PRESET = 119,
    ID_CHK_MONITOR = 120,
    ID_BTN_EXPORT_DIAG = 121,
    ID_EDIT_WIFI_IP = 122,
    ID_EDIT_WIFI_PORT = 123,
    ID_COMBO_WIFI_BIND = 124,
    ID_BTN_WIFI_APPLY = 125,
    ID_BTN_SETUP_RECHECK = 126,
    ID_BTN_SETUP_VBCABLE = 127,
    ID_BTN_SETUP_ADB = 128,
    ID_BTN_SETUP_WIFI = 129,
    ID_BTN_WIFI_ROTATE_KEY = 130,
    ID_BTN_WIFI_UNPAIR = 131,
    ID_BTN_SETUP_TOGGLE = 132,
    ID_EDIT_WIFI_PAIR_CODE = 133,
    ID_BTN_WIFI_PAIR_REFRESH = 134,
    ID_BTN_WIFI_PAIR_CONFIRM = 135,
    ID_BTN_WIFI_MISMATCH_USB = 136,
    ID_COMBO_LANGUAGE = 137,
    ID_BTN_SETUP_VB_REPAIR = 138,
    ID_BTN_SETUP_SOUND_SETTINGS = 139,
    ID_BTN_SETUP_INSTALL_APK = 140,
    ID_BTN_SETUP_BT_SETTINGS = 152,
    ID_HOTKEY_MUTE = 141,
    ID_BTN_MUTE_HOTKEY_APPLY = 142,
    ID_BTN_MUTE_HOTKEY_CLEAR = 143,
    ID_CHK_TELEMETRY = 144,
    ID_CHK_PRESENCE_WAKE = 145,
    ID_BTN_ROOM_EQ_CAL = 146,
    ID_BTN_ROOM_EQ_CANCEL = 147,
    ID_BTN_ROOM_EQ_RESET = 148,
    ID_COMBO_USB = 149,
    ID_COMBO_MONITOR = 150,
    ID_SLIDER_MONITOR = 151,
    ID_TAB_GENERAL = 160,
    ID_TAB_WATCH_LAB = 161,
    ID_CHK_LAB_DOOR_SENTINEL = 162,
    ID_COMBO_LAB_DOOR_ACTION = 163,
    ID_BTN_LAB_DOOR_SENS_LOW = 164,
    ID_BTN_LAB_DOOR_SENS_MED = 165,
    ID_BTN_LAB_DOOR_SENS_HIGH = 166,
    ID_BTN_LAB_DOOR_UPLOAD = 167,
    ID_BTN_LAB_DOOR_RESET = 168,
    ID_BTN_LAB_DOOR_DRY_RUN = 169,
    ID_CHK_LAB_ROOM_EQ = 170,
    ID_BTN_LAB_TEST_ALERT = 171,
    ID_BTN_FEEDBACK_CLOSE = 172,
    ID_TRAY_SHOW = 201,
    ID_TRAY_MUTE = 202,
    ID_TRAY_EXIT = 203,
    ID_TRAY_EXPORT_DIAG = 204,
    ID_TRAY_LANG_AUTO = 205,
    ID_TRAY_LANG_EN = 206,
    ID_TRAY_LANG_ZH = 207,
    ID_TRAY_PUSH_TELEMETRY = 208,
    ID_TRAY_LAB_DOOR_SENTINEL = 209,
    ID_TRAY_LAB_DOOR_NOTIFY = 210,
    ID_TRAY_LAB_DOOR_MEDIA = 211,
    ID_TRAY_LAB_DOOR_BOSS = 212,
    ID_TRAY_CONNECT = 213,
    ID_TRAY_LAB_ROOM_EQ = 214,
    ID_TRAY_LAB_ROOM_CAL = 215,
    ID_TRAY_LAB_TEST_ALERT = 216,
    ID_TRAY_LAB_DOOR_SENS_LOW = 217,
    ID_TRAY_LAB_DOOR_SENS_MED = 218,
    ID_TRAY_LAB_DOOR_SENS_HIGH = 219,
    ID_TRAY_LAB_DOOR_DRY_RUN = 220,
    ID_TRAY_LAB_DOOR_UPLOAD = 221,
    ID_TRAY_LAB_DOOR_RESET = 222
};

template <size_t N> void copyWideTrunc(wchar_t (&dst)[N], const wchar_t* src) {
    if (!src) {
        dst[0] = L'\0';
        return;
    }
    std::wcsncpy(dst, src, N - 1);
    dst[N - 1] = L'\0';
}

int scaleDpi(int px96, UINT dpi) {
    return MulDiv(px96, static_cast<int>(dpi), 96);
}

float scaleDpiF(float px96, UINT dpi) {
    return px96 * (static_cast<float>(dpi) / 96.0f);
}

void enablePerMonitorV2Dpi() {
    if (SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
        return;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE);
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
        UINT d = GetDpiForWindow(hwnd);
        if (d >= 96) return d;
    }
    return getInitialDpi();
}

void adjustWindowRectForDpi(RECT& rc, DWORD style, DWORD exStyle, UINT dpi) {
    if (AdjustWindowRectExForDpi(&rc, style, FALSE, exStyle, dpi)) {
        return;
    }
    AdjustWindowRectEx(&rc, style, FALSE, exStyle);
}

int getVScrollWidthForDpi(UINT dpi) {
    int w = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
    if (w <= 0) {
        w = GetSystemMetrics(SM_CXVSCROLL);
    }
    return std::max(0, w);
}

bool isWindows10Build1903OrLater() {
    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    if (!hNtdll) return false;
    using FnRtlGetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
    auto pRtlGetVersion = nomi::getProcAddressTyped<FnRtlGetVersion>(hNtdll, "RtlGetVersion");
    if (!pRtlGetVersion) return false;
    OSVERSIONINFOW osvi{};
    osvi.dwOSVersionInfoSize = sizeof(osvi);
    if (pRtlGetVersion(&osvi) != 0) return false;
    return (osvi.dwMajorVersion > 10) || (osvi.dwMajorVersion == 10 && osvi.dwBuildNumber >= 18362);
}

bool isSystemHighContrastEnabled() {
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0)) {
        return false;
    }
    return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

nomi::SystemThemeColors querySystemThemeColors() {
    nomi::SystemThemeColors sys{};
    sys.window = static_cast<nomi::ColorRgb>(GetSysColor(COLOR_WINDOW));
    sys.windowText = static_cast<nomi::ColorRgb>(GetSysColor(COLOR_WINDOWTEXT));
    sys.btnFace = static_cast<nomi::ColorRgb>(GetSysColor(COLOR_BTNFACE));
    sys.btnText = static_cast<nomi::ColorRgb>(GetSysColor(COLOR_BTNTEXT));
    sys.btnShadow = static_cast<nomi::ColorRgb>(GetSysColor(COLOR_BTNSHADOW));
    sys.windowFrame = static_cast<nomi::ColorRgb>(GetSysColor(COLOR_WINDOWFRAME));
    sys.highlight = static_cast<nomi::ColorRgb>(GetSysColor(COLOR_HIGHLIGHT));
    sys.highlightText = static_cast<nomi::ColorRgb>(GetSysColor(COLOR_HIGHLIGHTTEXT));
    sys.grayText = static_cast<nomi::ColorRgb>(GetSysColor(COLOR_GRAYTEXT));
    sys.hotLight = static_cast<nomi::ColorRgb>(GetSysColor(COLOR_HOTLIGHT));
    return sys;
}

void setAppDarkMode(bool enableDark, bool isStartup) {
    if (!isWindows10Build1903OrLater()) return;
    if (isStartup && !enableDark) return;
    HMODULE hUxTheme = GetModuleHandleW(L"uxtheme.dll");
    if (!hUxTheme) {
        hUxTheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    if (!hUxTheme) return;

    using FnSetPreferredAppMode = int(WINAPI*)(int);
    using FnFlushMenuThemes = void(WINAPI*)();
    auto pSetPreferredAppMode = nomi::getProcAddressTyped<FnSetPreferredAppMode>(hUxTheme, MAKEINTRESOURCEA(135));
    auto pFlushMenuThemes = nomi::getProcAddressTyped<FnFlushMenuThemes>(hUxTheme, MAKEINTRESOURCEA(136));
    if (pSetPreferredAppMode) {
        pSetPreferredAppMode(enableDark ? 2 : 0); // 2 = ForceDark, 0 = Default
    }
    if (pFlushMenuThemes) {
        pFlushMenuThemes();
    }
}

void applyWindowDarkMode(HWND hwnd, bool enableDark) {
    if (!hwnd) return;
    BOOL dark = enableDark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark)))) {
        constexpr DWORD kDwmwaUseImmersiveDarkModeBefore20H1 = 19;
        DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkModeBefore20H1, &dark, sizeof(dark));
    }

    if (!isWindows10Build1903OrLater()) return;
    HMODULE hUxTheme = GetModuleHandleW(L"uxtheme.dll");
    if (!hUxTheme) return;
    using FnAllowDarkModeForWindow = BOOL(WINAPI*)(HWND, BOOL);
    auto pAllow = nomi::getProcAddressTyped<FnAllowDarkModeForWindow>(hUxTheme, MAKEINTRESOURCEA(133));
    if (pAllow) {
        pAllow(hwnd, dark);
    }
}

bool shouldShowKeyboardFocusCue(HWND hwnd, UINT itemState) {
    if ((itemState & CDIS_SHOWKEYBOARDCUES) != 0) {
        return true;
    }
    if (!hwnd) return false;
    LRESULT uiState = SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0);
    return (uiState & UISF_HIDEFOCUS) == 0;
}

bool shouldShowOwnerDrawFocusCue(HWND hwnd, UINT itemState) {
    if ((itemState & ODS_NOFOCUSRECT) != 0) {
        return false;
    }
    if (!hwnd) return true;
    LRESULT uiState = SendMessageW(hwnd, WM_QUERYUISTATE, 0, 0);
    return (uiState & UISF_HIDEFOCUS) == 0;
}

Gdiplus::Color toGpColor(nomi::ColorRgb c, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, nomi::colorR(c), nomi::colorG(c), nomi::colorB(c));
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

struct OffscreenBuffer {
    HDC memDc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ oldBmp = nullptr;
    int width = 0;
    int height = 0;

    HDC ensure(HDC refDc, int w, int h) {
        if (!refDc || w <= 0 || h <= 0) return nullptr;
        if (!memDc) {
            memDc = CreateCompatibleDC(refDc);
            if (!memDc) return nullptr;
        }
        if (!bmp || width != w || height != h) {
            if (bmp) {
                if (oldBmp) {
                    SelectObject(memDc, oldBmp);
                    oldBmp = nullptr;
                }
                DeleteObject(bmp);
                bmp = nullptr;
                width = 0;
                height = 0;
            }
            HBITMAP newBmp = CreateCompatibleBitmap(refDc, w, h);
            if (!newBmp) return nullptr;
            HGDIOBJ prevBmp = SelectObject(memDc, newBmp);
            if (!prevBmp || prevBmp == HGDI_ERROR) {
                DeleteObject(newBmp);
                return nullptr;
            }
            bmp = newBmp;
            oldBmp = prevBmp;
            width = w;
            height = h;
        }
        return memDc;
    }

    void release() {
        if (memDc) {
            if (oldBmp) {
                SelectObject(memDc, oldBmp);
                oldBmp = nullptr;
            }
            if (bmp) {
                DeleteObject(bmp);
                bmp = nullptr;
            }
            DeleteDC(memDc);
            memDc = nullptr;
        }
        width = 0;
        height = 0;
    }
};

void ensureGpBrush(std::unique_ptr<Gdiplus::SolidBrush>& dst, Gdiplus::Color col) {
    if (!dst) {
        dst = std::make_unique<Gdiplus::SolidBrush>(col);
    } else {
        dst->SetColor(col);
    }
}

void ensureGpBrush(std::unique_ptr<Gdiplus::SolidBrush>& dst, nomi::ColorRgb col) {
    ensureGpBrush(dst, toGpColor(col));
}

void ensureGpPen(std::unique_ptr<Gdiplus::Pen>& dst, Gdiplus::Color col, float width) {
    if (!dst) {
        dst = std::make_unique<Gdiplus::Pen>(col, width);
    } else {
        dst->SetColor(col);
        dst->SetWidth(width);
    }
}

void ensureGpPen(std::unique_ptr<Gdiplus::Pen>& dst, nomi::ColorRgb col, float width) {
    ensureGpPen(dst, toGpColor(col), width);
}

void replaceGdiBrush(HBRUSH& dst, nomi::ColorRgb col) {
    HBRUSH next = CreateSolidBrush(static_cast<COLORREF>(col));
    if (next) {
        if (dst) DeleteObject(dst);
        dst = next;
    }
}

void replaceGdiPen(HPEN& dst, int width, nomi::ColorRgb col) {
    HPEN next = CreatePen(PS_SOLID, width, static_cast<COLORREF>(col));
    if (next) {
        if (dst) DeleteObject(dst);
        dst = next;
    }
}

template <typename HandleT> void releaseGdiObject(HandleT& handle) {
    if (handle) {
        DeleteObject(handle);
        handle = nullptr;
    }
}

struct HeaderRenderCache {
    nomi::HeaderStaticCacheState staticState;
    nomi::DpiResourceCacheState dpiState;
    nomi::HaloPenCacheState gdiRingPenState;
    bool backbufferValid = false;

    // Cached static/DPI-scaled geometry
    float cardX = 0.0f;
    float cardY = 0.0f;
    float cardW = 0.0f;
    float cardH = 0.0f;
    float cardR = 0.0f;
    float cx = 0.0f;
    float cy = 0.0f;
    float r = 0.0f;
    int icx = 0;
    int icy = 0;
    int ir = 0;
    float eyeY = 0.0f;
    float eyeMutedInner = 0.0f;
    float eyeMutedOuter = 0.0f;
    float eyeW = 0.0f;
    float eyeOffX = 0.0f;
    float meterBx0 = 0.0f;
    float meterBw = 0.0f;
    float meterBh = 0.0f;
    float meterBr = 0.0f;
    float micMeterBy = 0.0f;
    float spkMeterBy = 0.0f;
    float ringWConnected = 0.0f;
    float ringWIdle = 0.0f;

    int gdiCardX = 0;
    int gdiCardY = 0;
    int gdiCardRight = 0;
    int gdiCardBottom = 0;
    int gdiCardRad = 0;
    int gdiEyeY = 0;
    int gdiEyeMutedInner = 0;
    int gdiEyeMutedOuter = 0;
    int gdiEyeW = 0;
    int gdiEyeOffX = 0;
    int gdiEyeRad = 0;
    int gdiMeterBx0 = 0;
    int gdiMeterBx1 = 0;
    int gdiMeterBw = 0;
    int gdiMicTop = 0;
    int gdiMicBottom = 0;
    int gdiSpkTop = 0;
    int gdiSpkBottom = 0;
    int gdiRingWConnected = 1;
    int gdiRingWIdle = 1;

    // Persistent GDI+ resources (explicitly reset before GdiplusShutdown)
    std::unique_ptr<Gdiplus::SolidBrush> gpCardBrush;
    std::unique_ptr<Gdiplus::Pen> gpCardPen;
    std::unique_ptr<Gdiplus::SolidBrush> gpFaceBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpTrackBrush;
    std::unique_ptr<Gdiplus::Pen> gpRingPen;
    std::unique_ptr<Gdiplus::Pen> gpEyePen;
    std::unique_ptr<Gdiplus::SolidBrush> gpEyeBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpMeterFillBrush;
    std::unique_ptr<Gdiplus::Pen> gpTickPen;
    std::unique_ptr<Gdiplus::GraphicsPath> gpScratchPath;

    // Persistent GDI fallback resources
    HPEN hPenBorder = nullptr;
    HBRUSH hBrFace = nullptr;
    HPEN hPenRing = nullptr;
    HBRUSH hBrEyeIdle = nullptr;
    HBRUSH hBrEyeConnected = nullptr;
    HBRUSH hBrEyeMuted = nullptr;
    HPEN hPenEyeIdle = nullptr;
    HPEN hPenEyeConnected = nullptr;
    HPEN hPenEyeMuted = nullptr;
    HBRUSH hBrTrack = nullptr;
    HBRUSH hBrMicActive = nullptr;
    HBRUSH hBrMicMuted = nullptr;
    HBRUSH hBrMicGreen = nullptr;
    HBRUSH hBrMicYellow = nullptr;
    HBRUSH hBrMicRed = nullptr;
    HBRUSH hBrMicPeak = nullptr;
    HPEN hPenMeterTick = nullptr;
    HBRUSH hBrSpk = nullptr;
    HBRUSH hBrBufOk = nullptr;
    HBRUSH hBrBufWarn = nullptr;

    HeaderRenderCache() = default;
    ~HeaderRenderCache() { release(); }
    HeaderRenderCache(const HeaderRenderCache&) = delete;
    HeaderRenderCache& operator=(const HeaderRenderCache&) = delete;

    void computeGeometry(int w, int h, UINT dpi, bool showSpeakerMeter) {
        cardX = scaleDpiF(14.0f, dpi);
        cardY = scaleDpiF(10.0f, dpi);
        cardW = static_cast<float>(w) - scaleDpiF(28.0f, dpi);
        cardH = static_cast<float>(h) - scaleDpiF(14.0f, dpi);
        cardR = scaleDpiF(10.0f, dpi);

        cx = scaleDpiF(74.0f, dpi);
        cy = cardY + cardH * 0.5f;
        r = scaleDpiF(showSpeakerMeter ? 40.0f : 36.0f, dpi);
        icx = static_cast<int>(cx);
        icy = static_cast<int>(cy);
        ir = static_cast<int>(r);

        eyeY = cy - scaleDpiF(2.0f, dpi);
        eyeMutedInner = scaleDpiF(8.0f, dpi);
        eyeMutedOuter = scaleDpiF(18.0f, dpi);
        eyeW = scaleDpiF(4.8f, dpi);
        eyeOffX = scaleDpiF(13.5f, dpi);

        meterBx0 = scaleDpiF(190.0f, dpi);
        float bx1 = static_cast<float>(w) - scaleDpiF(28.0f, dpi);
        meterBw = std::max(0.0f, bx1 - meterBx0);
        meterBh = scaleDpiF(8.0f, dpi);
        meterBr = meterBh * 0.5f;
        micMeterBy = scaleDpiF(78.0f + 2.5f, dpi);
        spkMeterBy = scaleDpiF(102.0f + 2.5f, dpi);

        ringWConnected = scaleDpiF(3.0f, dpi);
        ringWIdle = scaleDpiF(2.0f, dpi);

        gdiCardX = scaleDpi(14, dpi);
        gdiCardY = scaleDpi(10, dpi);
        gdiCardRight = w - scaleDpi(14, dpi);
        gdiCardBottom = h - scaleDpi(4, dpi);
        gdiCardRad = scaleDpi(14, dpi);
        gdiEyeY = icy - scaleDpi(2, dpi);
        gdiEyeMutedInner = scaleDpi(8, dpi);
        gdiEyeMutedOuter = scaleDpi(18, dpi);
        gdiEyeW = scaleDpi(5, dpi);
        gdiEyeOffX = scaleDpi(14, dpi);
        gdiEyeRad = scaleDpi(6, dpi);
        gdiMeterBx0 = scaleDpi(190, dpi);
        gdiMeterBx1 = w - scaleDpi(28, dpi);
        gdiMeterBw = std::max(0, gdiMeterBx1 - gdiMeterBx0);
        gdiMicTop = scaleDpi(78 + 2, dpi);
        gdiMicBottom = scaleDpi(78 + 11, dpi);
        gdiSpkTop = scaleDpi(102 + 2, dpi);
        gdiSpkBottom = scaleDpi(102 + 11, dpi);
        gdiRingWConnected = std::max(1, scaleDpi(3, dpi));
        gdiRingWIdle = std::max(1, scaleDpi(2, dpi));
    }

    bool ensureDpiResources(UINT dpi, bool gdiplusOk, uint64_t themeGen, const nomi::ThemePalette& theme) {
        if (!dpiState.needsRebuild(dpi, gdiplusOk, themeGen)) {
            return true;
        }
        if (gdiplusOk) {
            releaseGdi();
            ensureGpBrush(gpCardBrush, theme.card);
            ensureGpBrush(gpFaceBrush, theme.faceBg);
            ensureGpBrush(gpTrackBrush, theme.meterTrack);
            ensureGpBrush(gpEyeBrush, theme.text);
            ensureGpBrush(gpMeterFillBrush, theme.text);
            if (!gpScratchPath) gpScratchPath = std::make_unique<Gdiplus::GraphicsPath>();

            float borderW = std::max(1.0f, scaleDpiF(1.0f, dpi));
            ensureGpPen(gpCardPen, theme.border, borderW);

            float ringInitW = scaleDpiF(2.0f, dpi);
            ensureGpPen(gpRingPen, theme.text, ringInitW);

            float eyePenW = scaleDpiF(2.4f, dpi);
            const bool createdEyePen = !gpEyePen;
            ensureGpPen(gpEyePen, theme.text, eyePenW);
            if (createdEyePen && gpEyePen) {
                gpEyePen->SetStartCap(Gdiplus::LineCapRound);
                gpEyePen->SetEndCap(Gdiplus::LineCapRound);
            }

            float tickPenW = std::max(1.0f, scaleDpiF(1.0f, dpi));
            ensureGpPen(gpTickPen, theme.micMeterTick, tickPenW);

            if (!gpCardBrush || !gpCardPen || !gpFaceBrush || !gpTrackBrush || !gpRingPen || !gpEyePen || !gpEyeBrush ||
                !gpMeterFillBrush || !gpTickPen || !gpScratchPath) {
                return false;
            }
        } else {
            releaseGdiplus();
            replaceGdiBrush(hBrFace, theme.faceBg);
            replaceGdiBrush(hBrTrack, theme.meterTrack);
            replaceGdiBrush(hBrMicActive, theme.micBarActive);
            replaceGdiBrush(hBrMicMuted, theme.micBarMuted);
            replaceGdiBrush(hBrMicGreen, theme.micZoneGreen);
            replaceGdiBrush(hBrMicYellow, theme.micZoneYellow);
            replaceGdiBrush(hBrMicRed, theme.micZoneRed);
            replaceGdiBrush(hBrMicPeak, theme.micPeakMarker);
            replaceGdiBrush(hBrSpk, theme.spkBar);
            replaceGdiBrush(hBrBufOk, theme.ok);
            replaceGdiBrush(hBrBufWarn, theme.warn);
            replaceGdiBrush(hBrEyeIdle, theme.eyeIdle);
            replaceGdiBrush(hBrEyeConnected, theme.eyeConnected);
            replaceGdiBrush(hBrEyeMuted, theme.eyeMuted);

            int borderW = std::max(1, scaleDpi(1, dpi));
            int eyeWpx = std::max(1, scaleDpi(2, dpi));
            replaceGdiPen(hPenBorder, borderW, theme.border);
            replaceGdiPen(hPenMeterTick, borderW, theme.micMeterTick);
            replaceGdiPen(hPenEyeIdle, eyeWpx, theme.eyeIdle);
            replaceGdiPen(hPenEyeConnected, eyeWpx, theme.eyeConnected);
            replaceGdiPen(hPenEyeMuted, eyeWpx, theme.eyeMuted);
            gdiRingPenState.invalidate();

            if (!hBrFace || !hBrTrack || !hBrMicActive || !hBrMicMuted || !hBrBufOk || !hBrBufWarn || !hBrMicGreen ||
                !hBrMicYellow || !hBrMicRed || !hBrMicPeak || !hBrSpk || !hBrEyeIdle || !hBrEyeConnected ||
                !hBrEyeMuted || !hPenBorder || !hPenMeterTick || !hPenEyeIdle || !hPenEyeConnected || !hPenEyeMuted) {
                return false;
            }
        }

        dpiState.markBuilt(dpi, gdiplusOk, themeGen);
        return true;
    }

    HPEN ensureGdiRingPen(COLORREF ringCol, int ringWidth) {
        if (!hPenRing || gdiRingPenState.needsUpdate(static_cast<uint32_t>(ringCol), ringWidth)) {
            HPEN next = CreatePen(PS_SOLID, ringWidth, ringCol);
            if (!next) return hPenRing;
            if (hPenRing) DeleteObject(hPenRing);
            hPenRing = next;
            gdiRingPenState.markUpdated(static_cast<uint32_t>(ringCol), ringWidth);
        }
        return hPenRing;
    }

    void invalidateForDpi() {
        staticState.invalidate();
        dpiState.invalidate();
        gdiRingPenState.invalidate();
        backbufferValid = false;
    }

    void releaseGdiplus() {
        gpScratchPath.reset();
        gpTickPen.reset();
        gpMeterFillBrush.reset();
        gpEyeBrush.reset();
        gpEyePen.reset();
        gpRingPen.reset();
        gpTrackBrush.reset();
        gpFaceBrush.reset();
        gpCardPen.reset();
        gpCardBrush.reset();
    }

    void releaseGdi() {
        releaseGdiObject(hPenBorder);
        releaseGdiObject(hBrFace);
        releaseGdiObject(hPenRing);
        releaseGdiObject(hBrEyeIdle);
        releaseGdiObject(hBrEyeConnected);
        releaseGdiObject(hBrEyeMuted);
        releaseGdiObject(hPenEyeIdle);
        releaseGdiObject(hPenEyeConnected);
        releaseGdiObject(hPenEyeMuted);
        releaseGdiObject(hBrTrack);
        releaseGdiObject(hBrMicActive);
        releaseGdiObject(hBrMicMuted);
        releaseGdiObject(hBrMicGreen);
        releaseGdiObject(hBrMicYellow);
        releaseGdiObject(hBrMicRed);
        releaseGdiObject(hBrMicPeak);
        releaseGdiObject(hPenMeterTick);
        releaseGdiObject(hBrSpk);
        releaseGdiObject(hBrBufOk);
        releaseGdiObject(hBrBufWarn);
        gdiRingPenState.invalidate();
    }

    void release() {
        releaseGdiplus();
        releaseGdi();
        staticState.invalidate();
        dpiState.invalidate();
        backbufferValid = false;
    }
};

enum class SensorBrushKind {
    Track,
    Accent,
    Ok,
    Warn,
    Text,
    BorderControl,
};

struct SensorRenderCache {
    nomi::DpiResourceCacheState dpiState;

    // Persistent GDI+ resources (explicitly reset before GdiplusShutdown)
    std::unique_ptr<Gdiplus::SolidBrush> gpCardBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpSubCardBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpBandBgBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpTrackBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpAccentBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpOkBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpWarnBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpTextBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpBorderControlBrush;
    std::unique_ptr<Gdiplus::Pen> gpCardPen;
    std::unique_ptr<Gdiplus::Pen> gpHcOutlinePen;
    std::unique_ptr<Gdiplus::GraphicsPath> gpScratchPath;

    // Persistent GDI fallback resources
    HBRUSH hBrCard = nullptr;
    HBRUSH hBrSubCard = nullptr;
    HBRUSH hBrTrack = nullptr;
    HBRUSH hBrAccent = nullptr;
    HBRUSH hBrOk = nullptr;
    HBRUSH hBrWarn = nullptr;
    HBRUSH hBrText = nullptr;
    HBRUSH hBrBorderControl = nullptr;
    HPEN hPenBorder = nullptr;

    SensorRenderCache() = default;
    ~SensorRenderCache() { release(); }
    SensorRenderCache(const SensorRenderCache&) = delete;
    SensorRenderCache& operator=(const SensorRenderCache&) = delete;

    bool ensureResources(UINT dpi, bool gdiplusOk, uint64_t themeGen, const nomi::ThemePalette& theme) {
        if (!dpiState.needsRebuild(dpi, gdiplusOk, themeGen)) {
            return true;
        }
        if (gdiplusOk) {
            releaseGdi();
            ensureGpBrush(gpCardBrush, theme.card);
            ensureGpBrush(gpSubCardBrush, theme.control);
            ensureGpBrush(gpBandBgBrush, theme.bg);
            ensureGpBrush(gpTrackBrush, theme.meterTrack);
            ensureGpBrush(gpAccentBrush, theme.accent);
            ensureGpBrush(gpOkBrush, theme.ok);
            ensureGpBrush(gpWarnBrush, theme.warn);
            ensureGpBrush(gpTextBrush, theme.text);
            ensureGpBrush(gpBorderControlBrush, theme.borderControl);
            if (!gpScratchPath) {
                gpScratchPath = std::make_unique<Gdiplus::GraphicsPath>();
            }

            float borderW = std::max(1.0f, scaleDpiF(1.0f, dpi));
            ensureGpPen(gpCardPen, theme.border, borderW);
            ensureGpPen(gpHcOutlinePen, theme.border, 1.0f);

            if (!gpCardBrush || !gpSubCardBrush || !gpBandBgBrush || !gpTrackBrush || !gpAccentBrush || !gpOkBrush ||
                !gpWarnBrush || !gpTextBrush || !gpBorderControlBrush || !gpCardPen || !gpHcOutlinePen ||
                !gpScratchPath) {
                return false;
            }
        } else {
            releaseGdiplus();
            replaceGdiBrush(hBrCard, theme.card);
            replaceGdiBrush(hBrSubCard, theme.control);
            replaceGdiBrush(hBrTrack, theme.meterTrack);
            replaceGdiBrush(hBrAccent, theme.accent);
            replaceGdiBrush(hBrOk, theme.ok);
            replaceGdiBrush(hBrWarn, theme.warn);
            replaceGdiBrush(hBrText, theme.text);
            replaceGdiBrush(hBrBorderControl, theme.borderControl);
            replaceGdiPen(hPenBorder, std::max(1, scaleDpi(1, dpi)), theme.border);

            if (!hBrCard || !hBrSubCard || !hBrTrack || !hBrAccent || !hBrOk || !hBrWarn || !hBrText ||
                !hBrBorderControl || !hPenBorder) {
                return false;
            }
        }

        dpiState.markBuilt(dpi, gdiplusOk, themeGen);
        return true;
    }

    Gdiplus::SolidBrush* gpBrush(SensorBrushKind kind) const {
        switch (kind) {
        case SensorBrushKind::Track:
            return gpTrackBrush.get();
        case SensorBrushKind::Accent:
            return gpAccentBrush.get();
        case SensorBrushKind::Ok:
            return gpOkBrush.get();
        case SensorBrushKind::Warn:
            return gpWarnBrush.get();
        case SensorBrushKind::Text:
            return gpTextBrush.get();
        case SensorBrushKind::BorderControl:
            return gpBorderControlBrush.get();
        }
        return gpTrackBrush.get();
    }

    HBRUSH gdiBrush(SensorBrushKind kind) const {
        switch (kind) {
        case SensorBrushKind::Track:
            return hBrTrack;
        case SensorBrushKind::Accent:
            return hBrAccent;
        case SensorBrushKind::Ok:
            return hBrOk;
        case SensorBrushKind::Warn:
            return hBrWarn;
        case SensorBrushKind::Text:
            return hBrText;
        case SensorBrushKind::BorderControl:
            return hBrBorderControl;
        }
        return hBrTrack;
    }

    void invalidateForDpi() { dpiState.invalidate(); }

    void releaseGdiplus() {
        gpScratchPath.reset();
        gpHcOutlinePen.reset();
        gpCardPen.reset();
        gpBorderControlBrush.reset();
        gpTextBrush.reset();
        gpWarnBrush.reset();
        gpOkBrush.reset();
        gpAccentBrush.reset();
        gpTrackBrush.reset();
        gpBandBgBrush.reset();
        gpSubCardBrush.reset();
        gpCardBrush.reset();
    }

    void releaseGdi() {
        releaseGdiObject(hBrCard);
        releaseGdiObject(hBrSubCard);
        releaseGdiObject(hBrTrack);
        releaseGdiObject(hBrAccent);
        releaseGdiObject(hBrOk);
        releaseGdiObject(hBrWarn);
        releaseGdiObject(hBrText);
        releaseGdiObject(hBrBorderControl);
        releaseGdiObject(hPenBorder);
    }

    void release() {
        releaseGdiplus();
        releaseGdi();
        dpiState.invalidate();
    }
};

struct TrackbarRenderCache {
    nomi::DpiResourceCacheState dpiState;

    // Persistent GDI+ resources (explicitly reset before GdiplusShutdown)
    std::unique_ptr<Gdiplus::SolidBrush> gpTrackBgBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpTrackFgBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpTrackDisabledBrush;
    std::unique_ptr<Gdiplus::Pen> gpTrackBorderPen;
    std::unique_ptr<Gdiplus::Pen> gpFocusOutlinePen;
    std::unique_ptr<Gdiplus::SolidBrush> gpThumbFocusHaloBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpThumbOuterBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpThumbInnerBrush;
    std::unique_ptr<Gdiplus::SolidBrush> gpThumbDisabledBrush;
    std::unique_ptr<Gdiplus::Pen> gpThumbBorderNormalPen;
    std::unique_ptr<Gdiplus::Pen> gpThumbBorderHotPen;
    std::unique_ptr<Gdiplus::Pen> gpThumbBorderFocusPen;
    std::unique_ptr<Gdiplus::Pen> gpThumbBorderDisabledPen;
    std::unique_ptr<Gdiplus::GraphicsPath> gpPath;

    // Persistent GDI fallback resources
    HBRUSH hBrTrack = nullptr;
    HBRUSH hBrActive = nullptr;
    HBRUSH hBrDisabled = nullptr;
    HBRUSH hBrThumbOuter = nullptr;
    HBRUSH hBrThumbInner = nullptr;
    HPEN hPenTrackBorder = nullptr;
    HPEN hPenFocusOutline = nullptr;
    HPEN hPenThumbFocusHalo = nullptr;
    HPEN hPenThumbBorderNormal = nullptr;
    HPEN hPenThumbBorderHot = nullptr;
    HPEN hPenThumbBorderFocus = nullptr;
    HPEN hPenThumbBorderDisabled = nullptr;
    HPEN hPenThumbInner = nullptr;

    TrackbarRenderCache() = default;
    ~TrackbarRenderCache() { release(); }
    TrackbarRenderCache(const TrackbarRenderCache&) = delete;
    TrackbarRenderCache& operator=(const TrackbarRenderCache&) = delete;

    bool ensureResources(UINT dpi, bool gdiplusOk, uint64_t themeGen, const nomi::ThemePalette& theme) {
        if (!dpiState.needsRebuild(dpi, gdiplusOk, themeGen)) {
            return true;
        }
        if (gdiplusOk) {
            releaseGdi();
            ensureGpBrush(gpTrackBgBrush, theme.sliderTrack);
            ensureGpBrush(gpTrackFgBrush, theme.sliderActive);
            ensureGpBrush(gpTrackDisabledBrush, theme.disabledBorder);
            ensureGpBrush(gpThumbFocusHaloBrush, toGpColor(theme.focusRing, theme.highContrast ? 120 : 88));
            ensureGpBrush(gpThumbOuterBrush, theme.sliderThumbFill);
            ensureGpBrush(gpThumbInnerBrush, theme.sliderThumbInner);
            ensureGpBrush(gpThumbDisabledBrush, theme.disabledText);
            if (!gpPath) {
                gpPath = std::make_unique<Gdiplus::GraphicsPath>();
            }

            float trackBorderW = std::max(1.0f, scaleDpiF(1.0f, dpi));
            float focusOutlineW = std::max(1.0f, scaleDpiF(theme.highContrast ? 2.0f : 1.25f, dpi));
            float penW = std::max(1.5f, scaleDpiF(1.8f, dpi));
            ensureGpPen(gpTrackBorderPen, theme.sliderTrackBorder, trackBorderW);
            ensureGpPen(gpFocusOutlinePen, toGpColor(theme.focusRing, theme.highContrast ? 255 : 165), focusOutlineW);
            ensureGpPen(gpThumbBorderNormalPen, theme.sliderThumbBorder, penW);
            ensureGpPen(gpThumbBorderHotPen, theme.sliderThumbBorderHot, penW);
            ensureGpPen(gpThumbBorderFocusPen, theme.focusRing, penW);
            ensureGpPen(gpThumbBorderDisabledPen, theme.disabledBorder, penW);

            if (!gpTrackBgBrush || !gpTrackFgBrush || !gpTrackDisabledBrush || !gpTrackBorderPen ||
                !gpFocusOutlinePen || !gpThumbFocusHaloBrush || !gpThumbOuterBrush || !gpThumbInnerBrush ||
                !gpThumbDisabledBrush || !gpThumbBorderNormalPen || !gpThumbBorderHotPen || !gpThumbBorderFocusPen ||
                !gpThumbBorderDisabledPen || !gpPath) {
                return false;
            }
        } else {
            releaseGdiplus();
            replaceGdiBrush(hBrTrack, theme.sliderTrack);
            replaceGdiBrush(hBrActive, theme.sliderActive);
            replaceGdiBrush(hBrDisabled, theme.disabledBorder);
            replaceGdiBrush(hBrThumbOuter, theme.sliderThumbFill);
            replaceGdiBrush(hBrThumbInner, theme.sliderThumbInner);

            int thinW = std::max(1, scaleDpi(1, dpi));
            int borderW = std::max(1, scaleDpi(2, dpi));
            int focusOutlineW = std::max(1, scaleDpi(theme.highContrast ? 2 : 1, dpi));
            replaceGdiPen(hPenTrackBorder, thinW, theme.sliderTrackBorder);
            replaceGdiPen(hPenFocusOutline, focusOutlineW, theme.focusRing);
            replaceGdiPen(hPenThumbFocusHalo, thinW, theme.focusRing);
            replaceGdiPen(hPenThumbBorderNormal, borderW, theme.sliderThumbBorder);
            replaceGdiPen(hPenThumbBorderHot, borderW, theme.sliderThumbBorderHot);
            replaceGdiPen(hPenThumbBorderFocus, borderW, theme.focusRing);
            replaceGdiPen(hPenThumbBorderDisabled, borderW, theme.disabledBorder);
            replaceGdiPen(hPenThumbInner, 1, theme.sliderThumbInner);

            if (!hBrTrack || !hBrActive || !hBrDisabled || !hBrThumbOuter || !hBrThumbInner || !hPenTrackBorder ||
                !hPenFocusOutline || !hPenThumbFocusHalo || !hPenThumbBorderNormal || !hPenThumbBorderHot ||
                !hPenThumbBorderFocus || !hPenThumbBorderDisabled || !hPenThumbInner) {
                return false;
            }
        }

        dpiState.markBuilt(dpi, gdiplusOk, themeGen);
        return true;
    }

    void invalidateForDpi() { dpiState.invalidate(); }

    void releaseGdiplus() {
        gpPath.reset();
        gpThumbBorderDisabledPen.reset();
        gpThumbBorderFocusPen.reset();
        gpThumbBorderHotPen.reset();
        gpThumbBorderNormalPen.reset();
        gpThumbDisabledBrush.reset();
        gpThumbInnerBrush.reset();
        gpThumbOuterBrush.reset();
        gpThumbFocusHaloBrush.reset();
        gpFocusOutlinePen.reset();
        gpTrackBorderPen.reset();
        gpTrackDisabledBrush.reset();
        gpTrackFgBrush.reset();
        gpTrackBgBrush.reset();
    }

    void releaseGdi() {
        releaseGdiObject(hBrTrack);
        releaseGdiObject(hBrActive);
        releaseGdiObject(hBrDisabled);
        releaseGdiObject(hBrThumbOuter);
        releaseGdiObject(hBrThumbInner);
        releaseGdiObject(hPenTrackBorder);
        releaseGdiObject(hPenFocusOutline);
        releaseGdiObject(hPenThumbFocusHalo);
        releaseGdiObject(hPenThumbBorderNormal);
        releaseGdiObject(hPenThumbBorderHot);
        releaseGdiObject(hPenThumbBorderFocus);
        releaseGdiObject(hPenThumbBorderDisabled);
        releaseGdiObject(hPenThumbInner);
    }

    void release() {
        releaseGdiplus();
        releaseGdi();
        dpiState.invalidate();
    }
};

enum class FontKind { Normal, Bold, Small };
enum class ControlThemeKind { None, Explorer, ComboCfd };
enum class ButtonSurface { Window, Card, BannerHeader, BannerBody };

struct ControlMeta {
    HWND hwnd = nullptr;
    FontKind font = FontKind::Normal;
    bool isCombo = false;
    ControlThemeKind themeKind = ControlThemeKind::None;
};

struct AppState {
    HWND hwnd = nullptr;
    HINSTANCE hInst = nullptr;
    UINT dpi = 96;
    bool gdiplusOk = false;
    nomi::ThemePalette theme = nomi::darkNomiPalette();
    uint64_t themeGeneration = 0;

    HICON hIconIdle = nullptr;
    HICON hIconConnected = nullptr;
    HICON hIconMuted = nullptr;
    HICON hIconLowBattery = nullptr;

    HFONT hFont = nullptr;
    HFONT hFontBold = nullptr;
    HFONT hFontSmall = nullptr;
    HBRUSH hBrBg = nullptr;
    HBRUSH hBrCard = nullptr;
    HBRUSH hBrControl = nullptr;
    HBRUSH hBrControlHover = nullptr;
    HBRUSH hBrDisabledBg = nullptr;
    HBRUSH hBrBannerBg = nullptr;
    HBRUSH hBrBannerHeader = nullptr;
    OffscreenBuffer headerGdi;
    OffscreenBuffer headerStaticGdi;
    OffscreenBuffer sensorGdi;
    OffscreenBuffer bannerGdi;
    HeaderRenderCache headerCache;
    SensorRenderCache sensorCache;
    TrackbarRenderCache trackbarCache;

    NOTIFYICONDATAW nid{};
    bool trayAdded = false;
    bool uiVisible = true;
    bool quitting = false;
    nomi::UiTimerPolicy uiTimer;
    nomi::HeaderDirtyTracker headerDirty;
    nomi::SensorDirtyTracker sensorDirty;
    nomi::SensorLiveSnapshot lastSensorLive;
    bool lastSensorStreamSent = false;
    nomi::SensorPollGate sensorPollGate;
    uint64_t headerStatusRevision = 0;
    bool hasSyncedHeaderStatus = false;
    nomi::EngineStatus lastSyncedHeaderStatus;

    nomi::NomiEngine engine;
    nomi::StitchTelemetryUploader telemetryUploader;
    bool showDevTelemetry = false;
    std::wstring configPath;
    nomi::AppConfig config;
    bool configDirty = false;
    std::wstring activeOutputId;
    std::wstring activeLoopbackId;
    std::wstring activeMonitorDeviceId;
    std::wstring activeBtMac;
    uint64_t activeBtAddr = 0;

    std::vector<nomi::AudioDeviceInfo> outputs;
    std::vector<nomi::AudioDeviceInfo> loopbacks;
    std::vector<nomi::BtDeviceInfo> btDevices;
    std::vector<nomi::NetAdapterInfo> netAdapters;
    std::vector<std::wstring> bindComboIps;
    bool outputHasPlaceholder = false;
    uint64_t latestRequestedDeviceGen = 0;
    uint64_t lastAppliedDeviceGen = 0;
    bool lastAppliedVbCableFound = false;
    bool engineStarted = false;

    nomi::EngineStatus lastStatus;
    nomi::TrayAlertPolicy alertPolicy;
    nomi::TrayIconState trayIconState = nomi::TrayIconState::Idle;
    std::wstring trayTooltip;
    std::wstring lastConnectedTransport;
    std::wstring lastBtnConnectText;
    std::wstring lastBtnMuteText;
    int lastBtnMuteEnabled = -1;

    std::wstring validationHint;
    ULONGLONG validationHintUntilMs = 0;
    nomi::HotkeyRegistrationState muteHotkeyState;
    nomi::HotkeyBinding pendingMuteHotkey;
    std::wstring activeMuteHotkey;

    float animPhase = 0.0f;
    float smoothMic = 0.0f;
    float smoothSpk = 0.0f;
    nomi::MicMeterTracker micMeter;

    // Adaptive layout state (96-DPI logical coordinates, scaled to app.dpi)
    bool layoutInitialized = false;
    UINT layoutDpi = 96;
    nomi::ResolvedLanguage layoutLanguage = nomi::ResolvedLanguage::English;
    nomi::LayoutWidthHints layoutWidthHints;
    nomi::ModePref layoutMode = nomi::ModePref::Auto;
    nomi::MainTab activeTab = nomi::MainTab::General;
    nomi::MainTab layoutActiveTab = nomi::MainTab::General;
    int layoutMaxClientH = 0;
    bool layoutShowFeedbackBar = false;
    int scrollY = 0;
    bool layoutDuplexActive = false;
    bool layoutWifiPaired = false;
    bool layoutWifiMismatch = false;
    bool layoutMonitorEnabled = false;
    bool layoutShowTelemetry = false;
    nomi::NoiseSuppressionMode layoutNoiseSuppression = nomi::NoiseSuppressionMode::Off;
    nomi::SensorPanelConfig layoutSensorPanel;
    nomi::SetupBannerState bannerState;
    bool bannerCollapsed = false;
    bool bannerCollapseUserOverride = false;
    bool lastBannerUsbPresent = false;
    bool lastBannerWatchAppInstalling = false;
    std::wstring lastBannerWatchAppError;
    nomi::WindowLayout currentLayout;

    // Persistent in-window status feedback bar
    bool labFeedbackVisible = false;
    nomi::LabFeedbackTone labFeedbackTone = nomi::LabFeedbackTone::None;
    std::wstring labFeedbackText;

    // Controls metadata (for font & DPI updates)
    std::vector<ControlMeta> controls;

    // Fixed top tab bar buttons
    HWND btnTabGeneral = nullptr, btnTabWatchLab = nullptr;

    // Watch Lab embedded panel controls
    HWND chkLabDoorSentinel = nullptr;
    HWND lblLabDoorAction = nullptr, cbLabDoorAction = nullptr;
    HWND lblLabDoorSens = nullptr, btnLabDoorSensLow = nullptr, btnLabDoorSensMed = nullptr,
         btnLabDoorSensHigh = nullptr;
    HWND btnLabDoorUpload = nullptr, btnLabDoorReset = nullptr, btnLabDoorDryRun = nullptr;
    HWND lblLabDoorHint = nullptr;
    HWND chkLabRoomEq = nullptr, btnLabTestAlert = nullptr;
    HWND btnFeedbackClose = nullptr;
    std::optional<nomi::WatchLabAvailability> lastWatchLabAvail;
    std::wstring lastLabDoorHintText;

    // Setup banner buttons
    HWND btnSetupToggle = nullptr, btnSetupRecheck = nullptr, btnSetupVbCable = nullptr, btnSetupVbRepair = nullptr,
         btnSetupSoundSettings = nullptr, btnSetupAdb = nullptr, btnSetupWifi = nullptr, btnSetupInstallApk = nullptr,
         btnSetupBtSettings = nullptr;
    int lastBtnSetupInstallEnabled = -1;
    std::wstring lastBtnSetupInstallText;
    bool vbCableRepairInProgress = false;
    int lastBtnSetupVbRepairEnabled = -1;
    std::wstring lastBtnSetupVbRepairText;

    // Inline Room Auto-EQ controls (Sensor Telemetry card)
    HWND btnRoomEqCal = nullptr, btnRoomEqCancel = nullptr, btnRoomEqReset = nullptr;
    bool roomCalBusy = false;
    nomi::StrId roomCalStatusId = nomi::StrId::Count;
    bool roomCalStatusIsError = false;
    bool roomCalStatusIsSuccess = false;
    uint32_t roomCalUiRev = 0;
    int lastBtnRoomEqCalEnabled = -1;
    int lastBtnRoomEqResetEnabled = -1;

    // Mode controls
    HWND lblModeTitle = nullptr;
    HWND lblLanguage = nullptr, cbLanguage = nullptr;
    HWND rbAuto = nullptr, rbUsb = nullptr, rbWifi = nullptr, rbWifiMic = nullptr, rbBt = nullptr;

    // USB controls
    HWND lblUsb = nullptr, cbUsb = nullptr;
    std::vector<nomi::UsbDeviceInfo> usbDevices;
    std::vector<std::wstring> usbComboSerials;

    // Bluetooth controls
    HWND lblBt = nullptr, cbBt = nullptr;

    // Wi-Fi settings controls
    HWND lblWifiIp = nullptr, edWifiIp = nullptr;
    HWND lblWifiPort = nullptr, edWifiPort = nullptr;
    HWND btnWifiApply = nullptr;
    HWND lblWifiBind = nullptr, cbWifiBind = nullptr;
    HWND lblWifiPair = nullptr, lblWifiPairStatus = nullptr;
    HWND btnWifiRotateKey = nullptr, btnWifiUnpair = nullptr;
    HWND btnWifiMismatchUsb = nullptr;
    HWND edWifiPairCode = nullptr, btnWifiPairRefresh = nullptr, btnWifiPairConfirm = nullptr;
    std::wstring pendingWifiPairingCodeDisplay;
    std::wstring inFlightWifiPairingCodeDisplay;
    uint64_t pendingWifiKeyOpRequestId = 0;
    uint64_t lastHandledWifiKeyOpRequestId = 0;
    std::wstring lastWifiPairStatusText;
    bool lastWifiPairPendingHighlight = false;
    int lastBtnWifiRotateEnabled = -1;
    int lastBtnWifiUnpairEnabled = -1;
    int lastBtnWifiPairConfirmEnabled = -1;
    int lastBtnWifiPairRefreshEnabled = -1;
    int lastEdWifiPairCodeEnabled = -1;
    std::wstring lastBtnWifiRotateText;
    std::wstring lastBtnWifiUnpairText;
    nomi::WifiKeyConfirmState wifiKeyConfirm;

    // Audio controls
    HWND lblAudioTitle = nullptr;
    HWND lblOut = nullptr, cbOut = nullptr;
    HWND lblLoop = nullptr, cbLoop = nullptr;
    HWND lblBufferPreset = nullptr, cbBufferPreset = nullptr;
    HWND lblNoiseSupp = nullptr, cbNoiseSupp = nullptr;
    HWND lblNoiseLevel = nullptr, slNoiseLevel = nullptr, lblNoiseLevelVal = nullptr;
    HWND lblMic = nullptr, slMic = nullptr, lblMicVal = nullptr;
    HWND lblSpk = nullptr, slSpk = nullptr, lblSpkVal = nullptr;
    HWND lblMonitorDev = nullptr, cbMonitorDev = nullptr;
    HWND lblMonitorVol = nullptr, slMonitorVol = nullptr, lblMonitorVolVal = nullptr;
    HWND chkEcho = nullptr, chkAutostart = nullptr, chkMonitor = nullptr, chkPresenceWake = nullptr,
         chkTelemetry = nullptr;
    HWND lblMuteHotkey = nullptr, hkMute = nullptr, btnMuteHotkeyApply = nullptr, btnMuteHotkeyClear = nullptr;
    int lastBtnMuteHotkeyApplyEnabled = -1;
    int lastBtnMuteHotkeyClearEnabled = -1;
    HWND btnConnect = nullptr, btnMute = nullptr, btnRefresh = nullptr, btnExportDiag = nullptr, btnTray = nullptr;
    HPOWERNOTIFY hDisplayPowerNotify = nullptr;
    nomi::PresenceWakePolicy presenceWakePolicy;
    nomi::DoorSentinelPolicy doorSentinelPolicy;
    bool doorMusicBusy = false;
    nomi::DeskAlertPipeServer deskAlertServer;
};

void executeDoorSentinelSystemAction(nomi::DoorSentinelDecision decision, bool dryRun = false) {
    if (!nomi::shouldExecuteDoorSentinelSystemAction(decision, dryRun)) {
        return;
    }
    if (decision == nomi::DoorSentinelDecision::TriggerMediaPlayPause) {
        INPUT inputs[2]{};
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wVk = VK_MEDIA_PLAY_PAUSE;
        inputs[1].type = INPUT_KEYBOARD;
        inputs[1].ki.wVk = VK_MEDIA_PLAY_PAUSE;
        inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, inputs, sizeof(INPUT));
    } else if (decision == nomi::DoorSentinelDecision::TriggerBossKeyMinimizeAll) {
        // Standard Win+D minimize-all boss key
        INPUT inputs[4]{};
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wVk = VK_LWIN;
        inputs[1].type = INPUT_KEYBOARD;
        inputs[1].ki.wVk = 'D';
        inputs[2].type = INPUT_KEYBOARD;
        inputs[2].ki.wVk = 'D';
        inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
        inputs[3].type = INPUT_KEYBOARD;
        inputs[3].ki.wVk = VK_LWIN;
        inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, inputs, sizeof(INPUT));
    }
}

void wakeWindowsDisplay() {
    // One-shot (non-continuous) pulse preserves the user's Windows power-saving screen-off timeout.
    SetThreadExecutionState(ES_DISPLAY_REQUIRED);
    INPUT inputs[2]{};
    inputs[0].type = INPUT_MOUSE;
    inputs[0].mi.dwFlags = MOUSEEVENTF_MOVE;
    inputs[0].mi.dx = 1;
    inputs[0].mi.dy = 0;
    inputs[1].type = INPUT_MOUSE;
    inputs[1].mi.dwFlags = MOUSEEVENTF_MOVE;
    inputs[1].mi.dx = -1;
    inputs[1].mi.dy = 0;
    SendInput(2, inputs, sizeof(INPUT));
}

AppState* g_app = nullptr;

void applyControlTheme(HWND ctl, ControlThemeKind themeKind, bool highContrast) {
    if (!ctl) return;
    if (themeKind == ControlThemeKind::Explorer) {
        SetWindowTheme(ctl, highContrast ? nullptr : L"DarkMode_Explorer", nullptr);
    } else if (themeKind == ControlThemeKind::ComboCfd) {
        SetWindowTheme(ctl, highContrast ? nullptr : L"DarkMode_CFD", nullptr);
    }
}

void applyControlThemes(const AppState& app) {
    for (const auto& meta : app.controls) {
        applyControlTheme(meta.hwnd, meta.themeKind, app.theme.highContrast);
    }
}

void rebuildThemeBrushes(AppState& app) {
    HBRUSH nextBg = CreateSolidBrush(static_cast<COLORREF>(app.theme.bg));
    if (nextBg) {
        if (app.hwnd) {
            SetClassLongPtrW(app.hwnd, GCLP_HBRBACKGROUND, reinterpret_cast<LONG_PTR>(nextBg));
        }
        if (app.hBrBg) DeleteObject(app.hBrBg);
        app.hBrBg = nextBg;
    }
    replaceGdiBrush(app.hBrCard, app.theme.card);
    replaceGdiBrush(app.hBrControl, app.theme.control);
    replaceGdiBrush(app.hBrControlHover, app.theme.controlHover);
    replaceGdiBrush(app.hBrDisabledBg, app.theme.disabledBg);
    replaceGdiBrush(app.hBrBannerBg, app.theme.bannerBg);
    replaceGdiBrush(app.hBrBannerHeader, app.theme.bannerHeader);
}

void releaseThemeBrushes(AppState& app) {
    releaseGdiObject(app.hBrBg);
    releaseGdiObject(app.hBrCard);
    releaseGdiObject(app.hBrControl);
    releaseGdiObject(app.hBrControlHover);
    releaseGdiObject(app.hBrDisabledBg);
    releaseGdiObject(app.hBrBannerBg);
    releaseGdiObject(app.hBrBannerHeader);
}

void refreshTheme(AppState& app, bool force = false) {
    const bool hc = isSystemHighContrastEnabled();
    const nomi::ThemePalette next = nomi::resolveThemePalette(hc, querySystemThemeColors());
    if (!force && next == app.theme) {
        return;
    }

    const bool hcChanged = (app.theme.highContrast != next.highContrast);
    app.theme = next;
    ++app.themeGeneration;

    rebuildThemeBrushes(app);
    app.headerCache.invalidateForDpi();
    app.sensorCache.invalidateForDpi();
    app.trackbarCache.invalidateForDpi();
    app.headerDirty.reset();
    app.sensorDirty.reset();

    if (hcChanged || force) {
        setAppDarkMode(!app.theme.highContrast, false);
        if (app.hwnd) {
            applyWindowDarkMode(app.hwnd, !app.theme.highContrast);
        }
        applyControlThemes(app);
    }

    if (app.hwnd) {
        SetWindowPos(app.hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        RedrawWindow(app.hwnd, nullptr, nullptr,
                     RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME | RDW_UPDATENOW);
    }
}

// Programmatic 4-state NOMI 32x32 ARGB icon (zero Pillow / zero .ico file!)
HICON createNomiIcon(nomi::TrayIconState state = nomi::TrayIconState::Idle) {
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
    if (!hColor || !px) {
        if (hColor) DeleteObject(hColor);
        if (hMask) DeleteObject(hMask);
        return LoadIconW(nullptr, IDI_APPLICATION);
    }

    uint32_t ringCol = 0xFFEAF4FF;
    uint32_t eyeCol = 0xFFFFFFFF;
    bool closedEyes = false;
    switch (state) {
    case nomi::TrayIconState::Idle:
        ringCol = 0xFFEAF4FF; // Monochrome NOMI halo
        eyeCol = 0xFFFFFFFF;
        break;
    case nomi::TrayIconState::Connected:
        ringCol = 0xFF60E098; // Active green halo
        eyeCol = 0xFFFFFFFF;
        break;
    case nomi::TrayIconState::Muted:
        ringCol = 0xFF69707D; // Muted gray halo
        eyeCol = 0xFF9AA4B4;
        closedEyes = true;
        break;
    case nomi::TrayIconState::LowBattery:
        ringCol = 0xFFF0B050; // Low-battery amber halo
        eyeCol = 0xFFFFE4B5;
        break;
    }

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            float dx = (x + 0.5f) - 16.0f;
            float dy = (y + 0.5f) - 16.0f;
            float r = std::sqrt(dx * dx + dy * dy);
            uint32_t col = 0x00000000;
            if (r <= 15.0f) {
                col = 0xFF0B0D10; // Deep OLED black circle
                if (r >= 12.2f && r <= 14.3f) {
                    col = ringCol;
                }
                bool leftEye = closedEyes ? (std::fabs(dx + 4.5f) <= 2.6f && std::fabs(dy + 0.5f) <= 1.1f)
                                          : (std::fabs(dx + 4.5f) <= 1.8f && std::fabs(dy + 0.5f) <= 3.6f);
                bool rightEye = closedEyes ? (std::fabs(dx - 4.5f) <= 2.6f && std::fabs(dy + 0.5f) <= 1.1f)
                                           : (std::fabs(dx - 4.5f) <= 1.8f && std::fabs(dy + 0.5f) <= 3.6f);
                if (leftEye || rightEye) {
                    col = eyeCol;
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

HICON trayIconHandleForState(const AppState& app, nomi::TrayIconState state) {
    switch (state) {
    case nomi::TrayIconState::Connected:
        return app.hIconConnected ? app.hIconConnected : app.hIconIdle;
    case nomi::TrayIconState::Muted:
        return app.hIconMuted ? app.hIconMuted : app.hIconIdle;
    case nomi::TrayIconState::LowBattery:
        return app.hIconLowBattery ? app.hIconLowBattery : app.hIconIdle;
    case nomi::TrayIconState::Idle:
    default:
        return app.hIconIdle;
    }
}

bool isAutostartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hKey) !=
        ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, len = 0;
    bool exists = (RegQueryValueExW(hKey, L"NomiWatchMic", nullptr, &type, nullptr, &len) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return exists;
}

void setAutostartEnabled(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_WRITE, &hKey) !=
        ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        wchar_t exePath[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
            std::wstring val = L"\"" + std::wstring(exePath) + L"\" --minimized";
            RegSetValueExW(hKey, L"NomiWatchMic", 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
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

void applyWifiConfigToEngine(AppState& app) {
    app.engine.setWifiConfig(nomi::wideAsciiToString(app.config.wifiManualIp), app.config.wifiUplinkPort,
                             nomi::wideAsciiToString(app.config.wifiBindIp));
}

void applyConfigToEngine(AppState& app) {
    app.engine.setMode(app.config.mode);
    app.engine.setBufferPreset(app.config.bufferPreset);
    app.engine.setMicGain(app.config.micGain);
    app.engine.setSpeakerGain(app.config.speakerGain);
    app.engine.setMonitorGain(app.config.monitorGain);
    app.engine.setNoiseSuppression(app.config.noiseSuppression);
    app.engine.setRnnoiseStrength(app.config.rnnoiseStrength);
    app.engine.setLegacyGateThreshold(app.config.legacyGateThreshold);
    app.engine.setEchoInterlock(app.config.echoInterlock);
    app.engine.setRoomEqConfig(app.config.roomEqEnabled, app.config.roomEqGainsDb);
    app.doorSentinelPolicy.setEnabled(app.config.doorSentinel);
    app.doorSentinelPolicy.setAction(app.config.doorSentinelAction);
    app.engine.setDoorSentinelConfig(app.config.doorSentinel, app.config.doorSentinelSensitivity);
    applyWifiConfigToEngine(app);
}

void applyUiTimerAction(AppState& app, const nomi::UiTimerAction& action) {
    if (!app.hwnd) return;
    if (action.killTimer) {
        KillTimer(app.hwnd, TIMER_UI);
    }
    if (action.startTimer) {
        SetTimer(app.hwnd, TIMER_UI, nomi::kUiTimerIntervalMs, nullptr);
    }
}

nomi::HeaderVisualKey currentHeaderVisualKey(const AppState& app, uint64_t nowMs) {
    const int trackWidthPx = std::max(0, scaleDpi(app.currentLayout.clientWidth - 190 - 28, app.dpi));
    const bool hintActive = !app.validationHint.empty() && nowMs < app.validationHintUntilMs;
    return nomi::computeHeaderVisualKey(
        app.lastStatus.connected, app.lastStatus.muted, app.smoothMic, app.smoothSpk, app.animPhase, trackWidthPx,
        app.currentLayout.showSpeakerMeter, hintActive, app.headerStatusRevision, app.micMeter.displayFraction(),
        app.micMeter.peakHoldFraction(), app.micMeter.isClipFlashActive(nowMs), app.theme.highContrast);
}

void invalidateHeaderArea(AppState& app) {
    if (!app.hwnd || !app.uiTimer.shouldRepaintHeader(IsIconic(app.hwnd) != FALSE)) return;
    app.headerCache.backbufferValid = false;
    app.headerDirty.recordPainted(currentHeaderVisualKey(app, GetTickCount64()));
    RECT rc{};
    GetClientRect(app.hwnd, &rc);
    rc.bottom = scaleDpi(app.currentLayout.headerHeight + 4, app.dpi);
    InvalidateRect(app.hwnd, &rc, FALSE);
}

void invalidateHeaderHaloArea(AppState& app, const nomi::HeaderVisualKey& key) {
    if (!app.hwnd || !app.uiTimer.shouldRepaintHeader(IsIconic(app.hwnd) != FALSE)) return;
    if (!app.headerCache.backbufferValid) {
        invalidateHeaderArea(app);
        return;
    }
    RECT rc{};
    GetClientRect(app.hwnd, &rc);
    const int w = rc.right - rc.left;
    const int h = scaleDpi(app.currentLayout.headerHeight, app.dpi);
    const nomi::PixelRect halo = nomi::computeHeaderHaloRectPx(w, h, app.dpi, app.currentLayout.showSpeakerMeter);
    if (halo.empty()) {
        invalidateHeaderArea(app);
        return;
    }
    app.headerDirty.recordPainted(key);
    RECT haloRc{static_cast<LONG>(halo.left), static_cast<LONG>(halo.top), static_cast<LONG>(halo.right),
                static_cast<LONG>(halo.bottom)};
    InvalidateRect(app.hwnd, &haloRc, FALSE);
}

nomi::StrId roomCalibrationFailureToStrId(nomi::RoomCalibrationFailure failure) {
    switch (failure) {
    case nomi::RoomCalibrationFailure::NotUsb:
        return nomi::StrId::RoomEqHintUsbRequired;
    case nomi::RoomCalibrationFailure::WatchMuted:
        return nomi::StrId::RoomEqErrWatchMuted;
    case nomi::RoomCalibrationFailure::WatchSpeakerMuted:
        return nomi::StrId::RoomEqErrWatchSpeakerMuted;
    case nomi::RoomCalibrationFailure::Timeout:
        return nomi::StrId::RoomEqErrTimeout;
    case nomi::RoomCalibrationFailure::LowSnr:
        return nomi::StrId::RoomEqErrLowSnr;
    case nomi::RoomCalibrationFailure::Canceled:
        return nomi::StrId::RoomEqErrCanceled;
    case nomi::RoomCalibrationFailure::SendFailed:
        return nomi::StrId::RoomEqErrSendFailed;
    case nomi::RoomCalibrationFailure::AlreadyRunning:
        return nomi::StrId::RoomEqErrAlreadyRunning;
    case nomi::RoomCalibrationFailure::None:
    default:
        return nomi::StrId::RoomEqStatusCalibrated;
    }
}

bool hasNonFlatRoomEqGains(const std::array<float, nomi::RoomEqBank::kNumBands>& gains) {
    return std::any_of(gains.begin(), gains.end(), [](float g) { return std::fabs(g) >= 0.05f; });
}

nomi::SensorPanelConfig currentSensorPanelConfig(const AppState& app) {
    nomi::SensorPanelConfig cfg{};
    cfg.showLight = app.config.presenceWake;
    cfg.showBaro = app.config.doorSentinel;
    cfg.showRoomEq = app.config.roomEqEnabled || app.roomCalBusy || (app.roomCalStatusId != nomi::StrId::Count) ||
                     app.lastStatus.connected;
    return cfg;
}

void syncSensorLiveStreamState(AppState& app) {
    const bool visible = !app.quitting && app.uiVisible && app.hwnd && (IsIconic(app.hwnd) == FALSE);
    const bool wantLive =
        visible && (app.activeTab == nomi::MainTab::WatchLab) && (app.config.presenceWake || app.config.doorSentinel);
    if (!app.lastStatus.connected) {
        app.lastSensorStreamSent = false;
        app.engine.setSensorLiveStreamEnabled(wantLive);
        return;
    }
    if (wantLive != app.lastSensorStreamSent) {
        app.lastSensorStreamSent = wantLive;
        app.engine.setSensorLiveStreamEnabled(wantLive);
        if (!wantLive) {
            app.lastSensorLive = nomi::SensorLiveSnapshot{};
            app.sensorPollGate.reset();
        }
    }
}

void invalidateSensorPanelArea(AppState& app) {
    if (!app.hwnd || !app.currentLayout.showSensorPanel || app.currentLayout.activeTab != nomi::MainTab::WatchLab ||
        !app.uiTimer.shouldRepaintHeader(IsIconic(app.hwnd) != FALSE)) {
        return;
    }
    const nomi::UiRect& sr = app.currentLayout.sensorPanelRect;
    const int topPx = std::max(scaleDpi(app.currentLayout.viewportTop, app.dpi), scaleDpi(sr.y - app.scrollY, app.dpi));
    const int botPx =
        std::min(scaleDpi(app.currentLayout.viewportBottom, app.dpi), scaleDpi(sr.y + sr.h - app.scrollY, app.dpi));
    if (botPx <= topPx) {
        return;
    }
    RECT rc{scaleDpi(sr.x, app.dpi), topPx, scaleDpi(sr.x + sr.w, app.dpi), botPx};
    InvalidateRect(app.hwnd, &rc, FALSE);
}

void invalidateBottomFooterArea(AppState& app) {
    if (!app.hwnd || !app.uiVisible || IsIconic(app.hwnd)) {
        return;
    }
    RECT rc{};
    GetClientRect(app.hwnd, &rc);
    rc.top = scaleDpi(app.currentLayout.footerTop, app.dpi);
    if (rc.bottom > rc.top) {
        InvalidateRect(app.hwnd, &rc, TRUE);
    }
}

nomi::WatchLabAvailability currentWatchLabAvailability(const AppState& app) {
    nomi::WatchLabAvailabilityInput in{};
    in.doorSentinelEnabled = app.config.doorSentinel;
    in.hasOnlineUsbTarget =
        !nomi::resolveApkInstallTarget(app.lastStatus.usbDevices, nomi::wideToUtf8(app.config.usbSerial)).empty();
    in.doorMusicBusy = app.doorMusicBusy;
    in.connected = app.lastStatus.connected;
    in.activeTransport = app.lastStatus.activeTransport;
    in.muted = app.lastStatus.muted;
    in.roomCalBusy = app.roomCalBusy;
    in.roomEqEnabled = app.config.roomEqEnabled;
    in.hasNonFlatRoomEq = hasNonFlatRoomEqGains(app.config.roomEqGainsDb);
    return nomi::computeWatchLabAvailability(in);
}

void setValidationHint(AppState& app, const std::wstring& hint) {
    app.validationHint = hint;
    app.validationHintUntilMs = hint.empty() ? 0 : (GetTickCount64() + 6000ULL);
    ++app.headerStatusRevision;
    invalidateHeaderArea(app);
}

void applyMuteHotkeyFromUi(AppState& app);
void clearMuteHotkeyFromUi(AppState& app);

nomi::HotkeyBinding activeMuteHotkeyBinding(const AppState& app) {
    return app.muteHotkeyState.registered ? app.muteHotkeyState.binding : nomi::HotkeyBinding{};
}

void syncHotkeyActionButtons(AppState& app) {
    const nomi::HotkeyBinding active = activeMuteHotkeyBinding(app);
    const bool isDirty = (app.pendingMuteHotkey != active);
    if (app.btnMuteHotkeyApply) {
        const int wantApplyEnabled = isDirty ? 1 : 0;
        if (app.lastBtnMuteHotkeyApplyEnabled != wantApplyEnabled) {
            app.lastBtnMuteHotkeyApplyEnabled = wantApplyEnabled;
            EnableWindow(app.btnMuteHotkeyApply, isDirty ? TRUE : FALSE);
        }
    }
    if (app.btnMuteHotkeyClear) {
        const bool canClear =
            !active.isDisabled() || !app.pendingMuteHotkey.isDisabled() || !app.config.muteHotkey.empty();
        const int wantClearEnabled = canClear ? 1 : 0;
        if (app.lastBtnMuteHotkeyClearEnabled != wantClearEnabled) {
            app.lastBtnMuteHotkeyClearEnabled = wantClearEnabled;
            EnableWindow(app.btnMuteHotkeyClear, canClear ? TRUE : FALSE);
        }
    }
}

void syncVbCableRepairButton(AppState& app) {
    if (!app.btnSetupVbRepair) return;
    const int wantEnabled = app.vbCableRepairInProgress ? 0 : 1;
    if (app.lastBtnSetupVbRepairEnabled != wantEnabled) {
        app.lastBtnSetupVbRepairEnabled = wantEnabled;
        EnableWindow(app.btnSetupVbRepair, app.vbCableRepairInProgress ? FALSE : TRUE);
    }
    const std::wstring wantText = nomi::tr(app.vbCableRepairInProgress ? nomi::StrId::BannerVbRepairBtnRepairing
                                                                       : nomi::StrId::BannerVbRepairBtn);
    if (app.lastBtnSetupVbRepairText != wantText) {
        app.lastBtnSetupVbRepairText = wantText;
        SetWindowTextW(app.btnSetupVbRepair, wantText.c_str());
    }
}

void syncHotkeyControlFromBinding(AppState& app, const nomi::HotkeyBinding& binding) {
    app.pendingMuteHotkey = binding;
    if (app.hkMute) {
        const std::wstring text = binding.isDisabled() ? L"" : nomi::formatHotkeyBinding(binding);
        SetWindowTextW(app.hkMute, text.c_str());
    }
    syncHotkeyActionButtons(app);
}

uint32_t readCurrentHotkeyModifiers() {
    uint32_t mods = 0u;
    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) mods |= nomi::kHotkeyModCtrl;
    if ((GetKeyState(VK_MENU) & 0x8000) != 0) mods |= nomi::kHotkeyModAlt;
    if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) mods |= nomi::kHotkeyModShift;
    if ((GetKeyState(VK_LWIN) & 0x8000) != 0 || (GetKeyState(VK_RWIN) & 0x8000) != 0) mods |= nomi::kHotkeyModWin;
    return mods;
}

LRESULT CALLBACK hotkeyEditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass,
                                        DWORD_PTR dwRefData) {
    auto* app = reinterpret_cast<AppState*>(dwRefData);

    switch (msg) {
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, hotkeyEditSubclassProc, uIdSubclass);
        break;

    case WM_GETDLGCODE: {
        if (lParam != 0) {
            const auto* keyMsg = reinterpret_cast<const MSG*>(lParam);
            if ((keyMsg->message == WM_KEYDOWN || keyMsg->message == WM_SYSKEYDOWN) && keyMsg->wParam == VK_TAB) {
                return 0;
            }
        }
        return DLGC_WANTALLKEYS;
    }

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        if (!app) break;
        nomi::HotkeyBinding captured;
        const auto action =
            nomi::classifyHotkeyCaptureKey(static_cast<uint32_t>(wParam), readCurrentHotkeyModifiers(), captured);
        switch (action) {
        case nomi::HotkeyCaptureAction::PassThrough:
            break;
        case nomi::HotkeyCaptureAction::IgnoreModifier:
        case nomi::HotkeyCaptureAction::UnsupportedKey:
            return 0;
        case nomi::HotkeyCaptureAction::Cancel: {
            nomi::HotkeyBinding currentBinding;
            nomi::parseHotkeyString(app->config.muteHotkey, currentBinding);
            syncHotkeyControlFromBinding(*app, currentBinding);
            setValidationHint(*app, L"");
            return 0;
        }
        case nomi::HotkeyCaptureAction::Clear:
            clearMuteHotkeyFromUi(*app);
            return 0;
        case nomi::HotkeyCaptureAction::Commit:
            applyMuteHotkeyFromUi(*app);
            return 0;
        case nomi::HotkeyCaptureAction::InvalidNeedsModifier:
            setValidationHint(*app, nomi::tr(nomi::StrId::HintHotkeyNeedModifier));
            return 0;
        case nomi::HotkeyCaptureAction::Accept:
            syncHotkeyControlFromBinding(*app, captured);
            if (captured != activeMuteHotkeyBinding(*app)) {
                setValidationHint(*app, nomi::tr(nomi::StrId::HintHotkeyPendingApply));
            } else {
                setValidationHint(*app, L"");
            }
            return 0;
        }
        break;
    }

    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_SYSKEYUP:
    case WM_PASTE:
    case WM_CUT:
    case WM_CLEAR:
    case WM_CONTEXTMENU:
        return 0;
    }

    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void unregisterMuteHotkey(AppState& app) {
    if (app.hwnd && app.muteHotkeyState.registered) {
        UnregisterHotKey(app.hwnd, HOTKEY_ID_MUTE);
    }
    app.muteHotkeyState = nomi::HotkeyRegistrationState{};
    app.activeMuteHotkey.clear();
}

bool applyMuteHotkeyBinding(AppState& app, const nomi::HotkeyBinding& binding, bool saveToConfig, bool showFeedback) {
    DWORD registerErr = 0;
    auto doRegister = [&](const nomi::HotkeyBinding& target) -> bool {
        const UINT fsModifiers = static_cast<UINT>(target.modifiers) | MOD_NOREPEAT;
        if (app.hwnd && RegisterHotKey(app.hwnd, HOTKEY_ID_MUTE, fsModifiers, static_cast<UINT>(target.vk))) {
            return true;
        }
        if (target == binding) {
            registerErr = GetLastError();
        }
        return false;
    };
    auto doUnregister = [&]() {
        if (app.hwnd) {
            UnregisterHotKey(app.hwnd, HOTKEY_ID_MUTE);
        }
    };

    const nomi::HotkeyApplyStatus status =
        nomi::applyHotkeyBindingTransaction(app.muteHotkeyState, binding, doRegister, doUnregister);

    if (status == nomi::HotkeyApplyStatus::InvalidBinding) {
        syncHotkeyActionButtons(app);
        if (showFeedback) {
            setValidationHint(app, nomi::tr(nomi::StrId::HintHotkeyNeedModifier));
        }
        return false;
    }

    if (status == nomi::HotkeyApplyStatus::Disabled) {
        app.activeMuteHotkey.clear();
        app.config.muteHotkey.clear();
        syncHotkeyControlFromBinding(app, nomi::HotkeyBinding{});
        if (saveToConfig) {
            saveConfig(app);
        }
        if (showFeedback) {
            setValidationHint(app, nomi::tr(nomi::StrId::HintHotkeyDisabled));
        }
        return true;
    }

    const std::wstring formatted = nomi::formatHotkeyBinding(binding);
    if (status == nomi::HotkeyApplyStatus::Registered || status == nomi::HotkeyApplyStatus::AlreadyActive) {
        app.activeMuteHotkey = formatted;
        app.config.muteHotkey = formatted;
        syncHotkeyControlFromBinding(app, binding);
        if (saveToConfig) {
            saveConfig(app);
        }
        if (showFeedback) {
            setValidationHint(app, std::wstring(nomi::tr(nomi::StrId::HintHotkeyEnabledPrefix)) + formatted + L")");
        }
        return true;
    }

    if (status == nomi::HotkeyApplyStatus::RegisterFailedRestored) {
        app.activeMuteHotkey = nomi::formatHotkeyBinding(app.muteHotkeyState.binding);
        syncHotkeyControlFromBinding(app, app.muteHotkeyState.binding);
    } else {
        app.activeMuteHotkey.clear();
        if (saveToConfig) {
            nomi::HotkeyBinding configured;
            nomi::parseHotkeyString(app.config.muteHotkey, configured);
            syncHotkeyControlFromBinding(app, configured);
        }
    }

    const nomi::StrId suffixId = (registerErr == ERROR_HOTKEY_ALREADY_REGISTERED)
                                     ? nomi::StrId::HintHotkeyConflictSuffix
                                     : nomi::StrId::HintHotkeyRegFailedSuffix;
    syncHotkeyActionButtons(app);
    setValidationHint(app,
                      std::wstring(nomi::tr(nomi::StrId::HintHotkeyConflictPrefix)) + formatted + nomi::tr(suffixId));
    return false;
}

void applyMuteHotkeyFromConfig(AppState& app) {
    nomi::HotkeyBinding binding;
    if (!nomi::parseHotkeyString(app.config.muteHotkey, binding)) {
        nomi::parseHotkeyString(nomi::kDefaultMuteHotkey, binding);
        app.config.muteHotkey = nomi::kDefaultMuteHotkey;
    }
    syncHotkeyControlFromBinding(app, binding);
    if (!binding.isDisabled()) {
        applyMuteHotkeyBinding(app, binding, /*saveToConfig=*/false, /*showFeedback=*/false);
    }
}

void applyMuteHotkeyFromUi(AppState& app) {
    applyMuteHotkeyBinding(app, app.pendingMuteHotkey, /*saveToConfig=*/true, /*showFeedback=*/true);
}

void clearMuteHotkeyFromUi(AppState& app) {
    applyMuteHotkeyBinding(app, nomi::HotkeyBinding{}, /*saveToConfig=*/true, /*showFeedback=*/true);
}

void applyManualWifiSettingsFromUi(AppState& app) {
    wchar_t ipBuf[128]{};
    wchar_t portBuf[32]{};
    GetWindowTextW(app.edWifiIp, ipBuf, static_cast<int>(std::size(ipBuf)));
    GetWindowTextW(app.edWifiPort, portBuf, static_cast<int>(std::size(portBuf)));

    std::wstring parsedIp;
    if (!nomi::parseOptionalIpv4(ipBuf, parsedIp)) {
        setValidationHint(app, nomi::tr(nomi::StrId::HintInvalidIpv4));
        return;
    }

    uint16_t parsedPort = nomi::UDP_UPLINK_PORT;
    if (!nomi::parseWifiPort(portBuf, nomi::UDP_UPLINK_PORT, parsedPort)) {
        setValidationHint(app, nomi::tr(nomi::StrId::HintInvalidPort));
        return;
    }

    int selBind = static_cast<int>(SendMessageW(app.cbWifiBind, CB_GETCURSEL, 0, 0));
    std::wstring selectedBindIp = (selBind >= 0 && static_cast<size_t>(selBind) < app.bindComboIps.size())
                                      ? app.bindComboIps[selBind]
                                      : app.config.wifiBindIp;

    app.config.wifiManualIp = parsedIp;
    app.config.wifiUplinkPort = parsedPort;
    app.config.wifiBindIp = selectedBindIp;

    SetWindowTextW(app.edWifiIp, parsedIp.c_str());
    SetWindowTextW(app.edWifiPort, std::to_wstring(parsedPort).c_str());
    setValidationHint(app, nomi::formatWifiAppliedHint(parsedIp, parsedPort));

    applyWifiConfigToEngine(app);
    saveConfig(app);
}

void clearPendingWifiPairingCode(AppState& app) {
    if (!app.pendingWifiPairingCodeDisplay.empty()) {
        nomi::crypto_detail::secureZero(app.pendingWifiPairingCodeDisplay.data(),
                                        app.pendingWifiPairingCodeDisplay.size() * sizeof(wchar_t));
        app.pendingWifiPairingCodeDisplay.clear();
    }
}

void clearInFlightWifiPairingCode(AppState& app) {
    if (!app.inFlightWifiPairingCodeDisplay.empty()) {
        nomi::crypto_detail::secureZero(app.inFlightWifiPairingCodeDisplay.data(),
                                        app.inFlightWifiPairingCodeDisplay.size() * sizeof(wchar_t));
        app.inFlightWifiPairingCodeDisplay.clear();
    }
}

bool isWifiKeyOpBusy(const AppState& app) {
    return app.lastStatus.wifiKeyOp.inFlight || app.pendingWifiKeyOpRequestId != 0;
}

bool generateRandomWifiPairingCodeDisplay(std::wstring& outDisplay) {
    return nomi::generateRandomWifiPairingCodeDisplayWithRng(nomi::crypto_detail::fillRandomBytes, outDisplay);
}

bool ensureWifiPairingCodePopulated(AppState& app, bool forceRegenerate) {
    if (!app.edWifiPairCode) return false;
    if (!forceRegenerate && GetWindowTextLengthW(app.edWifiPairCode) > 0) {
        return true;
    }
    std::wstring codeDisplay;
    if (!generateRandomWifiPairingCodeDisplay(codeDisplay)) {
        if (forceRegenerate) {
            SetWindowTextW(app.edWifiPairCode, L"");
        }
        setValidationHint(app, nomi::tr(nomi::StrId::HintPairCodeGenFailed));
        return false;
    }
    SetWindowTextW(app.edWifiPairCode, codeDisplay.c_str());
    nomi::crypto_detail::secureZero(codeDisplay.data(), codeDisplay.size() * sizeof(wchar_t));
    return true;
}

void applyWifiPairingCodeFromUi(AppState& app) {
    if (!app.edWifiPairCode || isWifiKeyOpBusy(app)) return;
    wchar_t codeBuf[64]{};
    GetWindowTextW(app.edWifiPairCode, codeBuf, static_cast<int>(std::size(codeBuf)));

    std::string normalized;
    bool valid = nomi::normalizeWifiPairingCodeInput(codeBuf, normalized);
    nomi::crypto_detail::secureZero(codeBuf, sizeof(codeBuf));
    if (!valid) {
        setValidationHint(app, nomi::tr(nomi::StrId::HintEnter6Digits));
        SetFocus(app.edWifiPairCode);
        return;
    }

    std::wstring formattedDisplay = nomi::formatWifiPairingCodeDisplay(normalized);
    const uint64_t reqId = app.engine.setWifiPairingCode(normalized);
    nomi::crypto_detail::secureZero(normalized.data(), normalized.size());
    if (reqId == 0) {
        if (!formattedDisplay.empty()) {
            nomi::crypto_detail::secureZero(formattedDisplay.data(), formattedDisplay.size() * sizeof(wchar_t));
        }
        return;
    }

    clearInFlightWifiPairingCode(app);
    app.inFlightWifiPairingCodeDisplay = std::move(formattedDisplay);
    app.pendingWifiKeyOpRequestId = reqId;
    app.wifiKeyConfirm.disarm();
}

void syncNoiseLevelControl(AppState& app) {
    if (app.lblNoiseLevel) {
        SetWindowTextW(app.lblNoiseLevel, nomi::noiseLevelLabel(app.config.noiseSuppression));
    }
    if (!app.slNoiseLevel || !app.lblNoiseLevelVal) {
        return;
    }
    if (app.config.noiseSuppression == nomi::NoiseSuppressionMode::LegacyGate) {
        int pos = nomi::legacyGateThresholdToSliderPos(app.config.legacyGateThreshold);
        app.config.legacyGateThreshold = nomi::sliderPosToLegacyGateThreshold(pos);
        SendMessageW(app.slNoiseLevel, TBM_SETRANGE, TRUE,
                     MAKELPARAM(nomi::kLegacyGateSliderMin, nomi::kLegacyGateSliderMax));
        SendMessageW(app.slNoiseLevel, TBM_SETPOS, TRUE, pos);
        SetWindowTextW(app.lblNoiseLevelVal,
                       nomi::formatLegacyGateThresholdValue(app.config.legacyGateThreshold).c_str());
    } else {
        int pos = nomi::rnnoiseStrengthToSliderPos(app.config.rnnoiseStrength);
        app.config.rnnoiseStrength = nomi::sliderPosToRnnoiseStrength(pos);
        SendMessageW(app.slNoiseLevel, TBM_SETRANGE, TRUE,
                     MAKELPARAM(nomi::kRnnoiseStrengthSliderMin, nomi::kRnnoiseStrengthSliderMax));
        SendMessageW(app.slNoiseLevel, TBM_SETPOS, TRUE, pos);
        wchar_t buf[16]{};
        swprintf_s(buf, L"%d%%", pos);
        SetWindowTextW(app.lblNoiseLevelVal, buf);
    }
    InvalidateRect(app.slNoiseLevel, nullptr, FALSE);
}

void handleNoiseLevelSliderScroll(AppState& app, UINT scrollCode) {
    if (!app.slNoiseLevel || !app.lblNoiseLevelVal) {
        return;
    }
    int pos = static_cast<int>(SendMessageW(app.slNoiseLevel, TBM_GETPOS, 0, 0));
    if (app.config.noiseSuppression == nomi::NoiseSuppressionMode::LegacyGate) {
        float threshold = nomi::sliderPosToLegacyGateThreshold(pos);
        app.config.legacyGateThreshold = threshold;
        app.configDirty = true;
        app.engine.setLegacyGateThreshold(threshold);
        SetWindowTextW(app.lblNoiseLevelVal, nomi::formatLegacyGateThresholdValue(threshold).c_str());
    } else if (app.config.noiseSuppression == nomi::NoiseSuppressionMode::Rnnoise) {
        int clampedPos = std::clamp(pos, nomi::kRnnoiseStrengthSliderMin, nomi::kRnnoiseStrengthSliderMax);
        float strength = nomi::sliderPosToRnnoiseStrength(clampedPos);
        app.config.rnnoiseStrength = strength;
        app.configDirty = true;
        app.engine.setRnnoiseStrength(strength);
        wchar_t buf[16]{};
        swprintf_s(buf, L"%d%%", clampedPos);
        SetWindowTextW(app.lblNoiseLevelVal, buf);
    }
    if (scrollCode == TB_ENDTRACK) {
        saveConfig(app);
    }
}

void handleGainSliderScroll(AppState& app, HWND slider, HWND valueLabel, UINT scrollCode, float& configGain,
                            void (nomi::NomiEngine::*setEngineGain)(float)) {
    int pos = static_cast<int>(SendMessageW(slider, TBM_GETPOS, 0, 0));
    float val = pos / 10.0f;
    configGain = val;
    app.configDirty = true;
    (app.engine.*setEngineGain)(val);
    wchar_t buf[16];
    swprintf_s(buf, L"%.1fx", val);
    SetWindowTextW(valueLabel, buf);
    if (scrollCode == TB_ENDTRACK) {
        saveConfig(app);
    }
}

void handleMonitorSliderScroll(AppState& app, UINT scrollCode) {
    int pos = static_cast<int>(SendMessageW(app.slMonitorVol, TBM_GETPOS, 0, 0));
    float val = nomi::monitorSliderPosToGain(pos);
    int clampedPos = nomi::monitorGainToSliderPos(val);
    app.config.monitorGain = val;
    app.configDirty = true;
    app.engine.setMonitorGain(val);
    wchar_t buf[16]{};
    swprintf_s(buf, L"%d%%", clampedPos);
    SetWindowTextW(app.lblMonitorVolVal, buf);
    if (scrollCode == TB_ENDTRACK) {
        saveConfig(app);
    }
}

void showFirstTrayNotice(AppState& app) {
    if (!app.trayAdded || app.config.trayNoticeShown) return;
    NOTIFYICONDATAW info = app.nid;
    info.uFlags = NIF_INFO;
    info.dwInfoFlags = NIIF_INFO;
    copyWideTrunc(info.szInfoTitle, nomi::tr(nomi::StrId::TrayNoticeMinimizedTitle));
    copyWideTrunc(info.szInfo, nomi::tr(nomi::StrId::TrayNoticeMinimizedBody));
    Shell_NotifyIconW(NIM_MODIFY, &info);
    app.config.trayNoticeShown = true;
    saveConfig(app);
}

void showTrayBalloon(const AppState& app, const wchar_t* title, const wchar_t* body, DWORD infoFlags) {
    if (!app.trayAdded) return;
    NOTIFYICONDATAW info = app.nid;
    info.uFlags = NIF_INFO;
    info.dwInfoFlags = infoFlags;
    copyWideTrunc(info.szInfoTitle, title);
    copyWideTrunc(info.szInfo, body);
    Shell_NotifyIconW(NIM_MODIFY, &info);
}

void showTrayWarningBalloon(const AppState& app, const wchar_t* title, const wchar_t* body) {
    showTrayBalloon(app, title, body, NIIF_WARNING);
}

void syncTrayVisuals(AppState& app, const nomi::EngineStatus& st, nomi::TrayIconState iconState) {
    if (!app.trayAdded) return;
    std::wstring nextTip = nomi::formatTrayTooltip(st);
    bool iconChanged = (iconState != app.trayIconState);
    bool tipChanged = (nextTip != app.trayTooltip);
    if (!iconChanged && !tipChanged) return;

    app.trayIconState = iconState;
    app.trayTooltip = nextTip;
    app.nid.hIcon = trayIconHandleForState(app, iconState);
    copyWideTrunc(app.nid.szTip, app.trayTooltip.c_str());

    NOTIFYICONDATAW upd = app.nid;
    upd.uFlags = 0;
    if (iconChanged) upd.uFlags |= NIF_ICON;
    if (tipChanged) upd.uFlags |= NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &upd);
}

void flashWindowOnDisconnect(AppState& app) {
    if (!app.config.flashOnDisconnect || !app.hwnd) return;
    // Only flash when the main window is visible and not already active in foreground
    if (!IsWindowVisible(app.hwnd) || GetForegroundWindow() == app.hwnd) return;
    FLASHWINFO fwi{};
    fwi.cbSize = sizeof(fwi);
    fwi.hwnd = app.hwnd;
    fwi.dwFlags = FLASHW_ALL;
    fwi.uCount = 5;
    fwi.dwTimeout = 0;
    FlashWindowEx(&fwi);
}

bool copyTextToClipboard(HWND hwnd, const std::wstring& text) {
    if (!OpenClipboard(hwnd)) return false;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) {
        CloseClipboard();
        return false;
    }
    void* dst = GlobalLock(hMem);
    if (!dst) {
        GlobalFree(hMem);
        CloseClipboard();
        return false;
    }
    std::memcpy(dst, text.c_str(), bytes);
    GlobalUnlock(hMem);
    if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
        GlobalFree(hMem);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

std::wstring findDeviceNameById(const std::vector<nomi::AudioDeviceInfo>& devices, const std::wstring& id) {
    if (id.empty()) return nomi::tr(nomi::StrId::DiagDevicePausedNone);
    auto it = std::find_if(devices.begin(), devices.end(), [&](const nomi::AudioDeviceInfo& d) { return d.id == id; });
    return (it != devices.end()) ? it->name : nomi::tr(nomi::StrId::DiagDeviceUnknown);
}

void exportDiagnosticsReport(AppState& app) {
    nomi::EngineStatus st = app.engine.getStatus();
    nomi::DiagReportContext ctx;
    ctx.mode = app.config.mode;
    ctx.vbcableFound = st.vbcableFound;
    ctx.vbCableHealth = st.vbCableHealth;
    ctx.outputDeviceName = findDeviceNameById(app.outputs, app.activeOutputId);
    ctx.loopbackDeviceName = app.activeLoopbackId.empty() ? nomi::tr(nomi::StrId::DiagDeviceSystemDefault)
                                                          : findDeviceNameById(app.loopbacks, app.activeLoopbackId);
    ctx.connected = st.connected;
    ctx.transport = st.transport;
    ctx.detail = st.detail;
    ctx.diagnosticDetail = st.diagnosticDetail;
    ctx.lastErrorCode = st.errorCode;
    ctx.lastErrorSummary = st.errorSummary;

    std::wstring report = nomi::formatDiagnosticReport(ctx, app.engine.getDiagnosticEvents());
    bool copied = copyTextToClipboard(app.hwnd, report);

    std::wstring outPath = nomi::getConfigDir() + L"\\micwatch_diagnostics.txt";
    bool saved = false;
    std::string utf8 = nomi::wideToUtf8(report);
    HANDLE hFile = CreateFileW(outPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        saved = WriteFile(hFile, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr) != 0 &&
                written == static_cast<DWORD>(utf8.size());
        CloseHandle(hFile);
    }

    std::wstring msg;
    if (copied && saved) {
        msg = std::wstring(nomi::tr(nomi::StrId::DiagCopiedAndSavedPrefix)) + outPath;
    } else if (copied) {
        msg = nomi::tr(nomi::StrId::DiagCopiedOnly);
    } else if (saved) {
        msg = std::wstring(nomi::tr(nomi::StrId::DiagSavedOnlyPrefix)) + outPath;
    } else {
        msg = nomi::tr(nomi::StrId::DiagExportFailed);
    }

    if (app.uiVisible) {
        MessageBoxW(app.hwnd, msg.c_str(), nomi::tr(nomi::StrId::DiagReportTitle),
                    MB_OK | ((copied || saved) ? MB_ICONINFORMATION : MB_ICONWARNING));
    } else if (app.trayAdded) {
        NOTIFYICONDATAW info = app.nid;
        info.uFlags = NIF_INFO;
        info.dwInfoFlags = (copied || saved) ? NIIF_INFO : NIIF_WARNING;
        copyWideTrunc(info.szInfoTitle, nomi::tr(nomi::StrId::DiagReportTitle));
        copyWideTrunc(info.szInfo, msg.c_str());
        Shell_NotifyIconW(NIM_MODIFY, &info);
    }
}

void disableLocalMonitor(AppState& app) {
    if (app.chkMonitor) {
        SendMessageW(app.chkMonitor, BM_SETCHECK, BST_UNCHECKED, 0);
    }
    app.engine.setLocalMonitor(false);
}

void createFontsForDpi(UINT dpi, HFONT& outNormal, HFONT& outBold, HFONT& outSmall) {
    outNormal =
        CreateFontW(-scaleDpi(14, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    outBold =
        CreateFontW(-scaleDpi(15, dpi), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    outSmall =
        CreateFontW(-scaleDpi(12, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
}

void updateControlFontsForDpi(AppState& app, UINT dpi) {
    HFONT newFont = nullptr;
    HFONT newFontBold = nullptr;
    HFONT newFontSmall = nullptr;
    createFontsForDpi(dpi, newFont, newFontBold, newFontSmall);

    HFONT oldFont = app.hFont;
    HFONT oldFontBold = app.hFontBold;
    HFONT oldFontSmall = app.hFontSmall;

    if (newFont) app.hFont = newFont;
    if (newFontBold) app.hFontBold = newFontBold;
    if (newFontSmall) app.hFontSmall = newFontSmall;

    for (const auto& meta : app.controls) {
        if (!meta.hwnd) continue;
        HFONT f = app.hFont;
        if (meta.font == FontKind::Bold)
            f = app.hFontBold;
        else if (meta.font == FontKind::Small)
            f = app.hFontSmall;
        SendMessageW(meta.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(f), FALSE);
        if (meta.isCombo) {
            SendMessageW(meta.hwnd, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), scaleDpi(20, dpi));
            SendMessageW(meta.hwnd, CB_SETITEMHEIGHT, 0, scaleDpi(24, dpi));
        }
    }

    if (oldFont && oldFont != app.hFont) DeleteObject(oldFont);
    if (oldFontBold && oldFontBold != app.hFontBold) DeleteObject(oldFontBold);
    if (oldFontSmall && oldFontSmall != app.hFontSmall) DeleteObject(oldFontSmall);
}

HWND getActiveModeRadio(const AppState& app) {
    switch (app.config.mode) {
    case nomi::ModePref::Auto:
        return app.rbAuto;
    case nomi::ModePref::Usb:
        return app.rbUsb;
    case nomi::ModePref::Wifi:
        return app.rbWifi;
    case nomi::ModePref::WifiMic:
        return app.rbWifiMic;
    case nomi::ModePref::Bluetooth:
        return app.rbBt;
    }
    return app.rbAuto;
}

bool isWindowOrChildFocused(HWND target, HWND focused) {
    return target != nullptr && focused != nullptr && (focused == target || IsChild(target, focused));
}

bool isLocalMonitorChecked(const AppState& app) {
    return app.chkMonitor != nullptr && (SendMessageW(app.chkMonitor, BM_GETCHECK, 0, 0) == BST_CHECKED);
}

RECT getMonitorWorkArea(HWND hwnd, const RECT* suggestedRect = nullptr) {
    RECT workArea{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    HMONITOR hMon = nullptr;
    if (suggestedRect) {
        hMon = MonitorFromRect(suggestedRect, MONITOR_DEFAULTTONEAREST);
    } else if (hwnd) {
        hMon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    }
    if (!hMon) {
        hMon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    }
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (hMon && GetMonitorInfoW(hMon, &mi)) {
        workArea = mi.rcWork;
    }
    return workArea;
}

nomi::LayoutWidthHints measureLayoutWidthHints(const AppState& app) {
    nomi::LayoutWidthHints hints;
    const UINT dpi = std::max<UINT>(96, app.dpi);
    HWND dcWnd = app.hwnd;
    HDC hdc = GetDC(dcWnd);
    if (!hdc && dcWnd != nullptr) {
        dcWnd = nullptr;
        hdc = GetDC(nullptr);
    }
    if (!hdc) {
        return hints;
    }

    auto measureLogicalTextW = [&](HFONT font, const wchar_t* text) -> int {
        if (!font || !text || !*text) return 0;
        HGDIOBJ prev = SelectObject(hdc, font);
        RECT rc{};
        DrawTextW(hdc, text, -1, &rc, DT_SINGLELINE | DT_CALCRECT);
        if (prev && prev != HGDI_ERROR) SelectObject(hdc, prev);
        const int physW = std::max(0, static_cast<int>(rc.right - rc.left));
        return (physW * 96 + static_cast<int>(dpi) - 1) / static_cast<int>(dpi);
    };

    auto radioOrCheckW = [&](nomi::StrId id) -> int {
        const int textW = measureLogicalTextW(app.hFont, nomi::tr(id));
        return (textW > 0) ? (textW + 28) : 0;
    };
    auto smallBtnW = [&](nomi::StrId id) -> int {
        const int textW = measureLogicalTextW(app.hFontSmall, nomi::tr(id));
        return (textW > 0) ? (textW + 18) : 0;
    };

    hints.rbAutoW = radioOrCheckW(nomi::StrId::ModeAuto);
    hints.rbUsbW = radioOrCheckW(nomi::StrId::ModeUsb);
    hints.rbWifiW = radioOrCheckW(nomi::StrId::ModeWifi);
    hints.rbWifiMicW = radioOrCheckW(nomi::StrId::ModeWifiMic);
    hints.rbBtW = radioOrCheckW(nomi::StrId::ModeBt);

    hints.btnSetupSoundSettingsW = smallBtnW(nomi::StrId::BannerSoundSettingsBtn);
    hints.btnSetupVbRepairW = smallBtnW(nomi::StrId::BannerVbRepairBtn);
    hints.btnSetupBtSettingsW = smallBtnW(nomi::StrId::BannerBtSettingsBtn);

    hints.chkEchoW = radioOrCheckW(nomi::StrId::ChkEchoInterlock);
    hints.chkAutostartW = radioOrCheckW(nomi::StrId::ChkAutostart);
    hints.chkMonitorW = radioOrCheckW(nomi::StrId::ChkLocalMonitor);

    ReleaseDC(dcWnd, hdc);
    return hints;
}

void updateScrollBar(AppState& app) {
    if (!app.hwnd) return;
    const auto& lo = app.currentLayout;
    if (!lo.needsVScroll) {
        ShowScrollBar(app.hwnd, SB_VERT, FALSE);
        return;
    }
    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = std::max(0, lo.contentHeight - 1);
    si.nPage = static_cast<UINT>(std::max(1, lo.viewportHeight));
    si.nPos = app.scrollY;
    SetScrollInfo(app.hwnd, SB_VERT, &si, TRUE);
    ShowScrollBar(app.hwnd, SB_VERT, TRUE);
}

void repositionViewportControls(AppState& app) {
    if (!app.hwnd) return;
    const auto& layout = app.currentLayout;
    const UINT dpi = app.dpi;
    const bool isGeneral = (layout.activeTab == nomi::MainTab::General);
    const bool isLab = (layout.activeTab == nomi::MainTab::WatchLab);
    const int vpTop = layout.viewportTop;
    const int vpBot = layout.viewportBottom;

    HDWP hdwp = BeginDeferWindowPos(84);
    auto placeFixed = [&](HWND ctl, const nomi::UiRect& r, bool show) {
        if (!ctl) return;
        SetWindowRgn(ctl, nullptr, FALSE);
        const UINT flags =
            SWP_NOZORDER | SWP_NOACTIVATE | (show ? SWP_SHOWWINDOW : (SWP_NOMOVE | SWP_NOSIZE | SWP_HIDEWINDOW));
        const int sx = scaleDpi(r.x, dpi);
        const int sy = scaleDpi(r.y, dpi);
        const int sw = scaleDpi(r.w, dpi);
        const int sh = scaleDpi(r.h, dpi);
        if (hdwp) {
            HDWP next = DeferWindowPos(hdwp, ctl, nullptr, sx, sy, sw, sh, flags);
            if (next) {
                hdwp = next;
                return;
            }
            hdwp = nullptr;
        }
        SetWindowPos(ctl, nullptr, sx, sy, sw, sh, flags);
    };

    auto placeScrollable = [&](HWND ctl, const nomi::UiRect& r, bool show, bool isCombo = false) {
        if (!ctl) return;
        if (!show || r.w <= 0 || r.h <= 0) {
            SetWindowRgn(ctl, nullptr, FALSE);
            const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_HIDEWINDOW;
            if (hdwp) {
                HDWP next = DeferWindowPos(hdwp, ctl, nullptr, 0, 0, 0, 0, flags);
                if (next) {
                    hdwp = next;
                    return;
                }
                hdwp = nullptr;
            }
            SetWindowPos(ctl, nullptr, 0, 0, 0, 0, flags);
            return;
        }

        const int visualH = isCombo ? nomi::kComboVisualHeight : r.h;
        const int screenY = r.y - app.scrollY;
        const int screenBot = screenY + visualH;
        if (screenBot <= vpTop || screenY >= vpBot) {
            SetWindowRgn(ctl, nullptr, FALSE);
            const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_HIDEWINDOW;
            if (hdwp) {
                HDWP next = DeferWindowPos(hdwp, ctl, nullptr, 0, 0, 0, 0, flags);
                if (next) {
                    hdwp = next;
                    return;
                }
                hdwp = nullptr;
            }
            SetWindowPos(ctl, nullptr, 0, 0, 0, 0, flags);
            return;
        }

        const int sx = scaleDpi(r.x, dpi);
        const int sy = scaleDpi(screenY, dpi);
        const int sw = scaleDpi(r.w, dpi);
        const int sh = scaleDpi(r.h, dpi);
        const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW;
        if (hdwp) {
            HDWP next = DeferWindowPos(hdwp, ctl, nullptr, sx, sy, sw, sh, flags);
            if (next) {
                hdwp = next;
            } else {
                hdwp = nullptr;
                SetWindowPos(ctl, nullptr, sx, sy, sw, sh, flags);
            }
        } else {
            SetWindowPos(ctl, nullptr, sx, sy, sw, sh, flags);
        }

        const bool clipTop = (screenY < vpTop);
        const bool clipBot = (screenBot > vpBot);
        if (clipTop || clipBot) {
            const int rgnTop = clipTop ? scaleDpi(vpTop - screenY, dpi) : 0;
            const int rgnBot = clipBot ? scaleDpi(vpBot - screenY, dpi) : scaleDpi(visualH, dpi);
            HRGN rgn = CreateRectRgn(0, std::max(0, rgnTop), sw + 2, std::max(rgnTop + 1, rgnBot));
            SetWindowRgn(ctl, rgn, TRUE);
        } else {
            SetWindowRgn(ctl, nullptr, FALSE);
        }
    };

    // Fixed top tab bar
    placeFixed(app.btnTabGeneral, layout.btnTabGeneral, true);
    placeFixed(app.btnTabWatchLab, layout.btnTabWatchLab, true);

    // Watch Lab tab controls
    placeScrollable(app.chkLabDoorSentinel, layout.chkLabDoorSentinel, isLab);
    placeScrollable(app.lblLabDoorAction, layout.lblLabDoorAction, isLab);
    placeScrollable(app.cbLabDoorAction, layout.cbLabDoorAction, isLab, true);
    placeScrollable(app.lblLabDoorSens, layout.lblLabDoorSens, isLab);
    placeScrollable(app.btnLabDoorSensLow, layout.btnLabDoorSensLow, isLab);
    placeScrollable(app.btnLabDoorSensMed, layout.btnLabDoorSensMed, isLab);
    placeScrollable(app.btnLabDoorSensHigh, layout.btnLabDoorSensHigh, isLab);
    placeScrollable(app.btnLabDoorUpload, layout.btnLabDoorUpload, isLab);
    placeScrollable(app.btnLabDoorReset, layout.btnLabDoorReset, isLab);
    placeScrollable(app.btnLabDoorDryRun, layout.btnLabDoorDryRun, isLab);
    placeScrollable(app.lblLabDoorHint, layout.lblLabDoorHint, isLab);
    placeScrollable(app.chkLabRoomEq, layout.chkLabRoomEq, isLab);
    placeScrollable(app.btnRoomEqCal, layout.btnRoomEqCal, isLab && layout.sensorPanel.showRoomEq && !app.roomCalBusy);
    placeScrollable(app.btnRoomEqCancel, layout.btnRoomEqCancel,
                    isLab && layout.sensorPanel.showRoomEq && app.roomCalBusy);
    placeScrollable(app.btnRoomEqReset, layout.btnRoomEqReset, isLab && layout.sensorPanel.showRoomEq);
    placeScrollable(app.btnLabTestAlert, layout.btnLabTestAlert, isLab);

    // General tab controls
    placeScrollable(app.btnSetupToggle, layout.btnSetupToggle, isGeneral && layout.showBanner);
    placeScrollable(app.btnSetupRecheck, layout.btnSetupRecheck, isGeneral && layout.showBanner);
    placeScrollable(app.btnSetupVbCable, layout.btnSetupVbCable, isGeneral && layout.showBannerVbCable);
    placeScrollable(app.btnSetupVbRepair, layout.btnSetupVbRepair, isGeneral && layout.showBannerVbRepair);
    placeScrollable(app.btnSetupSoundSettings, layout.btnSetupSoundSettings,
                    isGeneral && layout.showBannerSoundSettings);
    placeScrollable(app.btnSetupAdb, layout.btnSetupAdb, isGeneral && layout.showBannerAdb);
    placeScrollable(app.btnSetupWifi, layout.btnSetupWifi, isGeneral && layout.showBannerAdb);
    placeScrollable(app.btnSetupInstallApk, layout.btnSetupInstallApk, isGeneral && layout.showBannerWatchApp);
    placeScrollable(app.btnSetupBtSettings, layout.btnSetupBtSettings, isGeneral && layout.showBannerBtPairing);

    placeScrollable(app.lblModeTitle, layout.lblModeTitle, isGeneral);
    placeScrollable(app.lblLanguage, layout.lblLanguage, isGeneral);
    placeScrollable(app.cbLanguage, layout.cbLanguage, isGeneral, true);
    placeScrollable(app.rbAuto, layout.rbAuto, isGeneral);
    placeScrollable(app.rbUsb, layout.rbUsb, isGeneral);
    placeScrollable(app.rbWifi, layout.rbWifi, isGeneral);
    placeScrollable(app.rbWifiMic, layout.rbWifiMic, isGeneral);
    placeScrollable(app.rbBt, layout.rbBt, isGeneral);

    placeScrollable(app.lblUsb, layout.lblUsb, isGeneral && layout.showUsb);
    placeScrollable(app.cbUsb, layout.cbUsb, isGeneral && layout.showUsb, true);

    placeScrollable(app.lblBt, layout.lblBt, isGeneral && layout.showBt);
    placeScrollable(app.cbBt, layout.cbBt, isGeneral && layout.showBt, true);

    placeScrollable(app.lblWifiIp, layout.lblWifiIp, isGeneral && layout.showWifi);
    placeScrollable(app.edWifiIp, layout.edWifiIp, isGeneral && layout.showWifi);
    placeScrollable(app.lblWifiPort, layout.lblWifiPort, isGeneral && layout.showWifi);
    placeScrollable(app.edWifiPort, layout.edWifiPort, isGeneral && layout.showWifi);
    placeScrollable(app.btnWifiApply, layout.btnWifiApply, isGeneral && layout.showWifi);
    placeScrollable(app.lblWifiBind, layout.lblWifiBind, isGeneral && layout.showWifi);
    placeScrollable(app.cbWifiBind, layout.cbWifiBind, isGeneral && layout.showWifi, true);
    placeScrollable(app.lblWifiPair, layout.lblWifiPair, isGeneral && layout.showWifi);
    placeScrollable(app.lblWifiPairStatus, layout.lblWifiPairStatus, isGeneral && layout.showWifiPairedControls);
    placeScrollable(app.btnWifiRotateKey, layout.btnWifiRotateKey, isGeneral && layout.showWifiPairedControls);
    placeScrollable(app.btnWifiUnpair, layout.btnWifiUnpair, isGeneral && layout.showWifiPairedControls);
    placeScrollable(app.btnWifiMismatchUsb, layout.btnWifiMismatchUsb, isGeneral && layout.showWifiMismatch);
    placeScrollable(app.edWifiPairCode, layout.edWifiPairCode, isGeneral && layout.showWifiUnpairedControls);
    placeScrollable(app.btnWifiPairRefresh, layout.btnWifiPairRefresh, isGeneral && layout.showWifiUnpairedControls);
    placeScrollable(app.btnWifiPairConfirm, layout.btnWifiPairConfirm, isGeneral && layout.showWifiUnpairedControls);

    placeScrollable(app.lblAudioTitle, layout.lblAudioTitle, isGeneral);
    placeScrollable(app.lblOut, layout.lblOut, isGeneral);
    placeScrollable(app.cbOut, layout.cbOut, isGeneral, true);

    placeScrollable(app.lblLoop, layout.lblLoop, isGeneral && layout.showLoopDevice);
    placeScrollable(app.cbLoop, layout.cbLoop, isGeneral && layout.showLoopDevice, true);

    placeScrollable(app.lblBufferPreset, layout.lblBufferPreset, isGeneral);
    placeScrollable(app.cbBufferPreset, layout.cbBufferPreset, isGeneral, true);

    placeScrollable(app.lblNoiseSupp, layout.lblNoiseSupp, isGeneral);
    placeScrollable(app.cbNoiseSupp, layout.cbNoiseSupp, isGeneral, true);

    placeScrollable(app.lblNoiseLevel, layout.lblNoiseLevel, isGeneral && layout.showNoiseLevel);
    placeScrollable(app.slNoiseLevel, layout.slNoiseLevel, isGeneral && layout.showNoiseLevel);
    placeScrollable(app.lblNoiseLevelVal, layout.lblNoiseLevelVal, isGeneral && layout.showNoiseLevel);

    placeScrollable(app.lblMic, layout.lblMic, isGeneral);
    placeScrollable(app.slMic, layout.slMic, isGeneral);
    placeScrollable(app.lblMicVal, layout.lblMicVal, isGeneral);

    placeScrollable(app.lblSpk, layout.lblSpk, isGeneral && layout.showSpeaker);
    placeScrollable(app.slSpk, layout.slSpk, isGeneral && layout.showSpeaker);
    placeScrollable(app.lblSpkVal, layout.lblSpkVal, isGeneral && layout.showSpeaker);

    placeScrollable(app.lblMonitorDev, layout.lblMonitorDev, isGeneral && layout.showMonitorControls);
    placeScrollable(app.cbMonitorDev, layout.cbMonitorDev, isGeneral && layout.showMonitorControls, true);
    placeScrollable(app.lblMonitorVol, layout.lblMonitorVol, isGeneral && layout.showMonitorControls);
    placeScrollable(app.slMonitorVol, layout.slMonitorVol, isGeneral && layout.showMonitorControls);
    placeScrollable(app.lblMonitorVolVal, layout.lblMonitorVolVal, isGeneral && layout.showMonitorControls);

    placeScrollable(app.chkEcho, layout.chkEcho, isGeneral && layout.showSpeaker);
    placeScrollable(app.chkAutostart, layout.chkAutostart, isGeneral);
    placeScrollable(app.chkMonitor, layout.chkMonitor, isGeneral);
    placeScrollable(app.chkTelemetry, layout.chkTelemetry, isGeneral && layout.showTelemetry);
    placeScrollable(app.chkPresenceWake, layout.chkPresenceWake, isGeneral);

    placeScrollable(app.lblMuteHotkey, layout.lblMuteHotkey, isGeneral);
    placeScrollable(app.hkMute, layout.hkMute, isGeneral);
    placeScrollable(app.btnMuteHotkeyApply, layout.btnMuteHotkeyApply, isGeneral);
    placeScrollable(app.btnMuteHotkeyClear, layout.btnMuteHotkeyClear, isGeneral);

    // Fixed bottom feedback bar close button & 5 core action buttons
    placeFixed(app.btnFeedbackClose, layout.btnFeedbackClose, layout.showFeedbackBar);
    placeFixed(app.btnConnect, layout.btnConnect, true);
    placeFixed(app.btnMute, layout.btnMute, true);
    placeFixed(app.btnRefresh, layout.btnRefresh, true);
    placeFixed(app.btnExportDiag, layout.btnExportDiag, true);
    placeFixed(app.btnTray, layout.btnTray, true);

    if (hdwp) {
        EndDeferWindowPos(hdwp);
    }
}

void setViewportScrollY(AppState& app, int nextScrollY) {
    if (!app.hwnd) return;
    const int clamped = nomi::clampScrollOffset(nextScrollY, app.currentLayout.maxScrollY);
    if (clamped == app.scrollY) {
        return;
    }
    app.scrollY = clamped;
    updateScrollBar(app);
    const bool visible = (IsWindowVisible(app.hwnd) != FALSE);
    if (visible) {
        SendMessageW(app.hwnd, WM_SETREDRAW, FALSE, 0);
    }
    repositionViewportControls(app);
    if (visible) {
        SendMessageW(app.hwnd, WM_SETREDRAW, TRUE, 0);
        RECT rc{};
        GetClientRect(app.hwnd, &rc);
        rc.top = scaleDpi(app.currentLayout.viewportTop, app.dpi);
        rc.bottom = scaleDpi(app.currentLayout.viewportBottom, app.dpi);
        RedrawWindow(app.hwnd, &rc, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }
}

void applyAdaptiveLayout(AppState& app, bool force = false, const RECT* dpiSuggested = nullptr,
                         bool centerInWorkArea = false) {
    if (!app.hwnd) return;
    const bool duplex = app.lastStatus.duplexActive;
    const bool wifiPaired = app.lastStatus.wifiPaired;
    const bool wifiMismatch = app.lastStatus.wifiKeyMismatch;
    const bool monitorEnabled = isLocalMonitorChecked(app);
    const nomi::SensorPanelConfig sensorCfg = currentSensorPanelConfig(app);
    const nomi::ResolvedLanguage activeLang = nomi::getActiveLanguage();
    const bool showFeedbackBar = app.labFeedbackVisible && !app.labFeedbackText.empty();
    const bool dpiChanged = (app.layoutDpi != app.dpi);
    const bool langChanged = (app.layoutLanguage != activeLang);

    if (dpiChanged) {
        updateControlFontsForDpi(app, app.dpi);
    }
    if (!app.layoutInitialized || dpiChanged || langChanged || force) {
        app.layoutWidthHints = measureLayoutWidthHints(app);
    }

    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(app.hwnd, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(app.hwnd, GWL_EXSTYLE));
    const RECT workArea = getMonitorWorkArea(app.hwnd, dpiSuggested);
    RECT ncProbe{0, 0, 100, 100};
    adjustWindowRectForDpi(ncProbe, style & ~static_cast<DWORD>(WS_VSCROLL), exStyle, app.dpi);
    const int nonClientH = (ncProbe.bottom - ncProbe.top) - 100;
    const int maxClientH = nomi::computeMaxClientHeightLogical(workArea.bottom - workArea.top, nonClientH, app.dpi);

    const bool watchAppMissingForBanner =
        app.lastStatus.adbReachable && app.lastStatus.hasOnlineUsbDevice && app.lastStatus.watchAppMissing;
    const bool outputNotDefaultCapture = app.lastStatus.vbCableHealth.needsDefaultCaptureHint();
    const bool btPairingMissing = app.btDevices.empty() && !app.lastStatus.connected;
    const nomi::SetupBannerState expandedBanner = nomi::computeSetupBannerState(
        app.config.mode, app.lastStatus.vbcableFound, app.lastStatus.adbMissing, false,
        app.lastStatus.vbCableHealth.status, watchAppMissingForBanner, outputNotDefaultCapture, btPairingMissing);
    if (!expandedBanner.visible) {
        app.bannerCollapseUserOverride = false;
        app.bannerCollapsed = false;
    } else if (!app.bannerCollapseUserOverride) {
        app.bannerCollapsed = nomi::shouldDefaultBannerCollapsed(
            app.config.mode, duplex, expandedBanner, maxClientH, monitorEnabled, wifiPaired, wifiMismatch, sensorCfg,
            app.showDevTelemetry, app.layoutWidthHints, app.config.noiseSuppression, showFeedbackBar);
    }
    const nomi::SetupBannerState nextBanner = nomi::computeSetupBannerState(
        app.config.mode, app.lastStatus.vbcableFound, app.lastStatus.adbMissing, app.bannerCollapsed,
        app.lastStatus.vbCableHealth.status, watchAppMissingForBanner, outputNotDefaultCapture, btPairingMissing);

    bool usbPresentChanged = nextBanner.needAdb && (app.lastStatus.usbHardwarePresent != app.lastBannerUsbPresent);
    bool watchAppBannerTextChanged =
        nextBanner.needWatchApp && (app.lastStatus.watchAppInstalling != app.lastBannerWatchAppInstalling ||
                                    app.lastStatus.watchAppInstallError != app.lastBannerWatchAppError);

    if (!force && app.layoutInitialized && !dpiChanged && !langChanged && app.layoutMode == app.config.mode &&
        app.layoutActiveTab == app.activeTab && app.layoutMaxClientH == maxClientH &&
        app.layoutShowFeedbackBar == showFeedbackBar && app.layoutDuplexActive == duplex &&
        app.layoutMonitorEnabled == monitorEnabled && app.layoutWifiPaired == wifiPaired &&
        app.layoutWifiMismatch == wifiMismatch && app.layoutShowTelemetry == app.showDevTelemetry &&
        app.layoutNoiseSuppression == app.config.noiseSuppression && app.layoutSensorPanel == sensorCfg &&
        app.bannerState == nextBanner) {
        if ((usbPresentChanged || watchAppBannerTextChanged) && app.activeTab == nomi::MainTab::General &&
            app.uiVisible && !IsIconic(app.hwnd)) {
            app.lastBannerUsbPresent = app.lastStatus.usbHardwarePresent;
            app.lastBannerWatchAppInstalling = app.lastStatus.watchAppInstalling;
            app.lastBannerWatchAppError = app.lastStatus.watchAppInstallError;
            const int bTop = std::max(scaleDpi(app.currentLayout.viewportTop, app.dpi),
                                      scaleDpi(app.currentLayout.bannerTop - app.scrollY, app.dpi));
            const int bBot =
                std::min(scaleDpi(app.currentLayout.viewportBottom, app.dpi),
                         scaleDpi(app.currentLayout.bannerTop + app.currentLayout.bannerHeight - app.scrollY, app.dpi));
            if (bBot > bTop) {
                RECT rBanner{scaleDpi(14, app.dpi), bTop, scaleDpi(nomi::kClientWidth - 14, app.dpi), bBot};
                InvalidateRect(app.hwnd, &rBanner, FALSE);
            }
        }
        return;
    }

    const nomi::WindowLayout layout = nomi::computeWindowLayout(
        app.config.mode, duplex, nextBanner, monitorEnabled, wifiPaired, wifiMismatch, sensorCfg, app.showDevTelemetry,
        app.layoutWidthHints, app.config.noiseSuppression, app.activeTab, maxClientH, showFeedbackBar);
    app.layoutInitialized = true;
    app.layoutDpi = app.dpi;
    app.layoutLanguage = activeLang;
    app.layoutMode = app.config.mode;
    app.layoutActiveTab = app.activeTab;
    app.layoutMaxClientH = maxClientH;
    app.layoutShowFeedbackBar = showFeedbackBar;
    app.layoutDuplexActive = duplex;
    app.layoutWifiPaired = wifiPaired;
    app.layoutWifiMismatch = wifiMismatch;
    app.layoutMonitorEnabled = monitorEnabled;
    app.layoutShowTelemetry = app.showDevTelemetry;
    app.layoutNoiseSuppression = app.config.noiseSuppression;
    app.layoutSensorPanel = sensorCfg;
    app.bannerState = nextBanner;
    app.lastBannerUsbPresent = app.lastStatus.usbHardwarePresent;
    app.lastBannerWatchAppInstalling = app.lastStatus.watchAppInstalling;
    app.lastBannerWatchAppError = app.lastStatus.watchAppInstallError;
    app.currentLayout = layout;
    app.scrollY = nomi::clampScrollOffset(app.scrollY, layout.maxScrollY);
    app.headerCache.backbufferValid = false;
    app.headerDirty.reset();
    app.sensorDirty.reset();

    if (app.btnSetupToggle) {
        SetWindowTextW(app.btnSetupToggle,
                       nomi::tr(layout.bannerCollapsed ? nomi::StrId::BannerExpand : nomi::StrId::BannerCollapse));
    }

    if (app.lblLoop) {
        SetWindowTextW(app.lblLoop, nomi::loopDeviceLabel(true));
    }

    // Move keyboard focus to active tab's first usable control before hiding any focused control
    HWND focused = GetFocus();
    if (focused && IsWindowVisible(app.hwnd)) {
        const bool isGeneral = (layout.activeTab == nomi::MainTab::General);
        const bool isLab = (layout.activeTab == nomi::MainTab::WatchLab);
        bool hidingFocused = false;
        if (!isGeneral) {
            hidingFocused =
                hidingFocused || isWindowOrChildFocused(app.btnSetupToggle, focused) ||
                isWindowOrChildFocused(app.btnSetupRecheck, focused) ||
                isWindowOrChildFocused(app.btnSetupVbCable, focused) ||
                isWindowOrChildFocused(app.btnSetupVbRepair, focused) ||
                isWindowOrChildFocused(app.btnSetupSoundSettings, focused) ||
                isWindowOrChildFocused(app.btnSetupAdb, focused) || isWindowOrChildFocused(app.btnSetupWifi, focused) ||
                isWindowOrChildFocused(app.btnSetupInstallApk, focused) ||
                isWindowOrChildFocused(app.btnSetupBtSettings, focused) ||
                isWindowOrChildFocused(app.cbLanguage, focused) || isWindowOrChildFocused(app.rbAuto, focused) ||
                isWindowOrChildFocused(app.rbUsb, focused) || isWindowOrChildFocused(app.rbWifi, focused) ||
                isWindowOrChildFocused(app.rbWifiMic, focused) || isWindowOrChildFocused(app.rbBt, focused) ||
                isWindowOrChildFocused(app.cbUsb, focused) || isWindowOrChildFocused(app.cbBt, focused) ||
                isWindowOrChildFocused(app.edWifiIp, focused) || isWindowOrChildFocused(app.edWifiPort, focused) ||
                isWindowOrChildFocused(app.btnWifiApply, focused) || isWindowOrChildFocused(app.cbWifiBind, focused) ||
                isWindowOrChildFocused(app.btnWifiRotateKey, focused) ||
                isWindowOrChildFocused(app.btnWifiUnpair, focused) ||
                isWindowOrChildFocused(app.btnWifiMismatchUsb, focused) ||
                isWindowOrChildFocused(app.edWifiPairCode, focused) ||
                isWindowOrChildFocused(app.btnWifiPairRefresh, focused) ||
                isWindowOrChildFocused(app.btnWifiPairConfirm, focused) || isWindowOrChildFocused(app.cbOut, focused) ||
                isWindowOrChildFocused(app.cbLoop, focused) || isWindowOrChildFocused(app.cbBufferPreset, focused) ||
                isWindowOrChildFocused(app.cbNoiseSupp, focused) || isWindowOrChildFocused(app.slNoiseLevel, focused) ||
                isWindowOrChildFocused(app.slMic, focused) || isWindowOrChildFocused(app.slSpk, focused) ||
                isWindowOrChildFocused(app.cbMonitorDev, focused) ||
                isWindowOrChildFocused(app.slMonitorVol, focused) || isWindowOrChildFocused(app.chkEcho, focused) ||
                isWindowOrChildFocused(app.chkAutostart, focused) || isWindowOrChildFocused(app.chkMonitor, focused) ||
                isWindowOrChildFocused(app.chkTelemetry, focused) ||
                isWindowOrChildFocused(app.chkPresenceWake, focused) || isWindowOrChildFocused(app.hkMute, focused) ||
                isWindowOrChildFocused(app.btnMuteHotkeyApply, focused) ||
                isWindowOrChildFocused(app.btnMuteHotkeyClear, focused);
        } else {
            if (!layout.showBanner) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.btnSetupToggle, focused) ||
                                isWindowOrChildFocused(app.btnSetupRecheck, focused);
            }
            if (!layout.showBannerVbCable) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.btnSetupVbCable, focused);
            }
            if (!layout.showBannerVbRepair) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.btnSetupVbRepair, focused);
            }
            if (!layout.showBannerSoundSettings) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.btnSetupSoundSettings, focused);
            }
            if (!layout.showBannerAdb) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.btnSetupAdb, focused) ||
                                isWindowOrChildFocused(app.btnSetupWifi, focused);
            }
            if (!layout.showBannerWatchApp) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.btnSetupInstallApk, focused);
            }
            if (!layout.showBannerBtPairing) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.btnSetupBtSettings, focused);
            }
            if (!layout.showUsb) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.cbUsb, focused) ||
                                isWindowOrChildFocused(app.lblUsb, focused);
            }
            if (!layout.showBt) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.cbBt, focused) ||
                                isWindowOrChildFocused(app.lblBt, focused);
            }
            if (!layout.showWifi) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.edWifiIp, focused) ||
                                isWindowOrChildFocused(app.edWifiPort, focused) ||
                                isWindowOrChildFocused(app.btnWifiApply, focused) ||
                                isWindowOrChildFocused(app.cbWifiBind, focused);
            }
            if (!layout.showWifiPairedControls) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.btnWifiRotateKey, focused) ||
                                isWindowOrChildFocused(app.btnWifiUnpair, focused);
            }
            if (!layout.showWifiMismatch) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.btnWifiMismatchUsb, focused);
            }
            if (!layout.showWifiUnpairedControls) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.edWifiPairCode, focused) ||
                                isWindowOrChildFocused(app.btnWifiPairRefresh, focused) ||
                                isWindowOrChildFocused(app.btnWifiPairConfirm, focused);
            }
            if (!layout.showLoopDevice) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.cbLoop, focused) ||
                                isWindowOrChildFocused(app.lblLoop, focused);
            }
            if (!layout.showSpeaker) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.slSpk, focused) ||
                                isWindowOrChildFocused(app.lblSpk, focused) ||
                                isWindowOrChildFocused(app.lblSpkVal, focused) ||
                                isWindowOrChildFocused(app.chkEcho, focused);
            }
            if (!layout.showMonitorControls) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.cbMonitorDev, focused) ||
                                isWindowOrChildFocused(app.lblMonitorDev, focused) ||
                                isWindowOrChildFocused(app.slMonitorVol, focused) ||
                                isWindowOrChildFocused(app.lblMonitorVol, focused) ||
                                isWindowOrChildFocused(app.lblMonitorVolVal, focused);
            }
            if (!layout.showTelemetry) {
                hidingFocused = hidingFocused || isWindowOrChildFocused(app.chkTelemetry, focused);
            }
        }
        if (!isLab) {
            hidingFocused = hidingFocused || isWindowOrChildFocused(app.chkLabDoorSentinel, focused) ||
                            isWindowOrChildFocused(app.cbLabDoorAction, focused) ||
                            isWindowOrChildFocused(app.btnLabDoorSensLow, focused) ||
                            isWindowOrChildFocused(app.btnLabDoorSensMed, focused) ||
                            isWindowOrChildFocused(app.btnLabDoorSensHigh, focused) ||
                            isWindowOrChildFocused(app.btnLabDoorUpload, focused) ||
                            isWindowOrChildFocused(app.btnLabDoorReset, focused) ||
                            isWindowOrChildFocused(app.btnLabDoorDryRun, focused) ||
                            isWindowOrChildFocused(app.chkLabRoomEq, focused) ||
                            isWindowOrChildFocused(app.btnRoomEqCal, focused) ||
                            isWindowOrChildFocused(app.btnRoomEqCancel, focused) ||
                            isWindowOrChildFocused(app.btnRoomEqReset, focused) ||
                            isWindowOrChildFocused(app.btnLabTestAlert, focused);
        }
        if (!layout.showFeedbackBar) {
            hidingFocused = hidingFocused || isWindowOrChildFocused(app.btnFeedbackClose, focused);
        }
        if (hidingFocused) {
            HWND target = isLab ? (app.chkLabDoorSentinel ? app.chkLabDoorSentinel : app.btnTabWatchLab)
                                : (getActiveModeRadio(app) ? getActiveModeRadio(app) : app.btnTabGeneral);
            if (target) {
                SetFocus(target);
            }
        }
    }

    const UINT dpi = app.dpi;
    const bool visible = (IsWindowVisible(app.hwnd) != FALSE);
    if (visible) {
        SendMessageW(app.hwnd, WM_SETREDRAW, FALSE, 0);
    }

    if (layout.activeTab == nomi::MainTab::General) {
        if (layout.showWifiUnpairedControls) {
            ensureWifiPairingCodePopulated(app, false);
        } else if (wifiPaired && app.edWifiPairCode && GetWindowTextLengthW(app.edWifiPairCode) > 0) {
            SetWindowTextW(app.edWifiPairCode, L"");
        }
    }

    repositionViewportControls(app);
    updateScrollBar(app);

    RECT wr{0, 0, scaleDpi(layout.clientWidth, dpi), scaleDpi(layout.clientHeight, dpi)};
    adjustWindowRectForDpi(wr, style & ~static_cast<DWORD>(WS_VSCROLL), exStyle, dpi);
    int winW = (wr.right - wr.left) + (layout.needsVScroll ? getVScrollWidthForDpi(dpi) : 0);
    int winH = wr.bottom - wr.top;
    RECT curRc{};
    GetWindowRect(app.hwnd, &curRc);
    const int desiredX = dpiSuggested ? dpiSuggested->left : curRc.left;
    const int desiredY = dpiSuggested ? dpiSuggested->top : curRc.top;
    const nomi::ClampedWindowBounds clamped = nomi::clampWindowRectToWorkArea(
        desiredX, desiredY, winW, winH, workArea.left, workArea.top, workArea.right, workArea.bottom, centerInWorkArea);
    SetWindowPos(app.hwnd, nullptr, clamped.x, clamped.y, clamped.width, clamped.height, SWP_NOZORDER | SWP_NOACTIVATE);

    if (visible) {
        SendMessageW(app.hwnd, WM_SETREDRAW, TRUE, 0);
        RedrawWindow(app.hwnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }
}

void syncWatchLabControls(AppState& app) {
    const nomi::WatchLabAvailability avail = currentWatchLabAvailability(app);

    if (app.chkLabDoorSentinel) {
        const LRESULT want = app.config.doorSentinel ? BST_CHECKED : BST_UNCHECKED;
        if (SendMessageW(app.chkLabDoorSentinel, BM_GETCHECK, 0, 0) != want) {
            SendMessageW(app.chkLabDoorSentinel, BM_SETCHECK, static_cast<WPARAM>(want), 0);
        }
    }
    if (app.cbLabDoorAction) {
        const int wantSel = static_cast<int>(app.config.doorSentinelAction);
        if (SendMessageW(app.cbLabDoorAction, CB_GETCURSEL, 0, 0) != wantSel) {
            SendMessageW(app.cbLabDoorAction, CB_SETCURSEL, static_cast<WPARAM>(wantSel), 0);
        }
    }
    if (app.chkLabRoomEq) {
        const LRESULT want = app.config.roomEqEnabled ? BST_CHECKED : BST_UNCHECKED;
        if (SendMessageW(app.chkLabRoomEq, BM_GETCHECK, 0, 0) != want) {
            SendMessageW(app.chkLabRoomEq, BM_SETCHECK, static_cast<WPARAM>(want), 0);
        }
    }

    if (!app.lastWatchLabAvail || *app.lastWatchLabAvail != avail) {
        app.lastWatchLabAvail = avail;
        if (app.cbLabDoorAction) EnableWindow(app.cbLabDoorAction, avail.doorActionEnabled ? TRUE : FALSE);
        if (app.btnLabDoorSensLow) EnableWindow(app.btnLabDoorSensLow, avail.doorSensitivityEnabled ? TRUE : FALSE);
        if (app.btnLabDoorSensMed) EnableWindow(app.btnLabDoorSensMed, avail.doorSensitivityEnabled ? TRUE : FALSE);
        if (app.btnLabDoorSensHigh) EnableWindow(app.btnLabDoorSensHigh, avail.doorSensitivityEnabled ? TRUE : FALSE);
        if (app.btnLabDoorDryRun) EnableWindow(app.btnLabDoorDryRun, avail.doorDryRunEnabled ? TRUE : FALSE);
        if (app.btnLabDoorUpload) EnableWindow(app.btnLabDoorUpload, avail.doorMusicUploadEnabled ? TRUE : FALSE);
        if (app.btnLabDoorReset) EnableWindow(app.btnLabDoorReset, avail.doorMusicResetEnabled ? TRUE : FALSE);
        if (app.btnLabTestAlert) EnableWindow(app.btnLabTestAlert, avail.testDeskAlertEnabled ? TRUE : FALSE);
        if (app.btnRoomEqCal) {
            const int wantCal = avail.roomEqCalibrateEnabled ? 1 : 0;
            app.lastBtnRoomEqCalEnabled = wantCal;
            EnableWindow(app.btnRoomEqCal, wantCal ? TRUE : FALSE);
        }
        if (app.btnRoomEqReset) {
            const int wantReset = avail.roomEqResetEnabled ? 1 : 0;
            app.lastBtnRoomEqResetEnabled = wantReset;
            EnableWindow(app.btnRoomEqReset, wantReset ? TRUE : FALSE);
        }
    }

    if (app.lblLabDoorHint) {
        std::wstring hint;
        if (avail.doorMusicDisabledReason != nomi::StrId::Count) {
            hint = nomi::tr(avail.doorMusicDisabledReason);
        } else if (!app.config.doorSentinel) {
            hint = nomi::tr(nomi::StrId::LabHintDoorDisabled);
        }
        if (app.lastLabDoorHintText != hint) {
            app.lastLabDoorHintText = hint;
            SetWindowTextW(app.lblLabDoorHint, hint.c_str());
        }
    }
}

void postLabFeedback(AppState& app, nomi::LabFeedbackTone tone, const wchar_t* trayTitle, const std::wstring& body,
                     DWORD balloonFlags = NIIF_INFO) {
    app.labFeedbackVisible = !body.empty();
    app.labFeedbackTone = app.labFeedbackVisible ? tone : nomi::LabFeedbackTone::None;
    app.labFeedbackText = body;

    const bool windowVisible = app.hwnd && app.uiVisible && (IsIconic(app.hwnd) == FALSE);
    if (windowVisible) {
        applyAdaptiveLayout(app);
        invalidateBottomFooterArea(app);
    } else if (trayTitle && !body.empty()) {
        showTrayBalloon(app, trayTitle, body.c_str(), balloonFlags);
    }
}

void switchMainTab(AppState& app, nomi::MainTab tab) {
    if (app.activeTab == tab) {
        return;
    }
    app.activeTab = tab;
    app.scrollY = 0;
    syncWatchLabControls(app);
    applyAdaptiveLayout(app, true);
    syncSensorLiveStreamState(app);
    if (app.btnTabGeneral) InvalidateRect(app.btnTabGeneral, nullptr, FALSE);
    if (app.btnTabWatchLab) InvalidateRect(app.btnTabWatchLab, nullptr, FALSE);
}

void syncWifiKeyActionButtons(AppState& app, ULONGLONG nowMs) {
    app.wifiKeyConfirm.expireIfNeeded(nowMs);
    if (app.btnWifiRotateKey) {
        std::wstring want = app.wifiKeyConfirm.buttonLabel(nomi::WifiKeyConfirmAction::RotateKey, nowMs);
        if (app.lastBtnWifiRotateText != want) {
            app.lastBtnWifiRotateText = want;
            SetWindowTextW(app.btnWifiRotateKey, want.c_str());
            InvalidateRect(app.btnWifiRotateKey, nullptr, FALSE);
        }
    }
    if (app.btnWifiUnpair) {
        std::wstring want = app.wifiKeyConfirm.buttonLabel(nomi::WifiKeyConfirmAction::Unpair, nowMs);
        if (app.lastBtnWifiUnpairText != want) {
            app.lastBtnWifiUnpairText = want;
            SetWindowTextW(app.btnWifiUnpair, want.c_str());
            InvalidateRect(app.btnWifiUnpair, nullptr, FALSE);
        }
    }
}

void populateUsbDeviceCombo(AppState& app, const std::wstring& preferredSerial) {
    if (!app.cbUsb) return;
    SendMessageW(app.cbUsb, CB_RESETCONTENT, 0, 0);
    app.usbComboSerials.clear();
    SendMessageW(app.cbUsb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::ComboUsbAuto)));
    app.usbComboSerials.push_back(L"");

    int selUsb = 0;
    for (const auto& dev : app.usbDevices) {
        const std::wstring wSerial = nomi::utf8ToWide(dev.serial);
        const std::wstring label = nomi::formatUsbDeviceLabel(dev);
        SendMessageW(app.cbUsb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        app.usbComboSerials.push_back(wSerial);
        if (!preferredSerial.empty() && wSerial == preferredSerial) {
            selUsb = static_cast<int>(app.usbComboSerials.size()) - 1;
        }
    }
    if (!preferredSerial.empty() && selUsb == 0) {
        const std::wstring offlineLabel =
            std::wstring(nomi::tr(nomi::StrId::ComboUsbSavedOfflinePrefix)) + preferredSerial + L"]";
        SendMessageW(app.cbUsb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(offlineLabel.c_str()));
        app.usbComboSerials.push_back(preferredSerial);
        selUsb = static_cast<int>(app.usbComboSerials.size()) - 1;
    }
    SendMessageW(app.cbUsb, CB_SETCURSEL, selUsb, 0);
}

void syncUiFromStatus(AppState& app, bool invalidateIfVisible) {
    nomi::EngineStatus st = app.engine.getStatus();
    if (st.wifiKeyOp.completedRequestId != 0 && st.wifiKeyOp.completedRequestId != app.lastHandledWifiKeyOpRequestId) {
        app.lastHandledWifiKeyOpRequestId = st.wifiKeyOp.completedRequestId;
        if (app.pendingWifiKeyOpRequestId != 0 && st.wifiKeyOp.completedRequestId >= app.pendingWifiKeyOpRequestId) {
            app.pendingWifiKeyOpRequestId = 0;
        }
        switch (st.wifiKeyOp.completedKind) {
        case nomi::WifiKeyOpKind::SetPairingCode:
            if (st.wifiKeyOp.completedSuccess) {
                clearPendingWifiPairingCode(app);
                app.pendingWifiPairingCodeDisplay = std::move(app.inFlightWifiPairingCodeDisplay);
                clearInFlightWifiPairingCode(app);
                if (app.edWifiPairCode) {
                    SetWindowTextW(app.edWifiPairCode, L"");
                }
                setValidationHint(app, std::wstring(nomi::tr(nomi::StrId::DetailWaitingPairingCodePrefix)) +
                                           app.pendingWifiPairingCodeDisplay);
            } else {
                clearInFlightWifiPairingCode(app);
                setValidationHint(app, nomi::tr(nomi::StrId::HintPairDeriveFailed));
                if (app.edWifiPairCode && IsWindowVisible(app.edWifiPairCode)) {
                    SetFocus(app.edWifiPairCode);
                }
            }
            break;
        case nomi::WifiKeyOpKind::RotateKey:
            clearInFlightWifiPairingCode(app);
            if (st.wifiKeyOp.completedSuccess) {
                setValidationHint(app, nomi::tr(st.wifiKeyOp.completedUsbSynced ? nomi::StrId::HintRotatedUsbSynced
                                                                                : nomi::StrId::HintRotatedNeedSync));
            } else {
                setValidationHint(app, nomi::tr(nomi::StrId::HintPairDeriveFailed));
            }
            break;
        case nomi::WifiKeyOpKind::Unpair:
            clearInFlightWifiPairingCode(app);
            setValidationHint(app, nomi::tr(nomi::StrId::HintUnpairedCleared));
            break;
        case nomi::WifiKeyOpKind::None:
            break;
        }
    }
    if (!app.pendingWifiPairingCodeDisplay.empty() && nomi::shouldClearPendingWifiPairingCode(st)) {
        clearPendingWifiPairingCode(app);
    }
    nomi::applyPendingWifiPairingOverlay(st, app.config.mode, app.pendingWifiPairingCodeDisplay);
    app.uiTimer.markFullRefresh(GetTickCount64());
    if (!app.hasSyncedHeaderStatus || nomi::hasHeaderStatusChanged(app.lastSyncedHeaderStatus, st)) {
        ++app.headerStatusRevision;
        app.lastSyncedHeaderStatus = st;
        app.hasSyncedHeaderStatus = true;
    }
    const bool prevConnected = app.lastStatus.connected;
    if (st.connected && !st.transport.empty()) {
        app.lastConnectedTransport = st.transport;
    }
    app.lastStatus = st;
    if (prevConnected != st.connected) {
        if (!st.connected) {
            app.lastSensorStreamSent = false;
            app.lastSensorLive = nomi::SensorLiveSnapshot{};
        }
        syncSensorLiveStreamState(app);
    }

    // Tray alerts & 4-state icon sync (#52 + #60)
    nomi::TrayAlertDecision decision = app.alertPolicy.update(st);
    syncTrayVisuals(app, st, decision.iconState);

    if (decision.triggerLowBattery) {
        wchar_t body[160]{};
        swprintf_s(body, nomi::tr(nomi::StrId::TrayLowBatteryBodyFmt), decision.lowBatteryPercent);
        showTrayWarningBalloon(app, nomi::tr(nomi::StrId::TrayLowBatteryTitle), body);
    }

    if (decision.triggerUnexpectedDisconnect) {
        std::wstring body =
            app.lastConnectedTransport.empty()
                ? std::wstring(nomi::tr(nomi::StrId::TrayDisconnectBodyDefault))
                : (app.lastConnectedTransport + nomi::tr(nomi::StrId::TrayDisconnectBodyTransportSuffix));
        showTrayWarningBalloon(app, nomi::tr(nomi::StrId::TrayDisconnectTitle), body.c_str());
        flashWindowOnDisconnect(app);
    }

    // Wi-Fi pairing status & rotate/unpair/pair button enabled state
    const bool keyOpBusy = st.wifiKeyOp.inFlight || (app.pendingWifiKeyOpRequestId != 0);
    if (!st.wifiPaired || keyOpBusy) {
        app.wifiKeyConfirm.disarm();
    }
    if (app.lblWifiPairStatus) {
        std::wstring pairText = nomi::formatWifiPairStatusLabel(
            st.wifiPaired, st.wifiKeyIdHex, app.pendingWifiPairingCodeDisplay, st.wifiKeySyncPending);
        const bool pendingHighlight =
            st.wifiPaired && st.wifiKeySyncPending && app.pendingWifiPairingCodeDisplay.empty();
        const bool highlightChanged = (app.lastWifiPairPendingHighlight != pendingHighlight);
        app.lastWifiPairPendingHighlight = pendingHighlight;
        if (app.lastWifiPairStatusText != pairText) {
            app.lastWifiPairStatusText = pairText;
            SetWindowTextW(app.lblWifiPairStatus, pairText.c_str());
        } else if (highlightChanged) {
            InvalidateRect(app.lblWifiPairStatus, nullptr, TRUE);
        }
    }
    if (app.btnWifiRotateKey) {
        const int wantRotateEnabled = (st.wifiPaired && !keyOpBusy) ? 1 : 0;
        if (app.lastBtnWifiRotateEnabled != wantRotateEnabled) {
            app.lastBtnWifiRotateEnabled = wantRotateEnabled;
            EnableWindow(app.btnWifiRotateKey, wantRotateEnabled ? TRUE : FALSE);
        }
    }
    if (app.btnWifiUnpair) {
        const int wantUnpairEnabled = (st.wifiPaired && !keyOpBusy) ? 1 : 0;
        if (app.lastBtnWifiUnpairEnabled != wantUnpairEnabled) {
            app.lastBtnWifiUnpairEnabled = wantUnpairEnabled;
            EnableWindow(app.btnWifiUnpair, wantUnpairEnabled ? TRUE : FALSE);
        }
    }
    if (app.btnWifiPairConfirm) {
        const int wantPairConfirmEnabled = keyOpBusy ? 0 : 1;
        if (app.lastBtnWifiPairConfirmEnabled != wantPairConfirmEnabled) {
            app.lastBtnWifiPairConfirmEnabled = wantPairConfirmEnabled;
            EnableWindow(app.btnWifiPairConfirm, wantPairConfirmEnabled ? TRUE : FALSE);
        }
    }
    if (app.btnWifiPairRefresh) {
        const int wantPairRefreshEnabled = keyOpBusy ? 0 : 1;
        if (app.lastBtnWifiPairRefreshEnabled != wantPairRefreshEnabled) {
            app.lastBtnWifiPairRefreshEnabled = wantPairRefreshEnabled;
            EnableWindow(app.btnWifiPairRefresh, wantPairRefreshEnabled ? TRUE : FALSE);
        }
    }
    if (app.edWifiPairCode) {
        const int wantPairCodeEnabled = keyOpBusy ? 0 : 1;
        if (app.lastEdWifiPairCodeEnabled != wantPairCodeEnabled) {
            app.lastEdWifiPairCodeEnabled = wantPairCodeEnabled;
            EnableWindow(app.edWifiPairCode, wantPairCodeEnabled ? TRUE : FALSE);
        }
    }
    syncWifiKeyActionButtons(app, GetTickCount64());

    // Connect / Disconnect button label
    if (app.btnConnect) {
        const std::wstring wantText = nomi::tr(st.paused ? nomi::StrId::BtnConnect : nomi::StrId::BtnDisconnect);
        if (app.lastBtnConnectText != wantText) {
            app.lastBtnConnectText = wantText;
            SetWindowTextW(app.btnConnect, wantText.c_str());
        }
    }

    // Mute button enabled state & label (#60)
    if (app.btnMute) {
        const int wantEnabled = st.connected ? 1 : 0;
        if (app.lastBtnMuteEnabled != wantEnabled) {
            app.lastBtnMuteEnabled = wantEnabled;
            EnableWindow(app.btnMute, st.connected ? TRUE : FALSE);
        }
        const std::wstring wantText =
            nomi::tr((st.connected && st.muted) ? nomi::StrId::BtnUnmuteMic : nomi::StrId::BtnMuteMic);
        if (app.lastBtnMuteText != wantText) {
            app.lastBtnMuteText = wantText;
            SetWindowTextW(app.btnMute, wantText.c_str());
        }
    }

    // Watch APK installer button enabled state & label
    if (app.btnSetupInstallApk) {
        const int wantEnabled = st.watchAppInstalling ? 0 : 1;
        if (app.lastBtnSetupInstallEnabled != wantEnabled) {
            app.lastBtnSetupInstallEnabled = wantEnabled;
            EnableWindow(app.btnSetupInstallApk, st.watchAppInstalling ? FALSE : TRUE);
        }
        const std::wstring wantText =
            nomi::tr(st.watchAppInstalling ? nomi::StrId::BannerWatchAppBtnInstalling
                                           : (!st.watchAppInstallError.empty() ? nomi::StrId::BannerWatchAppBtnRetry
                                                                               : nomi::StrId::BannerWatchAppBtn));
        if (app.lastBtnSetupInstallText != wantText) {
            app.lastBtnSetupInstallText = wantText;
            SetWindowTextW(app.btnSetupInstallApk, wantText.c_str());
        }
    }

    if (st.usbDevices != app.usbDevices) {
        app.usbDevices = st.usbDevices;
        populateUsbDeviceCombo(app, app.config.usbSerial);
    }
    syncWatchLabControls(app);
    syncVbCableRepairButton(app);

    applyAdaptiveLayout(app);

    if (invalidateIfVisible && app.uiVisible && app.hwnd) {
        invalidateHeaderArea(app);
    }
}

void populateWifiBindCombo(AppState& app, const std::wstring& preferredBindIp) {
    if (!app.cbWifiBind) return;
    SendMessageW(app.cbWifiBind, CB_RESETCONTENT, 0, 0);
    app.bindComboIps.clear();
    SendMessageW(app.cbWifiBind, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::ComboWifiBindAuto)));
    app.bindComboIps.push_back(L"");
    for (const auto& adapter : app.netAdapters) {
        std::wstring label = adapter.name + L"  [" + adapter.ip + L"]";
        SendMessageW(app.cbWifiBind, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        app.bindComboIps.push_back(adapter.ip);
    }
    int selBind = nomi::resolveBindAdapterSelection(app.netAdapters, preferredBindIp);
    if (selBind < 0 && !preferredBindIp.empty()) {
        std::wstring offlineLabel =
            std::wstring(nomi::tr(nomi::StrId::ComboWifiBindSavedPrefix)) + preferredBindIp + L"]";
        SendMessageW(app.cbWifiBind, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(offlineLabel.c_str()));
        app.bindComboIps.push_back(preferredBindIp);
        selBind = static_cast<int>(app.bindComboIps.size()) - 1;
    }
    if (selBind < 0) selBind = 0;
    SendMessageW(app.cbWifiBind, CB_SETCURSEL, selBind, 0);
}

void applyPopulatedDeviceSnapshot(AppState& app, nomi::DeviceRefreshSnapshot& snap, bool syncUiAfter) {
    const bool startEngine = snap.startEngine || !app.engineStarted;
    const bool wasVbCableFound = app.lastAppliedVbCableFound;
    const bool nowVbCableFound = snap.nowVbCableFound;
    app.lastAppliedVbCableFound = nowVbCableFound;

    std::wstring preferredOutId;
    std::wstring preferredLoopId;
    std::wstring preferredMonitorId;
    std::wstring preferredBtMac;

    if (startEngine) {
        preferredOutId = app.config.outputDeviceId;
        preferredLoopId = app.config.loopbackDeviceId;
        preferredMonitorId = app.config.monitorDeviceId;
        preferredBtMac = app.config.btMac;
    } else {
        int curOut = static_cast<int>(SendMessageW(app.cbOut, CB_GETCURSEL, 0, 0));
        int devIdx = nomi::outputComboIndexToDeviceIndex(curOut, app.outputHasPlaceholder, app.outputs.size());
        if (devIdx >= 0) {
            preferredOutId = app.outputs[devIdx].id;
        } else if (app.outputHasPlaceholder && curOut == 0) {
            preferredOutId.clear();
        } else {
            preferredOutId = app.activeOutputId;
        }

        int curLoop = static_cast<int>(SendMessageW(app.cbLoop, CB_GETCURSEL, 0, 0));
        if (curLoop >= 0 && static_cast<size_t>(curLoop) < app.loopbacks.size()) {
            preferredLoopId = app.loopbacks[curLoop].id;
        } else {
            preferredLoopId = app.activeLoopbackId;
        }

        int curMon = static_cast<int>(SendMessageW(app.cbMonitorDev, CB_GETCURSEL, 0, 0));
        if (curMon >= 0 && static_cast<size_t>(curMon) < app.loopbacks.size()) {
            preferredMonitorId = app.loopbacks[curMon].id;
        } else {
            preferredMonitorId = app.activeMonitorDeviceId;
        }

        int curBt = static_cast<int>(SendMessageW(app.cbBt, CB_GETCURSEL, 0, 0));
        if (curBt >= 0 && static_cast<size_t>(curBt) < app.btDevices.size()) {
            preferredBtMac = app.btDevices[curBt].macStr;
        } else {
            preferredBtMac = app.activeBtMac;
        }
    }

    app.outputs = std::move(snap.outputs);
    app.loopbacks = std::move(snap.loopbacks);
    app.btDevices = std::move(snap.btDevices);
    app.netAdapters = std::move(snap.netAdapters);

    // Wi-Fi Bind Adapter combo (#66)
    populateWifiBindCombo(app, app.config.wifiBindIp);

    // Output (Virtual Mic) combo: safe paused placeholder when VB-Cable is absent (#67)
    // Auto-selects CABLE Input on hotplug transition from absent -> present (#70 cherry-pick)
    app.outputHasPlaceholder = !nowVbCableFound;
    SendMessageW(app.cbOut, CB_RESETCONTENT, 0, 0);
    if (app.outputHasPlaceholder) {
        SendMessageW(app.cbOut, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::outputPausedPlaceholder()));
    }
    for (size_t i = 0; i < app.outputs.size(); ++i) {
        SendMessageW(app.cbOut, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(app.outputs[i].name.c_str()));
    }
    int selOut = startEngine
                     ? nomi::resolveOutputSelection(app.outputs, preferredOutId)
                     : nomi::resolveAutoRefreshOutputSelection(app.outputs, preferredOutId, app.config.outputDeviceId,
                                                               wasVbCableFound, nowVbCableFound);
    int comboSelOut = nomi::deviceIndexToOutputComboIndex(selOut, app.outputHasPlaceholder);
    if (comboSelOut >= 0) {
        SendMessageW(app.cbOut, CB_SETCURSEL, comboSelOut, 0);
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

    // Monitor Output (Local Test) combo
    SendMessageW(app.cbMonitorDev, CB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < app.loopbacks.size(); ++i) {
        SendMessageW(app.cbMonitorDev, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(app.loopbacks[i].name.c_str()));
    }
    int selMon = nomi::resolveLoopbackSelection(app.loopbacks, preferredMonitorId);
    if (selMon >= 0) {
        SendMessageW(app.cbMonitorDev, CB_SETCURSEL, selMon, 0);
    }

    // Bluetooth devices combo with friendly disambiguated names (#63)
    SendMessageW(app.cbBt, CB_RESETCONTENT, 0, 0);
    auto btLabels = nomi::formatBluetoothDeviceLabels(app.btDevices);
    for (size_t i = 0; i < btLabels.size(); ++i) {
        SendMessageW(app.cbBt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(btLabels[i].c_str()));
    }
    int selBt = nomi::resolveBluetoothSelection(app.btDevices, preferredBtMac);
    if (selBt >= 0) {
        SendMessageW(app.cbBt, CB_SETCURSEL, selBt, 0);
    } else {
        SendMessageW(app.cbBt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::BtNoPairedDevices)));
        SendMessageW(app.cbBt, CB_SETCURSEL, 0, 0);
    }

    std::wstring outId = (selOut >= 0) ? app.outputs[selOut].id : L"";
    std::wstring loopId = (selLoop >= 0) ? app.loopbacks[selLoop].id : L"";
    std::wstring monId = (selMon >= 0) ? app.loopbacks[selMon].id : L"";
    uint64_t btAddr = (selBt >= 0) ? app.btDevices[selBt].btAddr : 0;
    std::wstring btMac = (selBt >= 0) ? app.btDevices[selBt].macStr : L"";

    if (startEngine) {
        app.engine.setUsbTargetSerial(nomi::wideToUtf8(app.config.usbSerial));
        if (selBt >= 0) {
            app.engine.setBluetoothTarget(btAddr, btMac);
        }
        app.activeOutputId = outId;
        app.activeLoopbackId = loopId;
        app.activeMonitorDeviceId = monId;
        app.activeBtAddr = btAddr;
        app.activeBtMac = btMac;
        app.engine.setMonitorDevice(monId);
        app.engine.start(outId, loopId);
        app.engineStarted = true;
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
        if (monId != app.activeMonitorDeviceId) {
            app.activeMonitorDeviceId = monId;
            app.engine.setMonitorDevice(monId);
        }
    }

    if (syncUiAfter) {
        syncUiFromStatus(app, true);
    }
}

void populateDeviceCombos(AppState& app, bool startEngine) {
    if (startEngine) {
        // Keep initial startup enumeration synchronous before applyAdaptiveLayout/ShowWindow
        // so users with VB-Cable never see a false setup-banner flash or window resize jump.
        nomi::DeviceRefreshSnapshot snap;
        snap.startEngine = true;
        snap.wasVbCableFound = app.engine.isVbCableFound();
        app.engine.refreshDevices(snap.outputs, snap.loopbacks, snap.btDevices);
        snap.nowVbCableFound = app.engine.isVbCableFound();
        snap.netAdapters = nomi::listLocalIpv4Adapters();
        applyPopulatedDeviceSnapshot(app, snap, false);
        return;
    }
    app.latestRequestedDeviceGen = app.engine.requestDeviceRefresh(false);
}

void applyDeviceRefreshSnapshot(AppState& app, uint64_t postedGen) {
    if (!nomi::shouldAcceptDeviceRefreshGeneration(postedGen, app.latestRequestedDeviceGen, app.lastAppliedDeviceGen)) {
        return;
    }

    nomi::DeviceRefreshSnapshot snap;
    if (!app.engine.takeDeviceRefreshSnapshot(snap)) {
        return;
    }
    if (!nomi::shouldAcceptDeviceRefreshGeneration(snap.generation, app.latestRequestedDeviceGen,
                                                   app.lastAppliedDeviceGen)) {
        return;
    }

    app.lastAppliedDeviceGen = snap.generation;
    applyPopulatedDeviceSnapshot(app, snap, true);
    if (snap.vbCableRepairAttempted) {
        app.vbCableRepairInProgress = false;
        syncVbCableRepairButton(app);
        if (snap.vbCableEndpointsRepaired > 0) {
            setValidationHint(app, std::wstring(nomi::tr(nomi::StrId::HintVbRepairRepairedPrefix)) +
                                       std::to_wstring(snap.vbCableEndpointsRepaired) +
                                       nomi::tr(nomi::StrId::HintVbRepairRepairedSuffix));
        } else if (FAILED(snap.vbCableRepairError)) {
            setValidationHint(app, std::wstring(nomi::tr(nomi::StrId::HintVbRepairFailedPrefix)) +
                                       nomi::formatHresultHex(static_cast<uint32_t>(snap.vbCableRepairError)) + L")");
        } else {
            setValidationHint(app, nomi::tr(nomi::StrId::HintVbRepairAlreadyHealthy));
        }
    }
}

void setModeFromUi(AppState& app, nomi::ModePref mode, bool updateRadios) {
    if (updateRadios) {
        SendMessageW(app.rbAuto, BM_SETCHECK, (mode == nomi::ModePref::Auto) ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(app.rbUsb, BM_SETCHECK, (mode == nomi::ModePref::Usb) ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(app.rbWifi, BM_SETCHECK, (mode == nomi::ModePref::Wifi) ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(app.rbWifiMic, BM_SETCHECK, (mode == nomi::ModePref::WifiMic) ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(app.rbBt, BM_SETCHECK, (mode == nomi::ModePref::Bluetooth) ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    app.config.mode = mode;
    app.engine.setMode(mode);
    saveConfig(app);
    syncUiFromStatus(app, true);
}

bool modePrefForRadioControl(int id, nomi::ModePref& outMode) {
    switch (id) {
    case ID_RADIO_AUTO:
        outMode = nomi::ModePref::Auto;
        return true;
    case ID_RADIO_USB:
        outMode = nomi::ModePref::Usb;
        return true;
    case ID_RADIO_WIFI:
        outMode = nomi::ModePref::Wifi;
        return true;
    case ID_RADIO_WIFI_MIC:
        outMode = nomi::ModePref::WifiMic;
        return true;
    case ID_RADIO_BT:
        outMode = nomi::ModePref::Bluetooth;
        return true;
    default:
        return false;
    }
}

bool handleModeRadioCommand(AppState& app, int id, int code) {
    nomi::ModePref mode = nomi::ModePref::Auto;
    if (!modePrefForRadioControl(id, mode)) return false;
    if (code == BN_CLICKED) {
        setModeFromUi(app, mode, false);
    }
    return true;
}

void hideToTray(AppState& app) {
    disableLocalMonitor(app);
    // Zero-wakeup tray: kill the UI timer and pause watch 8 Hz live sensor telemetry while hidden!
    applyUiTimerAction(app, app.uiTimer.onHideToTray());
    app.uiVisible = false;
    syncSensorLiveStreamState(app);
    ShowWindow(app.hwnd, SW_HIDE);
}

void restoreFromTray(AppState& app) {
    // Sync status and layout BEFORE showing window so no 1-frame jump occurs (#63)
    syncUiFromStatus(app, false);
    const nomi::UiTimerAction action = app.uiTimer.onRestoreFromTray();
    app.uiVisible = true;
    ShowWindow(app.hwnd, SW_RESTORE);
    SetForegroundWindow(app.hwnd);
    applyUiTimerAction(app, action);
    syncSensorLiveStreamState(app);
    populateDeviceCombos(app, false);
    app.headerCache.backbufferValid = false;
    app.headerDirty.reset();
    app.sensorDirty.reset();
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

void drawSensorTelemetryCard(HDC hdc, AppState& app) {
    if (!hdc || !app.currentLayout.showSensorPanel) return;
    const UINT dpi = app.dpi;
    const auto& theme = app.theme;
    const nomi::UiRect& pr = app.currentLayout.sensorPanelRect;
    const int cardLeft = scaleDpi(pr.x, dpi);
    const int cardTop = scaleDpi(pr.y, dpi);
    const int w = scaleDpi(pr.w, dpi);
    const int h = scaleDpi(pr.h, dpi);
    if (w <= 0 || h <= 0) return;

    HDC mem = app.sensorGdi.ensure(hdc, w, h);
    if (!mem) return;

    auto& cache = app.sensorCache;
    if (!cache.ensureResources(dpi, app.gdiplusOk, app.themeGeneration, theme)) return;

    RECT full{0, 0, w, h};
    FillRect(mem, &full, app.hBrBg);

    const float cardRad = scaleDpiF(10.0f, dpi);
    std::optional<Gdiplus::Graphics> gpGfx;
    if (app.gdiplusOk) {
        gpGfx.emplace(mem);
        gpGfx->SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        gpGfx->SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        cache.gpScratchPath->Reset();
        addRoundedRectPath(*cache.gpScratchPath, 0.5f, 0.5f, static_cast<float>(w) - 1.0f, static_cast<float>(h) - 1.0f,
                           cardRad);
        gpGfx->FillPath(cache.gpCardBrush.get(), cache.gpScratchPath.get());
        gpGfx->DrawPath(cache.gpCardPen.get(), cache.gpScratchPath.get());
    } else {
        HGDIOBJ oldBr = SelectObject(mem, cache.hBrCard);
        HGDIOBJ oldPen = SelectObject(mem, cache.hPenBorder);
        int rad = scaleDpi(10, dpi);
        RoundRect(mem, 0, 0, w, h, rad, rad);
        SelectObject(mem, oldPen);
        SelectObject(mem, oldBr);
    }

    const bool connected = app.lastStatus.connected;
    const auto& snap = app.lastSensorLive;
    const uint64_t nowMs = GetTickCount64();

    SetBkMode(mem, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(mem, app.hFontSmall);

    const int lblX = scaleDpi(10, dpi);
    const int lblW = scaleDpi(82, dpi);
    const int trackX = scaleDpi(96, dpi);
    const int trackW = scaleDpi(216, dpi);
    const int trackH = std::max(6, scaleDpi(7, dpi));
    const int valX = scaleDpi(318, dpi);
    const int valRight = w - scaleDpi(10, dpi);

    auto drawTrackFill = [&](int x, int y, int bw, int bh, SensorBrushKind kind, bool outlineIfHc) {
        if (bw <= 0 || bh <= 0) return;
        if (gpGfx) {
            cache.gpScratchPath->Reset();
            addRoundedRectPath(*cache.gpScratchPath, static_cast<float>(x), static_cast<float>(y),
                               static_cast<float>(bw), static_cast<float>(bh), static_cast<float>(bh) * 0.5f);
            gpGfx->FillPath(cache.gpBrush(kind), cache.gpScratchPath.get());
            if (outlineIfHc && theme.highContrast) {
                gpGfx->DrawPath(cache.gpHcOutlinePen.get(), cache.gpScratchPath.get());
            }
        } else {
            RECT r{x, y, x + bw, y + bh};
            FillRect(mem, &r, cache.gdiBrush(kind));
            if (outlineIfHc && theme.highContrast) {
                HGDIOBJ oldBrush = SelectObject(mem, GetStockObject(NULL_BRUSH));
                HGDIOBJ oldPen = SelectObject(mem, cache.hPenBorder);
                Rectangle(mem, r.left, r.top, r.right, r.bottom);
                SelectObject(mem, oldPen);
                SelectObject(mem, oldBrush);
            }
        }
    };

    auto drawTick = [&](int x, int yTop, int yBot, SensorBrushKind kind, int thickPx) {
        if (thickPx <= 0 || yBot <= yTop) return;
        const int left = x - thickPx / 2;
        if (gpGfx) {
            gpGfx->FillRectangle(cache.gpBrush(kind), left, yTop, thickPx, yBot - yTop);
        } else {
            RECT r{left, yTop, x + (thickPx + 1) / 2, yBot};
            FillRect(mem, &r, cache.gdiBrush(kind));
        }
    };

    auto rowLocalY = [&](const nomi::UiRect& row) -> int { return scaleDpi(row.y - pr.y, dpi); };
    const int rowH = scaleDpi(nomi::kSensorPanelRowHeight, dpi);

    // 1. Ambient Light Sensor (TYPE_LIGHT)
    if (app.currentLayout.sensorPanel.showLight) {
        const int ry = rowLocalY(app.currentLayout.sensorRowLight);
        const int ty = ry + (rowH - trackH) / 2;
        RECT rLbl{lblX, ry, lblX + lblW, ry + rowH};
        SetTextColor(mem, static_cast<COLORREF>(theme.subText));
        DrawTextW(mem, nomi::tr(nomi::StrId::SensorLblLight), -1, &rLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        drawTrackFill(trackX, ty, trackW, trackH, SensorBrushKind::Track, true);

        const nomi::SensorRowState lightState = nomi::resolveSensorRowState(
            connected, snap.lightValid, snap.capabilitiesKnown, snap.lightSupported, snap.pausedOnWatch);
        std::wstring readout = nomi::tr(nomi::StrId::SensorWaiting);
        nomi::ColorRgb valCol = theme.subText;
        if (lightState == nomi::SensorRowState::PausedOnWatch) {
            readout = nomi::tr(nomi::StrId::SensorPausedOnWatch);
        } else if (lightState == nomi::SensorRowState::Unsupported) {
            readout = nomi::tr(nomi::StrId::SensorUnsupported);
        } else if (lightState == nomi::SensorRowState::Live) {
            auto luxToNorm = [](uint16_t lx) -> float {
                return std::clamp(static_cast<float>(std::log10(1.0 + static_cast<double>(lx)) / 3.0), 0.0f, 1.0f);
            };
            int fillW = static_cast<int>(std::lround(luxToNorm(snap.currentLux) * static_cast<float>(trackW)));
            drawTrackFill(trackX, ty, std::max(fillW, snap.currentLux > 0 ? 3 : 0), trackH, SensorBrushKind::Accent,
                          false);
            int baseX =
                trackX + static_cast<int>(std::lround(luxToNorm(snap.baselineLux) * static_cast<float>(trackW)));
            drawTick(baseX, ty - scaleDpi(2, dpi), ty + trackH + scaleDpi(2, dpi), SensorBrushKind::Text,
                     std::max(2, scaleDpi(2, dpi)));
            wchar_t buf[48]{};
            swprintf_s(buf, L"%u / %u lux", static_cast<unsigned>(snap.currentLux),
                       static_cast<unsigned>(snap.baselineLux));
            readout = buf;
            valCol = theme.text;
        }
        RECT rVal{valX, ry, valRight, ry + rowH};
        SetTextColor(mem, static_cast<COLORREF>(valCol));
        DrawTextW(mem, readout.c_str(), -1, &rVal, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    // 2. Barometer Door Sentinel (icp101xx ΔP bipolar gauge + threshold markers)
    if (app.currentLayout.sensorPanel.showBaro) {
        const int ry = rowLocalY(app.currentLayout.sensorRowBaro);
        const int ty = ry + (rowH - trackH) / 2;
        RECT rLbl{lblX, ry, lblX + lblW, ry + rowH};
        SetTextColor(mem, static_cast<COLORREF>(theme.subText));
        DrawTextW(mem, nomi::tr(nomi::StrId::SensorLblBaro), -1, &rLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        drawTrackFill(trackX, ty, trackW, trackH, SensorBrushKind::Track, true);
        const int midX = trackX + trackW / 2;
        drawTick(midX, ty - 1, ty + trackH + 1, SensorBrushKind::BorderControl, 1);

        const nomi::SensorRowState baroState = nomi::resolveSensorRowState(
            connected, snap.baroValid, snap.capabilitiesKnown, snap.baroSupported, snap.pausedOnWatch);
        std::wstring readout = nomi::tr(nomi::StrId::SensorWaiting);
        nomi::ColorRgb valCol = theme.subText;
        if (baroState == nomi::SensorRowState::PausedOnWatch) {
            readout = nomi::tr(nomi::StrId::SensorPausedOnWatch);
        } else if (baroState == nomi::SensorRowState::Unsupported) {
            readout = nomi::tr(nomi::StrId::SensorUnsupported);
        } else if (baroState == nomi::SensorRowState::Live) {
            constexpr float kFullScalePa = 10.0f;
            float norm = std::clamp(snap.baroDeltaPa / kFullScalePa, -1.0f, 1.0f);
            float thNorm = std::clamp(snap.baroThresholdPa / kFullScalePa, 0.05f, 0.95f);
            const bool overThreshold = std::fabs(snap.baroDeltaPa) >= snap.baroThresholdPa;
            SensorBrushKind barKind = overThreshold ? SensorBrushKind::Warn : SensorBrushKind::Ok;
            int halfW = trackW / 2;
            int deltaPx = static_cast<int>(std::lround(std::fabs(norm) * static_cast<float>(halfW)));
            if (deltaPx > 0) {
                int bx = (norm >= 0.0f) ? midX : (midX - deltaPx);
                drawTrackFill(bx, ty, deltaPx, trackH, barKind, false);
            }
            int thPx = static_cast<int>(std::lround(thNorm * static_cast<float>(halfW)));
            drawTick(midX - thPx, ty - scaleDpi(2, dpi), ty + trackH + scaleDpi(2, dpi), SensorBrushKind::Warn,
                     std::max(1, scaleDpi(1, dpi)));
            drawTick(midX + thPx, ty - scaleDpi(2, dpi), ty + trackH + scaleDpi(2, dpi), SensorBrushKind::Warn,
                     std::max(1, scaleDpi(1, dpi)));

            wchar_t buf[64]{};
            swprintf_s(buf, L"%+.1fPa  %.1f", snap.baroDeltaPa, snap.baroBaseHpa);
            readout = buf;
            valCol = overThreshold ? theme.warn : theme.text;
        }
        RECT rVal{valX, ry, valRight, ry + rowH};
        SetTextColor(mem, static_cast<COLORREF>(valCol));
        DrawTextW(mem, readout.c_str(), -1, &rVal, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    // 3. Room Auto-EQ (expanded interactive card: status, progress bar, 4-band bars, inline Calibrate/Cancel/Reset)
    if (app.currentLayout.sensorPanel.showRoomEq) {
        const nomi::UiRect& eqRow = app.currentLayout.sensorRowRoomEq;
        const int rx = scaleDpi(eqRow.x - pr.x, dpi);
        const int ry = rowLocalY(eqRow);
        const int rw = scaleDpi(eqRow.w, dpi);
        const int rh = scaleDpi(eqRow.h, dpi);
        const int padX = scaleDpi(8, dpi);
        const int padY = scaleDpi(6, dpi);
        const bool usbReady = (app.lastStatus.activeTransport == nomi::ActiveTransport::Usb);
        const bool watchMuted = app.lastStatus.connected && app.lastStatus.muted;

        // Inner sub-card surface matching approved dark theme
        if (gpGfx) {
            cache.gpScratchPath->Reset();
            addRoundedRectPath(*cache.gpScratchPath, static_cast<float>(rx), static_cast<float>(ry),
                               static_cast<float>(rw), static_cast<float>(rh), scaleDpiF(7.0f, dpi));
            gpGfx->FillPath(cache.gpSubCardBrush.get(), cache.gpScratchPath.get());
            gpGfx->DrawPath(cache.gpCardPen.get(), cache.gpScratchPath.get());
        } else {
            RECT rSub{rx, ry, rx + rw, ry + rh};
            FillRect(mem, &rSub, cache.hBrSubCard);
        }

        const int textLeft = rx + padX;
        const int btnAreaLeft = scaleDpi(app.currentLayout.btnRoomEqCal.x - pr.x, dpi) - scaleDpi(6, dpi);
        const int headY = ry + padY;
        const int headH = scaleDpi(16, dpi);

        // Header title ("Room Auto-EQ") + inline status headline
        HGDIOBJ prevF = SelectObject(mem, app.hFontBold);
        RECT rTitle{textLeft, headY, textLeft + scaleDpi(92, dpi), headY + headH};
        SetTextColor(mem, static_cast<COLORREF>(theme.text));
        DrawTextW(mem, nomi::tr(nomi::StrId::SensorLblRoomEq), -1, &rTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (prevF && prevF != HGDI_ERROR) SelectObject(mem, prevF);

        std::wstring statusHeadline;
        nomi::ColorRgb statusCol = theme.subText;
        std::wstring subDetail;
        nomi::ColorRgb subCol = theme.subText;

        if (app.roomCalBusy) {
            statusHeadline = nomi::tr(nomi::StrId::RoomEqStatusCalibrating);
            statusCol = theme.accent;
            subDetail = nomi::tr(nomi::StrId::RoomEqStatusCalibratingDetail);
            subCol = theme.subText;
        } else if (app.roomCalStatusId != nomi::StrId::Count) {
            statusHeadline = nomi::tr(app.roomCalStatusId);
            statusCol = app.roomCalStatusIsError ? theme.err : (app.roomCalStatusIsSuccess ? theme.ok : theme.subText);
            if (!usbReady) {
                subDetail = nomi::tr(nomi::StrId::RoomEqHintUsbRequired);
                subCol = theme.warn;
            } else if (watchMuted) {
                subDetail = nomi::tr(nomi::StrId::RoomEqErrWatchMuted);
                subCol = theme.warn;
            }
        } else if (!usbReady) {
            statusHeadline = nomi::tr(nomi::StrId::RoomEqHintUsbRequired);
            statusCol = theme.warn;
        } else if (watchMuted) {
            statusHeadline = nomi::tr(nomi::StrId::RoomEqErrWatchMuted);
            statusCol = theme.warn;
        } else if (app.config.roomEqEnabled && hasNonFlatRoomEqGains(app.config.roomEqGainsDb)) {
            statusHeadline = nomi::tr(nomi::StrId::RoomEqStatusActive);
            statusCol = theme.ok;
        } else {
            statusHeadline = nomi::tr(nomi::StrId::RoomEqStatusIdleFlat);
            statusCol = theme.subText;
        }

        RECT rStatus{textLeft + scaleDpi(94, dpi), headY, std::max(textLeft + scaleDpi(94, dpi), btnAreaLeft),
                     headY + headH};
        SetTextColor(mem, static_cast<COLORREF>(statusCol));
        DrawTextW(mem, statusHeadline.c_str(), -1, &rStatus, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        // Subline (detail hint during sweep or secondary guidance)
        const int subY = headY + headH + scaleDpi(1, dpi);
        const int subH = scaleDpi(14, dpi);
        if (!subDetail.empty()) {
            RECT rSub{textLeft, subY, std::max(textLeft, btnAreaLeft), subY + subH};
            SetTextColor(mem, static_cast<COLORREF>(subCol));
            DrawTextW(mem, subDetail.c_str(), -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        // Animated sky-blue indeterminate progress bar during calibration
        const int progY = subY + subH + scaleDpi(4, dpi);
        const int progH = std::max(4, scaleDpi(5, dpi));
        const int progW = rw - padX * 2;
        if (app.roomCalBusy && progW > 8) {
            drawTrackFill(textLeft, progY, progW, progH, SensorBrushKind::Track, true);
            const int segW = std::max(scaleDpi(36, dpi), progW * 2 / 5);
            const float phase = static_cast<float>((nowMs / 45ULL) % 40ULL) / 40.0f;
            const int travel = progW + segW;
            const int rawX = textLeft - segW + static_cast<int>(std::lround(phase * static_cast<float>(travel)));
            const int clampedL = std::max(textLeft, rawX);
            const int clampedR = std::min(textLeft + progW, rawX + segW);
            if (clampedR > clampedL) {
                drawTrackFill(clampedL, progY, clampedR - clampedL, progH, SensorBrushKind::Accent, false);
            }
        }

        // Bottom row: 4 compact band cards (Low / Low-Mid / Presence / Air) to the left of Reset Flat
        const int resetLeft = scaleDpi(app.currentLayout.btnRoomEqReset.x - pr.x, dpi) - scaleDpi(8, dpi);
        const int bandsAreaW = std::max(scaleDpi(120, dpi), resetLeft - textLeft);
        const int cardGap = scaleDpi(6, dpi);
        const int cardW = (bandsAreaW - cardGap * 3) / 4;
        const int cardH = scaleDpi(28, dpi);
        const int cardY = ry + rh - padY - cardH;
        const nomi::StrId bandNames[nomi::RoomEqBank::kNumBands] = {
            nomi::StrId::RoomEqBandLow, nomi::StrId::RoomEqBandLowMid, nomi::StrId::RoomEqBandPresence,
            nomi::StrId::RoomEqBandAir};

        for (size_t b = 0; b < nomi::RoomEqBank::kNumBands; ++b) {
            const int cx = textLeft + static_cast<int>(b) * (cardW + cardGap);
            if (gpGfx) {
                cache.gpScratchPath->Reset();
                addRoundedRectPath(*cache.gpScratchPath, static_cast<float>(cx), static_cast<float>(cardY),
                                   static_cast<float>(cardW), static_cast<float>(cardH), scaleDpiF(4.0f, dpi));
                gpGfx->FillPath(cache.gpBandBgBrush.get(), cache.gpScratchPath.get());
                gpGfx->DrawPath(cache.gpHcOutlinePen.get(), cache.gpScratchPath.get());
            }
            const int barPad = scaleDpi(6, dpi);
            const int barX = cx + barPad;
            const int barW = std::max(8, cardW - barPad * 2);
            const int barY = cardY + scaleDpi(5, dpi);
            const int barH = std::max(3, scaleDpi(4, dpi));
            drawTrackFill(barX, barY, barW, barH, SensorBrushKind::Track, true);

            const float gain = app.config.roomEqGainsDb[b];
            const float norm = std::clamp(gain / nomi::RoomEqBank::kMaxGainDb, -1.0f, 1.0f);
            const int fillW = static_cast<int>(std::lround(((norm + 1.0f) * 0.5f) * static_cast<float>(barW)));
            const auto barCol = (gain < -0.05f) ? SensorBrushKind::Warn : SensorBrushKind::Accent;
            if (fillW > 0) {
                drawTrackFill(barX, barY, fillW, barH, barCol, false);
            }

            RECT rBand{cx + scaleDpi(2, dpi), barY + barH + scaleDpi(2, dpi), cx + cardW - scaleDpi(2, dpi),
                       cardY + cardH - scaleDpi(1, dpi)};
            SetTextColor(mem, static_cast<COLORREF>(theme.subText));
            DrawTextW(mem, nomi::tr(bandNames[b]), -1, &rBand,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
    }

    if (oldFont && oldFont != HGDI_ERROR) SelectObject(mem, oldFont);

    BitBlt(hdc, cardLeft, cardTop, w, h, mem, 0, 0, SRCCOPY);
    app.sensorDirty.recordPainted(nomi::computeSensorVisualKey(
        connected, snap, app.config.roomEqGainsDb.data(), nowMs, app.config.roomEqEnabled, app.roomCalBusy,
        app.roomCalUiRev, app.lastStatus.activeTransport == nomi::ActiveTransport::Usb, app.lastStatus.muted));
}

void rebuildHeaderStaticLayer(HDC staticMem, int w, int h, bool showSpeakerMeter, AppState& app) {
    RECT full{0, 0, w, h};
    FillRect(staticMem, &full, app.hBrBg);

    auto& cache = app.headerCache;
    if (app.gdiplusOk) {
        Gdiplus::Graphics gfx(staticMem);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        // Static card fill & border
        cache.gpScratchPath->Reset();
        addRoundedRectPath(*cache.gpScratchPath, cache.cardX, cache.cardY, cache.cardW, cache.cardH, cache.cardR);
        gfx.FillPath(cache.gpCardBrush.get(), cache.gpScratchPath.get());
        gfx.DrawPath(cache.gpCardPen.get(), cache.gpScratchPath.get());

        // Static NOMI face circle
        gfx.FillEllipse(cache.gpFaceBrush.get(), cache.cx - cache.r, cache.cy - cache.r, cache.r * 2.0f,
                        cache.r * 2.0f);

        // Static meter tracks
        auto drawMeterTrack = [&](float by) {
            cache.gpScratchPath->Reset();
            addRoundedRectPath(*cache.gpScratchPath, cache.meterBx0, by, cache.meterBw, cache.meterBh, cache.meterBr);
            gfx.FillPath(cache.gpTrackBrush.get(), cache.gpScratchPath.get());
            if (app.theme.highContrast) {
                gfx.DrawPath(cache.gpCardPen.get(), cache.gpScratchPath.get());
            }
        };
        drawMeterTrack(cache.micMeterBy);
        // Static dB reference ticks (-40, -20, -12, -6, 0 dB) beneath the mic meter track
        if (cache.meterBw > 1.0f) {
            constexpr float kTickDbs[] = {-40.0f, -20.0f, -12.0f, -6.0f, 0.0f};
            const float tickY0 = cache.micMeterBy + cache.meterBh + scaleDpiF(1.0f, app.dpi);
            const float tickY1 = tickY0 + scaleDpiF(3.0f, app.dpi);
            for (float db : kTickDbs) {
                const float tx = std::clamp(cache.meterBx0 + nomi::dbfsToMeterFraction(db) * cache.meterBw,
                                            cache.meterBx0 + 0.5f, cache.meterBx0 + cache.meterBw - 0.5f);
                gfx.DrawLine(cache.gpTickPen.get(), tx, tickY0, tx, tickY1);
            }
        }
        if (showSpeakerMeter) {
            drawMeterTrack(cache.spkMeterBy);
        }
    } else {
        HGDIOBJ oldBr = SelectObject(staticMem, app.hBrCard);
        HGDIOBJ oldPen = SelectObject(staticMem, cache.hPenBorder);
        RoundRect(staticMem, cache.gdiCardX, cache.gdiCardY, cache.gdiCardRight, cache.gdiCardBottom, cache.gdiCardRad,
                  cache.gdiCardRad);

        SelectObject(staticMem, cache.hBrFace);
        SelectObject(staticMem, GetStockObject(NULL_PEN));
        Ellipse(staticMem, cache.icx - cache.ir, cache.icy - cache.ir, cache.icx + cache.ir, cache.icy + cache.ir);

        auto drawGdiMeterTrack = [&](int top, int bottom) {
            RECT rTrack{cache.gdiMeterBx0, top, cache.gdiMeterBx1, bottom};
            FillRect(staticMem, &rTrack, cache.hBrTrack);
            if (app.theme.highContrast) {
                SelectObject(staticMem, GetStockObject(NULL_BRUSH));
                SelectObject(staticMem, cache.hPenBorder);
                Rectangle(staticMem, rTrack.left, rTrack.top, rTrack.right, rTrack.bottom);
            }
        };
        drawGdiMeterTrack(cache.gdiMicTop, cache.gdiMicBottom);
        if (cache.gdiMeterBw > 1) {
            constexpr float kTickDbs[] = {-40.0f, -20.0f, -12.0f, -6.0f, 0.0f};
            const int tickY0 = cache.gdiMicBottom + std::max(1, scaleDpi(1, app.dpi));
            const int tickY1 = tickY0 + std::max(2, scaleDpi(3, app.dpi));
            SelectObject(staticMem, cache.hPenMeterTick);
            for (float db : kTickDbs) {
                const int tx = std::clamp(
                    cache.gdiMeterBx0 + static_cast<int>(std::lround(nomi::dbfsToMeterFraction(db) * cache.gdiMeterBw)),
                    cache.gdiMeterBx0, cache.gdiMeterBx1 - 1);
                MoveToEx(staticMem, tx, tickY0, nullptr);
                LineTo(staticMem, tx, tickY1);
            }
        }
        if (showSpeakerMeter) {
            drawGdiMeterTrack(cache.gdiSpkTop, cache.gdiSpkBottom);
        }

        SelectObject(staticMem, oldPen);
        SelectObject(staticMem, oldBr);
    }
}

void drawStatusHeader(HDC hdc, const RECT& rc, const RECT& rcPaint, AppState& app) {
    const UINT dpi = app.dpi;
    const auto& theme = app.theme;
    const bool showSpeakerMeter = app.currentLayout.showSpeakerMeter;
    const int baseH = showSpeakerMeter ? nomi::kHeaderHeightDuplex : nomi::kHeaderHeightCompact;
    int w = rc.right - rc.left;
    int h = scaleDpi(baseH, dpi);
    if (!hdc || w <= 0 || h <= 0) return;

    const bool backbufferResized = (!app.headerGdi.bmp || app.headerGdi.width != w || app.headerGdi.height != h);
    HDC mem = app.headerGdi.ensure(hdc, w, h);
    HDC staticMem = app.headerStaticGdi.ensure(hdc, w, h);
    if (!mem || !staticMem) return;

    auto& cache = app.headerCache;
    if (backbufferResized) {
        cache.backbufferValid = false;
    }
    if (!cache.ensureDpiResources(dpi, app.gdiplusOk, app.themeGeneration, theme)) return;

    if (cache.staticState.needsRebuild(w, h, dpi, showSpeakerMeter, app.gdiplusOk, app.themeGeneration)) {
        cache.computeGeometry(w, h, dpi, showSpeakerMeter);
        rebuildHeaderStaticLayer(staticMem, w, h, showSpeakerMeter, app);
        cache.staticState.markBuilt(w, h, dpi, showSpeakerMeter, app.gdiplusOk, app.themeGeneration);
        cache.backbufferValid = false;
    }

    const auto& st = app.lastStatus;
    const bool effectiveMuted = st.connected && st.muted;

    int ringBright = nomi::computeRingBright(st.connected, st.muted, app.smoothMic, app.smoothSpk, app.animPhase,
                                             theme.highContrast);
    nomi::ColorRgb ringCol =
        theme.highContrast
            ? (effectiveMuted ? theme.ringMuted : (st.connected ? theme.ringConnected : theme.ringIdle))
            : (effectiveMuted ? theme.ringMuted
                              : nomi::rgb(static_cast<uint8_t>(ringBright), static_cast<uint8_t>(ringBright),
                                          static_cast<uint8_t>(std::min(255, ringBright + 10))));
    nomi::ColorRgb eyeCol = effectiveMuted ? theme.eyeMuted : (st.connected ? theme.eyeConnected : theme.eyeIdle);

    auto drawHaloAndEyesGp = [&](Gdiplus::Graphics& gfx) {
        // Dynamic halo ring
        cache.gpRingPen->SetColor(toGpColor(ringCol));
        cache.gpRingPen->SetWidth(st.connected ? cache.ringWConnected : cache.ringWIdle);
        gfx.DrawEllipse(cache.gpRingPen.get(), cache.cx - cache.r, cache.cy - cache.r, cache.r * 2.0f, cache.r * 2.0f);

        // Dynamic NOMI eyes
        if (effectiveMuted) {
            cache.gpEyePen->SetColor(toGpColor(eyeCol));
            gfx.DrawLine(cache.gpEyePen.get(), cache.cx - cache.eyeMutedOuter, cache.eyeY,
                         cache.cx - cache.eyeMutedInner, cache.eyeY);
            gfx.DrawLine(cache.gpEyePen.get(), cache.cx + cache.eyeMutedInner, cache.eyeY,
                         cache.cx + cache.eyeMutedOuter, cache.eyeY);
        } else {
            float eyeH = scaleDpiF(9.0f + app.smoothMic * 6.5f, dpi);
            cache.gpEyeBrush->SetColor(toGpColor(eyeCol));

            cache.gpScratchPath->Reset();
            addRoundedRectPath(*cache.gpScratchPath, cache.cx - cache.eyeOffX - cache.eyeW, cache.eyeY - eyeH,
                               cache.eyeW * 2.0f, eyeH * 2.0f, cache.eyeW);
            gfx.FillPath(cache.gpEyeBrush.get(), cache.gpScratchPath.get());

            cache.gpScratchPath->Reset();
            addRoundedRectPath(*cache.gpScratchPath, cache.cx + cache.eyeOffX - cache.eyeW, cache.eyeY - eyeH,
                               cache.eyeW * 2.0f, eyeH * 2.0f, cache.eyeW);
            gfx.FillPath(cache.gpEyeBrush.get(), cache.gpScratchPath.get());
        }
    };

    auto drawHaloAndEyesGdi = [&](HDC targetDc) {
        HPEN penRing = cache.ensureGdiRingPen(ringCol, st.connected ? cache.gdiRingWConnected : cache.gdiRingWIdle);
        HBRUSH brEye = effectiveMuted ? cache.hBrEyeMuted : (st.connected ? cache.hBrEyeConnected : cache.hBrEyeIdle);
        HPEN penEye = effectiveMuted ? cache.hPenEyeMuted : (st.connected ? cache.hPenEyeConnected : cache.hPenEyeIdle);

        HGDIOBJ oldBr = SelectObject(targetDc, GetStockObject(NULL_BRUSH));
        HGDIOBJ oldPen = SelectObject(targetDc, penRing);
        Ellipse(targetDc, cache.icx - cache.ir, cache.icy - cache.ir, cache.icx + cache.ir, cache.icy + cache.ir);

        SelectObject(targetDc, brEye);
        SelectObject(targetDc, penEye);
        if (effectiveMuted) {
            MoveToEx(targetDc, cache.icx - cache.gdiEyeMutedOuter, cache.gdiEyeY, nullptr);
            LineTo(targetDc, cache.icx - cache.gdiEyeMutedInner, cache.gdiEyeY);
            MoveToEx(targetDc, cache.icx + cache.gdiEyeMutedInner, cache.gdiEyeY, nullptr);
            LineTo(targetDc, cache.icx + cache.gdiEyeMutedOuter, cache.gdiEyeY);
        } else {
            int eh = scaleDpi(static_cast<int>(9 + app.smoothMic * 6.5f), dpi);
            RoundRect(targetDc, cache.icx - cache.gdiEyeOffX - cache.gdiEyeW, cache.gdiEyeY - eh,
                      cache.icx - cache.gdiEyeOffX + cache.gdiEyeW, cache.gdiEyeY + eh, cache.gdiEyeRad,
                      cache.gdiEyeRad);
            RoundRect(targetDc, cache.icx + cache.gdiEyeOffX - cache.gdiEyeW, cache.gdiEyeY - eh,
                      cache.icx + cache.gdiEyeOffX + cache.gdiEyeW, cache.gdiEyeY + eh, cache.gdiEyeRad,
                      cache.gdiEyeRad);
        }

        SelectObject(targetDc, oldPen);
        SelectObject(targetDc, oldBr);
    };

    const nomi::PixelRect halo = nomi::computeHeaderHaloRectPx(w, h, dpi, showSpeakerMeter);
    const nomi::PixelRect paintRect{static_cast<int>(rcPaint.left), static_cast<int>(rcPaint.top),
                                    static_cast<int>(rcPaint.right), static_cast<int>(rcPaint.bottom)};
    if (cache.backbufferValid && halo.contains(paintRect)) {
        BitBlt(mem, halo.left, halo.top, halo.width(), halo.height(), staticMem, halo.left, halo.top, SRCCOPY);
        if (app.gdiplusOk) {
            Gdiplus::Graphics gfx(mem);
            gfx.SetClip(Gdiplus::Rect(halo.left, halo.top, halo.width(), halo.height()));
            gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
            drawHaloAndEyesGp(gfx);
        } else {
            const int savedDc = SaveDC(mem);
            IntersectClipRect(mem, halo.left, halo.top, halo.right, halo.bottom);
            drawHaloAndEyesGdi(mem);
            if (savedDc != 0) RestoreDC(mem, savedDc);
        }
        BitBlt(hdc, halo.left, halo.top, halo.width(), halo.height(), mem, halo.left, halo.top, SRCCOPY);
        return;
    }

    // Blit cached static background, card, NOMI face circle, and meter tracks
    BitBlt(mem, 0, 0, w, h, staticMem, 0, 0, SRCCOPY);

    nomi::ColorRgb spkBarCol = theme.spkBar;

    const uint64_t nowMs = GetTickCount64();
    const float micFrac = (st.connected && !effectiveMuted) ? app.micMeter.displayFraction() : 0.0f;
    const float micPeakFrac = (st.connected && !effectiveMuted) ? app.micMeter.peakHoldFraction() : 0.0f;
    const bool micClipFlash = st.connected && !effectiveMuted && app.micMeter.isClipFlashActive(nowMs);
    const float yellowFrac = nomi::dbfsToMeterFraction(nomi::kMicZoneYellowDbfs);
    const float redFrac = nomi::dbfsToMeterFraction(nomi::kMicZoneRedDbfs);
    const int subY0 = scaleDpi(48, dpi);
    const int subY1 = scaleDpi(68, dpi);
    bool bufHealthy = false;
    nomi::ColorRgb bufCol = theme.micBarMuted;
    int bufBarX = 0;
    int bufBarY = 0;
    int bufBarW = 0;
    int bufBarH = 0;
    int bufFillW = 0;
    if (st.connected) {
        // Fixed-column visual buffer pill + tabular-anchored slots so buffer fluctuations NEVER jitter the row!
        const bool isWireless = (st.activeTransport == nomi::ActiveTransport::WifiDuplex ||
                                 st.activeTransport == nomi::ActiveTransport::WifiMic ||
                                 st.activeTransport == nomi::ActiveTransport::Bluetooth);
        const float targetMs = nomi::getBufferPresetTuning(st.bufferPreset, isWireless).targetMs;
        const float fullScaleMs = std::max(30.0f, targetMs * 2.5f);
        const float fillFrac = effectiveMuted ? 0.0f : std::clamp(st.bufferMs / fullScaleMs, 0.0f, 1.0f);
        bufHealthy = !effectiveMuted && st.bufferMs >= (targetMs * 0.35f) && st.bufferMs <= (targetMs * 2.0f);
        bufCol = effectiveMuted ? theme.micBarMuted : (bufHealthy ? theme.ok : theme.warn);
        bufBarX = scaleDpi(132, dpi);
        bufBarW = scaleDpi(38, dpi);
        bufBarH = std::max(5, scaleDpi(6, dpi));
        bufBarY = subY0 + (subY1 - subY0 - bufBarH) / 2;
        bufFillW = static_cast<int>(std::lround(fillFrac * static_cast<float>(bufBarW)));
    }

    if (app.gdiplusOk) {
        Gdiplus::Graphics gfx(mem);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        drawHaloAndEyesGp(gfx);

        // Dynamic 3-zone mic meter fill + peak-hold marker + right-edge clip cap
        if (cache.meterBw > 0.5f) {
            const float fillW = std::clamp(micFrac, 0.0f, 1.0f) * cache.meterBw;
            if (fillW > 0.5f) {
                const float drawW = std::min(cache.meterBw, std::max(fillW, cache.meterBh));
                cache.gpScratchPath->Reset();
                addRoundedRectPath(*cache.gpScratchPath, cache.meterBx0, cache.micMeterBy, drawW, cache.meterBh,
                                   cache.meterBr);
                const Gdiplus::GraphicsState clipState = gfx.Save();
                gfx.SetClip(cache.gpScratchPath.get());

                const float yellowX = cache.meterBx0 + yellowFrac * cache.meterBw;
                const float redX = cache.meterBx0 + redFrac * cache.meterBw;
                const float fillEnd = cache.meterBx0 + drawW;

                const float greenEnd = std::min(fillEnd, yellowX);
                if (greenEnd > cache.meterBx0) {
                    cache.gpMeterFillBrush->SetColor(toGpColor(theme.micZoneGreen));
                    gfx.FillRectangle(cache.gpMeterFillBrush.get(), cache.meterBx0, cache.micMeterBy,
                                      greenEnd - cache.meterBx0, cache.meterBh);
                }
                const float yellowEnd = std::min(fillEnd, redX);
                if (yellowEnd > yellowX) {
                    cache.gpMeterFillBrush->SetColor(toGpColor(theme.micZoneYellow));
                    gfx.FillRectangle(cache.gpMeterFillBrush.get(), yellowX, cache.micMeterBy, yellowEnd - yellowX,
                                      cache.meterBh);
                }
                if (fillEnd > redX) {
                    cache.gpMeterFillBrush->SetColor(toGpColor(theme.micZoneRed));
                    gfx.FillRectangle(cache.gpMeterFillBrush.get(), redX, cache.micMeterBy, fillEnd - redX,
                                      cache.meterBh);
                }
                gfx.Restore(clipState);
            }

            if (micPeakFrac > 0.0f) {
                const float peakW = std::max(1.5f, scaleDpiF(2.0f, dpi));
                const float peakX = std::clamp(cache.meterBx0 + micPeakFrac * cache.meterBw - peakW * 0.5f,
                                               cache.meterBx0, cache.meterBx0 + cache.meterBw - peakW);
                cache.gpMeterFillBrush->SetColor(toGpColor(theme.micPeakMarker));
                gfx.FillRectangle(cache.gpMeterFillBrush.get(), peakX, cache.micMeterBy, peakW, cache.meterBh);
            }

            if (micClipFlash) {
                const float clipW = std::min(cache.meterBw, std::max(scaleDpiF(4.0f, dpi), cache.meterBh * 0.65f));
                cache.gpScratchPath->Reset();
                addRoundedRectPath(*cache.gpScratchPath, cache.meterBx0, cache.micMeterBy, cache.meterBw, cache.meterBh,
                                   cache.meterBr);
                const Gdiplus::GraphicsState clipState = gfx.Save();
                gfx.SetClip(cache.gpScratchPath.get());
                cache.gpMeterFillBrush->SetColor(toGpColor(theme.micZoneRed));
                gfx.FillRectangle(cache.gpMeterFillBrush.get(), cache.meterBx0 + cache.meterBw - clipW,
                                  cache.micMeterBy, clipW, cache.meterBh);
                gfx.Restore(clipState);
            }
        }

        // Dynamic speaker meter fill
        auto drawMeterFill = [&](float by, float level, nomi::ColorRgb fillCol) {
            float clamped = std::clamp(level, 0.0f, 1.0f);
            float fillW = clamped * cache.meterBw;
            if (fillW > 0.5f) {
                float drawW = std::min(cache.meterBw, std::max(fillW, cache.meterBh));
                cache.gpScratchPath->Reset();
                addRoundedRectPath(*cache.gpScratchPath, cache.meterBx0, by, drawW, cache.meterBh, cache.meterBr);
                cache.gpMeterFillBrush->SetColor(toGpColor(fillCol));
                gfx.FillPath(cache.gpMeterFillBrush.get(), cache.gpScratchPath.get());
            }
        };

        if (showSpeakerMeter) {
            drawMeterFill(cache.spkMeterBy, app.smoothSpk, spkBarCol);
        }

        // Connected buffer pill (reusing the single Gdiplus::Graphics instance)
        if (st.connected) {
            float rad = static_cast<float>(bufBarH) * 0.5f;
            cache.gpScratchPath->Reset();
            addRoundedRectPath(*cache.gpScratchPath, static_cast<float>(bufBarX), static_cast<float>(bufBarY),
                               static_cast<float>(bufBarW), static_cast<float>(bufBarH), rad);
            gfx.FillPath(cache.gpTrackBrush.get(), cache.gpScratchPath.get());
            if (theme.highContrast) gfx.DrawPath(cache.gpCardPen.get(), cache.gpScratchPath.get());
            if (bufFillW > 0) {
                float drawW = std::min(static_cast<float>(bufBarW),
                                       std::max(static_cast<float>(bufFillW), static_cast<float>(bufBarH)));
                cache.gpScratchPath->Reset();
                addRoundedRectPath(*cache.gpScratchPath, static_cast<float>(bufBarX), static_cast<float>(bufBarY),
                                   drawW, static_cast<float>(bufBarH), rad);
                cache.gpMeterFillBrush->SetColor(toGpColor(bufCol));
                gfx.FillPath(cache.gpMeterFillBrush.get(), cache.gpScratchPath.get());
            }
        }
    } else {
        // Clean GDI fallback when GDI+ is unavailable (reusing cached handles)
        drawHaloAndEyesGdi(mem);

        if (cache.gdiMeterBw > 0) {
            const int fillW = static_cast<int>(std::lround(std::clamp(micFrac, 0.0f, 1.0f) * cache.gdiMeterBw));
            if (fillW > 0) {
                const int yellowX = cache.gdiMeterBx0 + static_cast<int>(std::lround(yellowFrac * cache.gdiMeterBw));
                const int redX = cache.gdiMeterBx0 + static_cast<int>(std::lround(redFrac * cache.gdiMeterBw));
                const int fillEnd = cache.gdiMeterBx0 + fillW;

                const int greenEnd = std::min(fillEnd, yellowX);
                if (greenEnd > cache.gdiMeterBx0) {
                    RECT rGreen{cache.gdiMeterBx0, cache.gdiMicTop, greenEnd, cache.gdiMicBottom};
                    FillRect(mem, &rGreen, cache.hBrMicGreen);
                }
                const int yellowEnd = std::min(fillEnd, redX);
                if (yellowEnd > yellowX) {
                    RECT rYellow{yellowX, cache.gdiMicTop, yellowEnd, cache.gdiMicBottom};
                    FillRect(mem, &rYellow, cache.hBrMicYellow);
                }
                if (fillEnd > redX) {
                    RECT rRed{redX, cache.gdiMicTop, fillEnd, cache.gdiMicBottom};
                    FillRect(mem, &rRed, cache.hBrMicRed);
                }
            }
            if (micPeakFrac > 0.0f) {
                const int peakW = std::max(2, scaleDpi(2, dpi));
                const int peakX = std::clamp(
                    cache.gdiMeterBx0 + static_cast<int>(std::lround(micPeakFrac * cache.gdiMeterBw)) - peakW / 2,
                    cache.gdiMeterBx0, cache.gdiMeterBx1 - peakW);
                RECT rPeak{peakX, cache.gdiMicTop, peakX + peakW, cache.gdiMicBottom};
                FillRect(mem, &rPeak, cache.hBrMicPeak);
            }
            if (micClipFlash) {
                const int clipW = std::min(cache.gdiMeterBw, std::max(4, scaleDpi(4, dpi)));
                RECT rClip{cache.gdiMeterBx1 - clipW, cache.gdiMicTop, cache.gdiMeterBx1, cache.gdiMicBottom};
                FillRect(mem, &rClip, cache.hBrMicRed);
            }
        }

        auto drawGdiMeterFill = [&](int top, int bottom, float level, HBRUSH fillBrush) {
            int fillW = static_cast<int>(std::clamp(level, 0.0f, 1.0f) * cache.gdiMeterBw);
            if (fillW > 0) {
                RECT rFill{cache.gdiMeterBx0, top, cache.gdiMeterBx0 + fillW, bottom};
                FillRect(mem, &rFill, fillBrush);
            }
        };

        if (showSpeakerMeter) {
            drawGdiMeterFill(cache.gdiSpkTop, cache.gdiSpkBottom, app.smoothSpk, cache.hBrSpk);
        }

        // Connected buffer pill (reusing cached GDI brushes)
        if (st.connected) {
            RECT rTr{bufBarX, bufBarY, bufBarX + bufBarW, bufBarY + bufBarH};
            FillRect(mem, &rTr, cache.hBrTrack);
            if (theme.highContrast) {
                HGDIOBJ prevBrush = SelectObject(mem, GetStockObject(NULL_BRUSH));
                HGDIOBJ prevPen = SelectObject(mem, cache.hPenBorder);
                Rectangle(mem, rTr.left, rTr.top, rTr.right, rTr.bottom);
                SelectObject(mem, prevPen);
                SelectObject(mem, prevBrush);
            }
            if (bufFillW > 0) {
                RECT rFl{bufBarX, bufBarY, bufBarX + bufFillW, bufBarY + bufBarH};
                HBRUSH hFl = effectiveMuted ? cache.hBrMicMuted : (bufHealthy ? cache.hBrBufOk : cache.hBrBufWarn);
                FillRect(mem, &rFl, hFl);
            }
        }
    }

    // Crisp ClearType text info on right side of NOMI face
    SetBkMode(mem, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(mem, app.hFontBold);
    const bool wifiAttentionHeader = !st.connected && (st.transport == nomi::tr(nomi::StrId::StatusWifiUnpaired) ||
                                                       st.transport == nomi::tr(nomi::StrId::StatusWaitingPairing));
    SetTextColor(mem, static_cast<COLORREF>(st.connected ? theme.ok : (wifiAttentionHeader ? theme.warn : theme.text)));
    RECT rTitle{scaleDpi(132, dpi), scaleDpi(22, dpi), w - scaleDpi(26, dpi), scaleDpi(46, dpi)};
    std::wstring title = st.transport;
    if (effectiveMuted) title += nomi::tr(nomi::StrId::StatusMutedBadge);
    DrawTextW(mem, title.c_str(), -1, &rTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    SelectObject(mem, app.hFontSmall);
    if (st.connected) {
        // Fixed Slot 1 numeric ms (right-aligned inside 172..224 -> zero shift on 0.0 vs 14.2 vs 100.0)
        wchar_t msBuf[24]{};
        swprintf_s(msBuf, L"%.1fms", st.bufferMs);
        RECT rMs{scaleDpi(172, dpi), subY0, scaleDpi(224, dpi), subY1};
        SetTextColor(mem, static_cast<COLORREF>(theme.subText));
        DrawTextW(mem, msBuf, -1, &rMs, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        // Fixed Slot 2: Battery (strictly anchored at x=234..308)
        if (nomi::isValidBatteryPercent(st.battery)) {
            wchar_t battBuf[32]{};
            swprintf_s(battBuf, nomi::tr(nomi::StrId::HeaderBattSlotFmt), st.battery);
            RECT rBatt{scaleDpi(234, dpi), subY0, scaleDpi(308, dpi), subY1};
            SetTextColor(mem, static_cast<COLORREF>(st.battery <= 15 ? theme.warn : theme.subText));
            DrawTextW(mem, battBuf, -1, &rBatt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }

        // Fixed Slot 3: Dropouts (when > 0) or connection detail (strictly anchored at x=314..right)
        RECT rDetail{scaleDpi(314, dpi), subY0, w - scaleDpi(26, dpi), subY1};
        if (st.dropouts > 0) {
            wchar_t dropBuf[64]{};
            swprintf_s(dropBuf, nomi::tr(nomi::StrId::HeaderDropSlotFmt), static_cast<unsigned>(st.dropouts));
            SetTextColor(mem, static_cast<COLORREF>(theme.warn));
            DrawTextW(mem, dropBuf, -1, &rDetail, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        } else {
            SetTextColor(mem, static_cast<COLORREF>(theme.subText));
            DrawTextW(mem, st.detail.c_str(), -1, &rDetail, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
    } else {
        SetTextColor(mem, static_cast<COLORREF>(theme.subText));
        RECT rSub{scaleDpi(132, dpi), subY0, w - scaleDpi(26, dpi), subY1};
        DrawTextW(mem, st.detail.c_str(), -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    // Meter labels
    SetTextColor(mem, static_cast<COLORREF>(theme.subText));
    RECT rMicLbl{scaleDpi(132, dpi), scaleDpi(76, dpi), scaleDpi(186, dpi), scaleDpi(92, dpi)};
    DrawTextW(mem, nomi::tr(nomi::StrId::MeterWatchMic), -1, &rMicLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (showSpeakerMeter) {
        RECT rSpkLbl{scaleDpi(132, dpi), scaleDpi(100, dpi), scaleDpi(186, dpi), scaleDpi(116, dpi)};
        DrawTextW(mem, nomi::tr(nomi::StrId::MeterSpeakerOut), -1, &rSpkLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    // Footer line inside card (priority: validation hint > plain diagnostic error > Wi-Fi error > monitor suppressed >
    // output paused > no VB-Cable > plain ready)
    int footY = showSpeakerMeter ? 123 : 104;
    RECT rFoot{scaleDpi(132, dpi), scaleDpi(footY, dpi), w - scaleDpi(26, dpi), scaleDpi(footY + 17, dpi)};
    bool showValidationHint = !app.validationHint.empty() && GetTickCount64() < app.validationHintUntilMs;
    const nomi::StatusFooterDisplay footer = nomi::resolveStatusFooter(st, app.validationHint, showValidationHint);

    COLORREF footerColor = static_cast<COLORREF>(theme.subText);
    if (footer.tone == nomi::StatusFooterTone::Error) {
        footerColor = static_cast<COLORREF>(theme.err);
    } else if (footer.tone == nomi::StatusFooterTone::Warning) {
        footerColor = static_cast<COLORREF>(theme.warn);
    }
    SetTextColor(mem, footerColor);
    DrawTextW(mem, footer.text.c_str(), -1, &rFoot, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    cache.backbufferValid = true;
    if (oldFont && oldFont != HGDI_ERROR) SelectObject(mem, oldFont);
}

void drawSetupBanner(HDC hdc, const RECT& rc, AppState& app) {
    if (!hdc || !app.bannerState.visible) return;
    const UINT dpi = app.dpi;
    const auto& theme = app.theme;
    int w = rc.right - rc.left;
    int top = scaleDpi(app.currentLayout.bannerTop, dpi);
    int h = scaleDpi(app.currentLayout.bannerHeight, dpi);
    if (w <= scaleDpi(32, dpi) || h <= 0) return;

    HDC mem = app.bannerGdi.ensure(hdc, w, h);
    if (!mem) return;

    RECT full{0, 0, w, h};
    FillRect(mem, &full, app.hBrBg);

    int left = scaleDpi(14, dpi);
    int right = w - scaleDpi(14, dpi);
    int hdrH = scaleDpi(nomi::kSetupBannerHeaderHeight, dpi);
    int rowH = scaleDpi(nomi::kSetupBannerRowHeight, dpi);

    if (app.gdiplusOk) {
        Gdiplus::Graphics gfx(mem);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        float borderW = std::max(1.0f, scaleDpiF(theme.highContrast ? 2.0f : 1.0f, dpi));
        float bx = static_cast<float>(left);
        float bw = static_cast<float>(right - left);
        float bh = static_cast<float>(h) - borderW;
        float br = scaleDpiF(8.0f, dpi);

        Gdiplus::GraphicsPath cardPath;
        addRoundedRectPath(cardPath, bx, borderW * 0.5f, bw, bh, br);
        Gdiplus::SolidBrush bgBr(toGpColor(theme.bannerBg));
        gfx.FillPath(&bgBr, &cardPath);

        // Clip to card path and paint warm header strip
        gfx.SetClip(&cardPath);
        Gdiplus::SolidBrush hdrBr(toGpColor(theme.bannerHeader));
        gfx.FillRectangle(&hdrBr, bx, 0.0f, bw, static_cast<float>(hdrH));
        if (!app.bannerState.collapsed) {
            Gdiplus::Pen sepPen(toGpColor(theme.bannerSep), std::max(1.0f, scaleDpiF(1.0f, dpi)));
            gfx.DrawLine(&sepPen, bx, static_cast<float>(hdrH), bx + bw, static_cast<float>(hdrH));
            for (int i = 1; i < app.bannerState.missingCount; ++i) {
                float midY = static_cast<float>(hdrH + i * rowH);
                gfx.DrawLine(&sepPen, bx + scaleDpiF(10.0f, dpi), midY, bx + bw - scaleDpiF(10.0f, dpi), midY);
            }
        }
        gfx.ResetClip();

        Gdiplus::Pen borderPen(toGpColor(theme.bannerBorder), borderW);
        gfx.DrawPath(&borderPen, &cardPath);
    } else {
        HBRUSH brBg = app.hBrBannerBg ? app.hBrBannerBg : CreateSolidBrush(static_cast<COLORREF>(theme.bannerBg));
        HBRUSH brHdr =
            app.hBrBannerHeader ? app.hBrBannerHeader : CreateSolidBrush(static_cast<COLORREF>(theme.bannerHeader));
        bool ownBg = (brBg != app.hBrBannerBg);
        bool ownHdr = (brHdr != app.hBrBannerHeader);
        int borderPx = std::max(1, scaleDpi(theme.highContrast ? 2 : 1, dpi));
        HPEN penBorder = CreatePen(PS_SOLID, borderPx, static_cast<COLORREF>(theme.bannerBorder));
        HPEN penSep = CreatePen(PS_SOLID, std::max(1, scaleDpi(1, dpi)), static_cast<COLORREF>(theme.bannerSep));

        HGDIOBJ oldBr = SelectObject(mem, brBg);
        HGDIOBJ oldPen = SelectObject(mem, penBorder);
        int rad = scaleDpi(10, dpi);
        RoundRect(mem, left, 0, right, h, rad, rad);

        RECT rHdrBg{left + 1, 1, right - 1, std::min(h - 1, hdrH)};
        FillRect(mem, &rHdrBg, brHdr);

        SelectObject(mem, GetStockObject(NULL_BRUSH));
        SelectObject(mem, penBorder);
        RoundRect(mem, left, 0, right, h, rad, rad);

        if (!app.bannerState.collapsed) {
            SelectObject(mem, penSep);
            MoveToEx(mem, left + 1, hdrH, nullptr);
            LineTo(mem, right - 1, hdrH);
            for (int i = 1; i < app.bannerState.missingCount; ++i) {
                MoveToEx(mem, left + scaleDpi(10, dpi), hdrH + i * rowH, nullptr);
                LineTo(mem, right - scaleDpi(10, dpi), hdrH + i * rowH);
            }
        }

        SelectObject(mem, oldPen);
        SelectObject(mem, oldBr);
        if (ownBg) DeleteObject(brBg);
        if (ownHdr) DeleteObject(brHdr);
        DeleteObject(penBorder);
        DeleteObject(penSep);
    }

    SetBkMode(mem, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(mem, app.hFontBold);

    RECT rHdrTitle{left + scaleDpi(12, dpi), scaleDpi(6, dpi), right - scaleDpi(160, dpi), scaleDpi(28, dpi)};
    SetTextColor(mem, static_cast<COLORREF>(theme.highContrast ? theme.warn : theme.text));
    const wchar_t* bannerTitle = nomi::tr(nomi::StrId::BannerTitle);
    DrawTextW(mem, bannerTitle, -1, &rHdrTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT rMeasure = rHdrTitle;
    DrawTextW(mem, bannerTitle, -1, &rMeasure, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_CALCRECT);

    SelectObject(mem, app.hFontSmall);
    SetTextColor(mem, static_cast<COLORREF>(theme.subText));
    wchar_t countBuf[64]{};
    swprintf_s(countBuf, nomi::tr(nomi::StrId::BannerPendingCountFmt), app.bannerState.missingCount);
    RECT rCount{rMeasure.right, scaleDpi(7, dpi), right - scaleDpi(160, dpi), scaleDpi(28, dpi)};
    DrawTextW(mem, countBuf, -1, &rCount, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    if (app.bannerState.collapsed) {
        BitBlt(hdc, 0, top, w, h, mem, 0, 0, SRCCOPY);
        if (oldFont && oldFont != HGDI_ERROR) SelectObject(mem, oldFont);
        return;
    }

    auto drawTaggedLine = [&](int x, int y, int maxX, const wchar_t* prefix, const wchar_t* highlight,
                              const wchar_t* suffix, nomi::ColorRgb highlightColor) {
        int curX = x;
        int lineH = scaleDpi(18, dpi);
        auto drawSeg = [&](const wchar_t* txt, HFONT font, nomi::ColorRgb col) {
            if (!txt || !*txt || curX >= maxX) return;
            SelectObject(mem, font);
            SetTextColor(mem, static_cast<COLORREF>(col));
            RECT rDraw{curX, y, maxX, y + lineH};
            DrawTextW(mem, txt, -1, &rDraw, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT rCalc = rDraw;
            DrawTextW(mem, txt, -1, &rCalc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_CALCRECT);
            curX = rCalc.right;
        };
        drawSeg(prefix, app.hFontBold, theme.text);
        drawSeg(highlight, app.hFontBold, highlightColor);
        drawSeg(suffix, app.hFontSmall, theme.subText);
    };

    int rowY = hdrH;
    if (app.bannerState.hasVbCableRow()) {
        int maxTextXLogical = 346;
        if (app.currentLayout.showBannerVbRepair && app.currentLayout.btnSetupVbRepair.w > 0) {
            maxTextXLogical = app.currentLayout.btnSetupVbRepair.x - 6;
        } else if (app.currentLayout.showBannerSoundSettings && app.currentLayout.btnSetupSoundSettings.w > 0) {
            maxTextXLogical = app.currentLayout.btnSetupSoundSettings.x - 6;
        } else if (app.currentLayout.showBannerVbCable && app.currentLayout.btnSetupVbCable.w > 0) {
            maxTextXLogical = app.currentLayout.btnSetupVbCable.x - 6;
        }
        const int maxTextX = scaleDpi(std::max(120, maxTextXLogical), dpi);
        const wchar_t* prefix = nomi::tr(nomi::StrId::BannerVbVirtualMicTitle);
        const wchar_t* highlight = nomi::tr(nomi::StrId::BannerVbCableMissing);
        const wchar_t* suffix = L"";
        const wchar_t* subText = nomi::tr(nomi::StrId::BannerVbCableDesc);
        nomi::ColorRgb highlightColor = theme.warn;

        switch (app.bannerState.vbCableHealth) {
        case nomi::VbCableHealthStatus::MissingDriver:
            prefix = nomi::tr(nomi::StrId::BannerVbCableTitle);
            highlight = nomi::tr(nomi::StrId::BannerVbCableMissing);
            suffix = nomi::tr(nomi::StrId::BannerVbCableRequired);
            subText = nomi::tr(nomi::StrId::BannerVbCableDesc);
            break;
        case nomi::VbCableHealthStatus::InputDisabled:
            highlight = nomi::tr(nomi::StrId::BannerVbInputDisabled);
            subText = nomi::tr(nomi::StrId::BannerVbInputDisabledDesc);
            break;
        case nomi::VbCableHealthStatus::InputMutedOrLowVolume:
            highlight = nomi::tr(nomi::StrId::BannerVbInputMuted);
            subText = nomi::tr(nomi::StrId::BannerVbInputMutedDesc);
            break;
        case nomi::VbCableHealthStatus::OutputDisabledOrMissing:
            highlight = nomi::tr(nomi::StrId::BannerVbOutputDisabled);
            subText = nomi::tr(nomi::StrId::BannerVbOutputDisabledDesc);
            break;
        case nomi::VbCableHealthStatus::OutputMutedOrLowVolume:
            highlight = nomi::tr(nomi::StrId::BannerVbOutputMuted);
            subText = nomi::tr(nomi::StrId::BannerVbOutputMutedDesc);
            break;
        case nomi::VbCableHealthStatus::Healthy:
            if (app.bannerState.needDefaultMicHint) {
                highlight = nomi::tr(nomi::StrId::BannerVbNotDefaultMic);
                subText = nomi::tr(nomi::StrId::BannerVbNotDefaultMicDesc);
                highlightColor = theme.accent;
            }
            break;
        }

        drawTaggedLine(left + scaleDpi(12, dpi), rowY + scaleDpi(6, dpi), maxTextX, prefix, highlight, suffix,
                       highlightColor);
        SelectObject(mem, app.hFontSmall);
        SetTextColor(mem, static_cast<COLORREF>(theme.subText));
        RECT rSub{left + scaleDpi(12, dpi), rowY + scaleDpi(25, dpi), maxTextX, rowY + scaleDpi(42, dpi)};
        DrawTextW(mem, subText, -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        rowY += rowH;
    }

    if (app.bannerState.needAdb) {
        drawTaggedLine(left + scaleDpi(12, dpi), rowY + scaleDpi(6, dpi), scaleDpi(294, dpi),
                       nomi::tr(nomi::StrId::BannerAdbTitle), nomi::tr(nomi::StrId::BannerAdbMissing),
                       nomi::tr(nomi::StrId::BannerAdbUsbOnly), theme.warn);
        SelectObject(mem, app.hFontSmall);
        SetTextColor(mem, static_cast<COLORREF>(theme.subText));
        const wchar_t* adbSub = nomi::tr(app.lastStatus.usbHardwarePresent ? nomi::StrId::BannerAdbDescDock
                                                                           : nomi::StrId::BannerAdbDescNoDock);
        RECT rSub{left + scaleDpi(12, dpi), rowY + scaleDpi(25, dpi), scaleDpi(294, dpi), rowY + scaleDpi(42, dpi)};
        DrawTextW(mem, adbSub, -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        rowY += rowH;
    }

    if (app.bannerState.needWatchApp) {
        drawTaggedLine(left + scaleDpi(12, dpi), rowY + scaleDpi(6, dpi), scaleDpi(346, dpi),
                       nomi::tr(nomi::StrId::BannerWatchAppTitle),
                       nomi::tr(app.lastStatus.watchAppInstalling ? nomi::StrId::BannerWatchAppInstalling
                                                                  : nomi::StrId::BannerWatchAppMissing),
                       nomi::tr(nomi::StrId::BannerWatchAppUsbOneClick), theme.warn);
        SelectObject(mem, app.hFontSmall);
        const bool hasInstallErr = !app.lastStatus.watchAppInstalling && !app.lastStatus.watchAppInstallError.empty();
        SetTextColor(mem, static_cast<COLORREF>(hasInstallErr ? theme.err : theme.subText));
        const wchar_t* watchSub = app.lastStatus.watchAppInstalling
                                      ? nomi::tr(nomi::StrId::BannerWatchAppDescInstalling)
                                      : (hasInstallErr ? app.lastStatus.watchAppInstallError.c_str()
                                                       : nomi::tr(nomi::StrId::BannerWatchAppDesc));
        RECT rSub{left + scaleDpi(12, dpi), rowY + scaleDpi(25, dpi), scaleDpi(346, dpi), rowY + scaleDpi(42, dpi)};
        DrawTextW(mem, watchSub, -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        rowY += rowH;
    }

    if (app.bannerState.needBtPairing) {
        int maxTextXLogical = 346;
        if (app.currentLayout.showBannerBtPairing && app.currentLayout.btnSetupBtSettings.w > 0) {
            maxTextXLogical = app.currentLayout.btnSetupBtSettings.x - 6;
        }
        const int maxTextX = scaleDpi(std::max(120, maxTextXLogical), dpi);
        drawTaggedLine(left + scaleDpi(12, dpi), rowY + scaleDpi(6, dpi), maxTextX,
                       nomi::tr(nomi::StrId::BannerBtPairingTitle), nomi::tr(nomi::StrId::BannerBtPairingMissing), L"",
                       theme.warn);
        SelectObject(mem, app.hFontSmall);
        SetTextColor(mem, static_cast<COLORREF>(theme.subText));
        RECT rSub{left + scaleDpi(12, dpi), rowY + scaleDpi(25, dpi), maxTextX, rowY + scaleDpi(42, dpi)};
        DrawTextW(mem, nomi::tr(nomi::StrId::BannerBtPairingDesc), -1, &rSub,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        rowY += rowH;
    }

    BitBlt(hdc, 0, top, w, h, mem, 0, 0, SRCCOPY);
    if (oldFont && oldFont != HGDI_ERROR) SelectObject(mem, oldFont);
}

void createUiControls(HWND hwnd, AppState& app) {
    const UINT dpi = app.dpi;
    app.controls.clear();

    auto registerControl = [&](HWND ctl, FontKind font = FontKind::Normal, bool isCombo = false,
                               ControlThemeKind themeKind = ControlThemeKind::None) {
        app.controls.push_back(ControlMeta{ctl, font, isCombo, themeKind});
        applyControlTheme(ctl, themeKind, app.theme.highContrast);
        HFONT f = app.hFont;
        if (font == FontKind::Bold)
            f = app.hFontBold;
        else if (font == FontKind::Small)
            f = app.hFontSmall;
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
        return ctl;
    };

    auto mkLabel = [&](const wchar_t* text, FontKind font = FontKind::Normal) {
        HWND ctl = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 10, 10, hwnd, nullptr,
                                   app.hInst, nullptr);
        return registerControl(ctl, font, false, ControlThemeKind::None);
    };

    auto mkButton = [&](int id, const wchar_t* text, DWORD style, FontKind font = FontKind::Normal) {
        HWND ctl = CreateWindowExW(0, L"BUTTON", text, style, 0, 0, 10, 10, hwnd,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), app.hInst, nullptr);
        return registerControl(ctl, font, false, ControlThemeKind::Explorer);
    };

    auto mkCombo = [&](int id) {
        HWND ctl = CreateWindowExW(
            0, L"COMBOBOX", nullptr,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL, 0,
            0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), app.hInst, nullptr);
        SendMessageW(ctl, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), scaleDpi(20, dpi));
        SendMessageW(ctl, CB_SETITEMHEIGHT, 0, scaleDpi(24, dpi));
        return registerControl(ctl, FontKind::Normal, true, ControlThemeKind::ComboCfd);
    };

    auto mkEdit = [&](int id, const wchar_t* text, DWORD extraStyle) {
        HWND ctl = CreateWindowExW(0, L"EDIT", text,
                                   WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | extraStyle, 0, 0,
                                   10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), app.hInst, nullptr);
        return registerControl(ctl, FontKind::Normal, false, ControlThemeKind::Explorer);
    };

    auto mkSlider = [&](int id) {
        HWND ctl =
            CreateWindowExW(0, TRACKBAR_CLASSW, nullptr, WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, 0,
                            0, 10, 10, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), app.hInst, nullptr);
        return registerControl(ctl, FontKind::Normal, false, ControlThemeKind::Explorer);
    };

    // Fixed top tab bar
    app.btnTabGeneral = mkButton(ID_TAB_GENERAL, nomi::tr(nomi::StrId::TabGeneral),
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnTabWatchLab = mkButton(ID_TAB_WATCH_LAB, nomi::tr(nomi::StrId::TabWatchLab),
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);

    // Watch Lab tab controls (shown dynamically when Watch Lab tab is active)
    app.chkLabDoorSentinel = mkButton(ID_CHK_LAB_DOOR_SENTINEL, nomi::tr(nomi::StrId::LabDoorSentinelToggle),
                                      WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX);
    app.lblLabDoorAction = mkLabel(nomi::tr(nomi::StrId::LabDoorActionLabel));
    app.cbLabDoorAction = mkCombo(ID_COMBO_LAB_DOOR_ACTION);
    SendMessageW(app.cbLabDoorAction, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LabDoorActionNotify)));
    SendMessageW(app.cbLabDoorAction, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LabDoorActionMedia)));
    SendMessageW(app.cbLabDoorAction, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LabDoorActionBossKey)));
    SendMessageW(app.cbLabDoorAction, CB_SETCURSEL, static_cast<WPARAM>(app.config.doorSentinelAction), 0);

    app.lblLabDoorSens = mkLabel(nomi::tr(nomi::StrId::LabDoorSensLabel));
    app.btnLabDoorSensLow = mkButton(ID_BTN_LAB_DOOR_SENS_LOW, nomi::tr(nomi::StrId::LabDoorSensLow),
                                     WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnLabDoorSensMed = mkButton(ID_BTN_LAB_DOOR_SENS_MED, nomi::tr(nomi::StrId::LabDoorSensMed),
                                     WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnLabDoorSensHigh = mkButton(ID_BTN_LAB_DOOR_SENS_HIGH, nomi::tr(nomi::StrId::LabDoorSensHigh),
                                      WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnLabDoorUpload = mkButton(ID_BTN_LAB_DOOR_UPLOAD, nomi::tr(nomi::StrId::LabDoorUploadBtn),
                                    WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnLabDoorReset = mkButton(ID_BTN_LAB_DOOR_RESET, nomi::tr(nomi::StrId::LabDoorResetBtn),
                                   WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnLabDoorDryRun = mkButton(ID_BTN_LAB_DOOR_DRY_RUN, nomi::tr(nomi::StrId::LabDoorDryRunBtn),
                                    WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.lblLabDoorHint = mkLabel(L"", FontKind::Small);

    app.chkLabRoomEq =
        mkButton(ID_CHK_LAB_ROOM_EQ, nomi::tr(nomi::StrId::LabRoomEqToggle), WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX);
    app.btnLabTestAlert = mkButton(ID_BTN_LAB_TEST_ALERT, nomi::tr(nomi::StrId::LabTestDeskAlertBtn),
                                   WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);

    // Persistent bottom feedback bar close button
    app.btnFeedbackClose =
        mkButton(ID_BTN_FEEDBACK_CLOSE, L"\u00D7", WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);

    // Inline Room Auto-EQ buttons (initially hidden; shown dynamically inside Sensor Telemetry card)
    app.btnRoomEqCal = mkButton(ID_BTN_ROOM_EQ_CAL, nomi::tr(nomi::StrId::BtnRoomEqCalibrate),
                                WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnRoomEqCancel = mkButton(ID_BTN_ROOM_EQ_CANCEL, nomi::tr(nomi::StrId::BtnRoomEqCancel),
                                   WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnRoomEqReset = mkButton(ID_BTN_ROOM_EQ_RESET, nomi::tr(nomi::StrId::BtnRoomEqResetFlat),
                                  WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);

    // Inline setup banner buttons (initially hidden; shown dynamically by applyAdaptiveLayout)
    app.btnSetupToggle = mkButton(ID_BTN_SETUP_TOGGLE, nomi::tr(nomi::StrId::BannerCollapse),
                                  WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnSetupRecheck = mkButton(ID_BTN_SETUP_RECHECK, nomi::tr(nomi::StrId::BannerRecheck),
                                   WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnSetupVbCable = mkButton(ID_BTN_SETUP_VBCABLE, nomi::tr(nomi::StrId::BannerVbCableBtn),
                                   WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnSetupVbRepair = mkButton(ID_BTN_SETUP_VB_REPAIR, nomi::tr(nomi::StrId::BannerVbRepairBtn),
                                    WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnSetupSoundSettings = mkButton(ID_BTN_SETUP_SOUND_SETTINGS, nomi::tr(nomi::StrId::BannerSoundSettingsBtn),
                                         WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnSetupAdb = mkButton(ID_BTN_SETUP_ADB, nomi::tr(nomi::StrId::BannerAdbBtn),
                               WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnSetupWifi = mkButton(ID_BTN_SETUP_WIFI, nomi::tr(nomi::StrId::BannerWifiBtn),
                                WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnSetupInstallApk = mkButton(ID_BTN_SETUP_INSTALL_APK, nomi::tr(nomi::StrId::BannerWatchAppBtn),
                                      WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.btnSetupBtSettings = mkButton(ID_BTN_SETUP_BT_SETTINGS, nomi::tr(nomi::StrId::BannerBtSettingsBtn),
                                      WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);

    // Mode Section + compact language selector
    app.lblModeTitle = mkLabel(nomi::tr(nomi::StrId::ModeSectionTitle), FontKind::Bold);
    app.lblLanguage = mkLabel(nomi::tr(nomi::StrId::LblLanguage));
    app.cbLanguage = mkCombo(ID_COMBO_LANGUAGE);
    SendMessageW(app.cbLanguage, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LangAuto)));
    SendMessageW(app.cbLanguage, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LangEnglish)));
    SendMessageW(app.cbLanguage, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LangChinese)));
    int langIdx = static_cast<int>(app.config.language);
    if (langIdx < 0 || langIdx > 2) langIdx = 0;
    SendMessageW(app.cbLanguage, CB_SETCURSEL, langIdx, 0);

    app.rbAuto = mkButton(ID_RADIO_AUTO, nomi::tr(nomi::StrId::ModeAuto),
                          WS_CHILD | WS_VISIBLE | WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON);
    app.rbUsb = mkButton(ID_RADIO_USB, nomi::tr(nomi::StrId::ModeUsb), WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON);
    app.rbWifi = mkButton(ID_RADIO_WIFI, nomi::tr(nomi::StrId::ModeWifi), WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON);
    app.rbWifiMic =
        mkButton(ID_RADIO_WIFI_MIC, nomi::tr(nomi::StrId::ModeWifiMic), WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON);
    app.rbBt = mkButton(ID_RADIO_BT, nomi::tr(nomi::StrId::ModeBt), WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON);

    SendMessageW(getActiveModeRadio(app), BM_SETCHECK, BST_CHECKED, 0);

    // USB device selector
    app.lblUsb = mkLabel(nomi::tr(nomi::StrId::LblUsbDevice));
    app.cbUsb = mkCombo(ID_COMBO_USB);
    populateUsbDeviceCombo(app, app.config.usbSerial);

    // Bluetooth device selector
    app.lblBt = mkLabel(nomi::tr(nomi::StrId::LblBtDevice));
    app.cbBt = mkCombo(ID_COMBO_BT);

    // Wi-Fi settings controls (#66, shown in Wifi / WifiMic / Auto)
    app.lblWifiIp = mkLabel(nomi::tr(nomi::StrId::LblWifiIp));
    app.edWifiIp = mkEdit(ID_EDIT_WIFI_IP, app.config.wifiManualIp.c_str(), 0);
    SendMessageW(app.edWifiIp, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::CueWifiIp)));

    app.lblWifiPort = mkLabel(nomi::tr(nomi::StrId::LblWifiPort));
    std::wstring portText = std::to_wstring(app.config.wifiUplinkPort);
    app.edWifiPort = mkEdit(ID_EDIT_WIFI_PORT, portText.c_str(), ES_NUMBER);

    app.btnWifiApply = mkButton(ID_BTN_WIFI_APPLY, nomi::tr(nomi::StrId::BtnWifiApply),
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON);

    app.lblWifiBind = mkLabel(nomi::tr(nomi::StrId::LblWifiBind));
    app.cbWifiBind = mkCombo(ID_COMBO_WIFI_BIND);

    app.lblWifiPair = mkLabel(nomi::tr(nomi::StrId::LblWifiPair));
    app.lblWifiPairStatus = mkLabel(nomi::tr(nomi::StrId::WifiPairUnpaired));
    app.btnWifiRotateKey = mkButton(ID_BTN_WIFI_ROTATE_KEY, nomi::tr(nomi::StrId::BtnWifiRotateKey),
                                    WS_CHILD | WS_VISIBLE | WS_DISABLED | WS_TABSTOP | BS_PUSHBUTTON);
    app.btnWifiUnpair = mkButton(ID_BTN_WIFI_UNPAIR, nomi::tr(nomi::StrId::BtnWifiUnpair),
                                 WS_CHILD | WS_VISIBLE | WS_DISABLED | WS_TABSTOP | BS_PUSHBUTTON);
    app.btnWifiMismatchUsb = mkButton(ID_BTN_WIFI_MISMATCH_USB, nomi::tr(nomi::StrId::BtnWifiMismatchUsb),
                                      WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, FontKind::Small);
    app.edWifiPairCode = mkEdit(ID_EDIT_WIFI_PAIR_CODE, L"", ES_CENTER);
    SendMessageW(app.edWifiPairCode, EM_SETLIMITTEXT, 24, 0);
    SendMessageW(app.edWifiPairCode, EM_SETCUEBANNER, TRUE,
                 reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::CueWifiPairCode)));
    app.btnWifiPairRefresh = mkButton(ID_BTN_WIFI_PAIR_REFRESH, nomi::tr(nomi::StrId::BtnWifiPairRefresh),
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON);
    app.btnWifiPairConfirm = mkButton(ID_BTN_WIFI_PAIR_CONFIRM, nomi::tr(nomi::StrId::BtnWifiPairConfirm),
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON);

    // Audio settings section
    app.lblAudioTitle = mkLabel(nomi::tr(nomi::StrId::AudioSectionTitle), FontKind::Bold);

    app.lblOut = mkLabel(nomi::tr(nomi::StrId::LblOutputDevice));
    app.cbOut = mkCombo(ID_COMBO_OUT);

    app.lblLoop = mkLabel(nomi::loopDeviceLabel(true));
    app.cbLoop = mkCombo(ID_COMBO_LOOP);

    app.lblBufferPreset = mkLabel(nomi::tr(nomi::StrId::LblBufferPreset));
    app.cbBufferPreset = mkCombo(ID_COMBO_BUFFER_PRESET);
    SendMessageW(app.cbBufferPreset, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::BufferPresetLow)));
    SendMessageW(app.cbBufferPreset, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::BufferPresetBalanced)));
    SendMessageW(app.cbBufferPreset, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::BufferPresetStable)));
    int presetIdx = static_cast<int>(app.config.bufferPreset);
    if (presetIdx < 0 || presetIdx > 2) presetIdx = static_cast<int>(nomi::BufferPreset::Balanced);
    SendMessageW(app.cbBufferPreset, CB_SETCURSEL, presetIdx, 0);

    app.lblNoiseSupp = mkLabel(nomi::tr(nomi::StrId::LblNoiseSuppression));
    app.cbNoiseSupp = mkCombo(ID_COMBO_NOISE_SUPP);
    SendMessageW(app.cbNoiseSupp, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::NoiseSuppOff)));
    SendMessageW(app.cbNoiseSupp, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::NoiseSuppRnnoise)));
    SendMessageW(app.cbNoiseSupp, CB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::NoiseSuppLegacyGate)));
    int nsIdx = 0;
    if (app.config.noiseSuppression == nomi::NoiseSuppressionMode::Rnnoise) {
        nsIdx = 1;
    } else if (app.config.noiseSuppression == nomi::NoiseSuppressionMode::LegacyGate) {
        nsIdx = 2;
    }
    SendMessageW(app.cbNoiseSupp, CB_SETCURSEL, nsIdx, 0);

    app.lblNoiseLevel = mkLabel(nomi::noiseLevelLabel(app.config.noiseSuppression));
    app.slNoiseLevel = mkSlider(ID_SLIDER_NOISE_LEVEL);
    app.lblNoiseLevelVal = mkLabel(L"");
    syncNoiseLevelControl(app);

    // Gain sliders
    int micPos = nomi::micGainToSliderPos(app.config.micGain);
    app.config.micGain = micPos / 10.0f;
    wchar_t micBuf[16]{};
    swprintf_s(micBuf, L"%.1fx", app.config.micGain);

    app.lblMic = mkLabel(nomi::tr(nomi::StrId::LblMicGain));
    app.slMic = mkSlider(ID_SLIDER_MIC);
    SendMessageW(app.slMic, TBM_SETRANGE, TRUE, MAKELPARAM(nomi::kMicSliderMin, nomi::kMicSliderMax));
    SendMessageW(app.slMic, TBM_SETPOS, TRUE, micPos);
    app.lblMicVal = mkLabel(micBuf);

    int spkPos = nomi::speakerGainToSliderPos(app.config.speakerGain);
    app.config.speakerGain = spkPos / 10.0f;
    wchar_t spkBuf[16]{};
    swprintf_s(spkBuf, L"%.1fx", app.config.speakerGain);

    app.lblSpk = mkLabel(nomi::tr(nomi::StrId::LblSpeakerVol));
    app.slSpk = mkSlider(ID_SLIDER_SPK);
    SendMessageW(app.slSpk, TBM_SETRANGE, TRUE, MAKELPARAM(nomi::kSpkSliderMin, nomi::kSpkSliderMax));
    SendMessageW(app.slSpk, TBM_SETPOS, TRUE, spkPos);
    app.lblSpkVal = mkLabel(spkBuf);

    // Local monitor output selector and independent monitor volume slider (0%..100%)
    app.lblMonitorDev = mkLabel(nomi::loopDeviceLabel(false));
    app.cbMonitorDev = mkCombo(ID_COMBO_MONITOR);

    int monPos = nomi::monitorGainToSliderPos(app.config.monitorGain);
    app.config.monitorGain = nomi::monitorSliderPosToGain(monPos);
    wchar_t monBuf[16]{};
    swprintf_s(monBuf, L"%d%%", monPos);

    app.lblMonitorVol = mkLabel(nomi::tr(nomi::StrId::LblMonitorVol));
    app.slMonitorVol = mkSlider(ID_SLIDER_MONITOR);
    SendMessageW(app.slMonitorVol, TBM_SETRANGE, TRUE, MAKELPARAM(nomi::kMonitorSliderMin, nomi::kMonitorSliderMax));
    SendMessageW(app.slMonitorVol, TBM_SETPOS, TRUE, monPos);
    app.lblMonitorVolVal = mkLabel(monBuf);

    // Checkboxes
    app.chkEcho = mkButton(ID_CHK_ECHO, nomi::tr(nomi::StrId::ChkEchoInterlock),
                           WS_CHILD | WS_VISIBLE | WS_GROUP | WS_TABSTOP | BS_AUTOCHECKBOX);
    app.chkAutostart = mkButton(ID_CHK_AUTOSTART, nomi::tr(nomi::StrId::ChkAutostart),
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX);
    app.chkMonitor = mkButton(ID_CHK_MONITOR, nomi::tr(nomi::StrId::ChkLocalMonitor),
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX);
    app.chkPresenceWake = mkButton(ID_CHK_PRESENCE_WAKE, nomi::tr(nomi::StrId::ChkPresenceWake),
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX);
    app.chkTelemetry = mkButton(ID_CHK_TELEMETRY, nomi::tr(nomi::StrId::ChkTelemetry),
                                WS_CHILD | (app.showDevTelemetry ? WS_VISIBLE : 0) | WS_TABSTOP | BS_AUTOCHECKBOX);

    if (app.config.echoInterlock) {
        SendMessageW(app.chkEcho, BM_SETCHECK, BST_CHECKED, 0);
    }
    if (isAutostartEnabled()) {
        SendMessageW(app.chkAutostart, BM_SETCHECK, BST_CHECKED, 0);
    }
    if (app.config.telemetryEnabled) {
        SendMessageW(app.chkTelemetry, BM_SETCHECK, BST_CHECKED, 0);
    }
    if (app.config.presenceWake) {
        SendMessageW(app.chkPresenceWake, BM_SETCHECK, BST_CHECKED, 0);
    }

    // Global mute hotkey row
    app.lblMuteHotkey = mkLabel(nomi::tr(nomi::StrId::LblMuteHotkey));
    app.hkMute = mkEdit(ID_HOTKEY_MUTE, L"", ES_READONLY | ES_CENTER);
    SendMessageW(app.hkMute, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::CueMuteHotkey)));
    SetWindowSubclass(app.hkMute, hotkeyEditSubclassProc, kHotkeyEditSubclassId, reinterpret_cast<DWORD_PTR>(&app));
    app.btnMuteHotkeyApply = mkButton(ID_BTN_MUTE_HOTKEY_APPLY, nomi::tr(nomi::StrId::BtnMuteHotkeyApply),
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON);
    app.btnMuteHotkeyClear = mkButton(ID_BTN_MUTE_HOTKEY_CLEAR, nomi::tr(nomi::StrId::BtnMuteHotkeyClear),
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON);

    // Bottom buttons
    app.btnConnect = mkButton(ID_BTN_CONNECT, nomi::tr(nomi::StrId::BtnDisconnect),
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON);
    app.btnMute = mkButton(ID_BTN_MUTE, nomi::tr(nomi::StrId::BtnMuteMic),
                           WS_CHILD | WS_VISIBLE | WS_DISABLED | WS_TABSTOP | BS_PUSHBUTTON);
    app.btnRefresh = mkButton(ID_BTN_REFRESH, nomi::tr(nomi::StrId::BtnRefreshDevices),
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON);
    app.btnExportDiag = mkButton(ID_BTN_EXPORT_DIAG, nomi::tr(nomi::StrId::BtnExportDiag),
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON);
    app.btnTray =
        mkButton(ID_BTN_TRAY, nomi::tr(nomi::StrId::BtnHideToTray), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON);
    syncWatchLabControls(app);
}

void applyLanguageChange(AppState& app, nomi::AppLanguage newLang) {
    app.config.language = newLang;
    nomi::setAppLanguagePref(newLang);
    saveConfig(app);

    // Clear stale validation hint from previous language
    setValidationHint(app, L"");

    auto setText = [](HWND ctl, nomi::StrId id) {
        if (ctl) SetWindowTextW(ctl, nomi::tr(id));
    };

    // Setup banner buttons
    if (app.btnSetupToggle) {
        SetWindowTextW(app.btnSetupToggle, nomi::tr(app.currentLayout.bannerCollapsed ? nomi::StrId::BannerExpand
                                                                                      : nomi::StrId::BannerCollapse));
    }
    setText(app.btnSetupRecheck, nomi::StrId::BannerRecheck);
    setText(app.btnSetupVbCable, nomi::StrId::BannerVbCableBtn);
    setText(app.btnSetupSoundSettings, nomi::StrId::BannerSoundSettingsBtn);
    setText(app.btnSetupBtSettings, nomi::StrId::BannerBtSettingsBtn);
    setText(app.btnSetupAdb, nomi::StrId::BannerAdbBtn);
    setText(app.btnSetupWifi, nomi::StrId::BannerWifiBtn);

    // Mode section + language selector
    setText(app.lblModeTitle, nomi::StrId::ModeSectionTitle);
    setText(app.lblLanguage, nomi::StrId::LblLanguage);
    if (app.cbLanguage) {
        SendMessageW(app.cbLanguage, CB_RESETCONTENT, 0, 0);
        SendMessageW(app.cbLanguage, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LangAuto)));
        SendMessageW(app.cbLanguage, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LangEnglish)));
        SendMessageW(app.cbLanguage, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LangChinese)));
        int langIdx = static_cast<int>(newLang);
        if (langIdx < 0 || langIdx > 2) langIdx = 0;
        SendMessageW(app.cbLanguage, CB_SETCURSEL, langIdx, 0);
    }
    setText(app.rbAuto, nomi::StrId::ModeAuto);
    setText(app.rbUsb, nomi::StrId::ModeUsb);
    setText(app.rbWifi, nomi::StrId::ModeWifi);
    setText(app.rbWifiMic, nomi::StrId::ModeWifiMic);
    setText(app.rbBt, nomi::StrId::ModeBt);

    // USB section
    setText(app.lblUsb, nomi::StrId::LblUsbDevice);
    if (app.cbUsb) {
        populateUsbDeviceCombo(app, app.config.usbSerial);
    }

    // Bluetooth section
    setText(app.lblBt, nomi::StrId::LblBtDevice);
    if (app.cbBt && app.btDevices.empty()) {
        SendMessageW(app.cbBt, CB_RESETCONTENT, 0, 0);
        SendMessageW(app.cbBt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::BtNoPairedDevices)));
        SendMessageW(app.cbBt, CB_SETCURSEL, 0, 0);
    } else if (app.cbBt) {
        int curBt = static_cast<int>(SendMessageW(app.cbBt, CB_GETCURSEL, 0, 0));
        SendMessageW(app.cbBt, CB_RESETCONTENT, 0, 0);
        auto btLabels = nomi::formatBluetoothDeviceLabels(app.btDevices);
        for (const auto& lbl : btLabels) {
            SendMessageW(app.cbBt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl.c_str()));
        }
        if (curBt >= 0 && static_cast<size_t>(curBt) < btLabels.size()) {
            SendMessageW(app.cbBt, CB_SETCURSEL, curBt, 0);
        }
    }

    // Wi-Fi section
    setText(app.lblWifiIp, nomi::StrId::LblWifiIp);
    if (app.edWifiIp) {
        SendMessageW(app.edWifiIp, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::CueWifiIp)));
    }
    setText(app.lblWifiPort, nomi::StrId::LblWifiPort);
    setText(app.btnWifiApply, nomi::StrId::BtnWifiApply);
    setText(app.lblWifiBind, nomi::StrId::LblWifiBind);
    if (app.cbWifiBind) {
        int curBind = static_cast<int>(SendMessageW(app.cbWifiBind, CB_GETCURSEL, 0, 0));
        std::wstring preferredBindIp = (curBind >= 0 && static_cast<size_t>(curBind) < app.bindComboIps.size())
                                           ? app.bindComboIps[curBind]
                                           : app.config.wifiBindIp;
        populateWifiBindCombo(app, preferredBindIp);
    }
    setText(app.lblWifiPair, nomi::StrId::LblWifiPair);
    setText(app.btnWifiMismatchUsb, nomi::StrId::BtnWifiMismatchUsb);
    if (app.edWifiPairCode) {
        SendMessageW(app.edWifiPairCode, EM_SETCUEBANNER, TRUE,
                     reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::CueWifiPairCode)));
    }
    setText(app.btnWifiPairRefresh, nomi::StrId::BtnWifiPairRefresh);
    setText(app.btnWifiPairConfirm, nomi::StrId::BtnWifiPairConfirm);

    // Audio section
    setText(app.lblAudioTitle, nomi::StrId::AudioSectionTitle);
    setText(app.lblOut, nomi::StrId::LblOutputDevice);
    if (app.cbOut && app.outputHasPlaceholder) {
        int curOut = static_cast<int>(SendMessageW(app.cbOut, CB_GETCURSEL, 0, 0));
        SendMessageW(app.cbOut, CB_DELETESTRING, 0, 0);
        SendMessageW(app.cbOut, CB_INSERTSTRING, 0, reinterpret_cast<LPARAM>(nomi::outputPausedPlaceholder()));
        if (curOut >= 0) {
            SendMessageW(app.cbOut, CB_SETCURSEL, curOut, 0);
        }
    }
    setText(app.lblLoop, nomi::StrId::LblLoopbackSource);
    setText(app.lblMonitorDev, nomi::StrId::LblMonitorOutput);
    setText(app.lblBufferPreset, nomi::StrId::LblBufferPreset);
    if (app.cbBufferPreset) {
        int curPreset = static_cast<int>(SendMessageW(app.cbBufferPreset, CB_GETCURSEL, 0, 0));
        SendMessageW(app.cbBufferPreset, CB_RESETCONTENT, 0, 0);
        SendMessageW(app.cbBufferPreset, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::BufferPresetLow)));
        SendMessageW(app.cbBufferPreset, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::BufferPresetBalanced)));
        SendMessageW(app.cbBufferPreset, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::BufferPresetStable)));
        if (curPreset < 0 || curPreset > 2) curPreset = static_cast<int>(app.config.bufferPreset);
        SendMessageW(app.cbBufferPreset, CB_SETCURSEL, curPreset, 0);
    }
    setText(app.lblNoiseSupp, nomi::StrId::LblNoiseSuppression);
    if (app.cbNoiseSupp) {
        int curNs = static_cast<int>(SendMessageW(app.cbNoiseSupp, CB_GETCURSEL, 0, 0));
        SendMessageW(app.cbNoiseSupp, CB_RESETCONTENT, 0, 0);
        SendMessageW(app.cbNoiseSupp, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::NoiseSuppOff)));
        SendMessageW(app.cbNoiseSupp, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::NoiseSuppRnnoise)));
        SendMessageW(app.cbNoiseSupp, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::NoiseSuppLegacyGate)));
        if (curNs < 0 || curNs > 2) {
            curNs = (app.config.noiseSuppression == nomi::NoiseSuppressionMode::Rnnoise)
                        ? 1
                        : (app.config.noiseSuppression == nomi::NoiseSuppressionMode::LegacyGate ? 2 : 0);
        }
        SendMessageW(app.cbNoiseSupp, CB_SETCURSEL, curNs, 0);
    }
    syncNoiseLevelControl(app);
    setText(app.lblMic, nomi::StrId::LblMicGain);
    setText(app.lblSpk, nomi::StrId::LblSpeakerVol);
    setText(app.lblMonitorVol, nomi::StrId::LblMonitorVol);
    setText(app.chkEcho, nomi::StrId::ChkEchoInterlock);
    setText(app.chkAutostart, nomi::StrId::ChkAutostart);
    setText(app.chkMonitor, nomi::StrId::ChkLocalMonitor);
    setText(app.chkPresenceWake, nomi::StrId::ChkPresenceWake);
    setText(app.chkTelemetry, nomi::StrId::ChkTelemetry);
    setText(app.lblMuteHotkey, nomi::StrId::LblMuteHotkey);
    if (app.hkMute) {
        SendMessageW(app.hkMute, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::CueMuteHotkey)));
    }
    setText(app.btnMuteHotkeyApply, nomi::StrId::BtnMuteHotkeyApply);
    setText(app.btnMuteHotkeyClear, nomi::StrId::BtnMuteHotkeyClear);

    // Tabs & Watch Lab controls
    setText(app.btnTabGeneral, nomi::StrId::TabGeneral);
    setText(app.btnTabWatchLab, nomi::StrId::TabWatchLab);
    setText(app.chkLabDoorSentinel, nomi::StrId::LabDoorSentinelToggle);
    setText(app.lblLabDoorAction, nomi::StrId::LabDoorActionLabel);
    if (app.cbLabDoorAction) {
        int curAction = static_cast<int>(SendMessageW(app.cbLabDoorAction, CB_GETCURSEL, 0, 0));
        SendMessageW(app.cbLabDoorAction, CB_RESETCONTENT, 0, 0);
        SendMessageW(app.cbLabDoorAction, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LabDoorActionNotify)));
        SendMessageW(app.cbLabDoorAction, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LabDoorActionMedia)));
        SendMessageW(app.cbLabDoorAction, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(nomi::tr(nomi::StrId::LabDoorActionBossKey)));
        if (curAction < 0 || curAction > 2) curAction = static_cast<int>(app.config.doorSentinelAction);
        SendMessageW(app.cbLabDoorAction, CB_SETCURSEL, curAction, 0);
    }
    setText(app.lblLabDoorSens, nomi::StrId::LabDoorSensLabel);
    setText(app.btnLabDoorSensLow, nomi::StrId::LabDoorSensLow);
    setText(app.btnLabDoorSensMed, nomi::StrId::LabDoorSensMed);
    setText(app.btnLabDoorSensHigh, nomi::StrId::LabDoorSensHigh);
    setText(app.btnLabDoorUpload, nomi::StrId::LabDoorUploadBtn);
    setText(app.btnLabDoorReset, nomi::StrId::LabDoorResetBtn);
    setText(app.btnLabDoorDryRun, nomi::StrId::LabDoorDryRunBtn);
    setText(app.chkLabRoomEq, nomi::StrId::LabRoomEqToggle);
    setText(app.btnLabTestAlert, nomi::StrId::LabTestDeskAlertBtn);
    app.lastLabDoorHintText.clear();
    app.lastWatchLabAvail.reset();

    // Bottom buttons & inline Room Auto-EQ buttons
    setText(app.btnRoomEqCal, nomi::StrId::BtnRoomEqCalibrate);
    setText(app.btnRoomEqCancel, nomi::StrId::BtnRoomEqCancel);
    setText(app.btnRoomEqReset, nomi::StrId::BtnRoomEqResetFlat);
    setText(app.btnRefresh, nomi::StrId::BtnRefreshDevices);
    setText(app.btnExportDiag, nomi::StrId::BtnExportDiag);
    setText(app.btnTray, nomi::StrId::BtnHideToTray);

    // Reset cached dynamic labels so syncUiFromStatus refreshes them in the new language
    app.lastBtnConnectText.clear();
    app.lastBtnMuteText.clear();
    app.lastBtnSetupInstallText.clear();
    app.lastBtnSetupVbRepairText.clear();
    app.lastBannerWatchAppError.clear();
    app.lastWifiPairStatusText.clear();
    app.lastBtnWifiRotateText.clear();
    app.lastBtnWifiUnpairText.clear();
    app.headerCache.staticState.invalidate();
    app.headerCache.backbufferValid = false;
    app.headerDirty.reset();
    app.sensorDirty.reset();
    app.trayTooltip.clear();

    applyAdaptiveLayout(app, true);
    syncHotkeyActionButtons(app);
    syncUiFromStatus(app, true);
    if (app.hwnd) {
        InvalidateRect(app.hwnd, nullptr, TRUE);
    }
}

void drawWifiMismatchStrip(HDC hdc, AppState& app) {
    if (!hdc || !app.currentLayout.showWifiMismatch) return;
    const UINT dpi = app.dpi;
    const auto& theme = app.theme;
    const nomi::UiRect& sr = app.currentLayout.wifiMismatchStrip;
    int left = scaleDpi(sr.x, dpi);
    int top = scaleDpi(sr.y, dpi);
    int right = scaleDpi(sr.x + sr.w, dpi);
    int bottom = scaleDpi(sr.y + sr.h, dpi);
    if (right <= left || bottom <= top) return;

    if (app.gdiplusOk) {
        Gdiplus::Graphics gfx(hdc);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        float bx = static_cast<float>(left) + 0.5f;
        float by = static_cast<float>(top) + 0.5f;
        float bw = static_cast<float>(right - left) - 1.0f;
        float bh = static_cast<float>(bottom - top) - 1.0f;
        float br = scaleDpiF(6.0f, dpi);

        Gdiplus::GraphicsPath path;
        addRoundedRectPath(path, bx, by, bw, bh, br);
        Gdiplus::SolidBrush bgBr(toGpColor(theme.bannerHeader));
        Gdiplus::Pen borderPen(toGpColor(theme.bannerBorder), std::max(1.0f, scaleDpiF(1.0f, dpi)));
        gfx.FillPath(&bgBr, &path);
        gfx.DrawPath(&borderPen, &path);
    } else {
        HBRUSH brBg = CreateSolidBrush(static_cast<COLORREF>(theme.bannerHeader));
        HPEN penBorder = CreatePen(PS_SOLID, std::max(1, scaleDpi(1, dpi)), static_cast<COLORREF>(theme.bannerBorder));
        HGDIOBJ oldBr = SelectObject(hdc, brBg);
        HGDIOBJ oldPen = SelectObject(hdc, penBorder);
        int rad = scaleDpi(6, dpi);
        RoundRect(hdc, left, top, right, bottom, rad, rad);
        SelectObject(hdc, oldPen);
        SelectObject(hdc, oldBr);
        DeleteObject(penBorder);
        DeleteObject(brBg);
    }

    int textRight = scaleDpi(app.currentLayout.btnWifiMismatchUsb.x - 8, dpi);
    RECT rText{left + scaleDpi(10, dpi), top, std::max(left + scaleDpi(10, dpi), textRight), bottom};
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, static_cast<COLORREF>(theme.warn));
    HGDIOBJ oldFont = SelectObject(hdc, app.hFontSmall);
    DrawTextW(hdc, nomi::tr(nomi::StrId::WifiMismatchBannerText), -1, &rText,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (oldFont && oldFont != HGDI_ERROR) SelectObject(hdc, oldFont);
}

void drawTabBar(HDC hdc, AppState& app) {
    if (!hdc) return;
    const UINT dpi = app.dpi;
    const auto& theme = app.theme;
    const nomi::UiRect& tr = app.currentLayout.tabBarRect;
    const int left = scaleDpi(tr.x, dpi);
    const int top = scaleDpi(tr.y, dpi);
    const int right = scaleDpi(tr.x + tr.w, dpi);
    const int bottom = scaleDpi(tr.y + tr.h, dpi);
    if (right <= left || bottom <= top) return;

    if (app.gdiplusOk) {
        Gdiplus::Graphics gfx(hdc);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        float borderW = std::max(1.0f, scaleDpiF(theme.highContrast ? 1.5f : 1.0f, dpi));
        float inset = borderW * 0.5f;
        Gdiplus::GraphicsPath path;
        addRoundedRectPath(path, static_cast<float>(left) + inset, static_cast<float>(top) + inset,
                           static_cast<float>(right - left) - borderW, static_cast<float>(bottom - top) - borderW,
                           scaleDpiF(7.0f, dpi));
        Gdiplus::SolidBrush fillBr(toGpColor(theme.card));
        Gdiplus::Pen borderPen(toGpColor(theme.border), borderW);
        gfx.FillPath(&fillBr, &path);
        gfx.DrawPath(&borderPen, &path);
    } else {
        HBRUSH brBg = CreateSolidBrush(static_cast<COLORREF>(theme.card));
        HPEN penBorder = CreatePen(PS_SOLID, std::max(1, scaleDpi(1, dpi)), static_cast<COLORREF>(theme.border));
        HGDIOBJ oldBr = SelectObject(hdc, brBg);
        HGDIOBJ oldPen = SelectObject(hdc, penBorder);
        int rad = scaleDpi(7, dpi);
        RoundRect(hdc, left, top, right, bottom, rad, rad);
        SelectObject(hdc, oldPen);
        SelectObject(hdc, oldBr);
        DeleteObject(penBorder);
        DeleteObject(brBg);
    }
}

void drawWatchLabCards(HDC hdc, AppState& app) {
    if (!hdc || app.currentLayout.activeTab != nomi::MainTab::WatchLab) return;
    const UINT dpi = app.dpi;
    const auto& theme = app.theme;

    auto drawCard = [&](const nomi::UiRect& cr, const wchar_t* title) {
        const int left = scaleDpi(cr.x, dpi);
        const int top = scaleDpi(cr.y, dpi);
        const int right = scaleDpi(cr.x + cr.w, dpi);
        const int bottom = scaleDpi(cr.y + cr.h, dpi);
        if (right <= left || bottom <= top) return;

        if (app.gdiplusOk) {
            Gdiplus::Graphics gfx(hdc);
            gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

            float borderW = std::max(1.0f, scaleDpiF(theme.highContrast ? 1.5f : 1.0f, dpi));
            float inset = borderW * 0.5f;
            Gdiplus::GraphicsPath path;
            addRoundedRectPath(path, static_cast<float>(left) + inset, static_cast<float>(top) + inset,
                               static_cast<float>(right - left) - borderW, static_cast<float>(bottom - top) - borderW,
                               scaleDpiF(8.0f, dpi));
            Gdiplus::SolidBrush fillBr(toGpColor(theme.card));
            Gdiplus::Pen borderPen(toGpColor(theme.border), borderW);
            gfx.FillPath(&fillBr, &path);
            gfx.DrawPath(&borderPen, &path);
        } else {
            HBRUSH brBg = CreateSolidBrush(static_cast<COLORREF>(theme.card));
            HPEN penBorder = CreatePen(PS_SOLID, std::max(1, scaleDpi(1, dpi)), static_cast<COLORREF>(theme.border));
            HGDIOBJ oldBr = SelectObject(hdc, brBg);
            HGDIOBJ oldPen = SelectObject(hdc, penBorder);
            int rad = scaleDpi(8, dpi);
            RoundRect(hdc, left, top, right, bottom, rad, rad);
            SelectObject(hdc, oldPen);
            SelectObject(hdc, oldBr);
            DeleteObject(penBorder);
            DeleteObject(brBg);
        }

        RECT rTitle{left + scaleDpi(12, dpi), top + scaleDpi(8, dpi), right - scaleDpi(12, dpi),
                    top + scaleDpi(26, dpi)};
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, static_cast<COLORREF>(theme.text));
        HGDIOBJ oldFont = SelectObject(hdc, app.hFontBold);
        DrawTextW(hdc, title, -1, &rTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (oldFont && oldFont != HGDI_ERROR) SelectObject(hdc, oldFont);
    };

    drawCard(app.currentLayout.labDoorCardRect, nomi::tr(nomi::StrId::LabDoorCardTitle));
    drawCard(app.currentLayout.labEqCardRect, nomi::tr(nomi::StrId::LabEqCardTitle));
}

void drawBottomFooter(HDC hdc, const RECT& rc, AppState& app) {
    if (!hdc) return;
    const UINT dpi = app.dpi;
    const auto& theme = app.theme;
    const auto& layout = app.currentLayout;

    const int footerTopPx = scaleDpi(layout.footerTop, dpi);
    RECT rFooter{0, footerTopPx, rc.right, rc.bottom};
    if (app.hBrBg) {
        FillRect(hdc, &rFooter, app.hBrBg);
    }

    // Subtle divider line separating scrollable viewport from fixed bottom area
    const int divH = std::max(1, scaleDpi(1, dpi));
    RECT rDiv{scaleDpi(14, dpi), footerTopPx, std::max(scaleDpi(14, dpi), rc.right - scaleDpi(14, dpi)),
              footerTopPx + divH};
    SetDCBrushColor(hdc, static_cast<COLORREF>(theme.border));
    FillRect(hdc, &rDiv, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));

    if (!layout.showFeedbackBar || !app.labFeedbackVisible || app.labFeedbackText.empty()) {
        return;
    }

    const nomi::UiRect& fr = layout.feedbackBarRect;
    const int left = scaleDpi(fr.x, dpi);
    const int top = scaleDpi(fr.y, dpi);
    const int right = scaleDpi(fr.x + fr.w, dpi);
    const int bottom = scaleDpi(fr.y + fr.h, dpi);
    if (right <= left || bottom <= top) return;

    nomi::ColorRgb toneCol = theme.accent;
    if (app.labFeedbackTone == nomi::LabFeedbackTone::Success) {
        toneCol = theme.ok;
    } else if (app.labFeedbackTone == nomi::LabFeedbackTone::Warning) {
        toneCol = theme.warn;
    } else if (app.labFeedbackTone == nomi::LabFeedbackTone::Error) {
        toneCol = theme.err;
    }

    if (app.gdiplusOk) {
        Gdiplus::Graphics gfx(hdc);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        float borderW = std::max(1.0f, scaleDpiF(theme.highContrast ? 1.5f : 1.0f, dpi));
        float inset = borderW * 0.5f;
        Gdiplus::GraphicsPath path;
        addRoundedRectPath(path, static_cast<float>(left) + inset, static_cast<float>(top) + inset,
                           static_cast<float>(right - left) - borderW, static_cast<float>(bottom - top) - borderW,
                           scaleDpiF(6.0f, dpi));
        Gdiplus::SolidBrush fillBr(toGpColor(theme.card));
        Gdiplus::Pen borderPen(toGpColor(toneCol), borderW);
        gfx.FillPath(&fillBr, &path);
        gfx.DrawPath(&borderPen, &path);

        float dotSize = scaleDpiF(7.0f, dpi);
        float dotX = static_cast<float>(left) + scaleDpiF(9.0f, dpi);
        float dotY = static_cast<float>(top) + (static_cast<float>(bottom - top) - dotSize) * 0.5f;
        Gdiplus::SolidBrush dotBr(toGpColor(toneCol));
        gfx.FillEllipse(&dotBr, dotX, dotY, dotSize, dotSize);
    } else {
        HBRUSH brBg = CreateSolidBrush(static_cast<COLORREF>(theme.card));
        HPEN penBorder = CreatePen(PS_SOLID, std::max(1, scaleDpi(1, dpi)), static_cast<COLORREF>(toneCol));
        HGDIOBJ oldBr = SelectObject(hdc, brBg);
        HGDIOBJ oldPen = SelectObject(hdc, penBorder);
        int rad = scaleDpi(6, dpi);
        RoundRect(hdc, left, top, right, bottom, rad, rad);
        SelectObject(hdc, oldPen);
        SelectObject(hdc, oldBr);
        DeleteObject(penBorder);
        DeleteObject(brBg);
    }

    const int textLeft = left + scaleDpi(22, dpi);
    const int textRight = std::max(textLeft + scaleDpi(16, dpi), scaleDpi(layout.btnFeedbackClose.x - 6, dpi));
    RECT rText{textLeft, top, textRight, bottom};
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, static_cast<COLORREF>(theme.text));
    HGDIOBJ oldFont = SelectObject(hdc, app.hFontSmall);
    DrawTextW(hdc, app.labFeedbackText.c_str(), -1, &rText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (oldFont && oldFont != HGDI_ERROR) SelectObject(hdc, oldFont);
}

LRESULT drawCustomPushButton(const NMCUSTOMDRAW& cd, AppState& app, bool smallFont = false,
                             ButtonSurface surface = ButtonSurface::Window, bool dangerArmed = false,
                             bool accentSelected = false) {
    HDC hdc = cd.hdc;
    RECT rc = cd.rc;
    const UINT dpi = app.dpi;
    const auto& theme = app.theme;

    bool disabled = (cd.uItemState & CDIS_DISABLED) != 0;
    bool pressed = !disabled && ((cd.uItemState & CDIS_SELECTED) != 0);
    bool hot = !disabled && ((cd.uItemState & CDIS_HOT) != 0);
    bool focused = !disabled && ((cd.uItemState & CDIS_FOCUS) != 0);
    bool showFocusCue = focused && shouldShowKeyboardFocusCue(cd.hdr.hwndFrom, cd.uItemState);

    nomi::ColorRgb bgCol =
        disabled ? theme.disabledBg : (pressed ? theme.buttonPressedBg : (hot ? theme.buttonHoverBg : theme.buttonBg));
    nomi::ColorRgb borderCol =
        disabled ? theme.disabledBorder : (focused ? theme.focusRing : (hot ? theme.borderControl : theme.border));
    nomi::ColorRgb textCol =
        disabled ? theme.disabledText
                 : (pressed ? theme.buttonPressedText : (hot ? theme.buttonHoverText : theme.buttonText));
    if (!disabled && dangerArmed) {
        bgCol = pressed ? theme.buttonDangerPressedBg : (hot ? theme.buttonDangerHoverBg : theme.buttonDangerBg);
        borderCol = theme.buttonDangerBorder;
        textCol =
            pressed ? theme.buttonDangerPressedText : (hot ? theme.buttonDangerHoverText : theme.buttonDangerText);
    } else if (!disabled && accentSelected) {
        bgCol = pressed ? theme.accentMuted : theme.accent;
        borderCol = focused ? theme.focusRing : theme.accent;
        textCol = theme.accentText;
    }

    HBRUSH backdropBr = app.hBrBg;
    if (surface == ButtonSurface::Card && app.hBrCard) {
        backdropBr = app.hBrCard;
    } else if (surface == ButtonSurface::BannerHeader && app.hBrBannerHeader) {
        backdropBr = app.hBrBannerHeader;
    } else if (surface == ButtonSurface::BannerBody && app.hBrBannerBg) {
        backdropBr = app.hBrBannerBg;
    }
    if (backdropBr) {
        FillRect(hdc, &rc, backdropBr);
    }

    const bool thickFocusBorder = theme.highContrast && showFocusCue;
    if (app.gdiplusOk) {
        Gdiplus::Graphics gfx(hdc);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        float borderW = std::max(1.0f, scaleDpiF(thickFocusBorder ? 2.0f : 1.0f, dpi));
        float inset = std::max(0.5f, borderW * 0.5f);
        float rw = static_cast<float>(rc.right - rc.left) - inset * 2.0f;
        float rh = static_cast<float>(rc.bottom - rc.top) - inset * 2.0f;
        float radius = scaleDpiF(6.0f, dpi);

        Gdiplus::GraphicsPath path;
        addRoundedRectPath(path, static_cast<float>(rc.left) + inset, static_cast<float>(rc.top) + inset, rw, rh,
                           radius);
        Gdiplus::SolidBrush fillBrush(toGpColor(bgCol));
        Gdiplus::Pen borderPen(toGpColor(borderCol), borderW);
        gfx.FillPath(&fillBrush, &path);
        gfx.DrawPath(&borderPen, &path);
    } else {
        HBRUSH br = CreateSolidBrush(static_cast<COLORREF>(bgCol));
        int borderPx = std::max(1, scaleDpi(thickFocusBorder ? 2 : 1, dpi));
        HPEN pen = CreatePen(PS_SOLID, borderPx, static_cast<COLORREF>(borderCol));
        HGDIOBJ oldBr = SelectObject(hdc, br);
        HGDIOBJ oldPen = SelectObject(hdc, pen);
        int rad = scaleDpi(6, dpi);
        RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, rad, rad);
        SelectObject(hdc, oldPen);
        SelectObject(hdc, oldBr);
        DeleteObject(pen);
        DeleteObject(br);
    }

    wchar_t text[128]{};
    GetWindowTextW(cd.hdr.hwndFrom, text, 128);
    RECT rText = rc;
    const int padX = scaleDpi(6, dpi);
    if ((rText.right - rText.left) > padX * 2) {
        rText.left += padX;
        rText.right -= padX;
    }
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, static_cast<COLORREF>(textCol));
    HGDIOBJ oldFont = SelectObject(hdc, smallFont ? app.hFontSmall : app.hFont);
    DrawTextW(hdc, text, -1, &rText, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (oldFont && oldFont != HGDI_ERROR) SelectObject(hdc, oldFont);

    return CDRF_SKIPDEFAULT;
}

LRESULT drawCustomRadioOrCheck(const NMCUSTOMDRAW& cd, AppState& app, bool isRadio, bool onCard = false) {
    HDC hdc = cd.hdc;
    RECT rc = cd.rc;
    const UINT dpi = app.dpi;
    const auto& theme = app.theme;

    bool disabled = (cd.uItemState & CDIS_DISABLED) != 0;
    bool checked = (SendMessageW(cd.hdr.hwndFrom, BM_GETCHECK, 0, 0) == BST_CHECKED);
    bool hot = !disabled && ((cd.uItemState & CDIS_HOT) != 0);
    bool pressed = !disabled && ((cd.uItemState & CDIS_SELECTED) != 0);
    bool focused = !disabled && ((cd.uItemState & CDIS_FOCUS) != 0);

    FillRect(hdc, &rc, (onCard && app.hBrCard) ? app.hBrCard : app.hBrBg);

    float boxSize = scaleDpiF(15.0f, dpi);
    float boxX = static_cast<float>(rc.left) + scaleDpiF(1.0f, dpi);
    float boxY = static_cast<float>(rc.top) + (static_cast<float>(rc.bottom - rc.top) - boxSize) * 0.5f;

    nomi::ColorRgb fillCol =
        disabled
            ? (checked ? theme.accentMuted : theme.disabledBg)
            : (checked ? theme.accent : (pressed ? theme.controlPressed : (hot ? theme.controlHover : theme.card)));
    nomi::ColorRgb borderCol =
        disabled ? theme.disabledBorder
                 : (checked ? theme.accent : (focused ? theme.focusRing : (hot ? theme.accent : theme.borderControl)));
    nomi::ColorRgb textCol = disabled ? theme.disabledText : theme.text;
    nomi::ColorRgb checkMarkCol = theme.accentText;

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
                Gdiplus::SolidBrush dotBr(toGpColor(checkMarkCol));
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
                Gdiplus::Pen chkPen(toGpColor(checkMarkCol), std::max(1.6f, scaleDpiF(1.8f, dpi)));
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
    } else {
        int bx = static_cast<int>(boxX);
        int by = static_cast<int>(boxY);
        int bs = static_cast<int>(boxSize);
        HBRUSH brFill = CreateSolidBrush(static_cast<COLORREF>(fillCol));
        HPEN penBorder = CreatePen(PS_SOLID, std::max(1, scaleDpi(1, dpi)), static_cast<COLORREF>(borderCol));
        HGDIOBJ oldBr = SelectObject(hdc, brFill);
        HGDIOBJ oldPen = SelectObject(hdc, penBorder);
        if (isRadio) {
            Ellipse(hdc, bx, by, bx + bs, by + bs);
            if (checked) {
                int pad = std::max(2, bs / 4);
                HBRUSH brDot = CreateSolidBrush(static_cast<COLORREF>(checkMarkCol));
                HPEN penDot = CreatePen(PS_SOLID, 1, static_cast<COLORREF>(checkMarkCol));
                SelectObject(hdc, brDot);
                SelectObject(hdc, penDot);
                Ellipse(hdc, bx + pad, by + pad, bx + bs - pad, by + bs - pad);
                SelectObject(hdc, oldPen);
                SelectObject(hdc, oldBr);
                DeleteObject(brDot);
                DeleteObject(penDot);
            } else {
                SelectObject(hdc, oldPen);
                SelectObject(hdc, oldBr);
            }
        } else {
            int rad = scaleDpi(3, dpi);
            RoundRect(hdc, bx, by, bx + bs, by + bs, rad, rad);
            if (checked) {
                HPEN penChk = CreatePen(PS_SOLID, std::max(2, scaleDpi(2, dpi)), static_cast<COLORREF>(checkMarkCol));
                SelectObject(hdc, penChk);
                MoveToEx(hdc, bx + bs / 4, by + bs / 2, nullptr);
                LineTo(hdc, bx + (bs * 44) / 100, by + (bs * 72) / 100);
                LineTo(hdc, bx + (bs * 78) / 100, by + (bs * 30) / 100);
                SelectObject(hdc, oldPen);
                SelectObject(hdc, oldBr);
                DeleteObject(penChk);
            } else {
                SelectObject(hdc, oldPen);
                SelectObject(hdc, oldBr);
            }
        }
        DeleteObject(penBorder);
        DeleteObject(brFill);
    }

    wchar_t text[128]{};
    GetWindowTextW(cd.hdr.hwndFrom, text, 128);
    RECT rText = rc;
    rText.left = static_cast<LONG>(boxX + boxSize + scaleDpiF(6.0f, dpi));
    rText.right = std::max(rText.left, rc.right - static_cast<LONG>(scaleDpi(4, dpi)));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, static_cast<COLORREF>(textCol));
    HGDIOBJ oldFont = SelectObject(hdc, app.hFont);
    DrawTextW(hdc, text, -1, &rText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (oldFont && oldFont != HGDI_ERROR) SelectObject(hdc, oldFont);

    // Draw keyboard focus cue only when Windows indicates keyboard cues should be shown
    if (focused && shouldShowKeyboardFocusCue(cd.hdr.hwndFrom, cd.uItemState)) {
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
    const auto& theme = app.theme;
    HDC hdc = cd.hdc;

    if (cd.dwItemSpec == TBCD_TICS) {
        return CDRF_SKIPDEFAULT;
    }

    const bool disabled = (cd.uItemState & CDIS_DISABLED) != 0 || (IsWindowEnabled(cd.hdr.hwndFrom) == FALSE);
    const bool hasFocus = !disabled && (GetFocus() == cd.hdr.hwndFrom || (cd.uItemState & CDIS_FOCUS) != 0);
    const bool showFocusCue = hasFocus && shouldShowKeyboardFocusCue(cd.hdr.hwndFrom, cd.uItemState);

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

        auto& cache = app.trackbarCache;
        if (!cache.ensureResources(dpi, app.gdiplusOk, app.themeGeneration, theme)) {
            return CDRF_DODEFAULT;
        }

        if (app.gdiplusOk) {
            Gdiplus::Graphics gfx(hdc);
            gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

            if (showFocusCue) {
                float outlineW = std::max(1.0f, scaleDpiF(theme.highContrast ? 2.0f : 1.25f, dpi));
                float inset = std::max(0.75f, outlineW * 0.5f);
                float fw = static_cast<float>(full.right - full.left) - inset * 2.0f;
                float fh = static_cast<float>(full.bottom - full.top) - inset * 2.0f;
                if (fw > 2.0f && fh > 2.0f) {
                    cache.gpPath->Reset();
                    addRoundedRectPath(*cache.gpPath, static_cast<float>(full.left) + inset,
                                       static_cast<float>(full.top) + inset, fw, fh, scaleDpiF(6.0f, dpi));
                    gfx.DrawPath(cache.gpFocusOutlinePen.get(), cache.gpPath.get());
                }
            }

            if (trackW > 0.0f) {
                cache.gpPath->Reset();
                addRoundedRectPath(*cache.gpPath, trackX, trackY, trackW, trackH, trackH * 0.5f);
                gfx.FillPath(cache.gpTrackBgBrush.get(), cache.gpPath.get());
                if (theme.highContrast) {
                    gfx.DrawPath(cache.gpTrackBorderPen.get(), cache.gpPath.get());
                }

                float activeW = std::clamp(thumbCenterX - trackX, 0.0f, trackW);
                if (activeW > 0.5f) {
                    cache.gpPath->Reset();
                    addRoundedRectPath(*cache.gpPath, trackX, trackY, activeW, trackH, trackH * 0.5f);
                    gfx.FillPath(disabled ? cache.gpTrackDisabledBrush.get() : cache.gpTrackFgBrush.get(),
                                 cache.gpPath.get());
                }
            }
        } else {
            if (showFocusCue) {
                HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
                HGDIOBJ oldPen = SelectObject(hdc, cache.hPenFocusOutline);
                int pad = std::max(1, scaleDpi(1, dpi));
                int rad = scaleDpi(6, dpi);
                RoundRect(hdc, full.left + pad, full.top + pad, full.right - pad, full.bottom - pad, rad, rad);
                SelectObject(hdc, oldPen);
                SelectObject(hdc, oldBr);
            }

            if (trackW > 0.0f) {
                RECT rTrack{static_cast<LONG>(trackX), static_cast<LONG>(trackY), static_cast<LONG>(trackX + trackW),
                            static_cast<LONG>(trackY + trackH)};
                FillRect(hdc, &rTrack, cache.hBrTrack);
                if (theme.highContrast) {
                    HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
                    HGDIOBJ oldPen = SelectObject(hdc, cache.hPenTrackBorder);
                    Rectangle(hdc, rTrack.left, rTrack.top, rTrack.right, rTrack.bottom);
                    SelectObject(hdc, oldPen);
                    SelectObject(hdc, oldBr);
                }
                int activeW = static_cast<int>(std::clamp(thumbCenterX - trackX, 0.0f, trackW));
                if (activeW > 0) {
                    RECT rActive{rTrack.left, rTrack.top, rTrack.left + activeW, rTrack.bottom};
                    FillRect(hdc, &rActive, disabled ? cache.hBrDisabled : cache.hBrActive);
                }
            }
        }
        return CDRF_SKIPDEFAULT;
    }

    if (cd.dwItemSpec == TBCD_THUMB) {
        auto& cache = app.trackbarCache;
        if (!cache.ensureResources(dpi, app.gdiplusOk, app.themeGeneration, theme)) {
            return CDRF_DODEFAULT;
        }
        bool hot = !disabled && ((cd.uItemState & CDIS_HOT) != 0);
        bool pressed = !disabled && ((cd.uItemState & CDIS_SELECTED) != 0);

        RECT full{};
        GetClientRect(cd.hdr.hwndFrom, &full);
        float maxHalfH = std::max(4.0f, static_cast<float>(full.bottom - full.top) * 0.5f - scaleDpiF(1.5f, dpi));

        float cx = static_cast<float>(cd.rc.left + cd.rc.right) * 0.5f;
        float cy = static_cast<float>(cd.rc.top + cd.rc.bottom) * 0.5f;
        float outerR = scaleDpiF(pressed ? 7.5f : ((hot || showFocusCue) ? 7.2f : 6.5f), dpi);
        float innerR = scaleDpiF(pressed ? 3.5f : 3.2f, dpi);
        float haloR = std::min(maxHalfH, outerR + scaleDpiF(3.0f, dpi));

        if (app.gdiplusOk) {
            Gdiplus::Graphics gfx(hdc);
            gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
            gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

            if (showFocusCue && haloR > outerR) {
                gfx.FillEllipse(cache.gpThumbFocusHaloBrush.get(), cx - haloR, cy - haloR, haloR * 2.0f, haloR * 2.0f);
            }

            Gdiplus::Pen* borderPen = disabled
                                          ? cache.gpThumbBorderDisabledPen.get()
                                          : (showFocusCue ? cache.gpThumbBorderFocusPen.get()
                                                          : ((hot || pressed) ? cache.gpThumbBorderHotPen.get()
                                                                              : cache.gpThumbBorderNormalPen.get()));
            gfx.FillEllipse(cache.gpThumbOuterBrush.get(), cx - outerR, cy - outerR, outerR * 2.0f, outerR * 2.0f);
            gfx.DrawEllipse(borderPen, cx - outerR, cy - outerR, outerR * 2.0f, outerR * 2.0f);
            gfx.FillEllipse(disabled ? cache.gpThumbDisabledBrush.get() : cache.gpThumbInnerBrush.get(), cx - innerR,
                            cy - innerR, innerR * 2.0f, innerR * 2.0f);
        } else {
            HPEN penBorder =
                disabled ? cache.hPenThumbBorderDisabled
                         : (showFocusCue ? cache.hPenThumbBorderFocus
                                         : ((hot || pressed) ? cache.hPenThumbBorderHot : cache.hPenThumbBorderNormal));

            int icx = static_cast<int>(cx), icy = static_cast<int>(cy);
            int ior = static_cast<int>(outerR), iir = static_cast<int>(innerR);
            int ihr = static_cast<int>(haloR);

            HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
            HGDIOBJ oldPen = SelectObject(hdc, cache.hPenThumbFocusHalo);
            if (showFocusCue && ihr > ior) {
                Ellipse(hdc, icx - ihr, icy - ihr, icx + ihr, icy + ihr);
            }

            SelectObject(hdc, cache.hBrThumbOuter);
            SelectObject(hdc, penBorder);
            Ellipse(hdc, icx - ior, icy - ior, icx + ior, icy + ior);

            SelectObject(hdc, disabled ? cache.hBrDisabled : cache.hBrThumbInner);
            SelectObject(hdc, disabled ? cache.hPenThumbBorderDisabled : cache.hPenThumbInner);
            Ellipse(hdc, icx - iir, icy - iir, icx + iir, icy + iir);

            SelectObject(hdc, oldPen);
            SelectObject(hdc, oldBr);
        }
        return CDRF_SKIPDEFAULT;
    }

    return CDRF_DODEFAULT;
}

std::wstring pickWatchFile(HWND hwnd, nomi::StrId title, nomi::StrId filter, const wchar_t* pattern) {
    std::wstring path;
    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(hrInit)) {
        // Including RPC_E_CHANGED_MODE: IFileOpenDialog requires STA, and CoUninitialize
        // must only be called when CoInitializeEx succeeded.
        return {};
    }
    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) &&
        dialog != nullptr) {
        DWORD options = 0;
        if (SUCCEEDED(dialog->GetOptions(&options))) {
            dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
        }
        dialog->SetTitle(nomi::tr(title));
        const COMDLG_FILTERSPEC filters[] = {
            {nomi::tr(filter), pattern},
            {nomi::tr(nomi::StrId::FileDialogAllFilesFilterLabel), L"*.*"},
        };
        if (SUCCEEDED(dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters))) {
            dialog->SetFileTypeIndex(1);
        }
        const HRESULT hrShow = dialog->Show(hwnd);
        if (SUCCEEDED(hrShow)) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item)) && item != nullptr) {
                PWSTR rawPath = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &rawPath)) && rawPath != nullptr) {
                    path = rawPath;
                    CoTaskMemFree(rawPath);
                }
                item->Release();
            }
        }
        dialog->Release();
    }
    CoUninitialize();
    return path;
}

void showTrayMenu(AppState& app) {
    app.lastStatus = app.engine.getStatus();
    const bool connected = app.lastStatus.connected;
    const bool paused = app.lastStatus.paused;
    const bool muted = connected && app.lastStatus.muted;
    const UINT muteFlags = MF_STRING | (connected ? MF_ENABLED : MF_GRAYED);

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, ID_TRAY_SHOW, nomi::tr(nomi::StrId::TrayMenuOpen));
    AppendMenuW(menu, MF_STRING, ID_TRAY_CONNECT,
                nomi::tr(paused ? nomi::StrId::TrayMenuConnect : nomi::StrId::TrayMenuDisconnect));
    const std::wstring muteLabel = nomi::formatTrayMuteMenuLabel(muted, app.activeMuteHotkey);
    AppendMenuW(menu, muteFlags, ID_TRAY_MUTE, muteLabel.c_str());
    AppendMenuW(menu, MF_STRING, ID_TRAY_EXPORT_DIAG, nomi::tr(nomi::StrId::TrayMenuExportDiag));
    if (app.showDevTelemetry) {
        AppendMenuW(menu, MF_STRING, ID_TRAY_PUSH_TELEMETRY, nomi::tr(nomi::StrId::TrayMenuPushTelemetry));
    }

    const nomi::WatchLabAvailability labAvail = currentWatchLabAvailability(app);
    const UINT doorActionFlags = MF_STRING | (labAvail.doorActionEnabled ? MF_ENABLED : MF_GRAYED);
    const UINT doorSensFlags = MF_STRING | (labAvail.doorSensitivityEnabled ? MF_ENABLED : MF_GRAYED);

    HMENU labMenu = CreatePopupMenu();
    AppendMenuW(labMenu, MF_STRING | (app.config.doorSentinel ? MF_CHECKED : 0), ID_TRAY_LAB_DOOR_SENTINEL,
                nomi::tr(nomi::StrId::TrayLabDoorSentinel));
    AppendMenuW(labMenu,
                doorActionFlags |
                    (app.config.doorSentinelAction == nomi::DoorSentinelAction::NotifyOnly ? MF_CHECKED : 0),
                ID_TRAY_LAB_DOOR_NOTIFY, nomi::tr(nomi::StrId::TrayLabDoorActionNotify));
    AppendMenuW(labMenu,
                doorActionFlags |
                    (app.config.doorSentinelAction == nomi::DoorSentinelAction::MediaPlayPause ? MF_CHECKED : 0),
                ID_TRAY_LAB_DOOR_MEDIA, nomi::tr(nomi::StrId::TrayLabDoorActionMedia));
    AppendMenuW(labMenu,
                doorActionFlags |
                    (app.config.doorSentinelAction == nomi::DoorSentinelAction::BossKeyMinimizeAll ? MF_CHECKED : 0),
                ID_TRAY_LAB_DOOR_BOSS, nomi::tr(nomi::StrId::TrayLabDoorActionBossKey));
    AppendMenuW(labMenu,
                doorSensFlags |
                    (app.config.doorSentinelSensitivity == nomi::DoorSentinelSensitivity::Low ? MF_CHECKED : 0),
                ID_TRAY_LAB_DOOR_SENS_LOW, nomi::tr(nomi::StrId::TrayLabDoorSensLow));
    AppendMenuW(labMenu,
                doorSensFlags |
                    (app.config.doorSentinelSensitivity == nomi::DoorSentinelSensitivity::Medium ? MF_CHECKED : 0),
                ID_TRAY_LAB_DOOR_SENS_MED, nomi::tr(nomi::StrId::TrayLabDoorSensMed));
    AppendMenuW(labMenu,
                doorSensFlags |
                    (app.config.doorSentinelSensitivity == nomi::DoorSentinelSensitivity::High ? MF_CHECKED : 0),
                ID_TRAY_LAB_DOOR_SENS_HIGH, nomi::tr(nomi::StrId::TrayLabDoorSensHigh));
    AppendMenuW(labMenu, MF_STRING | (labAvail.doorMusicUploadEnabled ? MF_ENABLED : MF_GRAYED),
                ID_TRAY_LAB_DOOR_UPLOAD, nomi::tr(nomi::StrId::TrayLabDoorUpload));
    AppendMenuW(labMenu, MF_STRING | (labAvail.doorMusicResetEnabled ? MF_ENABLED : MF_GRAYED), ID_TRAY_LAB_DOOR_RESET,
                nomi::tr(nomi::StrId::TrayLabDoorReset));
    AppendMenuW(labMenu, MF_STRING | (labAvail.doorDryRunEnabled ? MF_ENABLED : MF_GRAYED), ID_TRAY_LAB_DOOR_DRY_RUN,
                nomi::tr(nomi::StrId::TrayLabDoorDryRun));
    AppendMenuW(labMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(labMenu, MF_STRING | (app.config.roomEqEnabled ? MF_CHECKED : 0), ID_TRAY_LAB_ROOM_EQ,
                nomi::tr(nomi::StrId::TrayLabRoomEqEnabled));
    AppendMenuW(labMenu, MF_STRING | (labAvail.roomEqCalibrateEnabled ? MF_ENABLED : MF_GRAYED), ID_TRAY_LAB_ROOM_CAL,
                nomi::tr(nomi::StrId::TrayLabRoomEqCalibrate));
    AppendMenuW(labMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(labMenu, MF_STRING | (labAvail.testDeskAlertEnabled ? MF_ENABLED : MF_GRAYED), ID_TRAY_LAB_TEST_ALERT,
                nomi::tr(nomi::StrId::TrayLabTestDeskAlert));
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(labMenu), nomi::tr(nomi::StrId::TrayMenuLab));

    HMENU langMenu = CreatePopupMenu();
    AppendMenuW(langMenu, MF_STRING | (app.config.language == nomi::AppLanguage::Auto ? MF_CHECKED : 0),
                ID_TRAY_LANG_AUTO, nomi::tr(nomi::StrId::LangAuto));
    AppendMenuW(langMenu, MF_STRING | (app.config.language == nomi::AppLanguage::English ? MF_CHECKED : 0),
                ID_TRAY_LANG_EN, nomi::tr(nomi::StrId::LangEnglish));
    AppendMenuW(langMenu, MF_STRING | (app.config.language == nomi::AppLanguage::Chinese ? MF_CHECKED : 0),
                ID_TRAY_LANG_ZH, nomi::tr(nomi::StrId::LangChinese));
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(langMenu), nomi::tr(nomi::StrId::TrayMenuLanguage));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, nomi::tr(nomi::StrId::TrayMenuExit));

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
        const bool enableDark = app ? !app->theme.highContrast : !isSystemHighContrastEnabled();
        applyWindowDarkMode(hwnd, enableDark);
        return 0;
    }

    case WM_SYSCOLORCHANGE:
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED: {
        if (app) {
            refreshTheme(*app);
        }
        return 0;
    }

    case WM_DPICHANGED: {
        if (app) {
            UINT newDpi = HIWORD(wParam);
            if (newDpi >= 96) {
                app->dpi = newDpi;
                app->headerCache.invalidateForDpi();
                app->sensorCache.invalidateForDpi();
                app->trackbarCache.invalidateForDpi();
                const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
                applyAdaptiveLayout(*app, true, suggested);
            }
        }
        return 0;
    }

    case WM_DISPLAYCHANGE: {
        if (app) {
            applyAdaptiveLayout(*app, true);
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
            HWND ctl = reinterpret_cast<HWND>(lParam);
            const bool disabled = ctl && (IsWindowEnabled(ctl) == FALSE);
            if (ctl == app->hkMute && app->hBrControl) {
                SetTextColor(hdc, static_cast<COLORREF>(disabled ? app->theme.disabledText : app->theme.text));
                SetBkColor(hdc, static_cast<COLORREF>(disabled ? app->theme.disabledBg : app->theme.control));
                return reinterpret_cast<LRESULT>(disabled && app->hBrDisabledBg ? app->hBrDisabledBg : app->hBrControl);
            }
            if ((ctl == app->lblLabDoorAction || ctl == app->lblLabDoorSens || ctl == app->lblLabDoorHint) &&
                app->hBrCard) {
                nomi::ColorRgb cardTxt = disabled ? app->theme.disabledText : app->theme.text;
                if (ctl == app->lblLabDoorHint) {
                    const bool hasMusicWarn =
                        app->lastWatchLabAvail && app->lastWatchLabAvail->doorMusicDisabledReason != nomi::StrId::Count;
                    cardTxt = hasMusicWarn ? app->theme.warn : app->theme.subText;
                }
                SetTextColor(hdc, static_cast<COLORREF>(cardTxt));
                SetBkColor(hdc, static_cast<COLORREF>(app->theme.card));
                return reinterpret_cast<LRESULT>(app->hBrCard);
            }
            const bool syncPendingWarn = !disabled && (ctl == app->lblWifiPairStatus) && app->lastStatus.wifiPaired &&
                                         app->lastStatus.wifiKeySyncPending;
            const nomi::ColorRgb txtCol =
                disabled ? app->theme.disabledText : (syncPendingWarn ? app->theme.warn : app->theme.text);
            SetTextColor(hdc, static_cast<COLORREF>(txtCol));
            SetBkColor(hdc, static_cast<COLORREF>(app->theme.bg));
            return reinterpret_cast<LRESULT>(app->hBrBg);
        }
        break;
    }

    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT: {
        if (app && app->hBrControl) {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctl = reinterpret_cast<HWND>(lParam);
            const bool disabled = ctl && (IsWindowEnabled(ctl) == FALSE);
            SetTextColor(hdc, static_cast<COLORREF>(disabled ? app->theme.disabledText : app->theme.text));
            SetBkColor(hdc, static_cast<COLORREF>(disabled ? app->theme.disabledBg : app->theme.control));
            return reinterpret_cast<LRESULT>(disabled && app->hBrDisabledBg ? app->hBrDisabledBg : app->hBrControl);
        }
        break;
    }

    case WM_CTLCOLORBTN: {
        if (app && app->hBrBg) {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, static_cast<COLORREF>(app->theme.text));
            SetBkColor(hdc, static_cast<COLORREF>(app->theme.bg));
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
                const auto& theme = app->theme;
                const UINT dpi = app->dpi;
                const bool disabled = (dis->itemState & ODS_DISABLED) != 0 || (IsWindowEnabled(dis->hwndItem) == FALSE);
                const bool selected = !disabled && ((dis->itemState & ODS_SELECTED) != 0);
                const bool inEdit = (dis->itemState & ODS_COMBOBOXEDIT) != 0;
                const bool focused = !disabled && ((dis->itemState & ODS_FOCUS) != 0);
                const bool showFocusCue = focused && shouldShowOwnerDrawFocusCue(dis->hwndItem, dis->itemState);

                HBRUSH br = disabled ? (app->hBrDisabledBg ? app->hBrDisabledBg : app->hBrControl)
                                     : ((selected && !inEdit) ? app->hBrControlHover : app->hBrControl);
                if (br) {
                    FillRect(hdc, &rc, br);
                }

                nomi::ColorRgb textCol =
                    disabled ? theme.disabledText : ((selected && !inEdit) ? theme.controlHoverText : theme.text);

                if (dis->itemID != static_cast<UINT>(-1)) {
                    LRESULT len = SendMessageW(dis->hwndItem, CB_GETLBTEXTLEN, dis->itemID, 0);
                    if (len >= 0 && len < 1024) {
                        std::wstring text(static_cast<size_t>(len) + 1, L'\0');
                        SendMessageW(dis->hwndItem, CB_GETLBTEXT, dis->itemID, reinterpret_cast<LPARAM>(text.data()));
                        text.resize(static_cast<size_t>(len));

                        RECT rText = rc;
                        rText.left += scaleDpi(8, dpi);
                        rText.right -= scaleDpi(6, dpi);
                        SetBkMode(hdc, TRANSPARENT);
                        SetTextColor(hdc, static_cast<COLORREF>(textCol));
                        HGDIOBJ oldFont = SelectObject(hdc, app->hFont);
                        DrawTextW(hdc, text.c_str(), -1, &rText,
                                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                        if (oldFont && oldFont != HGDI_ERROR) SelectObject(hdc, oldFont);
                    }
                }

                if (inEdit && showFocusCue) {
                    if (app->gdiplusOk) {
                        Gdiplus::Graphics gfx(hdc);
                        gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
                        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
                        float borderW = std::max(1.25f, scaleDpiF(theme.highContrast ? 2.0f : 1.5f, dpi));
                        float inset = std::max(0.75f, borderW * 0.5f);
                        float rw = static_cast<float>(rc.right - rc.left) - inset * 2.0f;
                        float rh = static_cast<float>(rc.bottom - rc.top) - inset * 2.0f;
                        if (rw > 2.0f && rh > 2.0f) {
                            Gdiplus::GraphicsPath focusPath;
                            addRoundedRectPath(focusPath, static_cast<float>(rc.left) + inset,
                                               static_cast<float>(rc.top) + inset, rw, rh, scaleDpiF(3.0f, dpi));
                            Gdiplus::Pen focusPen(toGpColor(theme.focusRing), borderW);
                            gfx.DrawPath(&focusPen, &focusPath);
                        }
                    } else {
                        int borderPx = std::max(1, scaleDpi(theme.highContrast ? 2 : 1, dpi));
                        HPEN focusPen = CreatePen(PS_SOLID, borderPx, static_cast<COLORREF>(theme.focusRing));
                        HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
                        HGDIOBJ oldPen = SelectObject(hdc, focusPen);
                        int pad = std::max(1, borderPx / 2);
                        int rad = scaleDpi(3, dpi);
                        RoundRect(hdc, rc.left + pad, rc.top + pad, rc.right - pad, rc.bottom - pad, rad, rad);
                        SelectObject(hdc, oldPen);
                        SelectObject(hdc, oldBr);
                        DeleteObject(focusPen);
                    }
                } else if (inEdit && disabled && theme.highContrast) {
                    HPEN disPen =
                        CreatePen(PS_SOLID, std::max(1, scaleDpi(1, dpi)), static_cast<COLORREF>(theme.disabledBorder));
                    HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
                    HGDIOBJ oldPen = SelectObject(hdc, disPen);
                    Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
                    SelectObject(hdc, oldPen);
                    SelectObject(hdc, oldBr);
                    DeleteObject(disPen);
                } else if (!inEdit && showFocusCue) {
                    DrawFocusRect(hdc, &rc);
                }
                return TRUE;
            }
        }
        break;
    }

    case WM_NOTIFY: {
        if (app) {
            const auto* nm = reinterpret_cast<const NMHDR*>(lParam);
            if (nm && nm->code == NM_CUSTOMDRAW) {
                auto* cd = reinterpret_cast<NMCUSTOMDRAW*>(lParam);
                switch (nm->idFrom) {
                case ID_BTN_CONNECT:
                case ID_BTN_MUTE:
                case ID_BTN_REFRESH:
                case ID_BTN_EXPORT_DIAG:
                case ID_BTN_TRAY:
                case ID_BTN_WIFI_APPLY:
                case ID_BTN_WIFI_PAIR_REFRESH:
                case ID_BTN_WIFI_PAIR_CONFIRM:
                case ID_BTN_MUTE_HOTKEY_APPLY:
                case ID_BTN_MUTE_HOTKEY_CLEAR:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, false, ButtonSurface::Window);
                    }
                    break;
                case ID_BTN_WIFI_ROTATE_KEY:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        bool armed =
                            app->wifiKeyConfirm.isArmed(nomi::WifiKeyConfirmAction::RotateKey, GetTickCount64());
                        return drawCustomPushButton(*cd, *app, false, ButtonSurface::Window, armed);
                    }
                    break;
                case ID_BTN_WIFI_UNPAIR:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        bool armed = app->wifiKeyConfirm.isArmed(nomi::WifiKeyConfirmAction::Unpair, GetTickCount64());
                        return drawCustomPushButton(*cd, *app, false, ButtonSurface::Window, armed);
                    }
                    break;
                case ID_TAB_GENERAL:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, true, ButtonSurface::Card, false,
                                                    app->activeTab == nomi::MainTab::General);
                    }
                    break;
                case ID_TAB_WATCH_LAB:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, true, ButtonSurface::Card, false,
                                                    app->activeTab == nomi::MainTab::WatchLab);
                    }
                    break;
                case ID_BTN_LAB_DOOR_SENS_LOW:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, true, ButtonSurface::Card, false,
                                                    app->config.doorSentinelSensitivity ==
                                                        nomi::DoorSentinelSensitivity::Low);
                    }
                    break;
                case ID_BTN_LAB_DOOR_SENS_MED:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, true, ButtonSurface::Card, false,
                                                    app->config.doorSentinelSensitivity ==
                                                        nomi::DoorSentinelSensitivity::Medium);
                    }
                    break;
                case ID_BTN_LAB_DOOR_SENS_HIGH:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, true, ButtonSurface::Card, false,
                                                    app->config.doorSentinelSensitivity ==
                                                        nomi::DoorSentinelSensitivity::High);
                    }
                    break;
                case ID_BTN_LAB_DOOR_UPLOAD:
                case ID_BTN_LAB_DOOR_RESET:
                case ID_BTN_LAB_TEST_ALERT:
                case ID_BTN_FEEDBACK_CLOSE:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, true, ButtonSurface::Card, false);
                    }
                    break;
                case ID_BTN_LAB_DOOR_DRY_RUN:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, true, ButtonSurface::Card, false, true);
                    }
                    break;
                case ID_BTN_ROOM_EQ_CAL:
                case ID_BTN_ROOM_EQ_RESET:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, true, ButtonSurface::Card, false);
                    }
                    break;
                case ID_BTN_ROOM_EQ_CANCEL:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, true, ButtonSurface::Card, true);
                    }
                    break;
                case ID_BTN_WIFI_MISMATCH_USB:
                case ID_BTN_SETUP_TOGGLE:
                case ID_BTN_SETUP_RECHECK:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, true, ButtonSurface::BannerHeader);
                    }
                    break;
                case ID_BTN_SETUP_VBCABLE:
                case ID_BTN_SETUP_VB_REPAIR:
                case ID_BTN_SETUP_SOUND_SETTINGS:
                case ID_BTN_SETUP_BT_SETTINGS:
                case ID_BTN_SETUP_ADB:
                case ID_BTN_SETUP_WIFI:
                case ID_BTN_SETUP_INSTALL_APK:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomPushButton(*cd, *app, true, ButtonSurface::BannerBody);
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
                case ID_CHK_ECHO:
                case ID_CHK_AUTOSTART:
                case ID_CHK_MONITOR:
                case ID_CHK_TELEMETRY:
                case ID_CHK_PRESENCE_WAKE:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomRadioOrCheck(*cd, *app, false);
                    }
                    break;
                case ID_CHK_LAB_DOOR_SENTINEL:
                case ID_CHK_LAB_ROOM_EQ:
                    if (cd->dwDrawStage == CDDS_PREPAINT) {
                        return drawCustomRadioOrCheck(*cd, *app, false, true);
                    }
                    break;
                case ID_SLIDER_NOISE_LEVEL:
                case ID_SLIDER_MIC:
                case ID_SLIDER_SPK:
                case ID_SLIDER_MONITOR:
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
            const auto& layout = app->currentLayout;
            const int paintTop = static_cast<int>(ps.rcPaint.top);
            const int paintBottom = static_cast<int>(ps.rcPaint.bottom);
            const int headerBottom = scaleDpi(layout.headerHeight, app->dpi);
            if (nomi::paintBandIntersects(paintTop, paintBottom, 0, headerBottom)) {
                drawStatusHeader(hdc, rc, ps.rcPaint, *app);
            }
            const int tabTop = scaleDpi(layout.tabBarRect.y, app->dpi);
            const int tabBot = scaleDpi(layout.tabBarRect.y + layout.tabBarRect.h, app->dpi);
            if (nomi::paintBandIntersects(paintTop, paintBottom, tabTop, tabBot)) {
                drawTabBar(hdc, *app);
            }

            // Scrollable middle viewport clipped strictly between tab bar and fixed footer
            const int vpTopPx = scaleDpi(layout.viewportTop, app->dpi);
            const int vpBotPx = scaleDpi(layout.viewportBottom, app->dpi);
            if (vpBotPx > vpTopPx && nomi::paintBandIntersects(paintTop, paintBottom, vpTopPx, vpBotPx)) {
                const int scrollYPx = scaleDpi(app->scrollY, app->dpi);
                const int saved = SaveDC(hdc);
                IntersectClipRect(hdc, 0, vpTopPx, rc.right, vpBotPx);
                SetViewportOrgEx(hdc, 0, -scrollYPx, nullptr);

                const int docPaintTop = paintTop + scrollYPx;
                const int docPaintBot = paintBottom + scrollYPx;

                if (layout.activeTab == nomi::MainTab::General) {
                    if (app->bannerState.visible) {
                        const int bannerTop = scaleDpi(layout.bannerTop, app->dpi);
                        const int bannerBot = bannerTop + scaleDpi(layout.bannerHeight, app->dpi);
                        if (nomi::paintBandIntersects(docPaintTop, docPaintBot, bannerTop, bannerBot)) {
                            drawSetupBanner(hdc, rc, *app);
                        }
                    }
                    if (layout.showWifiMismatch) {
                        const nomi::UiRect& sr = layout.wifiMismatchStrip;
                        const int stripTop = scaleDpi(sr.y, app->dpi);
                        const int stripBot = scaleDpi(sr.y + sr.h, app->dpi);
                        if (nomi::paintBandIntersects(docPaintTop, docPaintBot, stripTop, stripBot)) {
                            drawWifiMismatchStrip(hdc, *app);
                        }
                    }
                    if (layout.showMonitorAccent) {
                        const int barTop = scaleDpi(layout.cbMonitorDev.y + 2, app->dpi);
                        const int barBottom = scaleDpi(layout.slMonitorVol.y + layout.slMonitorVol.h - 2, app->dpi);
                        if (nomi::paintBandIntersects(docPaintTop, docPaintBot, barTop, barBottom)) {
                            const int barX = scaleDpi(12, app->dpi);
                            const int barW = std::max(2, scaleDpi(2, app->dpi));
                            RECT rAccent{barX, barTop, barX + barW, barBottom};
                            SetDCBrushColor(hdc, static_cast<COLORREF>(app->theme.accent));
                            FillRect(hdc, &rAccent, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                        }
                    }
                } else {
                    drawWatchLabCards(hdc, *app);
                    if (layout.showSensorPanel) {
                        const int spTop = scaleDpi(layout.sensorPanelTop, app->dpi);
                        const int spBot = spTop + scaleDpi(layout.sensorPanelHeight, app->dpi);
                        if (nomi::paintBandIntersects(docPaintTop, docPaintBot, spTop, spBot)) {
                            drawSensorTelemetryCard(hdc, *app);
                        }
                    }
                }

                RestoreDC(hdc, saved);
            }

            const int footerTopPx = scaleDpi(layout.footerTop, app->dpi);
            if (nomi::paintBandIntersects(paintTop, paintBottom, footerTopPx, static_cast<int>(rc.bottom))) {
                drawBottomFooter(hdc, rc, *app);
            }
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_SIZE: {
        if (app && !app->quitting) {
            if (wParam == SIZE_MINIMIZED) {
                applyUiTimerAction(*app, app->uiTimer.onSizeMinimized());
                syncSensorLiveStreamState(*app);
            } else if (wParam == SIZE_RESTORED || wParam == SIZE_MAXIMIZED) {
                const nomi::UiTimerAction action = app->uiTimer.onSizeRestoredOrMaximized();
                if (action.syncFullUi) {
                    syncUiFromStatus(*app, true);
                    populateDeviceCombos(*app, false);
                }
                applyUiTimerAction(*app, action);
                syncSensorLiveStreamState(*app);
            }
        }
        return 0;
    }

    case WM_TIMER: {
        if (!app) return 0;
        if (wParam == TIMER_UI) {
            const bool iconic = (IsIconic(hwnd) != FALSE);
            if (!app->uiTimer.shouldPollTimerTick(iconic)) {
                if (iconic) {
                    applyUiTimerAction(*app, app->uiTimer.onSizeMinimized());
                }
                return 0;
            }

            const ULONGLONG nowMs = GetTickCount64();
            app->engine.pollRoomSweepTimeout();
            syncWifiKeyActionButtons(*app, nowMs);
            const nomi::LiveMeters meters = app->engine.getLiveMeters();
            const bool stateMismatch =
                (meters.connected != app->lastStatus.connected) || (meters.muted != app->lastStatus.muted);
            if (stateMismatch || app->uiTimer.shouldPeriodicFullRefresh(meters.connected, nowMs)) {
                syncUiFromStatus(*app, false);
            }

            app->lastStatus.micLevel = meters.micLevel;
            app->lastStatus.spkLevel = meters.spkLevel;
            app->lastStatus.bufferMs = meters.bufferMs;
            app->lastStatus.battery = meters.battery;

            const bool effectiveMuted = app->lastStatus.connected && app->lastStatus.muted;
            if (!effectiveMuted) {
                constexpr float kAnimWrap = 6.2831853f / 2.2f;
                app->animPhase = std::fmod(app->animPhase + 0.06f, kAnimWrap);
            }
            app->smoothMic += (meters.micLevel - app->smoothMic) * 0.35f;
            app->smoothSpk += (meters.spkLevel - app->smoothSpk) * 0.35f;
            app->micMeter.update(meters.connected, meters.muted, meters.micPeakDbfs, meters.micClipCount, nowMs);

            const nomi::HeaderVisualKey key = currentHeaderVisualKey(*app, nowMs);
            const nomi::HeaderDirtyRegion dirty = app->headerDirty.classifyDirty(key);
            if (dirty == nomi::HeaderDirtyRegion::HaloOnly) {
                invalidateHeaderHaloArea(*app, key);
            } else if (dirty == nomi::HeaderDirtyRegion::FullHeader) {
                invalidateHeaderArea(*app);
            }
            if (app->currentLayout.showSensorPanel) {
                const nomi::SensorPollAction pollAction = app->sensorPollGate.evaluate(
                    app->lastSensorStreamSent, app->lastStatus.connected, app->engine.sensorLiveSequence());
                if (pollAction == nomi::SensorPollAction::FetchSnapshot) {
                    app->lastSensorLive = app->engine.getSensorLiveSnapshot();
                } else if (pollAction == nomi::SensorPollAction::ClearSnapshot) {
                    app->lastSensorLive = nomi::SensorLiveSnapshot{};
                }
                const nomi::SensorVisualKey sk = nomi::computeSensorVisualKey(
                    app->lastStatus.connected, app->lastSensorLive, app->config.roomEqGainsDb.data(), nowMs,
                    app->config.roomEqEnabled, app->roomCalBusy, app->roomCalUiRev,
                    app->lastStatus.activeTransport == nomi::ActiveTransport::Usb, app->lastStatus.muted);
                if (app->sensorDirty.shouldRepaint(sk)) {
                    invalidateSensorPanelArea(*app);
                }
            }
        } else if (wParam == TIMER_AUDIO_DEBOUNCE) {
            KillTimer(hwnd, TIMER_AUDIO_DEBOUNCE);
            if (!app->quitting) {
                populateDeviceCombos(*app, false);
            }
        } else if (wParam == TIMER_ROOM_TIMEOUT) {
            KillTimer(hwnd, TIMER_ROOM_TIMEOUT);
            if (app->roomCalBusy && !app->engine.pollRoomSweepTimeout() && app->engine.isRoomSweepCalibrationActive()) {
                SetTimer(hwnd, TIMER_ROOM_TIMEOUT, 50, nullptr);
            }
        } else if (wParam == TIMER_USB_DEBOUNCE) {
            KillTimer(hwnd, TIMER_USB_DEBOUNCE);
            if (!app->quitting) {
                app->engine.onSystemUsbOrPowerEvent();
            }
        }
        return 0;
    }

    case WM_APP_STATE_CHANGED: {
        if (app && !app->quitting) {
            syncUiFromStatus(*app, true);
        }
        return 0;
    }

    case WM_APP_AUDIO_DEVICES_CHANGED: {
        if (app && !app->quitting) {
            SetTimer(hwnd, TIMER_AUDIO_DEBOUNCE, kAudioDeviceDebounceMs, nullptr);
        }
        return 0;
    }

    case WM_APP_DEVICES_REFRESHED: {
        if (app && !app->quitting) {
            applyDeviceRefreshSnapshot(*app, static_cast<uint64_t>(wParam));
        }
        return 0;
    }

    case WM_HSCROLL: {
        if (!app) break;
        HWND src = reinterpret_cast<HWND>(lParam);
        UINT scrollCode = LOWORD(wParam);
        if (src == app->slNoiseLevel) {
            handleNoiseLevelSliderScroll(*app, scrollCode);
        } else if (src == app->slMic) {
            handleGainSliderScroll(*app, app->slMic, app->lblMicVal, scrollCode, app->config.micGain,
                                   &nomi::NomiEngine::setMicGain);
        } else if (src == app->slSpk) {
            handleGainSliderScroll(*app, app->slSpk, app->lblSpkVal, scrollCode, app->config.speakerGain,
                                   &nomi::NomiEngine::setSpeakerGain);
        } else if (src == app->slMonitorVol) {
            handleMonitorSliderScroll(*app, scrollCode);
        }
        return 0;
    }

    case WM_VSCROLL: {
        if (!app || app->currentLayout.maxScrollY <= 0) break;
        int nextY = app->scrollY;
        const int pageStep = std::max(nomi::kScrollLineStep, app->currentLayout.viewportHeight - nomi::kScrollLineStep);
        switch (LOWORD(wParam)) {
        case SB_LINEUP:
            nextY -= nomi::kScrollLineStep;
            break;
        case SB_LINEDOWN:
            nextY += nomi::kScrollLineStep;
            break;
        case SB_PAGEUP:
            nextY -= pageStep;
            break;
        case SB_PAGEDOWN:
            nextY += pageStep;
            break;
        case SB_TOP:
            nextY = 0;
            break;
        case SB_BOTTOM:
            nextY = app->currentLayout.maxScrollY;
            break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: {
            SCROLLINFO si{};
            si.cbSize = sizeof(si);
            si.fMask = SIF_TRACKPOS;
            if (GetScrollInfo(hwnd, SB_VERT, &si)) {
                nextY = si.nTrackPos;
            }
            break;
        }
        default:
            return 0;
        }
        setViewportScrollY(*app, nextY);
        return 0;
    }

    case WM_MOUSEWHEEL: {
        if (!app || app->currentLayout.maxScrollY <= 0) break;
        // Conflict guard: do not hijack mouse wheel when hovering a ComboBox/Trackbar or when a ComboBox dropdown is open
        HWND focused = GetFocus();
        if (focused) {
            wchar_t cls[64]{};
            if (GetClassNameW(focused, cls, 64) > 0 && _wcsicmp(cls, L"ComboBox") == 0) {
                if (SendMessageW(focused, CB_GETDROPPEDSTATE, 0, 0) != 0) {
                    break;
                }
            }
        }
        POINT pt{static_cast<int>(static_cast<short>(LOWORD(lParam))),
                 static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        HWND hit = WindowFromPoint(pt);
        if (hit && hit != hwnd) {
            wchar_t cls[64]{};
            if (GetClassNameW(hit, cls, 64) > 0) {
                if (_wcsicmp(cls, L"ComboBox") == 0 || _wcsicmp(cls, L"ComboLBox") == 0 ||
                    _wcsicmp(cls, TRACKBAR_CLASSW) == 0) {
                    break;
                }
            }
        }
        const int deltaY = nomi::computeWheelScrollDelta(GET_WHEEL_DELTA_WPARAM(wParam));
        if (deltaY != 0) {
            setViewportScrollY(*app, app->scrollY + deltaY);
        }
        return 0;
    }

    case WM_COMMAND: {
        if (!app) break;
        int id = LOWORD(wParam);
        int code = HIWORD(wParam);

        if (handleModeRadioCommand(*app, id, code)) {
            return 0;
        }

        switch (id) {
        case IDOK: {
            HWND focused = GetFocus();
            if (app->currentLayout.showWifi &&
                (isWindowOrChildFocused(app->edWifiIp, focused) || isWindowOrChildFocused(app->edWifiPort, focused))) {
                applyManualWifiSettingsFromUi(*app);
            } else if (app->currentLayout.showWifiUnpairedControls &&
                       isWindowOrChildFocused(app->edWifiPairCode, focused)) {
                applyWifiPairingCodeFromUi(*app);
                syncUiFromStatus(*app, true);
            } else if (isWindowOrChildFocused(app->hkMute, focused)) {
                applyMuteHotkeyFromUi(*app);
            }
            break;
        }

        case ID_COMBO_LANGUAGE:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbLanguage, CB_GETCURSEL, 0, 0));
                nomi::AppLanguage nextLang = nomi::AppLanguage::Auto;
                if (sel == 1)
                    nextLang = nomi::AppLanguage::English;
                else if (sel == 2)
                    nextLang = nomi::AppLanguage::Chinese;
                if (nextLang != app->config.language) {
                    applyLanguageChange(*app, nextLang);
                }
            }
            break;

        case ID_COMBO_OUT:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbOut, CB_GETCURSEL, 0, 0));
                int devIdx = nomi::outputComboIndexToDeviceIndex(sel, app->outputHasPlaceholder, app->outputs.size());
                if (devIdx >= 0) {
                    app->activeOutputId = app->outputs[devIdx].id;
                    app->config.outputDeviceId = app->outputs[devIdx].id;
                    app->engine.setOutputDevice(app->outputs[devIdx].id);
                    saveConfig(*app);
                } else if (app->outputHasPlaceholder && sel == 0) {
                    app->activeOutputId.clear();
                    app->config.outputDeviceId.clear();
                    app->engine.setOutputDevice(L"");
                    saveConfig(*app);
                }
                syncUiFromStatus(*app, true);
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
                    syncUiFromStatus(*app, true);
                }
            }
            break;

        case ID_COMBO_MONITOR:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbMonitorDev, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && static_cast<size_t>(sel) < app->loopbacks.size()) {
                    app->activeMonitorDeviceId = app->loopbacks[sel].id;
                    app->config.monitorDeviceId = app->loopbacks[sel].id;
                    app->engine.setMonitorDevice(app->activeMonitorDeviceId);
                    saveConfig(*app);
                    syncUiFromStatus(*app, true);
                }
            }
            break;

        case ID_COMBO_BUFFER_PRESET:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbBufferPreset, CB_GETCURSEL, 0, 0));
                nomi::BufferPreset preset = nomi::BufferPreset::Balanced;
                if (sel == 0)
                    preset = nomi::BufferPreset::Low;
                else if (sel == 1)
                    preset = nomi::BufferPreset::Balanced;
                else if (sel == 2)
                    preset = nomi::BufferPreset::Stable;
                app->config.bufferPreset = preset;
                app->engine.setBufferPreset(preset);
                saveConfig(*app);
            }
            break;

        case ID_COMBO_USB:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbUsb, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && static_cast<size_t>(sel) < app->usbComboSerials.size()) {
                    const std::wstring& selectedSerial = app->usbComboSerials[sel];
                    app->config.usbSerial = selectedSerial;
                    app->engine.setUsbTargetSerial(nomi::wideToUtf8(selectedSerial));
                    saveConfig(*app);
                    syncUiFromStatus(*app, true);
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

        case ID_COMBO_WIFI_BIND:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbWifiBind, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && static_cast<size_t>(sel) < app->bindComboIps.size()) {
                    app->config.wifiBindIp = app->bindComboIps[sel];
                    setValidationHint(*app, L"");
                    applyWifiConfigToEngine(*app);
                    saveConfig(*app);
                }
            }
            break;

        case ID_BTN_WIFI_APPLY:
            if (code == BN_CLICKED) {
                applyManualWifiSettingsFromUi(*app);
            }
            break;

        case ID_BTN_WIFI_ROTATE_KEY:
            if (code == BN_CLICKED && app->lastStatus.wifiPaired && !isWifiKeyOpBusy(*app)) {
                const ULONGLONG nowMs = GetTickCount64();
                if (!app->wifiKeyConfirm.onActionClicked(nomi::WifiKeyConfirmAction::RotateKey, nowMs)) {
                    const bool usbConnected = (app->lastStatus.activeTransport == nomi::ActiveTransport::Usb);
                    setValidationHint(*app, nomi::tr(usbConnected ? nomi::StrId::HintConfirmRotateUsb
                                                                  : nomi::StrId::HintConfirmRotateNoUsb));
                    syncWifiKeyActionButtons(*app, nowMs);
                } else {
                    clearPendingWifiPairingCode(*app);
                    clearInFlightWifiPairingCode(*app);
                    const uint64_t reqId = app->engine.rotateWifiKey();
                    if (reqId != 0) {
                        app->pendingWifiKeyOpRequestId = reqId;
                    }
                    syncUiFromStatus(*app, true);
                }
            }
            break;

        case ID_BTN_WIFI_UNPAIR:
            if (code == BN_CLICKED && app->lastStatus.wifiPaired && !isWifiKeyOpBusy(*app)) {
                const ULONGLONG nowMs = GetTickCount64();
                if (!app->wifiKeyConfirm.onActionClicked(nomi::WifiKeyConfirmAction::Unpair, nowMs)) {
                    const bool usbConnected = (app->lastStatus.activeTransport == nomi::ActiveTransport::Usb);
                    setValidationHint(*app, nomi::tr(usbConnected ? nomi::StrId::HintConfirmUnpairUsb
                                                                  : nomi::StrId::HintConfirmUnpairNoUsb));
                    syncWifiKeyActionButtons(*app, nowMs);
                } else {
                    clearPendingWifiPairingCode(*app);
                    clearInFlightWifiPairingCode(*app);
                    const uint64_t reqId = app->engine.unpairWifi();
                    if (reqId != 0) {
                        app->pendingWifiKeyOpRequestId = reqId;
                    }
                    syncUiFromStatus(*app, true);
                }
            }
            break;

        case ID_BTN_WIFI_MISMATCH_USB:
            if (code == BN_CLICKED) {
                app->engine.clearWifiKeyMismatch();
                setModeFromUi(*app, nomi::ModePref::Auto, true);
                setValidationHint(*app, nomi::tr(nomi::StrId::HintSwitchedToAutoSync));
                syncUiFromStatus(*app, true);
            }
            break;

        case ID_BTN_WIFI_PAIR_REFRESH:
            if (code == BN_CLICKED && !isWifiKeyOpBusy(*app)) {
                if (ensureWifiPairingCodePopulated(*app, true)) {
                    setValidationHint(*app, L"");
                    if (app->edWifiPairCode) {
                        SetFocus(app->edWifiPairCode);
                        SendMessageW(app->edWifiPairCode, EM_SETSEL, 0, -1);
                    }
                }
            }
            break;

        case ID_BTN_WIFI_PAIR_CONFIRM:
            if (code == BN_CLICKED) {
                applyWifiPairingCodeFromUi(*app);
                syncUiFromStatus(*app, true);
            }
            break;

        case ID_COMBO_NOISE_SUPP:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbNoiseSupp, CB_GETCURSEL, 0, 0));
                nomi::NoiseSuppressionMode mode = nomi::NoiseSuppressionMode::Off;
                if (sel == 1) {
                    mode = nomi::NoiseSuppressionMode::Rnnoise;
                } else if (sel == 2) {
                    mode = nomi::NoiseSuppressionMode::LegacyGate;
                }
                app->config.noiseSuppression = mode;
                app->engine.setNoiseSuppression(mode);
                syncNoiseLevelControl(*app);
                applyAdaptiveLayout(*app);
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

        case ID_CHK_MONITOR:
            if (code == BN_CLICKED) {
                bool en = (SendMessageW(app->chkMonitor, BM_GETCHECK, 0, 0) == BST_CHECKED);
                app->engine.setLocalMonitor(en);
                applyAdaptiveLayout(*app);
                syncUiFromStatus(*app, true);
            }
            break;

        case ID_BTN_MUTE_HOTKEY_APPLY:
            if (code == BN_CLICKED) {
                applyMuteHotkeyFromUi(*app);
            }
            break;

        case ID_BTN_MUTE_HOTKEY_CLEAR:
            if (code == BN_CLICKED) {
                clearMuteHotkeyFromUi(*app);
            }
            break;

        case ID_CHK_TELEMETRY:
            if (code == BN_CLICKED && app->showDevTelemetry) {
                bool en = (SendMessageW(app->chkTelemetry, BM_GETCHECK, 0, 0) == BST_CHECKED);
                app->config.telemetryEnabled = en;
                app->telemetryUploader.setEnabled(en);
                saveConfig(*app);
            }
            break;

        case ID_CHK_PRESENCE_WAKE:
            if (code == BN_CLICKED) {
                bool en = (SendMessageW(app->chkPresenceWake, BM_GETCHECK, 0, 0) == BST_CHECKED);
                app->config.presenceWake = en;
                app->presenceWakePolicy.setEnabled(en);
                app->engine.setPresenceWakeEnabled(en);
                saveConfig(*app);
                applyAdaptiveLayout(*app, true);
                syncSensorLiveStreamState(*app);
            }
            break;

        case ID_TRAY_PUSH_TELEMETRY:
            if (app->showDevTelemetry) {
                app->telemetryUploader.submitSession(app->engine.captureCurrentTelemetrySummary(), true);
            }
            break;
        case ID_BTN_CONNECT:
        case ID_TRAY_CONNECT:
            app->engine.setPaused(!app->engine.isPaused());
            syncUiFromStatus(*app, true);
            break;
        case ID_BTN_MUTE:
        case ID_TRAY_MUTE:
            if (!app->engine.toggleWatchMute()) {
                syncUiFromStatus(*app, true);
            }
            break;

        case ID_BTN_SETUP_TOGGLE:
            if (app->bannerState.visible) {
                app->bannerCollapseUserOverride = true;
                app->bannerCollapsed = !app->bannerCollapsed;
                applyAdaptiveLayout(*app, true);
            }
            break;

        case ID_BTN_REFRESH:
        case ID_BTN_SETUP_RECHECK:
            populateDeviceCombos(*app, false);
            app->engine.refreshUsbIfDisconnected();
            syncUiFromStatus(*app, true);
            break;

        case ID_BTN_SETUP_VBCABLE:
            ShellExecuteW(hwnd, L"open", kVbCableDownloadUrl, nullptr, nullptr, SW_SHOWNORMAL);
            break;

        case ID_BTN_SETUP_VB_REPAIR: {
            if (app->vbCableRepairInProgress) {
                break;
            }
            app->vbCableRepairInProgress = true;
            syncVbCableRepairButton(*app);
            app->latestRequestedDeviceGen = app->engine.requestVbCableRepair();
            break;
        }

        case ID_BTN_SETUP_SOUND_SETTINGS: {
            HINSTANCE res = ShellExecuteW(hwnd, L"open", L"ms-settings:sound", nullptr, nullptr, SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(res) <= 32) {
                ShellExecuteW(hwnd, L"open", L"mmsys.cpl", nullptr, nullptr, SW_SHOWNORMAL);
            }
            break;
        }

        case ID_BTN_SETUP_BT_SETTINGS: {
            HINSTANCE res = ShellExecuteW(hwnd, L"open", L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(res) <= 32) {
                ShellExecuteW(hwnd, L"open", L"control.exe", L"bthprops.cpl", nullptr, SW_SHOWNORMAL);
            }
            break;
        }

        case ID_BTN_SETUP_ADB:
            ShellExecuteW(hwnd, L"open", kAdbDownloadUrl, nullptr, nullptr, SW_SHOWNORMAL);
            break;

        case ID_BTN_SETUP_WIFI:
            setModeFromUi(*app, nomi::ModePref::Wifi, true);
            if (!app->lastStatus.wifiPaired && app->edWifiPairCode) {
                ensureWifiPairingCodePopulated(*app, false);
                SetFocus(app->edWifiPairCode);
                SendMessageW(app->edWifiPairCode, EM_SETSEL, 0, -1);
            }
            break;

        case ID_BTN_SETUP_INSTALL_APK: {
            if (app->lastStatus.watchAppInstalling) {
                break;
            }
            const auto installTarget =
                nomi::resolveApkInstallTarget(app->usbDevices, nomi::wideToUtf8(app->config.usbSerial));
            if (installTarget.empty()) break;
            std::wstring apkPath;
            wchar_t exePath[MAX_PATH]{};
            if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
                std::wstring dir(exePath);
                size_t slash = dir.find_last_of(L"\\/");
                if (slash != std::wstring::npos) {
                    dir.resize(slash);
                    const std::wstring siblingApk = dir + L"\\NomiWatchMic.apk";
                    DWORD attrs = GetFileAttributesW(siblingApk.c_str());
                    if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                        apkPath = siblingApk;
                    }
                }
            }
            if (apkPath.empty()) {
                apkPath = pickWatchFile(hwnd, nomi::StrId::FileDialogApkTitle, nomi::StrId::FileDialogApkFilterLabel,
                                        L"*.apk");
                if (apkPath.empty()) {
                    break;
                }
            }
            if (!apkPath.empty()) {
                app->engine.installWatchApk(apkPath, installTarget);
                syncUiFromStatus(*app, true);
            }
            break;
        }

        case ID_BTN_EXPORT_DIAG:
        case ID_TRAY_EXPORT_DIAG:
            exportDiagnosticsReport(*app);
            break;

        case ID_BTN_TRAY:
            flushDirtyConfig(*app);
            hideToTray(*app);
            break;

        case ID_TRAY_SHOW:
            restoreFromTray(*app);
            break;

        case ID_TRAY_LANG_AUTO:
            applyLanguageChange(*app, nomi::AppLanguage::Auto);
            break;

        case ID_TRAY_LANG_EN:
            applyLanguageChange(*app, nomi::AppLanguage::English);
            break;

        case ID_TRAY_LANG_ZH:
            applyLanguageChange(*app, nomi::AppLanguage::Chinese);
            break;

        case ID_TAB_GENERAL:
            if (code == BN_CLICKED) {
                switchMainTab(*app, nomi::MainTab::General);
            }
            break;

        case ID_TAB_WATCH_LAB:
            if (code == BN_CLICKED) {
                switchMainTab(*app, nomi::MainTab::WatchLab);
            }
            break;

        case ID_BTN_FEEDBACK_CLOSE:
            if (code == BN_CLICKED) {
                app->labFeedbackVisible = false;
                app->labFeedbackTone = nomi::LabFeedbackTone::None;
                app->labFeedbackText.clear();
                applyAdaptiveLayout(*app, true);
            }
            break;

        case ID_CHK_LAB_DOOR_SENTINEL:
            if (code == BN_CLICKED) {
                app->config.doorSentinel = (SendMessageW(app->chkLabDoorSentinel, BM_GETCHECK, 0, 0) == BST_CHECKED);
                app->doorSentinelPolicy.setEnabled(app->config.doorSentinel);
                app->engine.setDoorSentinelConfig(app->config.doorSentinel, app->config.doorSentinelSensitivity);
                saveConfig(*app);
                syncWatchLabControls(*app);
                applyAdaptiveLayout(*app, true);
                syncSensorLiveStreamState(*app);
            }
            break;

        case ID_TRAY_LAB_DOOR_SENTINEL:
            app->config.doorSentinel = !app->config.doorSentinel;
            app->doorSentinelPolicy.setEnabled(app->config.doorSentinel);
            app->engine.setDoorSentinelConfig(app->config.doorSentinel, app->config.doorSentinelSensitivity);
            saveConfig(*app);
            syncWatchLabControls(*app);
            applyAdaptiveLayout(*app, true);
            syncSensorLiveStreamState(*app);
            break;

        case ID_COMBO_LAB_DOOR_ACTION:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbLabDoorAction, CB_GETCURSEL, 0, 0));
                if (sel >= 0 && sel <= 2) {
                    app->config.doorSentinelAction = static_cast<nomi::DoorSentinelAction>(sel);
                    app->doorSentinelPolicy.setAction(app->config.doorSentinelAction);
                    saveConfig(*app);
                }
            }
            break;

        case ID_TRAY_LAB_DOOR_NOTIFY:
            app->config.doorSentinelAction = nomi::DoorSentinelAction::NotifyOnly;
            app->doorSentinelPolicy.setAction(app->config.doorSentinelAction);
            saveConfig(*app);
            syncWatchLabControls(*app);
            break;

        case ID_TRAY_LAB_DOOR_MEDIA:
            app->config.doorSentinelAction = nomi::DoorSentinelAction::MediaPlayPause;
            app->doorSentinelPolicy.setAction(app->config.doorSentinelAction);
            saveConfig(*app);
            syncWatchLabControls(*app);
            break;

        case ID_TRAY_LAB_DOOR_BOSS:
            app->config.doorSentinelAction = nomi::DoorSentinelAction::BossKeyMinimizeAll;
            app->doorSentinelPolicy.setAction(app->config.doorSentinelAction);
            saveConfig(*app);
            syncWatchLabControls(*app);
            break;

        case ID_BTN_LAB_DOOR_SENS_LOW:
        case ID_TRAY_LAB_DOOR_SENS_LOW:
            if (id == ID_TRAY_LAB_DOOR_SENS_LOW || code == BN_CLICKED) {
                app->config.doorSentinelSensitivity = nomi::DoorSentinelSensitivity::Low;
                app->engine.setDoorSentinelConfig(app->config.doorSentinel, app->config.doorSentinelSensitivity);
                saveConfig(*app);
                if (app->btnLabDoorSensLow) InvalidateRect(app->btnLabDoorSensLow, nullptr, FALSE);
                if (app->btnLabDoorSensMed) InvalidateRect(app->btnLabDoorSensMed, nullptr, FALSE);
                if (app->btnLabDoorSensHigh) InvalidateRect(app->btnLabDoorSensHigh, nullptr, FALSE);
            }
            break;

        case ID_BTN_LAB_DOOR_SENS_MED:
        case ID_TRAY_LAB_DOOR_SENS_MED:
            if (id == ID_TRAY_LAB_DOOR_SENS_MED || code == BN_CLICKED) {
                app->config.doorSentinelSensitivity = nomi::DoorSentinelSensitivity::Medium;
                app->engine.setDoorSentinelConfig(app->config.doorSentinel, app->config.doorSentinelSensitivity);
                saveConfig(*app);
                if (app->btnLabDoorSensLow) InvalidateRect(app->btnLabDoorSensLow, nullptr, FALSE);
                if (app->btnLabDoorSensMed) InvalidateRect(app->btnLabDoorSensMed, nullptr, FALSE);
                if (app->btnLabDoorSensHigh) InvalidateRect(app->btnLabDoorSensHigh, nullptr, FALSE);
            }
            break;

        case ID_BTN_LAB_DOOR_SENS_HIGH:
        case ID_TRAY_LAB_DOOR_SENS_HIGH:
            if (id == ID_TRAY_LAB_DOOR_SENS_HIGH || code == BN_CLICKED) {
                app->config.doorSentinelSensitivity = nomi::DoorSentinelSensitivity::High;
                app->engine.setDoorSentinelConfig(app->config.doorSentinel, app->config.doorSentinelSensitivity);
                saveConfig(*app);
                if (app->btnLabDoorSensLow) InvalidateRect(app->btnLabDoorSensLow, nullptr, FALSE);
                if (app->btnLabDoorSensMed) InvalidateRect(app->btnLabDoorSensMed, nullptr, FALSE);
                if (app->btnLabDoorSensHigh) InvalidateRect(app->btnLabDoorSensHigh, nullptr, FALSE);
            }
            break;

        case ID_BTN_LAB_DOOR_UPLOAD:
        case ID_BTN_LAB_DOOR_RESET:
        case ID_TRAY_LAB_DOOR_UPLOAD:
        case ID_TRAY_LAB_DOOR_RESET: {
            if ((id == ID_BTN_LAB_DOOR_UPLOAD || id == ID_BTN_LAB_DOOR_RESET) && code != BN_CLICKED) break;
            if (app->doorMusicBusy) break;
            const auto target = nomi::resolveApkInstallTarget(app->engine.getStatus().usbDevices,
                                                              nomi::wideToUtf8(app->config.usbSerial));
            const auto title = nomi::tr(nomi::StrId::DoorMusicTitle);
            if (target.empty()) {
                postLabFeedback(*app, nomi::LabFeedbackTone::Warning, title, nomi::tr(nomi::StrId::DoorMusicDevice),
                                NIIF_WARNING);
                break;
            }
            std::wstring path;
            if (id == ID_TRAY_LAB_DOOR_UPLOAD || id == ID_BTN_LAB_DOOR_UPLOAD) {
                path = pickWatchFile(hwnd, nomi::StrId::DoorMusicTitle, nomi::StrId::DoorMusicFilter,
                                     nomi::kDoorMusicFilter);
                if (path.empty()) break;
            }
            app->doorMusicBusy = app->engine.setDoorMusic(path, target, [hwnd](nomi::StrId result) {
                PostMessageW(hwnd, WM_APP_DOOR_MUSIC_DONE, static_cast<WPARAM>(result), 0);
            });
            syncWatchLabControls(*app);
            if (!app->doorMusicBusy) {
                postLabFeedback(*app, nomi::LabFeedbackTone::Error, title, nomi::tr(nomi::StrId::DoorMusicFailed),
                                NIIF_WARNING);
            }
            break;
        }
        case ID_BTN_LAB_DOOR_DRY_RUN:
        case ID_TRAY_LAB_DOOR_DRY_RUN: {
            if (id == ID_BTN_LAB_DOOR_DRY_RUN && code != BN_CLICKED) break;
            if (!app->config.doorSentinel) break;
            const float threshPa = nomi::doorSentinelSensitivityThresholdPa(app->config.doorSentinelSensitivity);
            nomi::DoorPressureEvent simEv{};
            simEv.version = nomi::DOOR_EVENT_VERSION;
            simEv.kind = nomi::DOOR_KIND_OPEN_DROP;
            simEv.deltaDeciPa = static_cast<int16_t>(-static_cast<int>(std::lround(threshPa * 10.0f)) - 8);
            simEv.noiseDeciPa = 6;
            simEv.durationMs = 240;
            const std::wstring deltaStr = nomi::formatDoorPressureDelta(simEv.deltaDeciPa);
            app->engine.diagnosticsPtr()->record(nomi::DiagSeverity::Info, L"DOOR", L"DOOR_DRY_RUN",
                                                 L"delta=" + deltaStr + L" action_suppressed=1");
            // Never invoke SendInput during dry-run previews
            executeDoorSentinelSystemAction(nomi::DoorSentinelDecision::TriggerBossKeyMinimizeAll, true);
            wchar_t body[160]{};
            swprintf_s(body, nomi::tr(nomi::StrId::BalloonDoorDryRunBodyFmt), deltaStr.c_str());
            postLabFeedback(*app, nomi::LabFeedbackTone::Info, nomi::tr(nomi::StrId::BalloonDoorDryRunTitle), body,
                            NIIF_INFO);
            app->engine.sendDeskAlert(nomi::DESK_ALERT_DOOR, nomi::formatDoorWatchBannerUtf8(simEv, true));
            break;
        }

        case ID_CHK_LAB_ROOM_EQ:
            if (code == BN_CLICKED) {
                app->config.roomEqEnabled = (SendMessageW(app->chkLabRoomEq, BM_GETCHECK, 0, 0) == BST_CHECKED);
                app->engine.setRoomEqConfig(app->config.roomEqEnabled, app->config.roomEqGainsDb);
                saveConfig(*app);
                syncWatchLabControls(*app);
                applyAdaptiveLayout(*app, true);
            }
            break;

        case ID_TRAY_LAB_ROOM_EQ:
            app->config.roomEqEnabled = !app->config.roomEqEnabled;
            app->engine.setRoomEqConfig(app->config.roomEqEnabled, app->config.roomEqGainsDb);
            saveConfig(*app);
            syncWatchLabControls(*app);
            applyAdaptiveLayout(*app, true);
            break;

        case ID_BTN_ROOM_EQ_CAL:
        case ID_TRAY_LAB_ROOM_CAL: {
            const nomi::RoomCalibrationFailure preflight = app->engine.startRoomSweepCalibration();
            if (preflight == nomi::RoomCalibrationFailure::None) {
                app->roomCalBusy = true;
                // The UI polling timer is suspended in the tray. Bound zero-frame sweeps too.
                SetTimer(hwnd, TIMER_ROOM_TIMEOUT, static_cast<UINT>(nomi::RoomSweepCalibrator::kWaitTimeoutMs),
                         nullptr);
                app->roomCalStatusId = nomi::StrId::RoomEqStatusCalibrating;
                app->roomCalStatusIsError = false;
                app->roomCalStatusIsSuccess = false;
                ++app->roomCalUiRev;
                applyAdaptiveLayout(*app, true);
                syncUiFromStatus(*app, false);
                invalidateSensorPanelArea(*app);
            } else {
                app->roomCalBusy = false;
                app->roomCalStatusId = roomCalibrationFailureToStrId(preflight);
                app->roomCalStatusIsError = true;
                app->roomCalStatusIsSuccess = false;
                ++app->roomCalUiRev;
                applyAdaptiveLayout(*app, true);
                syncUiFromStatus(*app, false);
                invalidateSensorPanelArea(*app);
                postLabFeedback(*app, nomi::LabFeedbackTone::Warning, nomi::tr(nomi::StrId::BalloonRoomEqTitle),
                                nomi::tr(app->roomCalStatusId), NIIF_WARNING);
            }
            break;
        }

        case ID_BTN_ROOM_EQ_CANCEL:
            app->engine.cancelRoomSweepCalibration(nomi::RoomCalibrationFailure::Canceled, true);
            break;

        case ID_BTN_ROOM_EQ_RESET:
            app->config.roomEqGainsDb = {0.0f, 0.0f, 0.0f, 0.0f};
            app->engine.setRoomEqConfig(app->config.roomEqEnabled, app->config.roomEqGainsDb);
            saveConfig(*app);
            app->roomCalStatusId = nomi::StrId::RoomEqStatusResetFlat;
            app->roomCalStatusIsError = false;
            app->roomCalStatusIsSuccess = true;
            ++app->roomCalUiRev;
            syncUiFromStatus(*app, false);
            invalidateSensorPanelArea(*app);
            postLabFeedback(*app, nomi::LabFeedbackTone::Success, nomi::tr(nomi::StrId::BalloonRoomEqTitle),
                            nomi::tr(nomi::StrId::RoomEqStatusResetFlat), NIIF_INFO);
            break;

        case ID_BTN_LAB_TEST_ALERT:
        case ID_TRAY_LAB_TEST_ALERT:
            if (id == ID_BTN_LAB_TEST_ALERT && code != BN_CLICKED) break;
            if (!app->lastStatus.connected) break;
            app->engine.sendDeskAlert(nomi::DESK_ALERT_SUCCESS, nomi::trUtf8(nomi::StrId::WatchAlertTestOk));
            postLabFeedback(*app, nomi::LabFeedbackTone::Success, nomi::tr(nomi::StrId::TrayMenuLab),
                            nomi::tr(nomi::StrId::LabFeedbackTestAlertSent), NIIF_INFO);
            break;

        case ID_TRAY_EXIT:
            app->quitting = true;
            DestroyWindow(hwnd);
            break;
        }
        return 0;
    }

    case WM_HOTKEY: {
        if (app && !app->quitting && wParam == static_cast<WPARAM>(HOTKEY_ID_MUTE)) {
            if (!app->engine.toggleWatchMute()) {
                syncUiFromStatus(*app, true);
            }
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
        if (app && !app->quitting &&
            (wParam == DBT_DEVICEARRIVAL || wParam == DBT_DEVNODES_CHANGED || wParam == DBT_DEVICEREMOVECOMPLETE)) {
            SetTimer(hwnd, TIMER_USB_DEBOUNCE, kUsbDeviceDebounceMs, nullptr);
        }
        return TRUE;
    }

    case WM_POWERBROADCAST: {
        if (app && !app->quitting) {
            if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
                SetTimer(hwnd, TIMER_USB_DEBOUNCE, kUsbDeviceDebounceMs, nullptr);
            } else if (wParam == PBT_POWERSETTINGCHANGE && lParam != 0) {
                const auto* pbs = reinterpret_cast<const POWERBROADCAST_SETTING*>(lParam);
                if (IsEqualGUID(pbs->PowerSetting, kGuidConsoleDisplayState) && pbs->DataLength >= sizeof(DWORD)) {
                    DWORD rawState = 0;
                    std::memcpy(&rawState, pbs->Data, sizeof(DWORD));
                    const nomi::DisplayPowerState nextState = nomi::displayPowerStateFromWindowsDword(rawState);
                    const nomi::DisplayPowerState prevState = app->presenceWakePolicy.displayState();
                    app->presenceWakePolicy.onDisplayStateChanged(nextState, GetTickCount64());
                    if (nextState != prevState) {
                        app->engine.diagnosticsPtr()->record(nomi::DiagSeverity::Info, L"POWER", L"DISPLAY_STATE",
                                                             L"state=" + std::to_wstring(rawState));
                    }
                }
            }
        }
        return TRUE;
    }

    case WM_APP_PRESENCE_WAKE: {
        if (app && !app->quitting) {
            const uint8_t reason = static_cast<uint8_t>(wParam & 0xFFu);
            const uint32_t packedLux = static_cast<uint32_t>(lParam);
            const uint16_t baseLux = static_cast<uint16_t>((packedLux >> 16) & 0xFFFFu);
            const uint16_t curLux = static_cast<uint16_t>(packedLux & 0xFFFFu);
            const nomi::PresenceWakeDecision decision = app->presenceWakePolicy.evaluate(GetTickCount64());
            const bool wokeDisplay = (decision == nomi::PresenceWakeDecision::WakeDisplay);
            app->engine.recordPresenceWakeOutcome(wokeDisplay);
            std::wstring detail = L"reason=" + std::wstring(nomi::presenceReasonToWide(reason)) + L" base=" +
                                  std::to_wstring(baseLux) + L"lux cur=" + std::to_wstring(curLux) + L"lux action=" +
                                  std::wstring(nomi::presenceDecisionToWide(decision));
            app->engine.diagnosticsPtr()->record(nomi::DiagSeverity::Info, L"PRESENCE", L"PRESENCE_WAKE", detail);
            if (wokeDisplay) {
                wakeWindowsDisplay();
            }
        }
        return 0;
    }

    case WM_APP_DOOR_EVENT: {
        auto* ev = reinterpret_cast<nomi::DoorPressureEvent*>(lParam);
        if (ev) {
            if (app && !app->quitting) {
                const auto decision = app->doorSentinelPolicy.evaluate(GetTickCount64());
                std::wstring deltaStr = nomi::formatDoorPressureDelta(ev->deltaDeciPa);
                std::wstring diagMsg = L"kind=" + std::wstring(nomi::doorKindToWide(ev->kind)) + L" delta=" + deltaStr +
                                       L" dur=" + std::to_wstring(ev->durationMs) + L"ms";
                app->engine.diagnosticsPtr()->record(nomi::DiagSeverity::Info, L"DOOR", L"DOOR_PULSE", diagMsg);
                if (decision != nomi::DoorSentinelDecision::Disabled &&
                    decision != nomi::DoorSentinelDecision::Cooldown) {
                    executeDoorSentinelSystemAction(decision);
                    wchar_t body[160]{};
                    swprintf_s(body, nomi::tr(nomi::StrId::BalloonDoorBodyFmt), deltaStr.c_str());
                    showTrayWarningBalloon(*app, nomi::tr(nomi::StrId::BalloonDoorTitle), body);
                    app->engine.sendDeskAlert(nomi::DESK_ALERT_DOOR, nomi::formatDoorWatchBannerUtf8(*ev));
                }
            }
            delete ev;
        }
        return 0;
    }

    case WM_APP_DESK_ALERT: {
        auto* req = reinterpret_cast<nomi::DeskAlertRequest*>(lParam);
        if (req) {
            if (app && !app->quitting) {
                app->engine.sendDeskAlert(req->kind, req->utf8Label);
                app->engine.diagnosticsPtr()->record(nomi::DiagSeverity::Info, L"ALERT", L"DESK_ALERT",
                                                     L"kind=" + std::to_wstring(req->kind) + L" len=" +
                                                         std::to_wstring(req->utf8Label.size()));
            }
            delete req;
        }
        return 0;
    }

    case WM_APP_ROOM_CALIBRATION: {
        KillTimer(hwnd, TIMER_ROOM_TIMEOUT);
        auto* res = reinterpret_cast<nomi::RoomCalibrationResult*>(lParam);
        if (res) {
            if (app && !app->quitting) {
                app->roomCalBusy = false;
                ++app->roomCalUiRev;
                if (res->ok) {
                    app->config.roomEqGainsDb = res->gainsDb;
                    app->config.roomEqEnabled = true;
                    app->engine.setRoomEqConfig(true, res->gainsDb);
                    saveConfig(*app);
                    app->roomCalStatusId = nomi::StrId::RoomEqStatusCalibrated;
                    app->roomCalStatusIsError = false;
                    app->roomCalStatusIsSuccess = true;
                    wchar_t diagBuf[160]{};
                    swprintf_s(diagBuf, L"snr=%.1fdB gains=%.1f,%.1f,%.1f,%.1fdB", res->snrDb, res->gainsDb[0],
                               res->gainsDb[1], res->gainsDb[2], res->gainsDb[3]);
                    app->engine.diagnosticsPtr()->record(nomi::DiagSeverity::Info, L"ROOM_EQ", L"CALIBRATED", diagBuf);
                    applyAdaptiveLayout(*app, true);
                    syncUiFromStatus(*app, false);
                    invalidateSensorPanelArea(*app);
                    postLabFeedback(*app, nomi::LabFeedbackTone::Success, nomi::tr(nomi::StrId::BalloonRoomEqTitle),
                                    nomi::tr(nomi::StrId::RoomEqStatusCalibrated), NIIF_INFO);
                    app->engine.sendDeskAlert(nomi::DESK_ALERT_SUCCESS,
                                              nomi::trUtf8(nomi::StrId::WatchAlertEqCalibrated));
                } else {
                    const nomi::RoomCalibrationFailure fail = (res->failure != nomi::RoomCalibrationFailure::None)
                                                                  ? res->failure
                                                                  : nomi::RoomCalibrationFailure::LowSnr;
                    app->roomCalStatusId = roomCalibrationFailureToStrId(fail);
                    app->roomCalStatusIsError = (fail != nomi::RoomCalibrationFailure::Canceled);
                    app->roomCalStatusIsSuccess = false;
                    wchar_t diagBuf[96]{};
                    swprintf_s(diagBuf, L"failure=%u snr=%.1fdB", static_cast<unsigned>(fail), res->snrDb);
                    app->engine.diagnosticsPtr()->record(nomi::DiagSeverity::Warn, L"ROOM_EQ", L"CALIBRATION_FAILED",
                                                         diagBuf);
                    applyAdaptiveLayout(*app, true);
                    syncUiFromStatus(*app, false);
                    invalidateSensorPanelArea(*app);
                    const bool canceled = (fail == nomi::RoomCalibrationFailure::Canceled);
                    postLabFeedback(*app, canceled ? nomi::LabFeedbackTone::Info : nomi::LabFeedbackTone::Error,
                                    nomi::tr(nomi::StrId::BalloonRoomEqTitle), nomi::tr(app->roomCalStatusId),
                                    canceled ? NIIF_INFO : NIIF_WARNING);
                    if (!canceled) {
                        app->engine.sendDeskAlert(nomi::DESK_ALERT_ERROR,
                                                  nomi::trUtf8(nomi::StrId::WatchAlertEqFailed));
                    }
                }
            }
            delete res;
        }
        return 0;
    }

    case WM_CLOSE: {
        if (app && !app->quitting) {
            hideToTray(*app);
            showFirstTrayNotice(*app);
            flushDirtyConfig(*app);
            return 0;
        }
        if (app) {
            disableLocalMonitor(*app);
        }
        DestroyWindow(hwnd);
        return 0;
    }

    case WM_APP_TELEMETRY_CONTEXT_ID: {
        auto* ctxId = reinterpret_cast<std::wstring*>(lParam);
        if (ctxId) {
            if (app && !app->quitting && !ctxId->empty() && app->config.telemetryContextId != *ctxId) {
                app->config.telemetryContextId = *ctxId;
                saveConfig(*app);
            }
            delete ctxId;
        }
        return 0;
    }

    case WM_APP_DOOR_MUSIC_DONE: {
        if (app && !app->quitting) {
            app->doorMusicBusy = false;
            syncWatchLabControls(*app);
            const auto result = static_cast<nomi::StrId>(wParam);
            const bool ok = result == nomi::StrId::DoorMusicUploaded || result == nomi::StrId::DoorMusicReset;
            postLabFeedback(*app, ok ? nomi::LabFeedbackTone::Success : nomi::LabFeedbackTone::Error,
                            nomi::tr(nomi::StrId::DoorMusicTitle), nomi::tr(result), ok ? NIIF_INFO : NIIF_WARNING);
        }
        return 0;
    }

    case WM_APP_TELEMETRY_MANUAL_DONE: {
        if (app && !app->quitting) {
            const bool ok = (wParam != 0);
            const auto status = static_cast<nomi::UploadStatus>(lParam);
            showTrayBalloon(
                *app, nomi::tr(ok ? nomi::StrId::TrayTelemetryUploadedTitle : nomi::StrId::TrayTelemetryHintTitle),
                nomi::tr(nomi::telemetryUploadStatusStrId(status)), ok ? NIIF_INFO : NIIF_WARNING);
        }
        return 0;
    }

    case WM_DESTROY: {
        if (app) {
            app->quitting = true;
            unregisterMuteHotkey(*app);
            clearPendingWifiPairingCode(*app);
            clearInFlightWifiPairingCode(*app);
            disableLocalMonitor(*app);
            flushDirtyConfig(*app);
            app->uiTimer.onHideToTray();
            KillTimer(hwnd, TIMER_UI);
            KillTimer(hwnd, TIMER_AUDIO_DEBOUNCE);
            KillTimer(hwnd, TIMER_USB_DEBOUNCE);
            app->deskAlertServer.stop();
            app->engine.setTelemetrySessionCallback(nullptr);
            app->engine.setPresenceWakeCallback(nullptr);
            app->engine.setDoorEventCallback(nullptr);
            app->engine.setRoomCalibrationCallback(nullptr);
            app->engine.setNotificationWindow(nullptr, 0, 0, 0);
            if (app->hDisplayPowerNotify) {
                UnregisterPowerSettingNotification(app->hDisplayPowerNotify);
                app->hDisplayPowerNotify = nullptr;
            }
            if (app->trayAdded) {
                Shell_NotifyIconW(NIM_DELETE, &app->nid);
                app->trayAdded = false;
            }
            app->engine.stop();
            app->telemetryUploader.stop();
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
    // Exclude the current working directory from SearchPathW resolution permanently
    SetSearchPathMode(BASE_SEARCH_PATH_ENABLE_SAFE_SEARCHMODE | BASE_SEARCH_PATH_PERMANENT);

    // Enable Per-Monitor V2 DPI awareness before any UI or metric calls
    enablePerMonitorV2Dpi();

    // Fast CLI one-shot desk-alert delivery: NomiWatchMic.exe --alert <success|error|info|door> "<text>"
    bool cliDevTelemetry = false;
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            std::vector<std::wstring> cliArgs;
            cliArgs.reserve(static_cast<size_t>(std::max(0, argc)));
            for (int i = 0; i < argc; ++i) {
                cliArgs.emplace_back(argv[i]);
            }
            LocalFree(argv);
            nomi::DeskAlertRequest alertReq{};
            if (nomi::parseDeskAlertCliArgs(cliArgs, alertReq)) {
                return nomi::sendDeskAlertViaPipe(alertReq) ? 0 : 1;
            }
            cliDevTelemetry = nomi::hasDevTelemetryCliFlag(cliArgs);
        }
    }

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

    const bool initialHighContrast = isSystemHighContrastEnabled();
    setAppDarkMode(!initialHighContrast, true);

    AppState app;
    g_app = &app;
    app.hInst = hInst;
    app.dpi = getInitialDpi();
    app.layoutDpi = app.dpi;
    app.gdiplusOk = gdiplusOk;
    app.theme = nomi::resolveThemePalette(initialHighContrast, querySystemThemeColors());
    app.hIconIdle = createNomiIcon(nomi::TrayIconState::Idle);
    app.hIconConnected = createNomiIcon(nomi::TrayIconState::Connected);
    app.hIconMuted = createNomiIcon(nomi::TrayIconState::Muted);
    app.hIconLowBattery = createNomiIcon(nomi::TrayIconState::LowBattery);
    rebuildThemeBrushes(app);
    createFontsForDpi(app.dpi, app.hFont, app.hFontBold, app.hFontSmall);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hInst;
    wc.hIcon = app.hIconIdle;
    wc.hIconSm = app.hIconIdle;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = app.hBrBg;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);

    app.configPath = nomi::getConfigDir() + L"\\config.ini";
    app.config = nomi::loadAppConfig(app.configPath);
    app.showDevTelemetry = nomi::shouldShowDevTelemetryUi(cliDevTelemetry, app.config.telemetryWorkspaceId);
    nomi::setAppLanguagePref(app.config.language);
    const nomi::WindowLayout initialLayout = nomi::computeWindowLayout(
        app.config.mode, false, nomi::SetupBannerState{}, false, true, false, nomi::SensorPanelConfig{},
        app.showDevTelemetry, nomi::LayoutWidthHints{}, app.config.noiseSuppression);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT wr{0, 0, scaleDpi(initialLayout.clientWidth, app.dpi), scaleDpi(initialLayout.clientHeight, app.dpi)};
    adjustWindowRectForDpi(wr, style, 0, app.dpi);

    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;
    const RECT workArea = getMonitorWorkArea(nullptr);
    const nomi::ClampedWindowBounds initialBounds = nomi::clampWindowRectToWorkArea(
        0, 0, winW, winH, workArea.left, workArea.top, workArea.right, workArea.bottom, true);

    app.hwnd = CreateWindowExW(0, kWindowClass, L"Micwatch", style, initialBounds.x, initialBounds.y,
                               initialBounds.width, initialBounds.height, nullptr, nullptr, hInst, nullptr);

    // Sync with actual window DPI in case Windows placed it on a different monitor
    UINT actualDpi = getWindowDpi(app.hwnd);
    if (actualDpi != app.dpi) {
        app.dpi = actualDpi;
        app.headerCache.invalidateForDpi();
        app.sensorCache.invalidateForDpi();
        app.trackbarCache.invalidateForDpi();
        updateControlFontsForDpi(app, app.dpi);
        app.layoutDpi = app.dpi;
    }

    createUiControls(app.hwnd, app);
    applyMuteHotkeyFromConfig(app);
    app.engine.setNotificationWindow(app.hwnd, WM_APP_STATE_CHANGED, WM_APP_AUDIO_DEVICES_CHANGED,
                                     WM_APP_DEVICES_REFRESHED);
    app.telemetryUploader.configure(
        nomi::getConfigDir() + L"\\telemetry", app.showDevTelemetry && app.config.telemetryEnabled,
        app.config.telemetryWorkspaceId, app.config.telemetryContextId, app.engine.diagnosticsPtr(),
        [hwnd = app.hwnd](const std::wstring& newCtxId) {
            auto* copy = new std::wstring(newCtxId);
            if (!PostMessageW(hwnd, WM_APP_TELEMETRY_CONTEXT_ID, 0, reinterpret_cast<LPARAM>(copy))) {
                delete copy;
            }
        },
        [hwnd = app.hwnd](const nomi::StitchTelemetryUploader::UploadResult& res) {
            PostMessageW(hwnd, WM_APP_TELEMETRY_MANUAL_DONE, res.uploaded ? 1 : 0, static_cast<LPARAM>(res.status));
        },
        [&app]() { return app.engine.captureCurrentTelemetrySummary(); });
    app.telemetryUploader.start();
    app.engine.setTelemetrySessionCallback(
        [&app](const nomi::TelemetrySessionSummary& summary) { app.telemetryUploader.submitSession(summary, false); });
    app.presenceWakePolicy.setEnabled(app.config.presenceWake);
    app.engine.setPresenceWakeEnabled(app.config.presenceWake);
    app.hDisplayPowerNotify =
        RegisterPowerSettingNotification(app.hwnd, &kGuidConsoleDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE);
    app.engine.setPresenceWakeCallback([hwnd = app.hwnd](const nomi::PresenceWakeEvent& ev) {
        LPARAM packedLux =
            static_cast<LPARAM>((static_cast<uint32_t>(ev.baselineLux) << 16) | static_cast<uint32_t>(ev.currentLux));
        PostMessageW(hwnd, WM_APP_PRESENCE_WAKE, static_cast<WPARAM>(ev.reason), packedLux);
    });
    app.engine.setDoorEventCallback([hwnd = app.hwnd](const nomi::DoorPressureEvent& ev) {
        auto* copy = new nomi::DoorPressureEvent(ev);
        if (!PostMessageW(hwnd, WM_APP_DOOR_EVENT, 0, reinterpret_cast<LPARAM>(copy))) {
            delete copy;
        }
    });
    app.engine.setRoomCalibrationCallback([hwnd = app.hwnd](const nomi::RoomCalibrationResult& res) {
        auto* copy = new nomi::RoomCalibrationResult(res);
        if (!PostMessageW(hwnd, WM_APP_ROOM_CALIBRATION, 0, reinterpret_cast<LPARAM>(copy))) {
            delete copy;
        }
    });
    app.deskAlertServer.start([hwnd = app.hwnd](const nomi::DeskAlertRequest& req) {
        auto* copy = new nomi::DeskAlertRequest(req);
        if (!PostMessageW(hwnd, WM_APP_DESK_ALERT, 0, reinterpret_cast<LPARAM>(copy))) {
            delete copy;
        }
    });
    applyConfigToEngine(app);
    populateDeviceCombos(app, true);

    // Add system tray icon
    app.lastStatus = app.engine.getStatus();
    app.trayIconState = nomi::TrayIconState::Idle;
    app.trayTooltip = nomi::formatTrayTooltip(app.lastStatus);
    app.nid.cbSize = sizeof(app.nid);
    app.nid.hWnd = app.hwnd;
    app.nid.uID = 1;
    app.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    app.nid.uCallbackMessage = WM_TRAY_ICON;
    app.nid.hIcon = app.hIconIdle;
    copyWideTrunc(app.nid.szTip, app.trayTooltip.c_str());
    app.trayAdded = (Shell_NotifyIconW(NIM_ADD, &app.nid) == TRUE);

    syncUiFromStatus(app, false);
    applyAdaptiveLayout(app, true, nullptr, /*centerInWorkArea=*/true);

    if (startMinimized) {
        hideToTray(app);
    } else {
        ShowWindow(app.hwnd, nCmdShow);
        UpdateWindow(app.hwnd);
        const nomi::UiTimerAction action = app.uiTimer.onWindowShown(IsIconic(app.hwnd) != FALSE);
        app.uiVisible = app.uiTimer.isUiVisible();
        applyUiTimerAction(app, action);
        syncSensorLiveStreamState(app);
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(app.hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    g_app = nullptr;
    app.headerCache.release();
    app.sensorCache.release();
    app.trackbarCache.release();
    app.headerStaticGdi.release();
    app.headerGdi.release();
    app.sensorGdi.release();
    app.bannerGdi.release();
    DeleteObject(app.hFont);
    DeleteObject(app.hFontBold);
    DeleteObject(app.hFontSmall);
    releaseThemeBrushes(app);
    if (app.hIconIdle) DestroyIcon(app.hIconIdle);
    if (app.hIconConnected) DestroyIcon(app.hIconConnected);
    if (app.hIconMuted) DestroyIcon(app.hIconMuted);
    if (app.hIconLowBattery) DestroyIcon(app.hIconLowBattery);
    if (gdiplusOk) {
        Gdiplus::GdiplusShutdown(gdiplusToken);
    }
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
