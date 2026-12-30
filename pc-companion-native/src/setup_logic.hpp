#pragma once

#include "config.hpp"
#include "protocol.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <vector>

namespace nomi {

constexpr size_t kMaxAdbCaptureBytes = 4096u;
constexpr int kSetupBannerHeaderHeight = 34;
constexpr int kSetupBannerRowHeight = 46;
constexpr int kSetupBannerBottomPad = 4;
constexpr int kSetupBannerGapBelow = 12;

inline std::wstring utf8BytesToWidePortable(const std::string& utf8) {
    std::wstring out;
    out.reserve(utf8.size());
    size_t i = 0;
    while (i < utf8.size()) {
        const unsigned char b0 = static_cast<unsigned char>(utf8[i]);
        if (b0 < 0x80u) {
            out.push_back(static_cast<wchar_t>(b0));
            ++i;
            continue;
        }
        uint32_t cp = 0xFFFDu;
        size_t extra = 0;
        if ((b0 & 0xE0u) == 0xC0u) {
            cp = b0 & 0x1Fu;
            extra = 1;
        } else if ((b0 & 0xF0u) == 0xE0u) {
            cp = b0 & 0x0Fu;
            extra = 2;
        } else if ((b0 & 0xF8u) == 0xF0u) {
            cp = b0 & 0x07u;
            extra = 3;
        } else {
            out.push_back(L'?');
            ++i;
            continue;
        }
        if (i + extra >= utf8.size()) {
            break;
        }
        bool valid = true;
        for (size_t k = 1; k <= extra; ++k) {
            const unsigned char bk = static_cast<unsigned char>(utf8[i + k]);
            if ((bk & 0xC0u) != 0x80u) {
                valid = false;
                break;
            }
            cp = (cp << 6) | (bk & 0x3Fu);
        }
        if (!valid) {
            out.push_back(L'?');
            ++i;
            continue;
        }
        i += extra + 1;
        if (cp <= 0xFFFFu) {
            out.push_back(static_cast<wchar_t>(cp));
        } else if (cp <= 0x10FFFFu) {
            if constexpr (sizeof(wchar_t) == 2) {
                cp -= 0x10000u;
                out.push_back(static_cast<wchar_t>(0xD800u + (cp >> 10)));
                out.push_back(static_cast<wchar_t>(0xDC00u + (cp & 0x3FFu)));
            } else {
                out.push_back(static_cast<wchar_t>(cp));
            }
        }
    }
    return out;
}

inline std::string asciiLower(const std::string& s) {
    std::string out(s.size(), '\0');
    std::transform(s.begin(), s.end(), out.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return out;
}

inline AdbDeviceKind classifyAdbCharacteristics(const std::string& rawCharacteristics) {
    bool hasAnyToken = false;
    std::string token;
    auto flushToken = [&]() -> bool {
        if (token.empty()) return false;
        hasAnyToken = true;
        const bool isWatchTok = (token == "watch");
        token.clear();
        return isWatchTok;
    };
    for (unsigned char ch : rawCharacteristics) {
        if (ch == ',' || ch == ';' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            if (flushToken()) {
                return AdbDeviceKind::Watch;
            }
        } else if (ch >= 0x20u && ch < 0x7Fu) {
            token.push_back(static_cast<char>(std::tolower(ch)));
        }
    }
    if (flushToken()) {
        return AdbDeviceKind::Watch;
    }
    return hasAnyToken ? AdbDeviceKind::NonWatch : AdbDeviceKind::Unknown;
}

inline std::wstring sanitizeAdbModelString(const std::string& rawModel, size_t maxChars = 64u) {
    std::string clean;
    clean.reserve(std::min<size_t>(rawModel.size(), maxChars * 2u));
    bool prevSpace = true;
    for (unsigned char ch : rawModel) {
        if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
            if (!prevSpace) {
                clean.push_back(' ');
                prevSpace = true;
            }
        } else if (ch >= 0x20u && ch != 0x7Fu) {
            clean.push_back(static_cast<char>(ch));
            prevSpace = false;
        }
    }
    while (!clean.empty() && clean.back() == ' ') {
        clean.pop_back();
    }
    std::wstring wide = utf8BytesToWidePortable(clean);
    if (wide.size() > maxChars) {
        wide.resize(maxChars);
    }
    return wide;
}

inline std::wstring formatUsbDeviceDisplayLabel(const UsbAdbDeviceInfo& dev,
                                                ResolvedLanguage lang = getActiveLanguage()) {
    const std::wstring wSerial = utf8BytesToWidePortable(dev.serial);
    if (!dev.model.empty()) {
        if (!wSerial.empty()) {
            return dev.model + L" (" + wSerial + L")";
        }
        return dev.model;
    }
    if (dev.isWatch() && !wSerial.empty()) {
        return std::wstring(tr(StrId::BannerWatchTargetTagWatch, lang)) + L" (" + wSerial + L")";
    }
    return wSerial;
}

struct UsbTargetResolution {
    std::string targetSerial;
    std::wstring targetModel;
    std::wstring targetLabel;
    WatchAppState targetAppState = WatchAppState::Unknown;
    bool selectionRequired = false;
    bool showPicker = false;
    bool hasAnyCandidateMissing = false;
};

inline UsbTargetResolution resolveUsbWatchTarget(const std::vector<UsbAdbDeviceInfo>& devices,
                                                 const std::string& userSelectedSerial,
                                                 ResolvedLanguage lang = getActiveLanguage()) {
    UsbTargetResolution res;
    if (devices.empty()) {
        return res;
    }

    size_t watchCount = 0;
    size_t singleWatchIdx = 0;
    size_t userIdx = devices.size();
    for (size_t i = 0; i < devices.size(); ++i) {
        if (devices[i].kind == AdbDeviceKind::Watch) {
            ++watchCount;
            singleWatchIdx = i;
        }
        if (!userSelectedSerial.empty() && devices[i].serial == userSelectedSerial) {
            userIdx = i;
        }
        if (devices[i].appState == WatchAppState::Missing || devices[i].appState == WatchAppState::NeedsLaunch) {
            res.hasAnyCandidateMissing = true;
        }
    }

    auto bindDevice = [&](const UsbAdbDeviceInfo& dev) {
        res.targetSerial = dev.serial;
        res.targetModel = dev.model;
        res.targetLabel = formatUsbDeviceDisplayLabel(dev, lang);
        res.targetAppState = dev.appState;
    };

    if (watchCount == 1u) {
        // Single confirmed Wear OS watch online: auto-select it (unless user explicitly chose another device).
        if (userIdx < devices.size()) {
            bindDevice(devices[userIdx]);
        } else {
            bindDevice(devices[singleWatchIdx]);
        }
        res.selectionRequired = false;
        res.showPicker = false;
        return res;
    }

    if (watchCount > 1u || devices.size() > 1u) {
        // Multiple watches or multiple unconfirmed USB devices: require explicit user selection before sideloading.
        res.showPicker = true;
        if (userIdx < devices.size()) {
            bindDevice(devices[userIdx]);
            res.selectionRequired = false;
        } else {
            res.selectionRequired = true;
        }
        return res;
    }

    // Single USB device that is NOT confirmed as a Wear OS watch: never auto-select for sideloading.
    if (userIdx < devices.size()) {
        bindDevice(devices[userIdx]);
    }
    res.selectionRequired = false;
    res.showPicker = false;
    return res;
}

inline AdbErrorCategory classifyAdbErrorOutput(const std::string& rawOutput, bool timedOut = false) {
    if (timedOut) {
        return AdbErrorCategory::Timeout;
    }
    const std::string lower = asciiLower(rawOutput);
    if (lower.find("install_failed_insufficient_storage") != std::string::npos ||
        lower.find("no space left on device") != std::string::npos) {
        return AdbErrorCategory::InsufficientStorage;
    }
    if (lower.find("install_failed_update_incompatible") != std::string::npos ||
        lower.find("install_failed_signature") != std::string::npos ||
        lower.find("install_parse_failed_inconsistent_certificates") != std::string::npos ||
        lower.find("signatures do not match") != std::string::npos) {
        return AdbErrorCategory::SignatureMismatch;
    }
    if (lower.find("device unauthorized") != std::string::npos || lower.find("unauthorized") != std::string::npos) {
        return AdbErrorCategory::Unauthorized;
    }
    if (lower.find("install_failed_user_restricted") != std::string::npos ||
        lower.find("user restricted") != std::string::npos) {
        return AdbErrorCategory::UserRestricted;
    }
    if (lower.find("device offline") != std::string::npos || lower.find("error: closed") != std::string::npos ||
        lower.find("device not found") != std::string::npos ||
        (lower.find("device '") != std::string::npos && lower.find("' not found") != std::string::npos)) {
        return AdbErrorCategory::Offline;
    }
    if (lower.find("timed out") != std::string::npos || lower.find("timeout") != std::string::npos) {
        return AdbErrorCategory::Timeout;
    }
    return AdbErrorCategory::Unknown;
}

inline StrId mapAdbErrorToStrId(AdbErrorCategory cat, AdbInstallStep step) {
    switch (cat) {
    case AdbErrorCategory::InsufficientStorage:
        return StrId::ErrWatchApkInsufficientStorage;
    case AdbErrorCategory::SignatureMismatch:
        return StrId::ErrWatchApkSignatureMismatch;
    case AdbErrorCategory::Unauthorized:
        return StrId::ErrWatchApkUnauthorized;
    case AdbErrorCategory::UserRestricted:
        return StrId::ErrWatchApkUserRestricted;
    case AdbErrorCategory::Offline:
        return StrId::ErrWatchApkOffline;
    case AdbErrorCategory::Timeout:
        return StrId::ErrWatchApkTimeout;
    case AdbErrorCategory::None:
    case AdbErrorCategory::Unknown:
        break;
    }
    switch (step) {
    case AdbInstallStep::Grant:
        return StrId::ErrWatchApkGrantFail;
    case AdbInstallStep::Start:
        return StrId::ErrWatchApkStartFail;
    case AdbInstallStep::Install:
    default:
        return StrId::ErrWatchApkInstallFail;
    }
}

inline const wchar_t* adbErrorCategoryName(AdbErrorCategory cat) {
    switch (cat) {
    case AdbErrorCategory::InsufficientStorage:
        return L"INSUFFICIENT_STORAGE";
    case AdbErrorCategory::SignatureMismatch:
        return L"SIGNATURE_MISMATCH";
    case AdbErrorCategory::Unauthorized:
        return L"UNAUTHORIZED";
    case AdbErrorCategory::UserRestricted:
        return L"USER_RESTRICTED";
    case AdbErrorCategory::Offline:
        return L"OFFLINE";
    case AdbErrorCategory::Timeout:
        return L"TIMEOUT";
    case AdbErrorCategory::None:
        return L"NONE";
    case AdbErrorCategory::Unknown:
    default:
        return L"UNKNOWN";
    }
}

inline std::wstring sanitizeAdbDiagnosticOutput(const std::string& rawOutput, size_t maxChars = 320u) {
    const size_t boundedLen = std::min<size_t>(rawOutput.size(), kMaxAdbCaptureBytes);
    std::string cleaned;
    cleaned.reserve(std::min<size_t>(boundedLen, maxChars + 32u));

    bool prevSpace = true;
    for (size_t i = 0; i < boundedLen; ++i) {
        const unsigned char ch = static_cast<unsigned char>(rawOutput[i]);
        if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
            if (!prevSpace) {
                cleaned.push_back(' ');
                prevSpace = true;
            }
        } else if (ch >= 0x20u && ch != 0x7Fu) {
            cleaned.push_back(static_cast<char>(ch));
            prevSpace = false;
        }
    }
    while (!cleaned.empty() && cleaned.back() == ' ') {
        cleaned.pop_back();
    }

    // Redact Windows drive paths (e.g. C:\Users\...) and UNC paths (\\server\share\...)
    std::string redacted;
    redacted.reserve(cleaned.size());
    for (size_t i = 0; i < cleaned.size();) {
        const bool isDrivePath = (i + 2u < cleaned.size() && std::isalpha(static_cast<unsigned char>(cleaned[i])) &&
                                  cleaned[i + 1u] == ':' && (cleaned[i + 2u] == '\\' || cleaned[i + 2u] == '/'));
        const bool isUncPath = (i + 1u < cleaned.size() && cleaned[i] == '\\' && cleaned[i + 1u] == '\\');
        if (isDrivePath || isUncPath) {
            redacted += "<path>";
            while (i < cleaned.size() && cleaned[i] != ' ' && cleaned[i] != '"' && cleaned[i] != '\'' &&
                   cleaned[i] != ')' && cleaned[i] != ',' && cleaned[i] != ';') {
                ++i;
            }
        } else {
            redacted.push_back(cleaned[i]);
            ++i;
        }
    }

    std::wstring wide = utf8BytesToWidePortable(redacted);
    if (wide.size() > maxChars) {
        if (maxChars > 3u) {
            wide.resize(maxChars - 3u);
            wide += L"...";
        } else {
            wide.resize(maxChars);
        }
    }
    return wide;
}

inline const wchar_t* outputPausedPlaceholder(ResolvedLanguage lang = getActiveLanguage()) {
    return tr(StrId::OutputPausedPlaceholder, lang);
}

struct SetupBannerState {
    bool needVbCable = false;
    bool needVbRepair = false;
    bool needSoundSettings = false;
    VbCableHealthStatus vbCableHealth = VbCableHealthStatus::Healthy;
    bool needAdb = false;
    bool needWatchApp = false;
    bool watchAppNeedsLaunch = false;
    bool watchAppSelectTarget = false;
    bool showWatchTargetPicker = false;
    int missingCount = 0;
    bool visible = false;
    bool collapsed = false;
    int bannerHeight = 0;
    int layoutOffsetY = 0;

    bool hasVbCableRow() const { return needVbCable || needVbRepair || needSoundSettings; }

    bool operator==(const SetupBannerState& other) const = default;
};

inline bool modeRequiresAdb(ModePref mode) {
    return mode == ModePref::Auto || mode == ModePref::Usb;
}

inline SetupBannerState computeSetupBannerState(ModePref mode, bool vbCableFound, bool adbMissing,
                                                bool collapsed = false,
                                                VbCableHealthStatus vbHealth = VbCableHealthStatus::Healthy,
                                                bool watchAppMissing = false, bool watchAppNeedsLaunch = false,
                                                bool watchAppSelectTarget = false, bool showWatchTargetPicker = false) {
    SetupBannerState st;
    if (vbHealth == VbCableHealthStatus::InputDisabled) {
        st.needSoundSettings = true;
        st.vbCableHealth = VbCableHealthStatus::InputDisabled;
    } else if (!vbCableFound || vbHealth == VbCableHealthStatus::MissingDriver) {
        st.needVbCable = true;
        st.vbCableHealth = VbCableHealthStatus::MissingDriver;
    } else {
        st.vbCableHealth = vbHealth;
        switch (vbHealth) {
        case VbCableHealthStatus::InputMutedOrLowVolume:
        case VbCableHealthStatus::OutputMutedOrLowVolume:
            st.needVbRepair = true;
            st.needSoundSettings = true;
            break;
        case VbCableHealthStatus::OutputDisabledOrMissing:
            st.needSoundSettings = true;
            break;
        case VbCableHealthStatus::Healthy:
        case VbCableHealthStatus::MissingDriver:
        case VbCableHealthStatus::InputDisabled:
            break;
        }
    }
    st.needAdb = adbMissing && modeRequiresAdb(mode);
    const bool watchRowActive =
        (watchAppMissing || watchAppNeedsLaunch || watchAppSelectTarget) && !adbMissing && modeRequiresAdb(mode);
    st.needWatchApp = watchRowActive;
    st.watchAppNeedsLaunch = watchRowActive && watchAppNeedsLaunch && !watchAppSelectTarget;
    st.watchAppSelectTarget = watchRowActive && watchAppSelectTarget;
    st.showWatchTargetPicker = watchRowActive && (showWatchTargetPicker || watchAppSelectTarget);
    st.missingCount = (st.hasVbCableRow() ? 1 : 0) + (st.needAdb ? 1 : 0) + (st.needWatchApp ? 1 : 0);
    st.visible = (st.missingCount > 0);
    if (st.visible) {
        st.collapsed = collapsed;
        st.bannerHeight =
            st.collapsed ? kSetupBannerHeaderHeight
                         : (kSetupBannerHeaderHeight + st.missingCount * kSetupBannerRowHeight + kSetupBannerBottomPad);
        st.layoutOffsetY = st.bannerHeight + kSetupBannerGapBelow;
    }
    return st;
}

inline int outputComboIndexToDeviceIndex(int comboIndex, bool hasPlaceholder, size_t outputCount) {
    if (comboIndex < 0) return -1;
    if (hasPlaceholder) {
        if (comboIndex == 0) return -1;
        int devIdx = comboIndex - 1;
        return (static_cast<size_t>(devIdx) < outputCount) ? devIdx : -1;
    }
    return (static_cast<size_t>(comboIndex) < outputCount) ? comboIndex : -1;
}

inline int deviceIndexToOutputComboIndex(int deviceIndex, bool hasPlaceholder) {
    if (hasPlaceholder) {
        return (deviceIndex >= 0) ? (deviceIndex + 1) : 0;
    }
    return deviceIndex;
}

inline int findVbCableOutputIndex(const std::vector<AudioDeviceInfo>& outputs) {
    for (size_t i = 0; i < outputs.size(); ++i) {
        if (containsInsensitive(outputs[i].name, L"cable input")) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

/**
 * Resolves output device selection during device hotplug auto-refresh or manual refresh:
 * - If VB-Cable newly appeared (wasVbCableFound == false && nowVbCableFound == true),
 *   auto-selects CABLE Input unless the user explicitly saved a different non-VB-Cable
 *   output device that is still present.
 * - Otherwise preserves currentOutputId if still present (never interrupts active audio).
 */
inline int resolveAutoRefreshOutputSelection(const std::vector<AudioDeviceInfo>& outputs,
                                             const std::wstring& currentOutputId,
                                             const std::wstring& savedConfigOutputId, bool wasVbCableFound,
                                             bool nowVbCableFound) {
    if (outputs.empty()) return -1;

    if (!wasVbCableFound && nowVbCableFound) {
        int vbIdx = findVbCableOutputIndex(outputs);
        if (vbIdx >= 0) {
            if (savedConfigOutputId.empty()) {
                return vbIdx;
            }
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

inline std::wstring formatDisconnectedDetail(ModePref mode, bool adbReachable, bool adbMissing, bool usbHardwarePresent,
                                             const std::wstring& firstOnlineSerial, const std::wstring& usbDiagState,
                                             bool watchAppMissing = false, bool watchAppInstalling = false,
                                             ResolvedLanguage lang = getActiveLanguage(),
                                             bool watchAppNeedsLaunch = false,
                                             bool usbTargetSelectionRequired = false) {
    if (mode == ModePref::Usb) {
        if (!adbReachable) {
            if (adbMissing) {
                if (usbHardwarePresent) {
                    return tr(StrId::DetailUsbDockNoAdb, lang);
                }
                return tr(StrId::DetailNoAdbPlatformTools, lang);
            }
            return tr(StrId::DetailStartingAdbService, lang);
        }
        if (usbTargetSelectionRequired) {
            return tr(StrId::DetailUsbMultiDeviceSelect, lang);
        }
        if (!firstOnlineSerial.empty()) {
            if (watchAppInstalling) {
                return std::wstring(tr(StrId::DetailUsbWatchInstallingPrefix, lang)) + firstOnlineSerial +
                       tr(StrId::DetailUsbWatchInstallingSuffix, lang);
            }
            if (watchAppNeedsLaunch) {
                return std::wstring(tr(StrId::DetailUsbIdentifiedPrefix, lang)) + firstOnlineSerial +
                       tr(StrId::DetailUsbIdentifiedNeedsLaunchSuffix, lang);
            }
            if (watchAppMissing) {
                return std::wstring(tr(StrId::DetailUsbIdentifiedPrefix, lang)) + firstOnlineSerial +
                       tr(StrId::DetailUsbIdentifiedWatchMissingSuffix, lang);
            }
            return std::wstring(tr(StrId::DetailUsbIdentifiedPrefix, lang)) + firstOnlineSerial +
                   tr(StrId::DetailUsbIdentifiedWaitingSuffix, lang);
        }
        if (!usbDiagState.empty()) {
            return usbDiagState;
        }
        return tr(StrId::DetailWaitingUsbDock, lang);
    }
    if (mode == ModePref::Wifi) {
        return tr(StrId::DetailSearchingWifi, lang);
    }
    if (mode == ModePref::WifiMic) {
        return tr(StrId::DetailSearchingWifiMicOnly, lang);
    }
    if (mode == ModePref::Bluetooth) {
        return tr(StrId::DetailWaitingBtSpp, lang);
    }

    // ModePref::Auto
    if (usbTargetSelectionRequired) {
        return tr(StrId::DetailUsbMultiDeviceSelectAuto, lang);
    }
    if (!firstOnlineSerial.empty()) {
        if (watchAppInstalling) {
            return std::wstring(tr(StrId::DetailUsbWatchInstallingPrefix, lang)) + firstOnlineSerial +
                   tr(StrId::DetailUsbWatchInstallingSuffix, lang);
        }
        if (watchAppNeedsLaunch) {
            return std::wstring(tr(StrId::DetailUsbIdentifiedPrefix, lang)) + firstOnlineSerial +
                   tr(StrId::DetailUsbIdentifiedNeedsLaunchAutoSuffix, lang);
        }
        if (watchAppMissing) {
            return std::wstring(tr(StrId::DetailUsbIdentifiedPrefix, lang)) + firstOnlineSerial +
                   tr(StrId::DetailUsbIdentifiedWatchMissingAutoSuffix, lang);
        }
        return std::wstring(tr(StrId::DetailUsbIdentifiedPrefix, lang)) + firstOnlineSerial +
               tr(StrId::DetailUsbIdentifiedAutoSuffix, lang);
    }
    if (!adbReachable && adbMissing && usbHardwarePresent) {
        return tr(StrId::DetailUsbDockNoAdbWifiHint, lang);
    }
    if (!usbDiagState.empty()) {
        return usbDiagState;
    }
    return tr(StrId::DetailAutoListening, lang);
}

inline std::wstring formatDisconnectedDetail(ModePref mode, bool adbReachable, bool adbMissing, bool usbHardwarePresent,
                                             const std::wstring& firstOnlineSerial, const std::wstring& usbDiagState,
                                             ResolvedLanguage lang) {
    return formatDisconnectedDetail(mode, adbReachable, adbMissing, usbHardwarePresent, firstOnlineSerial, usbDiagState,
                                    false, false, lang, false, false);
}

} // namespace nomi
