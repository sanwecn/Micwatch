#pragma once

#include "config.hpp"
#include "protocol.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace nomi {

constexpr int kSetupBannerHeaderHeight = 34;
constexpr int kSetupBannerRowHeight = 46;
constexpr int kSetupBannerBottomPad = 4;
constexpr int kSetupBannerGapBelow = 12;

inline const wchar_t* outputPausedPlaceholder(ResolvedLanguage lang = getActiveLanguage()) {
    return tr(StrId::OutputPausedPlaceholder, lang);
}

struct SetupBannerState {
    bool needVbCable = false;
    bool needVbRepair = false;
    bool needSoundSettings = false;
    bool needDefaultMicHint = false;
    VbCableHealthStatus vbCableHealth = VbCableHealthStatus::Healthy;
    bool needAdb = false;
    bool needWatchApp = false;
    bool needBtPairing = false;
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

inline bool modeRequiresBtPairing(ModePref mode) {
    return mode == ModePref::Bluetooth;
}

inline SetupBannerState computeSetupBannerState(ModePref mode, bool vbCableFound, bool adbMissing,
                                                bool collapsed = false,
                                                VbCableHealthStatus vbHealth = VbCableHealthStatus::Healthy,
                                                bool watchAppMissing = false, bool outputNotDefaultCapture = false,
                                                bool btPairingMissing = false) {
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
            if (outputNotDefaultCapture) {
                st.needDefaultMicHint = true;
                st.needSoundSettings = true;
            }
            break;
        case VbCableHealthStatus::MissingDriver:
        case VbCableHealthStatus::InputDisabled:
            break;
        }
    }
    st.needAdb = adbMissing && modeRequiresAdb(mode);
    st.needWatchApp = watchAppMissing && !adbMissing && modeRequiresAdb(mode);
    st.needBtPairing = btPairingMissing && modeRequiresBtPairing(mode);
    st.missingCount =
        (st.hasVbCableRow() ? 1 : 0) + (st.needAdb ? 1 : 0) + (st.needWatchApp ? 1 : 0) + (st.needBtPairing ? 1 : 0);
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
                                             bool btPairingMissing = false,
                                             ResolvedLanguage lang = getActiveLanguage()) {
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
        if (!firstOnlineSerial.empty()) {
            if (watchAppInstalling) {
                return std::wstring(tr(StrId::DetailUsbWatchInstallingPrefix, lang)) + firstOnlineSerial +
                       tr(StrId::DetailUsbWatchInstallingSuffix, lang);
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
        return tr(btPairingMissing ? StrId::DetailBtNoPairedWatch : StrId::DetailWaitingBtSpp, lang);
    }

    // ModePref::Auto
    if (!firstOnlineSerial.empty()) {
        if (watchAppInstalling) {
            return std::wstring(tr(StrId::DetailUsbWatchInstallingPrefix, lang)) + firstOnlineSerial +
                   tr(StrId::DetailUsbWatchInstallingSuffix, lang);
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
                                             bool watchAppMissing, bool watchAppInstalling, ResolvedLanguage lang) {
    return formatDisconnectedDetail(mode, adbReachable, adbMissing, usbHardwarePresent, firstOnlineSerial, usbDiagState,
                                    watchAppMissing, watchAppInstalling, false, lang);
}

inline std::wstring formatDisconnectedDetail(ModePref mode, bool adbReachable, bool adbMissing, bool usbHardwarePresent,
                                             const std::wstring& firstOnlineSerial, const std::wstring& usbDiagState,
                                             ResolvedLanguage lang) {
    return formatDisconnectedDetail(mode, adbReachable, adbMissing, usbHardwarePresent, firstOnlineSerial, usbDiagState,
                                    false, false, false, lang);
}

} // namespace nomi
