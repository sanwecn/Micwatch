#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "transports.hpp"
#include "config.hpp"
#include "setup_helper.hpp"

#include <commctrl.h>
#include <dbt.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kWindowClass[] = L"NomiWatchMicNativeWindowClass";
constexpr wchar_t kMutexName[] = L"Local\\NomiWatchMic_Native_SingleInstance_v2";
constexpr UINT WM_TRAY_ICON = WM_APP + 1;
constexpr UINT WM_WAKE_EXISTING = WM_APP + 2;
constexpr UINT_PTR TIMER_UI = 1;
constexpr UINT_PTR TIMER_DEVICE_REFRESH = 2;
constexpr int kBaseClientW = 488;
constexpr int kBaseClientH = 512;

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
    ID_BTN_SETUP_VBCABLE = 119,
    ID_BTN_SETUP_ADB_DL = 120,
    ID_BTN_SETUP_ADB_COPY = 121,
    ID_BTN_SETUP_FIREWALL = 122,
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
constexpr COLORREF kColBannerBg = RGB(30, 24, 18);
constexpr COLORREF kColBannerBorder = RGB(126, 90, 38);
constexpr COLORREF kColBannerText = RGB(250, 214, 140);

struct ControlPlacement {
    HWND hwnd = nullptr;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct HeaderGdiCache {
    HDC memDc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ oldBmp = nullptr;
    int width = 0;
    int height = 0;

    HPEN hPenBorder = nullptr;
    HBRUSH hBrFace = nullptr;
    HPEN hPenRing = nullptr;
    int ringPenWidth = 0;
    COLORREF ringPenCol = 0;

    HBRUSH hBrEyeMuted = nullptr;
    HPEN hPenEyeMuted = nullptr;
    HBRUSH hBrEyeConnected = nullptr;
    HPEN hPenEyeConnected = nullptr;
    HBRUSH hBrEyeIdle = nullptr;
    HPEN hPenEyeIdle = nullptr;

    HBRUSH hBrBarTrack = nullptr;
    HBRUSH hBrBarMicMuted = nullptr;
    HBRUSH hBrBarMicActive = nullptr;
    HBRUSH hBrBarSpk = nullptr;

    HBRUSH hBrBannerBg = nullptr;
    HPEN hPenBannerBorder = nullptr;
};

struct AppState {
    HWND hwnd = nullptr;
    HINSTANCE hInst = nullptr;
    HICON hIcon = nullptr;
    HFONT hFont = nullptr;
    HFONT hFontBold = nullptr;
    HFONT hFontSmall = nullptr;
    HBRUSH hBrBg = nullptr;
    HBRUSH hBrCard = nullptr;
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
    nomi::DependencyBannerState bannerState;
    int currentBannerOffset = 0;
    ULONGLONG disconnectedSinceMs = 0;
    ULONGLONG adbCopiedFeedbackUntilMs = 0;
    ULONGLONG firewallFeedbackUntilMs = 0;
    float animPhase = 0.0f;
    float smoothMic = 0.0f;
    float smoothSpk = 0.0f;

    // Inline dependency banner controls
    HWND lblBannerVbCable = nullptr, btnBannerVbCable = nullptr;
    HWND lblBannerAdb = nullptr, btnBannerAdbDl = nullptr, btnBannerAdbCopy = nullptr;
    HWND lblBannerWifi = nullptr, btnBannerWifiFirewall = nullptr;
    std::vector<ControlPlacement> shiftableControls;

    // Controls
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

void openExternalUrl(HWND hwnd, const wchar_t* url) {
    ShellExecuteW(hwnd, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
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

bool configureWifiFirewallRules(HWND hwnd) {
    std::wstring args = nomi::buildFirewallNetshArgs();
    HINSTANCE res = ShellExecuteW(hwnd, L"runas", L"cmd.exe", args.c_str(), nullptr, SW_HIDE);
    return reinterpret_cast<INT_PTR>(res) > 32;
}

void updateBannerLayout(AppState& app, bool force = false) {
    int rows = app.bannerState.visibleRowCount();
    int cardH = (rows > 0) ? (8 + rows * 30 + 2) : 0;
    int bannerOffset = (rows > 0) ? (cardH + 8) : 0;

    auto setCtrl = [](HWND ctl, bool show, int x, int y, int w, int h) {
        if (!ctl) return;
        if (show) {
            SetWindowPos(ctl, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        } else {
            ShowWindow(ctl, SW_HIDE);
        }
    };

    int curY = 152 + 8;
    if (app.bannerState.showVbCable) {
        setCtrl(app.lblBannerVbCable, true, 24, curY + 4, 316, 18);
        setCtrl(app.btnBannerVbCable, true, 348, curY, 116, 24);
        curY += 30;
    } else {
        setCtrl(app.lblBannerVbCable, false, 0, 0, 0, 0);
        setCtrl(app.btnBannerVbCable, false, 0, 0, 0, 0);
    }

    if (app.bannerState.showAdbMissing) {
        setCtrl(app.lblBannerAdb, true, 24, curY + 4, 218, 18);
        setCtrl(app.btnBannerAdbDl, true, 248, curY, 108, 24);
        setCtrl(app.btnBannerAdbCopy, true, 362, curY, 102, 24);
        curY += 30;
    } else {
        setCtrl(app.lblBannerAdb, false, 0, 0, 0, 0);
        setCtrl(app.btnBannerAdbDl, false, 0, 0, 0, 0);
        setCtrl(app.btnBannerAdbCopy, false, 0, 0, 0, 0);
    }

    if (app.bannerState.showWifiFirewall) {
        setCtrl(app.lblBannerWifi, true, 24, curY + 4, 308, 18);
        setCtrl(app.btnBannerWifiFirewall, true, 338, curY, 126, 24);
        curY += 30;
    } else {
        setCtrl(app.lblBannerWifi, false, 0, 0, 0, 0);
        setCtrl(app.btnBannerWifiFirewall, false, 0, 0, 0, 0);
    }

    if (force || bannerOffset != app.currentBannerOffset) {
        app.currentBannerOffset = bannerOffset;

        if (!app.shiftableControls.empty()) {
            HDWP hdwp = BeginDeferWindowPos(static_cast<int>(app.shiftableControls.size()));
            for (const auto& cp : app.shiftableControls) {
                if (!cp.hwnd) continue;
                if (hdwp) {
                    hdwp = DeferWindowPos(hdwp, cp.hwnd, nullptr,
                                          cp.x, cp.y + bannerOffset, cp.w, cp.h,
                                          SWP_NOZORDER | SWP_NOACTIVATE);
                } else {
                    SetWindowPos(cp.hwnd, nullptr,
                                 cp.x, cp.y + bannerOffset, cp.w, cp.h,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
            }
            if (hdwp) EndDeferWindowPos(hdwp);
        }

        DWORD style = static_cast<DWORD>(GetWindowLongW(app.hwnd, GWL_STYLE));
        RECT wr{0, 0, kBaseClientW, kBaseClientH + bannerOffset};
        AdjustWindowRect(&wr, style, FALSE);
        SetWindowPos(app.hwnd, nullptr, 0, 0, wr.right - wr.left, wr.bottom - wr.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    if (app.uiVisible) {
        InvalidateRect(app.hwnd, nullptr, TRUE);
    }
}

void syncBannerWithStatus(AppState& app, bool forceLayout = false) {
    ULONGLONG now = GetTickCount64();
    if (app.lastStatus.connected) {
        app.disconnectedSinceMs = 0;
    } else if (app.disconnectedSinceMs == 0) {
        app.disconnectedSinceMs = now;
    }

    bool autoWifiLongEnough = (app.disconnectedSinceMs > 0) &&
                              ((now - app.disconnectedSinceMs) >= nomi::kAutoWifiFirewallHintDelayMs);
    nomi::DependencyBannerState next = nomi::computeDependencyBannerState(
        app.lastStatus, app.config.mode, autoWifiLongEnough);
    if (forceLayout || next != app.bannerState) {
        app.bannerState = next;
        updateBannerLayout(app, forceLayout);
    }
}

void updateActionFeedbackLabels(AppState& app) {
    ULONGLONG now = GetTickCount64();
    if (app.adbCopiedFeedbackUntilMs > 0 && now >= app.adbCopiedFeedbackUntilMs) {
        app.adbCopiedFeedbackUntilMs = 0;
        if (app.btnBannerAdbCopy) {
            SetWindowTextW(app.btnBannerAdbCopy, L"复制 WinGet");
        }
    }
    if (app.firewallFeedbackUntilMs > 0 && now >= app.firewallFeedbackUntilMs) {
        app.firewallFeedbackUntilMs = 0;
        if (app.btnBannerWifiFirewall) {
            SetWindowTextW(app.btnBannerWifiFirewall, L"配置防火墙 (UAC)");
        }
    }
}

void populateDeviceCombos(AppState& app, bool startEngine) {
    const bool wasVbCableFound = app.lastStatus.vbcableFound;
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
    const bool nowVbCableFound = (nomi::findVbCableOutputIndex(app.outputs) >= 0);

    // Output (Virtual Mic) combo
    SendMessageW(app.cbOut, CB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < app.outputs.size(); ++i) {
        SendMessageW(app.cbOut, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(app.outputs[i].name.c_str()));
    }
    int selOut = startEngine
        ? nomi::resolveOutputSelection(app.outputs, preferredOutId)
        : nomi::resolveAutoRefreshOutputSelection(
              app.outputs, preferredOutId, app.config.outputDeviceId, wasVbCableFound, nowVbCableFound);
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
    app.lastStatus = app.engine.getStatus();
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
    syncBannerWithStatus(app);
    SetTimer(app.hwnd, TIMER_UI, 60, nullptr);
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

void initHeaderGdi(AppState& app) {
    auto& g = app.headerGdi;
    g.hPenBorder = CreatePen(PS_SOLID, 1, kColBorder);
    g.hBrFace = CreateSolidBrush(RGB(6, 7, 10));

    g.hBrEyeMuted = CreateSolidBrush(RGB(120, 128, 140));
    g.hPenEyeMuted = CreatePen(PS_SOLID, 2, RGB(120, 128, 140));
    g.hBrEyeConnected = CreateSolidBrush(RGB(248, 252, 255));
    g.hPenEyeConnected = CreatePen(PS_SOLID, 2, RGB(248, 252, 255));
    g.hBrEyeIdle = CreateSolidBrush(RGB(145, 155, 170));
    g.hPenEyeIdle = CreatePen(PS_SOLID, 2, RGB(145, 155, 170));

    g.hBrBarTrack = CreateSolidBrush(RGB(30, 36, 46));
    g.hBrBarMicMuted = CreateSolidBrush(RGB(100, 108, 120));
    g.hBrBarMicActive = CreateSolidBrush(RGB(230, 245, 255));
    g.hBrBarSpk = CreateSolidBrush(RGB(140, 200, 255));

    g.hBrBannerBg = CreateSolidBrush(kColBannerBg);
    g.hPenBannerBorder = CreatePen(PS_SOLID, 1, kColBannerBorder);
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

    auto deleteObj = [](auto& handle) {
        if (handle) {
            DeleteObject(handle);
            handle = nullptr;
        }
    };

    deleteObj(g.hPenBorder);
    deleteObj(g.hBrFace);
    deleteObj(g.hPenRing);
    g.ringPenWidth = 0;
    g.ringPenCol = 0;

    deleteObj(g.hBrEyeMuted);
    deleteObj(g.hPenEyeMuted);
    deleteObj(g.hBrEyeConnected);
    deleteObj(g.hPenEyeConnected);
    deleteObj(g.hBrEyeIdle);
    deleteObj(g.hPenEyeIdle);

    deleteObj(g.hBrBarTrack);
    deleteObj(g.hBrBarMicMuted);
    deleteObj(g.hBrBarMicActive);
    deleteObj(g.hBrBarSpk);

    deleteObj(g.hBrBannerBg);
    deleteObj(g.hPenBannerBorder);
}

void drawStatusHeader(HDC hdc, const RECT& rc, AppState& app) {
    // Double-buffered top NOMI card (y: 12..148)
    int w = rc.right - rc.left;
    int h = 148;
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

    // Card rounded rectangle
    HGDIOBJ oldBr = SelectObject(mem, app.hBrCard);
    HGDIOBJ oldPen = SelectObject(mem, g.hPenBorder);
    RoundRect(mem, 14, 10, w - 14, h - 4, 14, 14);

    const auto& st = app.lastStatus;

    // Mini monochrome NOMI face on the left (center 74, 76, radius 42)
    int cx = 74, cy = 76;
    int r = 40;
    float breath = 0.5f + 0.5f * std::sin(app.animPhase * 2.2f);
    int ringBright = st.connected
        ? static_cast<int>(185 + 65 * std::min(1.0f, app.smoothMic + app.smoothSpk + breath * 0.25f))
        : static_cast<int>(70 + 35 * breath);
    COLORREF ringCol = st.muted ? RGB(105, 112, 125) : RGB(ringBright, ringBright, std::min(255, ringBright + 10));
    int ringWidth = st.connected ? 3 : 2;
    if (!g.hPenRing || g.ringPenWidth != ringWidth || g.ringPenCol != ringCol) {
        HPEN newPen = CreatePen(PS_SOLID, ringWidth, ringCol);
        if (newPen) {
            if (g.hPenRing) DeleteObject(g.hPenRing);
            g.hPenRing = newPen;
            g.ringPenWidth = ringWidth;
            g.ringPenCol = ringCol;
        }
    }

    SelectObject(mem, g.hBrFace);
    if (g.hPenRing) SelectObject(mem, g.hPenRing);
    Ellipse(mem, cx - r, cy - r, cx + r, cy + r);

    // NOMI eyes
    HBRUSH brEye = st.muted ? g.hBrEyeMuted : (st.connected ? g.hBrEyeConnected : g.hBrEyeIdle);
    HPEN penEye = st.muted ? g.hPenEyeMuted : (st.connected ? g.hPenEyeConnected : g.hPenEyeIdle);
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

    // Text info on right side of NOMI face
    SetBkMode(mem, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(mem, app.hFontBold);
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
    auto drawBar = [&](int y, const wchar_t* label, float level, HBRUSH fillBrush) {
        RECT rLbl{132, y - 2, 186, y + 14};
        SetTextColor(mem, kColSub);
        DrawTextW(mem, label, -1, &rLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int bx0 = 190, bx1 = w - 28;
        int bw = bx1 - bx0;
        RECT rTrack{bx0, y + 2, bx1, y + 11};
        FillRect(mem, &rTrack, g.hBrBarTrack);

        int fillW = static_cast<int>(std::clamp(level, 0.0f, 1.0f) * bw);
        if (fillW > 0) {
            RECT rFill{bx0, y + 2, bx0 + fillW, y + 11};
            FillRect(mem, &rFill, fillBrush);
        }
    };

    drawBar(78, L"手表麦", app.smoothMic, st.muted ? g.hBrBarMicMuted : g.hBrBarMicActive);
    drawBar(102, L"外放流", app.smoothSpk, g.hBrBarSpk);

    // Footer line inside card: points to interactive banner when setup is needed
    if (app.bannerState.any()) {
        SetTextColor(mem, kColWarn);
        RECT rWarn{132, 123, w - 26, 140};
        DrawTextW(mem, L"检测到待配置环境，请点击下方快捷按钮一键处理", -1, &rWarn,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        SetTextColor(mem, RGB(96, 114, 132));
        RECT rFoot{132, 123, w - 26, 140};
        DrawTextW(mem, L"Native C++20 · Event WASAPI · 0 adb.exe 轮询 · 零拷贝", -1, &rFoot,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    if (oldFont && oldFont != HGDI_ERROR) SelectObject(mem, oldFont);
    if (oldPen && oldPen != HGDI_ERROR) SelectObject(mem, oldPen);
    if (oldBr && oldBr != HGDI_ERROR) SelectObject(mem, oldBr);
}

void drawDependencyBanner(HDC hdc, const RECT& rc, AppState& app) {
    int rows = app.bannerState.visibleRowCount();
    if (!hdc || rows <= 0) return;

    int w = rc.right - rc.left;
    int cardH = 8 + rows * 30 + 2;
    auto& g = app.headerGdi;
    if (!g.hBrBannerBg || !g.hPenBannerBorder) return;

    HGDIOBJ oldBr = SelectObject(hdc, g.hBrBannerBg);
    HGDIOBJ oldPen = SelectObject(hdc, g.hPenBannerBorder);
    RoundRect(hdc, 14, 152, w - 14, 152 + cardH, 12, 12);
    if (oldPen && oldPen != HGDI_ERROR) SelectObject(hdc, oldPen);
    if (oldBr && oldBr != HGDI_ERROR) SelectObject(hdc, oldBr);
}

void createUiControls(HWND hwnd, AppState& app) {
    app.shiftableControls.clear();

    auto registerShiftable = [&](HWND ctl, int x, int y, int w, int h) {
        if (ctl) {
            app.shiftableControls.push_back(ControlPlacement{ctl, x, y, w, h});
        }
        return ctl;
    };

    auto mkLabel = [&](int x, int y, int w, int h, const wchar_t* text, HFONT font = nullptr) {
        HWND ctl = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT,
                                   x, y, w, h, hwnd, nullptr, app.hInst, nullptr);
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : app.hFont), TRUE);
        return registerShiftable(ctl, x, y, w, h);
    };

    auto mkBannerLabel = [&](const wchar_t* text) {
        HWND ctl = CreateWindowExW(0, L"STATIC", text, WS_CHILD | SS_LEFT | SS_ENDELLIPSIS,
                                   0, 0, 10, 10, hwnd, nullptr, app.hInst, nullptr);
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFontSmall), TRUE);
        return ctl;
    };

    auto mkBannerBtn = [&](const wchar_t* text, int id) {
        HWND ctl = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | BS_PUSHBUTTON,
                                   0, 0, 10, 10, hwnd,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                   app.hInst, nullptr);
        SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFontSmall), TRUE);
        return ctl;
    };

    // Interactive inline dependency banner controls (shown/positioned dynamically)
    app.lblBannerVbCable = mkBannerLabel(L"未检测到 VB-Cable 虚拟声卡（安装后自动切换）");
    app.btnBannerVbCable = mkBannerBtn(L"下载 VB-Cable", ID_BTN_SETUP_VBCABLE);

    app.lblBannerAdb = mkBannerLabel(L"未检测到 adb.exe（USB 模式需要）");
    app.btnBannerAdbDl = mkBannerBtn(L"下载 ADB", ID_BTN_SETUP_ADB_DL);
    app.btnBannerAdbCopy = mkBannerBtn(L"复制 WinGet", ID_BTN_SETUP_ADB_COPY);

    app.lblBannerWifi = mkBannerLabel(L"Wi-Fi 连接受阻？需放行 UDP 19678-19680");
    app.btnBannerWifiFirewall = mkBannerBtn(L"配置防火墙 (UAC)", ID_BTN_SETUP_FIREWALL);

    // Mode Section (y = 160)
    mkLabel(18, 160, 440, 20, L"连接模式", app.hFontBold);
    app.rbAuto = registerShiftable(CreateWindowExW(0, L"BUTTON", L"自动",
        WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON,
        16, 184, 54, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_AUTO), app.hInst, nullptr),
        16, 184, 54, 22);
    app.rbUsb = registerShiftable(CreateWindowExW(0, L"BUTTON", L"USB 有线",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        74, 184, 82, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_USB), app.hInst, nullptr),
        74, 184, 82, 22);
    app.rbWifi = registerShiftable(CreateWindowExW(0, L"BUTTON", L"Wi-Fi 项链",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        160, 184, 92, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_WIFI), app.hInst, nullptr),
        160, 184, 92, 22);
    app.rbWifiMic = registerShiftable(CreateWindowExW(0, L"BUTTON", L"Wi-Fi 无外放",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        256, 184, 106, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_WIFI_MIC), app.hInst, nullptr),
        256, 184, 106, 22);
    app.rbBt = registerShiftable(CreateWindowExW(0, L"BUTTON", L"蓝牙纯麦",
        WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
        366, 184, 86, 22, hwnd, reinterpret_cast<HMENU>(ID_RADIO_BT), app.hInst, nullptr),
        366, 184, 86, 22);

    for (HWND rb : {app.rbAuto, app.rbUsb, app.rbWifi, app.rbWifiMic, app.rbBt}) {
        SendMessageW(rb, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
        SetWindowTheme(rb, L"", L"");
    }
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
    app.cbBt = registerShiftable(CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        118, 214, 348, 200, hwnd, reinterpret_cast<HMENU>(ID_COMBO_BT), app.hInst, nullptr),
        118, 214, 348, 200);
    SendMessageW(app.cbBt, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);

    // Audio routing section (y = 254)
    mkLabel(18, 252, 440, 20, L"音频路由 (原生 WASAPI)", app.hFontBold);

    mkLabel(18, 280, 96, 20, L"虚拟麦输出:");
    app.cbOut = registerShiftable(CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        118, 276, 348, 240, hwnd, reinterpret_cast<HMENU>(ID_COMBO_OUT), app.hInst, nullptr),
        118, 276, 348, 240);
    SendMessageW(app.cbOut, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);

    mkLabel(18, 314, 96, 20, L"电脑内录源:");
    app.cbLoop = registerShiftable(CreateWindowExW(0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
        118, 310, 348, 240, hwnd, reinterpret_cast<HMENU>(ID_COMBO_LOOP), app.hInst, nullptr),
        118, 310, 348, 240);
    SendMessageW(app.cbLoop, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);

    // Gain sliders (y = 352)
    int micPos = nomi::micGainToSliderPos(app.config.micGain);
    app.config.micGain = micPos / 10.0f;
    wchar_t micBuf[16]{};
    swprintf_s(micBuf, L"%.1fx", app.config.micGain);

    mkLabel(18, 354, 96, 20, L"软件麦增益:");
    app.slMic = registerShiftable(CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        118, 350, 285, 26, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_MIC), app.hInst, nullptr),
        118, 350, 285, 26);
    SendMessageW(app.slMic, TBM_SETRANGE, TRUE, MAKELPARAM(nomi::kMicSliderMin, nomi::kMicSliderMax));
    SendMessageW(app.slMic, TBM_SETPOS, TRUE, micPos);
    app.lblMicVal = mkLabel(410, 354, 56, 20, micBuf);

    int spkPos = nomi::speakerGainToSliderPos(app.config.speakerGain);
    app.config.speakerGain = spkPos / 10.0f;
    wchar_t spkBuf[16]{};
    swprintf_s(spkBuf, L"%.1fx", app.config.speakerGain);

    mkLabel(18, 386, 96, 20, L"手表外放音量:");
    app.slSpk = registerShiftable(CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
        118, 382, 285, 26, hwnd, reinterpret_cast<HMENU>(ID_SLIDER_SPK), app.hInst, nullptr),
        118, 382, 285, 26);
    SendMessageW(app.slSpk, TBM_SETRANGE, TRUE, MAKELPARAM(nomi::kSpkSliderMin, nomi::kSpkSliderMax));
    SendMessageW(app.slSpk, TBM_SETPOS, TRUE, spkPos);
    app.lblSpkVal = mkLabel(410, 386, 56, 20, spkBuf);

    // Checkboxes (y = 422)
    app.chkGate = registerShiftable(CreateWindowExW(0, L"BUTTON", L"底噪门限",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        18, 422, 110, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_GATE), app.hInst, nullptr),
        18, 422, 110, 22);
    app.chkEcho = registerShiftable(CreateWindowExW(0, L"BUTTON", L"防回声互锁 (Wi-Fi)",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        142, 422, 165, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_ECHO), app.hInst, nullptr),
        142, 422, 165, 22);
    app.chkAutostart = registerShiftable(CreateWindowExW(0, L"BUTTON", L"开机自启(静默托盘)",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        318, 422, 152, 22, hwnd, reinterpret_cast<HMENU>(ID_CHK_AUTOSTART), app.hInst, nullptr),
        318, 422, 152, 22);

    for (HWND c : {app.chkGate, app.chkEcho, app.chkAutostart}) {
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(app.hFont), TRUE);
        SetWindowTheme(c, L"", L"");
    }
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
    app.btnMute = registerShiftable(CreateWindowExW(0, L"BUTTON", L"静音切换",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        18, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_MUTE), app.hInst, nullptr),
        18, 460, 140, 32);
    app.btnRefresh = registerShiftable(CreateWindowExW(0, L"BUTTON", L"刷新设备",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        172, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_REFRESH), app.hInst, nullptr),
        172, 460, 140, 32);
    app.btnTray = registerShiftable(CreateWindowExW(0, L"BUTTON", L"隐藏到托盘",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        326, 460, 140, 32, hwnd, reinterpret_cast<HMENU>(ID_BTN_TRAY), app.hInst, nullptr),
        326, 460, 140, 32);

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
            if ((ctl == app->lblBannerVbCable || ctl == app->lblBannerAdb || ctl == app->lblBannerWifi) &&
                app->headerGdi.hBrBannerBg) {
                SetTextColor(hdc, kColBannerText);
                SetBkColor(hdc, kColBannerBg);
                return reinterpret_cast<LRESULT>(app->headerGdi.hBrBannerBg);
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
            if (app->bannerState.any() && ps.rcPaint.bottom > 148) {
                drawDependencyBanner(hdc, rc, *app);
            }
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_TIMER: {
        if (!app) return 0;
        if (wParam == TIMER_DEVICE_REFRESH) {
            KillTimer(hwnd, TIMER_DEVICE_REFRESH);
            populateDeviceCombos(*app, false);
            syncBannerWithStatus(*app);
            if (app->uiVisible) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        if (wParam == TIMER_UI && app->uiVisible) {
            app->lastStatus = app->engine.getStatus();
            syncBannerWithStatus(*app);
            updateActionFeedbackLabels(*app);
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
                app->lastStatus = app->engine.getStatus();
                syncBannerWithStatus(*app);
            }
            break;
        case ID_RADIO_USB:
            if (code == BN_CLICKED) {
                app->config.mode = nomi::ModePref::Usb;
                app->engine.setMode(nomi::ModePref::Usb);
                saveConfig(*app);
                app->lastStatus = app->engine.getStatus();
                syncBannerWithStatus(*app);
            }
            break;
        case ID_RADIO_WIFI:
            if (code == BN_CLICKED) {
                app->config.mode = nomi::ModePref::Wifi;
                app->engine.setMode(nomi::ModePref::Wifi);
                saveConfig(*app);
                app->lastStatus = app->engine.getStatus();
                syncBannerWithStatus(*app);
            }
            break;
        case ID_RADIO_WIFI_MIC:
            if (code == BN_CLICKED) {
                app->config.mode = nomi::ModePref::WifiMic;
                app->engine.setMode(nomi::ModePref::WifiMic);
                saveConfig(*app);
                app->lastStatus = app->engine.getStatus();
                syncBannerWithStatus(*app);
            }
            break;
        case ID_RADIO_BT:
            if (code == BN_CLICKED) {
                app->config.mode = nomi::ModePref::Bluetooth;
                app->engine.setMode(nomi::ModePref::Bluetooth);
                saveConfig(*app);
                app->lastStatus = app->engine.getStatus();
                syncBannerWithStatus(*app);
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
            syncBannerWithStatus(*app);
            break;
        case ID_BTN_TRAY:
            flushDirtyConfig(*app);
            hideToTray(*app);
            break;
        case ID_BTN_SETUP_VBCABLE:
            if (code == BN_CLICKED) {
                openExternalUrl(hwnd, nomi::kVbCableDownloadUrl);
            }
            break;
        case ID_BTN_SETUP_ADB_DL:
            if (code == BN_CLICKED) {
                openExternalUrl(hwnd, nomi::kPlatformToolsDownloadUrl);
            }
            break;
        case ID_BTN_SETUP_ADB_COPY:
            if (code == BN_CLICKED) {
                if (copyTextToClipboard(hwnd, nomi::kWingetPlatformToolsCmd) && app->btnBannerAdbCopy) {
                    SetWindowTextW(app->btnBannerAdbCopy, L"已复制 ✓");
                    app->adbCopiedFeedbackUntilMs = GetTickCount64() + 2000;
                }
            }
            break;
        case ID_BTN_SETUP_FIREWALL:
            if (code == BN_CLICKED) {
                if (configureWifiFirewallRules(hwnd) && app->btnBannerWifiFirewall) {
                    SetWindowTextW(app->btnBannerWifiFirewall, L"已配置 ✓");
                    app->firewallFeedbackUntilMs = GetTickCount64() + 3000;
                }
            }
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
            SetTimer(hwnd, TIMER_DEVICE_REFRESH, nomi::kDeviceRefreshDebounceMs, nullptr);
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
            KillTimer(hwnd, TIMER_DEVICE_REFRESH);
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
    initHeaderGdi(app);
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
    RECT wr{0, 0, kBaseClientW, kBaseClientH};
    AdjustWindowRect(&wr, style, FALSE);

    int winW = wr.right - wr.left;
    int winH = wr.bottom - wr.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    app.hwnd = CreateWindowExW(
        0, kWindowClass, L"Micwatch · Nomi Watch Mic",
        style, sx, sy, winW, winH,
        nullptr, nullptr, hInst, nullptr);

    app.configPath = nomi::getConfigDir() + L"\\config.ini";
    app.config = nomi::loadAppConfig(app.configPath);

    createUiControls(app.hwnd, app);
    applyConfigToEngine(app);
    populateDeviceCombos(app, true);
    syncBannerWithStatus(app, true);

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

    releaseHeaderGdi(app);
    DeleteObject(app.hFont);
    DeleteObject(app.hFontBold);
    DeleteObject(app.hFontSmall);
    DeleteObject(app.hBrBg);
    DeleteObject(app.hBrCard);
    DestroyIcon(app.hIcon);
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
