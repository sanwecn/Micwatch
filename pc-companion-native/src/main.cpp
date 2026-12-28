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
    ID_BTN_BANNER_PRIMARY = 119,
    ID_BTN_BANNER_RECHECK = 120,
    ID_TRAY_SHOW = 201,
    ID_TRAY_MUTE = 202,
    ID_TRAY_EXIT = 203
};

constexpr wchar_t kStandbyPlaceholder[] = L"未检测到 VB-Cable (已暂停输出)";
constexpr wchar_t kUrlVbCable[] = L"https://vb-audio.com/Cable/";
constexpr wchar_t kUrlPlatformTools[] = L"https://developer.android.com/tools/releases/platform-tools";

constexpr int kClientWidth = 488;
constexpr int kBaseClientHeight = 512;
constexpr int kBannerTop = 152;
constexpr int kBannerHeight = 56;
constexpr int kBannerOffset = 66;

// Dark monochrome NOMI palette
constexpr COLORREF kColBg = RGB(11, 13, 16);       // #0B0D10
constexpr COLORREF kColCard = RGB(20, 24, 31);     // #14181F
constexpr COLORREF kColBorder = RGB(36, 43, 54);   // #242B36
constexpr COLORREF kColText = RGB(234, 244, 255);  // #EAF4FF
constexpr COLORREF kColSub = RGB(138, 148, 166);   // #8A94A6
constexpr COLORREF kColOk = RGB(96, 224, 152);
constexpr COLORREF kColWarn = RGB(240, 176, 80);

// Inline amber recovery banner palette
constexpr COLORREF kColBannerBg = RGB(27, 23, 16);          // #1B1710
constexpr COLORREF kColBannerBorder = RGB(124, 88, 32);     // #7C5820
constexpr COLORREF kColBannerAmber = RGB(245, 185, 66);     // #F5B942
constexpr COLORREF kColBannerAmberPress = RGB(217, 158, 43);// #D99E2B
constexpr COLORREF kColBannerTitle = RGB(247, 208, 122);    // #F7D07A
constexpr COLORREF kColBannerDetail = RGB(199, 169, 107);   // #C7A96B
constexpr COLORREF kColBannerBtnDarkText = RGB(20, 17, 11); // #14110B
constexpr COLORREF kColBannerSecBg = RGB(34, 34, 34);       // #222222
constexpr COLORREF kColBannerSecPress = RGB(48, 48, 48);    // #303030
constexpr COLORREF kColBannerSecBorder = RGB(68, 68, 68);   // #444444
constexpr COLORREF kColBannerSecText = RGB(224, 224, 224);  // #E0E0E0
constexpr COLORREF kColStandbyBg = RGB(36, 29, 18);         // #241D12

enum class BannerIssue : int {
    None = 0,
    MissingVbCable,
    WasapiRenderError,
    WasapiLoopbackError,
    UdpPortConflict,
    MissingAdb
};

struct BannerContent {
    BannerIssue issue = BannerIssue::None;
    std::wstring title;
    std::wstring detail;
    std::wstring primaryLabel;

    bool operator==(const BannerContent& o) const {
        return issue == o.issue && title == o.title
            && detail == o.detail && primaryLabel == o.primaryLabel;
    }
};

struct LayoutItem {
    HWND hwnd = nullptr;
    int x = 0;
    int baseY = 0;
};

struct AppState {
    HWND hwnd = nullptr;
    HINSTANCE hInst = nullptr;
    HICON hIcon = nullptr;
    HFONT hFont = nullptr;
    HFONT hFontBold = nullptr;
    HFONT hFontSmall = nullptr;
    HFONT hFontBannerTitle = nullptr;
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
    bool outComboHasStandbyPlaceholder = false;
    bool outputStandbySelected = false;

    nomi::EngineStatus lastStatus;
    BannerContent banner;
    bool bannerVisible = false;
    std::vector<LayoutItem> lowerControls;

    float animPhase = 0.0f;
    float smoothMic = 0.0f;
    float smoothSpk = 0.0f;

    // Controls
    HWND btnBannerPrimary = nullptr, btnBannerRecheck = nullptr;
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

BannerContent resolveBannerContent(const nomi::EngineStatus& st,
                                   nomi::ModePref mode,
                                   bool outputStandbySelected) {
    BannerContent b;
    if (!st.vbcableFound && outputStandbySelected) {
        b.issue = BannerIssue::MissingVbCable;
        b.title = L"未检测到 VB-Cable 虚拟声卡";
        b.detail = L"已暂停虚拟麦输出以防止扬声器啸叫";
        b.primaryLabel = L"去下载 VB-Cable";
        return b;
    }
    if (!st.wasapiRenderError.empty()) {
        b.issue = BannerIssue::WasapiRenderError;
        b.title = L"虚拟麦输出设备初始化失败";
        b.detail = st.wasapiRenderError;
        b.primaryLabel = L"重试";
        return b;
    }
    if (!st.wasapiLoopbackError.empty()) {
        b.issue = BannerIssue::WasapiLoopbackError;
        b.title = L"电脑内录源初始化失败";
        b.detail = st.wasapiLoopbackError;
        b.primaryLabel = L"重试";
        return b;
    }
    bool wifiRelevant = (mode == nomi::ModePref::Auto || mode == nomi::ModePref::Wifi || mode == nomi::ModePref::WifiMic);
    if (!st.udpBindError.empty() && wifiRelevant) {
        b.issue = BannerIssue::UdpPortConflict;
        b.title = L"Wi-Fi 端口 UDP 19679 冲突";
        b.detail = st.udpBindError;
        b.primaryLabel = L"重试";
        return b;
    }
    bool adbRelevant = (mode == nomi::ModePref::Usb)
                    || (mode == nomi::ModePref::Auto && !st.connected);
    if (st.adbState == nomi::AdbState::Missing && adbRelevant) {
        b.issue = BannerIssue::MissingAdb;
        b.title = L"未检测到 ADB 工具 (adb.exe)";
        b.detail = L"请安装 Platform-Tools 或切换 Wi-Fi";
        b.primaryLabel = L"获取 ADB 工具";
        return b;
    }
    if (!st.vbcableFound) {
        b.issue = BannerIssue::MissingVbCable;
        b.title = L"未检测到 VB-Cable 虚拟声卡";
        b.detail = L"当前为手动输出，建议安装 VB-Cable";
        b.primaryLabel = L"去下载 VB-Cable";
        return b;
    }
    return b;
}

void updateBannerState(AppState& app) {
    BannerContent next = resolveBannerContent(app.lastStatus, app.engine.getMode(), app.outputStandbySelected);
    bool nextVisible = (next.issue != BannerIssue::None);
    bool visChanged = (nextVisible != app.bannerVisible);
    bool contentChanged = !(next == app.banner);

    if (!visChanged && !contentChanged) {
        return;
    }

    app.banner = next;
    if (app.btnBannerPrimary) {
        SetWindowTextW(app.btnBannerPrimary, next.primaryLabel.c_str());
    }

    if (visChanged) {
        app.bannerVisible = nextVisible;
        int dy = nextVisible ? kBannerOffset : 0;

        if (app.btnBannerPrimary) ShowWindow(app.btnBannerPrimary, nextVisible ? SW_SHOW : SW_HIDE);
        if (app.btnBannerRecheck) ShowWindow(app.btnBannerRecheck, nextVisible ? SW_SHOW : SW_HIDE);

        if (!app.lowerControls.empty()) {
            HDWP hdwp = BeginDeferWindowPos(static_cast<int>(app.lowerControls.size()));
            for (const auto& item : app.lowerControls) {
                if (hdwp) {
                    hdwp = DeferWindowPos(hdwp, item.hwnd, nullptr, item.x, item.baseY + dy, 0, 0,
                                          SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
            }
            if (hdwp) EndDeferWindowPos(hdwp);
        }

        DWORD style = static_cast<DWORD>(GetWindowLongW(app.hwnd, GWL_STYLE));
        RECT wr{0, 0, kClientWidth, kBaseClientHeight + dy};
        AdjustWindowRect(&wr, style, FALSE);
        SetWindowPos(app.hwnd, nullptr, 0, 0, wr.right - wr.left, wr.bottom - wr.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(app.hwnd, nullptr, TRUE);
    } else if (nextVisible) {
        RECT rBanner{0, kBannerTop - 2, kClientWidth, kBannerTop + kBannerHeight + 2};
        InvalidateRect(app.hwnd, &rBanner, FALSE);
        if (app.btnBannerPrimary) InvalidateRect(app.btnBannerPrimary, nullptr, FALSE);
        if (app.btnBannerRecheck) InvalidateRect(app.btnBannerRecheck, nullptr, FALSE);
    }
}

void populateDeviceCombos(AppState& app, bool startEngine) {
    app.engine.refreshDevices(app.outputs, app.loopbacks, app.btDevices, app.vbCableFound);

    // Output (Virtual Mic) combo: hold in safe standby when VB-Cable is absent
    SendMessageW(app.cbOut, CB_RESETCONTENT, 0, 0);
    std::wstring outId;
    if (app.vbCableFound) {
        app.outComboHasStandbyPlaceholder = false;
        app.outputStandbySelected = false;
        int selOut = 0;
        for (size_t i = 0; i < app.outputs.size(); ++i) {
            SendMessageW(app.cbOut, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(app.outputs[i].name.c_str()));
            if (nomi::containsInsensitive(app.outputs[i].name, L"cable input")) {
                selOut = static_cast<int>(i);
            }
        }
        if (!app.outputs.empty()) {
            SendMessageW(app.cbOut, CB_SETCURSEL, selOut, 0);
            outId = app.outputs[selOut].id;
        }
    } else {
        app.outComboHasStandbyPlaceholder = true;
        app.outputStandbySelected = true;
        SendMessageW(app.cbOut, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(kStandbyPlaceholder));
        for (size_t i = 0; i < app.outputs.size(); ++i) {
            SendMessageW(app.cbOut, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(app.outputs[i].name.c_str()));
        }
        SendMessageW(app.cbOut, CB_SETCURSEL, 0, 0);
        outId.clear(); // Empty device ID keeps WasapiAudioSystem in safe standby
    }
    InvalidateRect(app.cbOut, nullptr, TRUE);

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

    // Engine info footer line inside card (dependency warnings render in the dedicated banner below)
    SetTextColor(mem, RGB(96, 114, 132));
    RECT rFoot{132, 123, w - 26, 140};
    DrawTextW(mem, L"Native C++20 · Event WASAPI · 0 adb.exe 轮询 · 零拷贝", -1, &rFoot,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void drawRecoveryBanner(HDC hdc, const RECT& rc, const AppState& app) {
    if (!app.bannerVisible || app.banner.issue == BannerIssue::None) return;

    int w = rc.right - rc.left;
    int h = kBannerHeight;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    HBRUSH brBg = CreateSolidBrush(kColBg);
    RECT full{0, 0, w, h};
    FillRect(mem, &full, brBg);
    DeleteObject(brBg);

    // Amber rounded banner card (14..w-14, 0..h)
    HBRUSH brCard = CreateSolidBrush(kColBannerBg);
    HPEN penBorder = CreatePen(PS_SOLID, 1, kColBannerBorder);
    HGDIOBJ oldBr = SelectObject(mem, brCard);
    HGDIOBJ oldPen = SelectObject(mem, penBorder);
    RoundRect(mem, 14, 0, w - 14, h, 10, 10);
    SelectObject(mem, oldBr);
    SelectObject(mem, oldPen);
    DeleteObject(brCard);
    DeleteObject(penBorder);

    // Amber warning triangle icon on left (centered around x=34, y=28)
    POINT tri[3] = {{34, 19}, {43, 35}, {25, 35}};
    HBRUSH brTri = CreateSolidBrush(kColBannerAmber);
    HPEN penTri = CreatePen(PS_SOLID, 1, kColBannerAmber);
    oldBr = SelectObject(mem, brTri);
    oldPen = SelectObject(mem, penTri);
    Polygon(mem, tri, 3);
    SelectObject(mem, oldBr);
    SelectObject(mem, oldPen);
    DeleteObject(brTri);
    DeleteObject(penTri);

    // Exclamation mark inside triangle
    HBRUSH brExcl = CreateSolidBrush(kColBannerBtnDarkText);
    RECT rStem{33, 24, 35, 30};
    RECT rDot{33, 31, 35, 33};
    FillRect(mem, &rStem, brExcl);
    FillRect(mem, &rDot, brExcl);
    DeleteObject(brExcl);

    // Two concise text lines to the left of the action buttons
    SetBkMode(mem, TRANSPARENT);
    int textRight = w - 202;
    SelectObject(mem, app.hFontBannerTitle);
    SetTextColor(mem, kColBannerTitle);
    RECT rTitle{50, 9, textRight, 27};
    DrawTextW(mem, app.banner.title.c_str(), -1, &rTitle,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    SelectObject(mem, app.hFontSmall);
    SetTextColor(mem, kColBannerDetail);
    RECT rDetail{50, 29, textRight, 47};
    DrawTextW(mem, app.banner.detail.c_str(), -1, &rDetail,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    BitBlt(hdc, 0, kBannerTop, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void createUiControls(HWND hwnd, AppState& app) {
    app.lowerControls.clear();
    auto trackLower = [&](HWND ctl, int x, int y) {
        app.lowerControls.push_back({ctl, x, y});
        return ctl;
    };

    auto mkLabel = [&](int x, int y, int w, int h, const wchar_t* text, HFONT font = nullptr) {
        HWND ctl = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT,
                                   x, y, w, h, hwnd, nullptr, app.hInst, nullptr);
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : app.hFont), TRUE);
        return trackLower(ctl, x, y);
    };

    // Inline recovery banner buttons (initially hidden; shown when bannerVisible == true)
    app.btnBannerPrimary = CreateWindowExW(0, L"BUTTON", L"去下载 VB-Cable",
        WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
        292, kBannerTop + 14, 102, 28, hwnd, reinterpret_cast<HMENU>(ID_BTN_BANNER_PRIMARY), app.hInst, nullptr);
    app.btnBannerRecheck = CreateWindowExW(0, L"BUTTON", L"重新检测",
        WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
        400, kBannerTop + 14, 66, 28, hwnd, reinterpret_cast<HMENU>(ID_BTN_BANNER_RECHECK), app.hInst, nullptr);
    SendMessageW(app.btnBannerPrimary, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFontSmall), TRUE);
    SendMessageW(app.btnBannerRecheck, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFontSmall), TRUE);

    // Mode Section (y = 160)
    mkLabel(18, 160, 440, 20, L"连接模式", app.hFontBold);
    app.rbAuto = trackLower(CreateWindowExW(0, L"BUTTON", L"自动",
        WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON,
        16, 184, 54, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_AUTO), app.hInst, nullptr), 16, 184);
    app.rbUsb = trackLower(CreateWindowExW(0, L"BUTTON", L"USB 有线",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        74, 184, 82, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_USB), app.hInst, nullptr), 74, 184);
    app.rbWifi = trackLower(CreateWindowExW(0, L"BUTTON", L"Wi-Fi 项链",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        160, 184, 92, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_WIFI), app.hInst, nullptr), 160, 184);
    app.rbWifiMic = trackLower(CreateWindowExW(0, L"BUTTON", L"Wi-Fi 无外放",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        256, 184, 106, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_WIFI_MIC), app.hInst, nullptr), 256, 184);
    app.rbBt = trackLower(CreateWindowExW(0, L"BUTTON", L"蓝牙纯麦",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        366, 184, 86, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_BT), app.hInst, nullptr), 366, 184);

    for (HWND rb : {app.rbAuto, app.rbUsb, app.rbWifi, app.rbWifiMic, app.rbBt}) {
        SendMessageW(rb, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
        SetWindowTheme(rb, L"", L"");
    }
    SendMessageW(app.rbAuto, BM_SETCHECK, BST_CHECKED, 0);

    // Bluetooth device selector (y = 214)
    mkLabel(18, 218, 96, 20, L"蓝牙手表设备:");
    app.cbBt = trackLower(CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        118, 214, 348, 200, hwnd, reinterpret_cast<HMENU>(ID_COMBO_BT), app.hInst, nullptr), 118, 214);
    SendMessageW(app.cbBt, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);

    // Audio routing section (y = 254)
    mkLabel(18, 252, 440, 20, L"音频路由 (原生 WASAPI)", app.hFontBold);

    mkLabel(18, 280, 96, 20, L"虚拟麦输出:");
    app.cbOut = trackLower(CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
        118, 276, 348, 240, hwnd, reinterpret_cast<HMENU>(ID_COMBO_OUT), app.hInst, nullptr), 118, 276);
    SendMessageW(app.cbOut, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);

    mkLabel(18, 314, 96, 20, L"电脑内录源:");
    app.cbLoop = trackLower(CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        118, 310, 348, 240, hwnd, reinterpret_cast<HMENU>(ID_COMBO_LOOP), app.hInst, nullptr), 118, 310);
    SendMessageW(app.cbLoop, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);

    // Gain sliders (y = 352)
    mkLabel(18, 354, 96, 20, L"软件麦增益:");
    app.slMic = trackLower(CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        118, 350, 285, 26, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_MIC), app.hInst, nullptr), 118, 350);
    SendMessageW(app.slMic, TBM_SETRANGE, TRUE, MAKELPARAM(5, 40));
    SendMessageW(app.slMic, TBM_SETPOS, TRUE, 10);
    app.lblMicVal = mkLabel(410, 354, 56, 20, L"1.0x");

    mkLabel(18, 386, 96, 20, L"手表外放音量:");
    app.slSpk = trackLower(CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        118, 382, 285, 26, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_SPK), app.hInst, nullptr), 118, 382);
    SendMessageW(app.slSpk, TBM_SETRANGE, TRUE, MAKELPARAM(2, 20));
    SendMessageW(app.slSpk, TBM_SETPOS, TRUE, 10);
    app.lblSpkVal = mkLabel(410, 386, 56, 20, L"1.0x");

    // Checkboxes (y = 422)
    app.chkGate = trackLower(CreateWindowExW(0, L"BUTTON", L"底噪门限",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        18, 422, 110, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_GATE), app.hInst, nullptr), 18, 422);
    app.chkEcho = trackLower(CreateWindowExW(0, L"BUTTON", L"防回声互锁 (Wi-Fi)",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        142, 422, 165, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_ECHO), app.hInst, nullptr), 142, 422);
    app.chkAutostart = trackLower(CreateWindowExW(0, L"BUTTON", L"开机自启(静默托盘)",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        318, 422, 152, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_AUTOSTART), app.hInst, nullptr), 318, 422);

    for (HWND c : {app.chkGate, app.chkEcho, app.chkAutostart}) {
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
        SetWindowTheme(c, L"", L"");
    }
    SendMessageW(app.chkEcho, BM_SETCHECK, BST_CHECKED, 0);
    if (isAutostartEnabled()) {
        SendMessageW(app.chkAutostart, BM_SETCHECK, BST_CHECKED, 0);
    }

    // Bottom buttons (y = 460)
    app.btnMute = trackLower(CreateWindowExW(0, L"BUTTON", L"静音切换",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        18, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_MUTE), app.hInst, nullptr), 18, 460);
    app.btnRefresh = trackLower(CreateWindowExW(0, L"BUTTON", L"刷新设备",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        172, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_REFRESH), app.hInst, nullptr), 172, 460);
    app.btnTray = trackLower(CreateWindowExW(0, L"BUTTON", L"隐藏到托盘",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        326, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_TRAY), app.hInst, nullptr), 326, 460);

    for (HWND b : {app.btnMute, app.btnRefresh, app.btnTray}) {
        SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
    }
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

    case WM_MEASUREITEM: {
        auto* mis = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
        if (mis && mis->CtlID == ID_COMBO_OUT) {
            mis->itemHeight = 20;
            return TRUE;
        }
        break;
    }

    case WM_DRAWITEM: {
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (!app || !dis) break;

        if (dis->CtlID == ID_BTN_BANNER_PRIMARY || dis->CtlID == ID_BTN_BANNER_RECHECK) {
            bool isPrimary = (dis->CtlID == ID_BTN_BANNER_PRIMARY);
            bool pressed = (dis->itemState & ODS_SELECTED) != 0;
            RECT r = dis->rcItem;

            HBRUSH brParent = CreateSolidBrush(kColBannerBg);
            FillRect(dis->hDC, &r, brParent);
            DeleteObject(brParent);

            COLORREF bgCol = isPrimary
                ? (pressed ? kColBannerAmberPress : kColBannerAmber)
                : (pressed ? kColBannerSecPress : kColBannerSecBg);
            COLORREF borderCol = isPrimary ? bgCol : kColBannerSecBorder;
            COLORREF textCol = isPrimary ? kColBannerBtnDarkText : kColBannerSecText;

            HBRUSH br = CreateSolidBrush(bgCol);
            HPEN pen = CreatePen(PS_SOLID, 1, borderCol);
            HGDIOBJ oldBr = SelectObject(dis->hDC, br);
            HGDIOBJ oldPen = SelectObject(dis->hDC, pen);
            RoundRect(dis->hDC, r.left, r.top, r.right, r.bottom, 6, 6);
            SelectObject(dis->hDC, oldBr);
            SelectObject(dis->hDC, oldPen);
            DeleteObject(br);
            DeleteObject(pen);

            wchar_t text[64]{};
            GetWindowTextW(dis->hwndItem, text, 64);
            SetBkMode(dis->hDC, TRANSPARENT);
            SetTextColor(dis->hDC, textCol);
            SelectObject(dis->hDC, isPrimary ? app->hFontBannerTitle : app->hFontSmall);
            DrawTextW(dis->hDC, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            if (dis->itemState & ODS_FOCUS) {
                RECT rf = r;
                InflateRect(&rf, -3, -3);
                DrawFocusRect(dis->hDC, &rf);
            }
            return TRUE;
        }

        if (dis->CtlID == ID_COMBO_OUT) {
            RECT r = dis->rcItem;
            bool isStandbyItem = app->outComboHasStandbyPlaceholder && (dis->itemID == 0);
            bool isComboEdit = (dis->itemState & ODS_COMBOBOXEDIT) != 0;
            bool isSelected = (dis->itemState & ODS_SELECTED) != 0;

            COLORREF bgCol = RGB(243, 243, 243);
            COLORREF textCol = RGB(17, 17, 17);
            if (isStandbyItem && (isComboEdit || !isSelected)) {
                bgCol = kColStandbyBg;
                textCol = kColBannerAmber;
            } else if (isSelected && !isComboEdit) {
                bgCol = GetSysColor(COLOR_HIGHLIGHT);
                textCol = GetSysColor(COLOR_HIGHLIGHTTEXT);
            }

            HBRUSH br = CreateSolidBrush(bgCol);
            FillRect(dis->hDC, &r, br);
            DeleteObject(br);

            if (dis->itemID != static_cast<UINT>(-1)) {
                int len = static_cast<int>(SendMessageW(dis->hwndItem, CB_GETLBTEXTLEN, dis->itemID, 0));
                if (len > 0) {
                    std::wstring txt(static_cast<size_t>(len), L'\0');
                    SendMessageW(dis->hwndItem, CB_GETLBTEXT, dis->itemID, reinterpret_cast<LPARAM>(txt.data()));
                    RECT rt = r;
                    rt.left += 6;
                    rt.right -= 4;
                    SetBkMode(dis->hDC, TRANSPARENT);
                    SetTextColor(dis->hDC, textCol);
                    SelectObject(dis->hDC, app->hFont);
                    DrawTextW(dis->hDC, txt.c_str(), -1, &rt,
                              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                }
            }
            return TRUE;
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
            if (app->bannerVisible) {
                drawRecoveryBanner(hdc, rc, *app);
            }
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
            updateBannerState(*app);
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
            app->engine.setMode(nomi::ModePref::Auto);
            app->lastStatus = app->engine.getStatus();
            updateBannerState(*app);
            break;
        case ID_RADIO_USB:
            app->engine.setMode(nomi::ModePref::Usb);
            app->lastStatus = app->engine.getStatus();
            updateBannerState(*app);
            break;
        case ID_RADIO_WIFI:
            app->engine.setMode(nomi::ModePref::Wifi);
            app->lastStatus = app->engine.getStatus();
            updateBannerState(*app);
            break;
        case ID_RADIO_WIFI_MIC:
            app->engine.setMode(nomi::ModePref::WifiMic);
            app->lastStatus = app->engine.getStatus();
            updateBannerState(*app);
            break;
        case ID_RADIO_BT:
            app->engine.setMode(nomi::ModePref::Bluetooth);
            app->lastStatus = app->engine.getStatus();
            updateBannerState(*app);
            break;

        case ID_COMBO_OUT:
            if (code == CBN_SELCHANGE) {
                int sel = static_cast<int>(SendMessageW(app->cbOut, CB_GETCURSEL, 0, 0));
                if (app->outComboHasStandbyPlaceholder) {
                    if (sel == 0) {
                        app->outputStandbySelected = true;
                        app->engine.setOutputDevice(L"");
                    } else if (sel > 0 && static_cast<size_t>(sel - 1) < app->outputs.size()) {
                        app->outputStandbySelected = false;
                        app->engine.setOutputDevice(app->outputs[sel - 1].id);
                    }
                } else if (sel >= 0 && static_cast<size_t>(sel) < app->outputs.size()) {
                    app->outputStandbySelected = false;
                    app->engine.setOutputDevice(app->outputs[sel].id);
                }
                InvalidateRect(app->cbOut, nullptr, TRUE);
                app->lastStatus = app->engine.getStatus();
                updateBannerState(*app);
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

        case ID_BTN_BANNER_PRIMARY:
            switch (app->banner.issue) {
            case BannerIssue::MissingVbCable:
                ShellExecuteW(hwnd, L"open", kUrlVbCable, nullptr, nullptr, SW_SHOWNORMAL);
                break;
            case BannerIssue::MissingAdb:
                ShellExecuteW(hwnd, L"open", kUrlPlatformTools, nullptr, nullptr, SW_SHOWNORMAL);
                break;
            case BannerIssue::UdpPortConflict:
                app->engine.retryWifiBind();
                break;
            case BannerIssue::WasapiRenderError:
            case BannerIssue::WasapiLoopbackError:
                populateDeviceCombos(*app, false);
                app->engine.retryAudio();
                break;
            case BannerIssue::None:
                break;
            }
            break;
        case ID_BTN_BANNER_RECHECK:
            populateDeviceCombos(*app, false);
            app->engine.reconnectUsb();
            app->engine.retryWifiBind();
            app->engine.retryAudio();
            app->lastStatus = app->engine.getStatus();
            updateBannerState(*app);
            break;
        case ID_BTN_MUTE:
        case ID_TRAY_MUTE:
            app->engine.toggleWatchMute();
            break;
        case ID_BTN_REFRESH:
            populateDeviceCombos(*app, false);
            app->engine.reconnectUsb();
            app->engine.retryWifiBind();
            app->engine.retryAudio();
            app->lastStatus = app->engine.getStatus();
            updateBannerState(*app);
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
    app.hFontBannerTitle = CreateFontW(-12, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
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
    RECT wr{0, 0, kClientWidth, kBaseClientHeight};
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
    app.lastStatus = app.engine.getStatus();
    updateBannerState(app);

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
    DeleteObject(app.hFontBannerTitle);
    DeleteObject(app.hBrBg);
    DeleteObject(app.hBrCard);
    DestroyIcon(app.hIcon);
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
