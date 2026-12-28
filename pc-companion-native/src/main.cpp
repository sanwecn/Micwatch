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
#include <oleacc.h>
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
    ID_LBL_STATUS_TITLE = 119,
    ID_LBL_STATUS_DETAIL = 120,
    ID_LBL_MIC_BAR = 121,
    ID_LBL_MIC_LEVEL = 122,
    ID_LBL_SPK_BAR = 123,
    ID_LBL_SPK_LEVEL = 124,
    ID_LBL_STATUS_FOOTER = 125,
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
constexpr COLORREF kColFoot = RGB(96, 114, 132);

struct AppState {
    HWND hwnd = nullptr;
    HINSTANCE hInst = nullptr;
    HICON hIcon = nullptr;
    HFONT hFont = nullptr;
    HFONT hFontBold = nullptr;
    HFONT hFontSmall = nullptr;
    HBRUSH hBrBg = nullptr;
    HBRUSH hBrCard = nullptr;
    IAccPropServices* accProp = nullptr;
    bool comInitialized = false;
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

    // Accessibility / status change tracking (prevents 60 ms timer flicker and speech chatter)
    bool statusInitialized = false;
    bool prevConnected = false;
    std::wstring prevTransport;
    bool prevMuted = false;
    bool prevVbCableFound = true;
    std::wstring cachedStatusTitle;
    std::wstring cachedStatusDetail;
    std::wstring cachedMicSummary;
    std::wstring cachedSpkSummary;
    std::wstring cachedStatusFooter;
    int lastMicGainPos = 10;
    int lastSpkGainPos = 10;

    // Status card controls
    HWND lblStatusTitle = nullptr, lblStatusDetail = nullptr;
    HWND lblMicBar = nullptr, lblMicLevel = nullptr;
    HWND lblSpkBar = nullptr, lblSpkLevel = nullptr;
    HWND lblStatusFooter = nullptr;

    // Controls
    HWND rbAuto = nullptr, rbUsb = nullptr, rbWifi = nullptr, rbWifiMic = nullptr, rbBt = nullptr;
    HWND cbBt = nullptr, cbOut = nullptr, cbLoop = nullptr;
    HWND slMic = nullptr, slSpk = nullptr;
    HWND lblMicVal = nullptr, lblSpkVal = nullptr;
    HWND chkGate = nullptr, chkEcho = nullptr, chkAutostart = nullptr;
    HWND btnMute = nullptr, btnRefresh = nullptr, btnTray = nullptr;
};

AppState* g_app = nullptr;

void setControlAccessibleName(AppState& app, HWND ctl, const wchar_t* name) {
    if (!ctl || !name) return;
    SetWindowTextW(ctl, name);
    if (app.accProp) {
        app.accProp->SetHwndPropStr(ctl, OBJID_CLIENT, CHILDID_SELF, PROPID_ACC_NAME, name);
    }
}

void setControlAccessibleValue(AppState& app, HWND ctl, const wchar_t* value) {
    if (!ctl || !value) return;
    if (app.accProp) {
        app.accProp->SetHwndPropStr(ctl, OBJID_CLIENT, CHILDID_SELF, PROPID_ACC_VALUE, value);
    }
}

void releaseAccessibility(AppState& app) {
    if (app.accProp) {
        const MSAAPROPID nameProp[] = {PROPID_ACC_NAME};
        const MSAAPROPID nameValProps[] = {PROPID_ACC_NAME, PROPID_ACC_VALUE};
        for (HWND ctl : {app.cbBt, app.cbOut, app.cbLoop, app.lblMicLevel, app.lblSpkLevel}) {
            if (ctl) {
                app.accProp->ClearHwndProps(ctl, OBJID_CLIENT, CHILDID_SELF, nameProp, 1);
            }
        }
        for (HWND ctl : {app.slMic, app.slSpk}) {
            if (ctl) {
                app.accProp->ClearHwndProps(ctl, OBJID_CLIENT, CHILDID_SELF, nameValProps, 2);
            }
        }
        app.accProp->Release();
        app.accProp = nullptr;
    }
}

std::wstring formatLevelBucket(float level, bool muted) {
    if (muted) return L"已静音";
    int pct = static_cast<int>(std::lround(std::clamp(level, 0.0f, 1.0f) * 10.0f)) * 10;
    wchar_t buf[16];
    swprintf_s(buf, L"%d%%", pct);
    return buf;
}

void syncStatusControls(AppState& app, bool allowAnnouncements) {
    const auto& st = app.lastStatus;

    const bool connectedChanged = app.statusInitialized && (st.connected != app.prevConnected);
    const bool transportChanged = app.statusInitialized && (st.transport != app.prevTransport);
    const bool mutedChanged = app.statusInitialized && (st.muted != app.prevMuted);
    const bool vbCableChanged = (st.vbcableFound != app.prevVbCableFound);

    std::wstring title = st.transport;
    if (st.muted) title += L"  [已静音]";
    if (title != app.cachedStatusTitle) {
        app.cachedStatusTitle = title;
        if (app.lblStatusTitle) SetWindowTextW(app.lblStatusTitle, title.c_str());
    } else if (connectedChanged && app.lblStatusTitle) {
        InvalidateRect(app.lblStatusTitle, nullptr, TRUE);
    }

    wchar_t subBuf[256];
    if (st.connected) {
        swprintf_s(subBuf, L"%s   |   电量 %d%%   |   缓冲 %.1f ms",
                   st.detail.c_str(), st.battery >= 0 ? st.battery : 0, st.bufferMs);
    } else {
        swprintf_s(subBuf, L"%s   |   VB-Cable: %s",
                   st.detail.c_str(), st.vbcableFound ? L"已就绪" : L"未检测到");
    }
    std::wstring detail(subBuf);
    if (detail != app.cachedStatusDetail) {
        app.cachedStatusDetail = detail;
        if (app.lblStatusDetail) SetWindowTextW(app.lblStatusDetail, detail.c_str());
    }

    std::wstring micSummary = formatLevelBucket(app.smoothMic, st.muted);
    if (micSummary != app.cachedMicSummary) {
        app.cachedMicSummary = micSummary;
        if (app.lblMicLevel) {
            SetWindowTextW(app.lblMicLevel, micSummary.c_str());
            if (app.accProp) {
                std::wstring accName = L"手表麦电平: " + micSummary;
                app.accProp->SetHwndPropStr(app.lblMicLevel, OBJID_CLIENT, CHILDID_SELF,
                                            PROPID_ACC_NAME, accName.c_str());
            }
        }
    }

    std::wstring spkSummary = formatLevelBucket(app.smoothSpk, false);
    if (spkSummary != app.cachedSpkSummary) {
        app.cachedSpkSummary = spkSummary;
        if (app.lblSpkLevel) {
            SetWindowTextW(app.lblSpkLevel, spkSummary.c_str());
            if (app.accProp) {
                std::wstring accName = L"外放流电平: " + spkSummary;
                app.accProp->SetHwndPropStr(app.lblSpkLevel, OBJID_CLIENT, CHILDID_SELF,
                                            PROPID_ACC_NAME, accName.c_str());
            }
        }
    }

    std::wstring footer = st.vbcableFound
        ? L"Native C++20 · Event WASAPI · 0 adb.exe 轮询 · 零拷贝"
        : L"提示: 未找到 VB-Cable Input，请确认虚拟声卡已安装";
    if (footer != app.cachedStatusFooter) {
        app.cachedStatusFooter = footer;
        if (app.lblStatusFooter) SetWindowTextW(app.lblStatusFooter, footer.c_str());
    } else if (vbCableChanged && app.lblStatusFooter) {
        InvalidateRect(app.lblStatusFooter, nullptr, TRUE);
    }

    if (!app.statusInitialized || mutedChanged) {
        if (app.btnMute) {
            SetWindowTextW(app.btnMute, st.muted ? L"取消静音" : L"静音麦克风");
            if (allowAnnouncements && mutedChanged) {
                NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, app.btnMute, OBJID_CLIENT, CHILDID_SELF);
            }
        }
    }

    if (allowAnnouncements) {
        if ((connectedChanged || transportChanged || mutedChanged) && app.lblStatusTitle) {
            NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, app.lblStatusTitle, OBJID_CLIENT, CHILDID_SELF);
            NotifyWinEvent(EVENT_OBJECT_LIVEREGIONCHANGED, app.lblStatusTitle, OBJID_CLIENT, CHILDID_SELF);
        }
        if (vbCableChanged && app.lblStatusFooter) {
            NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, app.lblStatusFooter, OBJID_CLIENT, CHILDID_SELF);
            NotifyWinEvent(EVENT_OBJECT_LIVEREGIONCHANGED, app.lblStatusFooter, OBJID_CLIENT, CHILDID_SELF);
        }
    }

    app.statusInitialized = true;
    app.prevConnected = st.connected;
    app.prevTransport = st.transport;
    app.prevMuted = st.muted;
    app.prevVbCableFound = st.vbcableFound;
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
    app.lastStatus = app.engine.getStatus();
    syncStatusControls(app, true);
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

    // Mic & Speaker Level Bars (text labels and level summaries are rendered via child STATIC controls)
    auto drawBar = [&](int y, float level, COLORREF fillCol) {
        int bx0 = 190, bx1 = w - 82;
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

    drawBar(78, app.smoothMic, st.muted ? RGB(100, 108, 120) : RGB(230, 245, 255));
    drawBar(102, app.smoothSpk, RGB(140, 200, 255));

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

    auto mkCardLabel = [&](int x, int y, int w, int h, const wchar_t* text, HFONT font,
                           int id, DWORD extraStyle = SS_LEFT | SS_ENDELLIPSIS) {
        HWND ctl = CreateWindowExW(0, L"STATIC", text,
                                   WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE | SS_NOPREFIX | extraStyle,
                                   x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                   app.hInst, nullptr);
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return ctl;
    };

    // Status card child STATIC controls (x: 132..462 inside card)
    app.lblStatusTitle = mkCardLabel(132, 22, 330, 24, L"未连接", app.hFontBold, ID_LBL_STATUS_TITLE);
    app.lblStatusDetail = mkCardLabel(132, 48, 330, 20, L"等待手表连接...", app.hFontSmall, ID_LBL_STATUS_DETAIL);
    app.lblMicBar = mkCardLabel(132, 76, 54, 16, L"手表麦", app.hFontSmall, ID_LBL_MIC_BAR, SS_LEFT);
    app.lblMicLevel = mkCardLabel(410, 76, 52, 16, L"0%", app.hFontSmall, ID_LBL_MIC_LEVEL, SS_RIGHT);
    app.lblSpkBar = mkCardLabel(132, 100, 54, 16, L"外放流", app.hFontSmall, ID_LBL_SPK_BAR, SS_LEFT);
    app.lblSpkLevel = mkCardLabel(410, 100, 52, 16, L"0%", app.hFontSmall, ID_LBL_SPK_LEVEL, SS_RIGHT);
    app.lblStatusFooter = mkCardLabel(132, 123, 330, 17,
                                      L"Native C++20 · Event WASAPI · 0 adb.exe 轮询 · 零拷贝",
                                      app.hFontSmall, ID_LBL_STATUS_FOOTER);

    // Mode Section (y = 160)
    mkLabel(18, 160, 440, 20, L"连接模式", app.hFontBold);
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

    // Bluetooth device selector (y = 214)
    mkLabel(18, 218, 96, 20, L"蓝牙手表设备:");
    app.cbBt = CreateWindowExW(0, L"COMBOBOX", L"蓝牙手表设备",
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        118, 214, 348, 200, hwnd, reinterpret_cast<HMENU>(ID_COMBO_BT), app.hInst, nullptr);
    SendMessageW(app.cbBt, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
    setControlAccessibleName(app, app.cbBt, L"蓝牙手表设备");

    // Audio routing section (y = 254)
    mkLabel(18, 252, 440, 20, L"音频路由 (原生 WASAPI)", app.hFontBold);

    mkLabel(18, 280, 96, 20, L"虚拟麦输出:");
    app.cbOut = CreateWindowExW(0, L"COMBOBOX", L"虚拟麦输出",
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        118, 276, 348, 240, hwnd, reinterpret_cast<HMENU>(ID_COMBO_OUT), app.hInst, nullptr);
    SendMessageW(app.cbOut, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
    setControlAccessibleName(app, app.cbOut, L"虚拟麦输出");

    mkLabel(18, 314, 96, 20, L"电脑内录源:");
    app.cbLoop = CreateWindowExW(0, L"COMBOBOX", L"电脑内录源",
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        118, 310, 348, 240, hwnd, reinterpret_cast<HMENU>(ID_COMBO_LOOP), app.hInst, nullptr);
    SendMessageW(app.cbLoop, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
    setControlAccessibleName(app, app.cbLoop, L"电脑内录源");

    // Gain sliders (y = 352)
    mkLabel(18, 354, 96, 20, L"软件麦增益:");
    app.slMic = CreateWindowExW(0, TRACKBAR_CLASSW, L"软件麦增益",
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        118, 350, 285, 26, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_MIC), app.hInst, nullptr);
    SendMessageW(app.slMic, TBM_SETRANGE, TRUE, MAKELPARAM(5, 40));
    SendMessageW(app.slMic, TBM_SETPOS, TRUE, 10);
    setControlAccessibleName(app, app.slMic, L"软件麦增益");
    setControlAccessibleValue(app, app.slMic, L"1.0x");
    app.lblMicVal = mkLabel(410, 354, 56, 20, L"1.0x");

    mkLabel(18, 386, 96, 20, L"手表外放音量:");
    app.slSpk = CreateWindowExW(0, TRACKBAR_CLASSW, L"手表外放音量",
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        118, 382, 285, 26, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_SPK), app.hInst, nullptr);
    SendMessageW(app.slSpk, TBM_SETRANGE, TRUE, MAKELPARAM(2, 20));
    SendMessageW(app.slSpk, TBM_SETPOS, TRUE, 10);
    setControlAccessibleName(app, app.slSpk, L"手表外放音量");
    setControlAccessibleValue(app, app.slSpk, L"1.0x");
    app.lblSpkVal = mkLabel(410, 386, 56, 20, L"1.0x");

    // Checkboxes (y = 422)
    app.chkGate = CreateWindowExW(0, L"BUTTON", L"底噪门限",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        18, 422, 110, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_GATE), app.hInst, nullptr);
    app.chkEcho = CreateWindowExW(0, L"BUTTON", L"防回声互锁 (Wi-Fi)",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        142, 422, 165, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_ECHO), app.hInst, nullptr);
    app.chkAutostart = CreateWindowExW(0, L"BUTTON", L"开机自启(静默托盘)",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        318, 422, 152, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_AUTOSTART), app.hInst, nullptr);

    for (HWND c : {app.chkGate, app.chkEcho, app.chkAutostart}) {
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
        SetWindowTheme(c, L"", L"");
    }
    SendMessageW(app.chkEcho, BM_SETCHECK, BST_CHECKED, 0);
    if (isAutostartEnabled()) {
        SendMessageW(app.chkAutostart, BM_SETCHECK, BST_CHECKED, 0);
    }

    // Bottom buttons (y = 462)
    app.btnMute = CreateWindowExW(0, L"BUTTON", L"静音麦克风",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        18, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_MUTE), app.hInst, nullptr);
    app.btnRefresh = CreateWindowExW(0, L"BUTTON", L"刷新设备",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        172, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_REFRESH), app.hInst, nullptr);
    app.btnTray = CreateWindowExW(0, L"BUTTON", L"隐藏到托盘",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        326, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_TRAY), app.hInst, nullptr);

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
            HWND ctl = reinterpret_cast<HWND>(lParam);
            if (ctl == app->lblStatusTitle) {
                SetTextColor(hdc, app->lastStatus.connected ? kColOk : kColText);
                SetBkColor(hdc, kColCard);
                return reinterpret_cast<LRESULT>(app->hBrCard);
            }
            if (ctl == app->lblStatusDetail || ctl == app->lblMicBar || ctl == app->lblSpkBar ||
                ctl == app->lblMicLevel || ctl == app->lblSpkLevel) {
                SetTextColor(hdc, kColSub);
                SetBkColor(hdc, kColCard);
                return reinterpret_cast<LRESULT>(app->hBrCard);
            }
            if (ctl == app->lblStatusFooter) {
                SetTextColor(hdc, app->lastStatus.vbcableFound ? kColFoot : kColWarn);
                SetBkColor(hdc, kColCard);
                return reinterpret_cast<LRESULT>(app->hBrCard);
            }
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
            syncStatusControls(*app, true);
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
            if (pos != app->lastMicGainPos) {
                app->lastMicGainPos = pos;
                float val = pos / 10.0f;
                app->engine.setMicGain(val);
                wchar_t buf[16];
                swprintf_s(buf, L"%.1fx", val);
                SetWindowTextW(app->lblMicVal, buf);
                setControlAccessibleValue(*app, app->slMic, buf);
                NotifyWinEvent(EVENT_OBJECT_VALUECHANGE, app->slMic, OBJID_CLIENT, CHILDID_SELF);
            }
        } else if (src == app->slSpk) {
            int pos = static_cast<int>(SendMessageW(app->slSpk, TBM_GETPOS, 0, 0));
            if (pos != app->lastSpkGainPos) {
                app->lastSpkGainPos = pos;
                float val = pos / 10.0f;
                app->engine.setSpeakerGain(val);
                wchar_t buf[16];
                swprintf_s(buf, L"%.1fx", val);
                SetWindowTextW(app->lblSpkVal, buf);
                setControlAccessibleValue(*app, app->slSpk, buf);
                NotifyWinEvent(EVENT_OBJECT_VALUECHANGE, app->slSpk, OBJID_CLIENT, CHILDID_SELF);
            }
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
            syncStatusControls(*app, app->uiVisible);
            break;
        case ID_BTN_REFRESH:
            populateDeviceCombos(*app, false);
            app->engine.reconnectUsb();
            app->lastStatus = app->engine.getStatus();
            syncStatusControls(*app, app->uiVisible);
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
            releaseAccessibility(*app);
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

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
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

    HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    app.comInitialized = SUCCEEDED(hrCom);
    if (SUCCEEDED(hrCom) || hrCom == RPC_E_CHANGED_MODE) {
        CoCreateInstance(CLSID_AccPropServices, nullptr, CLSCTX_SERVER,
                         IID_IAccPropServices, reinterpret_cast<void**>(&app.accProp));
    }

    createUiControls(app.hwnd, app);
    populateDeviceCombos(app, true);
    app.lastStatus = app.engine.getStatus();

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
        syncStatusControls(app, false);
        hideToTray(app);
    } else {
        ShowWindow(app.hwnd, nCmdShow);
        UpdateWindow(app.hwnd);
        app.uiVisible = true;
        syncStatusControls(app, true);
        SetTimer(app.hwnd, TIMER_UI, 60, nullptr);
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    releaseAccessibility(app);
    if (app.comInitialized) {
        CoUninitialize();
        app.comInitialized = false;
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
