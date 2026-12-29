#pragma once

#include "config.hpp"
#include "protocol.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace nomi {

constexpr const wchar_t* kVbCableDownloadUrl = L"https://vb-audio.com/Cable/";
constexpr const wchar_t* kPlatformToolsDownloadUrl =
    L"https://developer.android.com/tools/releases/platform-tools";
constexpr const wchar_t* kWingetPlatformToolsCmd =
    L"winget install --id Google.PlatformTools -e";
constexpr const wchar_t* kFirewallRuleName = L"Micwatch UDP (19678-19680)";

constexpr uint32_t kDeviceRefreshDebounceMs = 500;
constexpr uint64_t kAutoWifiFirewallHintDelayMs = 5000;

struct DependencyBannerState {
    bool showVbCable = false;
    bool showAdbMissing = false;
    bool showWifiFirewall = false;

    int visibleRowCount() const {
        return (showVbCable ? 1 : 0) + (showAdbMissing ? 1 : 0) + (showWifiFirewall ? 1 : 0);
    }

    bool any() const {
        return showVbCable || showAdbMissing || showWifiFirewall;
    }

    bool operator==(const DependencyBannerState& other) const {
        return showVbCable == other.showVbCable &&
               showAdbMissing == other.showAdbMissing &&
               showWifiFirewall == other.showWifiFirewall;
    }

    bool operator!=(const DependencyBannerState& other) const {
        return !(*this == other);
    }
};

inline bool isAdbMissing(const EngineStatus& status) {
    return !status.adbReachable && status.adbChecked && !status.adbBinaryFound;
}

inline DependencyBannerState computeDependencyBannerState(
    const EngineStatus& status,
    ModePref mode,
    bool autoWifiDisconnectedLongEnough) {
    DependencyBannerState banner;
    banner.showVbCable = !status.vbcableFound;

    const bool usbRelevant = (mode == ModePref::Auto || mode == ModePref::Usb);
    banner.showAdbMissing = !status.connected && usbRelevant && isAdbMissing(status);

    const bool wifiExplicit = (mode == ModePref::Wifi || mode == ModePref::WifiMic);
    const bool wifiAutoHint = (mode == ModePref::Auto && autoWifiDisconnectedLongEnough);
    banner.showWifiFirewall = !status.connected && (wifiExplicit || wifiAutoHint);
    return banner;
}

inline std::wstring formatUsbDisconnectedDetail(
    bool adbReachable,
    bool adbChecked,
    bool adbBinaryFound,
    const std::wstring& firstSerial,
    const std::wstring& usbDiagState) {
    if (!adbReachable) {
        if (adbChecked && !adbBinaryFound) {
            return L"未检测到 adb.exe，请安装 Platform-Tools 后点击刷新";
        }
        return L"正在拉起 ADB 服务 (127.0.0.1:5037)...";
    }
    if (!firstSerial.empty()) {
        return L"已识别 USB (" + firstSerial + L")，等待手表进入 USB 模式...";
    }
    if (!usbDiagState.empty()) {
        return usbDiagState;
    }
    return L"等待 USB 底座连接...";
}

inline int findVbCableOutputIndex(const std::vector<AudioDeviceInfo>& outputs) {
    for (size_t i = 0; i < outputs.size(); ++i) {
        if (detail::containsInsensitiveLocal(outputs[i].name, L"cable input")) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

/**
 * Resolves output device selection during device auto-refresh / manual refresh:
 * - If VB-Cable newly appeared (wasVbCableFound == false && nowVbCableFound == true),
 *   auto-selects CABLE Input unless the user explicitly saved a different non-VB-Cable
 *   output device that is still present.
 * - Otherwise preserves currentOutputId if still present so unrelated USB plug/unplug
 *   events never interrupt an active audio stream.
 */
inline int resolveAutoRefreshOutputSelection(
    const std::vector<AudioDeviceInfo>& outputs,
    const std::wstring& currentOutputId,
    const std::wstring& savedConfigOutputId,
    bool wasVbCableFound,
    bool nowVbCableFound) {
    if (outputs.empty()) return -1;

    if (!wasVbCableFound && nowVbCableFound) {
        int vbIdx = findVbCableOutputIndex(outputs);
        if (vbIdx >= 0) {
            if (savedConfigOutputId.empty()) {
                return vbIdx;
            }
            // Check whether the saved config device is still present and is not VB-Cable
            int savedIdx = -1;
            for (size_t i = 0; i < outputs.size(); ++i) {
                if (outputs[i].id == savedConfigOutputId) {
                    savedIdx = static_cast<int>(i);
                    break;
                }
            }
            if (savedIdx < 0) {
                return vbIdx;
            }
            return savedIdx;
        }
    }

    return resolveOutputSelection(outputs, currentOutputId);
}

/**
 * Builds idempotent cmd.exe /c arguments to add Windows Firewall inbound UDP rules
 * for the Wi-Fi discovery, uplink, and downlink ports defined in protocol.hpp.
 */
inline std::wstring buildFirewallNetshArgs(
    uint16_t discoveryPort = UDP_DISCOVERY_PORT,
    uint16_t uplinkPort = UDP_UPLINK_PORT,
    uint16_t downlinkPort = UDP_DOWNLINK_PORT) {
    std::wstring ports = std::to_wstring(discoveryPort) + L"," +
                         std::to_wstring(uplinkPort) + L"," +
                         std::to_wstring(downlinkPort);
    std::wstring rule = kFirewallRuleName;
    return L"/c netsh advfirewall firewall delete rule name=\"" + rule +
           L"\" >nul 2>&1 & netsh advfirewall firewall add rule name=\"" + rule +
           L"\" dir=in action=allow protocol=UDP localport=" + ports +
           L" enable=yes";
}

} // namespace nomi
