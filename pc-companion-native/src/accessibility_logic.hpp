#pragma once

#include "alert_policy.hpp"
#include "i18n.hpp"
#include "room_eq.hpp"
#include "setup_logic.hpp"
#include "ui_layout.hpp"
#include "ui_timer_policy.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace nomi {

inline void appendA11ySegment(std::wstring& out, const std::wstring& seg) {
    if (seg.empty()) return;
    if (!out.empty()) {
        out += L" | ";
    }
    out += seg;
}

inline void appendA11ySegment(std::wstring& out, const wchar_t* seg) {
    if (!seg || !*seg) return;
    if (!out.empty()) {
        out += L" | ";
    }
    out += seg;
}

inline bool hasNonFlatA11yRoomEqGains(const std::array<float, RoomEqBank::kNumBands>& gainsDb) {
    return std::any_of(gainsDb.begin(), gainsDb.end(), [](float g) { return std::fabs(g) > 0.05f; });
}

inline std::wstring buildStatusHeaderA11yText(const EngineStatus& st, const StatusFooterDisplay& footer,
                                              bool effectiveMuted, ResolvedLanguage lang = getActiveLanguage()) {
    std::wstring out;
    std::wstring title = st.transport;
    if (effectiveMuted) {
        title += tr(StrId::StatusMutedBadge, lang);
    }
    appendA11ySegment(out, title);

    if (st.connected) {
        wchar_t msBuf[32]{};
        std::swprintf(msBuf, sizeof(msBuf) / sizeof(msBuf[0]), L"%.1fms", st.bufferMs);
        appendA11ySegment(out, msBuf);

        if (isValidBatteryPercent(st.battery)) {
            wchar_t battBuf[32]{};
            std::swprintf(battBuf, sizeof(battBuf) / sizeof(battBuf[0]), tr(StrId::HeaderBattSlotFmt, lang),
                          st.battery);
            appendA11ySegment(out, battBuf);
        }

        if (st.dropouts > 0) {
            wchar_t dropBuf[64]{};
            std::swprintf(dropBuf, sizeof(dropBuf) / sizeof(dropBuf[0]), tr(StrId::HeaderDropSlotFmt, lang),
                          static_cast<unsigned>(st.dropouts));
            appendA11ySegment(out, dropBuf);
        } else {
            appendA11ySegment(out, st.detail);
        }
    } else {
        appendA11ySegment(out, st.detail);
    }

    appendA11ySegment(out, footer.text);
    return out;
}

inline std::wstring buildSetupBannerA11yText(const SetupBannerState& banner, const EngineStatus& st,
                                             ResolvedLanguage lang = getActiveLanguage()) {
    if (!banner.visible) return L"";

    std::wstring out;
    std::wstring header = tr(StrId::BannerTitle, lang);
    wchar_t countBuf[64]{};
    std::swprintf(countBuf, sizeof(countBuf) / sizeof(countBuf[0]), tr(StrId::BannerPendingCountFmt, lang),
                  banner.missingCount);
    header += countBuf;
    appendA11ySegment(out, header);

    if (banner.collapsed) {
        return out;
    }

    if (banner.hasVbCableRow()) {
        const wchar_t* prefix = tr(StrId::BannerVbVirtualMicTitle, lang);
        const wchar_t* highlight = tr(StrId::BannerVbCableMissing, lang);
        const wchar_t* suffix = L"";
        const wchar_t* subText = tr(StrId::BannerVbCableDesc, lang);
        switch (banner.vbCableHealth) {
        case VbCableHealthStatus::MissingDriver:
            prefix = tr(StrId::BannerVbCableTitle, lang);
            highlight = tr(StrId::BannerVbCableMissing, lang);
            suffix = tr(StrId::BannerVbCableRequired, lang);
            subText = tr(StrId::BannerVbCableDesc, lang);
            break;
        case VbCableHealthStatus::InputDisabled:
            highlight = tr(StrId::BannerVbInputDisabled, lang);
            subText = tr(StrId::BannerVbInputDisabledDesc, lang);
            break;
        case VbCableHealthStatus::InputMutedOrLowVolume:
            highlight = tr(StrId::BannerVbInputMuted, lang);
            subText = tr(StrId::BannerVbInputMutedDesc, lang);
            break;
        case VbCableHealthStatus::OutputDisabledOrMissing:
            highlight = tr(StrId::BannerVbOutputDisabled, lang);
            subText = tr(StrId::BannerVbOutputDisabledDesc, lang);
            break;
        case VbCableHealthStatus::OutputMutedOrLowVolume:
            highlight = tr(StrId::BannerVbOutputMuted, lang);
            subText = tr(StrId::BannerVbOutputMutedDesc, lang);
            break;
        case VbCableHealthStatus::Healthy:
            if (banner.needDefaultMicHint) {
                highlight = tr(StrId::BannerVbNotDefaultMic, lang);
                subText = tr(StrId::BannerVbNotDefaultMicDesc, lang);
            }
            break;
        }
        std::wstring row = std::wstring(prefix) + highlight + suffix;
        if (subText && *subText) {
            row += L" ";
            row += subText;
        }
        appendA11ySegment(out, row);
    }

    if (banner.needAdb) {
        std::wstring row = std::wstring(tr(StrId::BannerAdbTitle, lang)) + tr(StrId::BannerAdbMissing, lang) +
                           tr(StrId::BannerAdbUsbOnly, lang) + L" " +
                           tr(st.usbHardwarePresent ? StrId::BannerAdbDescDock : StrId::BannerAdbDescNoDock, lang);
        appendA11ySegment(out, row);
    }

    if (banner.needWatchApp) {
        const bool hasInstallErr = !st.watchAppInstalling && !st.watchAppInstallError.empty();
        const wchar_t* watchSub = st.watchAppInstalling ? tr(StrId::BannerWatchAppDescInstalling, lang)
                                                        : (hasInstallErr ? st.watchAppInstallError.c_str()
                                                                         : tr(StrId::BannerWatchAppDesc, lang));
        std::wstring row =
            std::wstring(tr(StrId::BannerWatchAppTitle, lang)) +
            tr(st.watchAppInstalling ? StrId::BannerWatchAppInstalling : StrId::BannerWatchAppMissing, lang) +
            tr(StrId::BannerWatchAppUsbOneClick, lang) + L" " + watchSub;
        appendA11ySegment(out, row);
    }

    if (banner.needBtPairing) {
        std::wstring row = std::wstring(tr(StrId::BannerBtPairingTitle, lang)) +
                           tr(StrId::BannerBtPairingMissing, lang) + L" " + tr(StrId::BannerBtPairingDesc, lang);
        appendA11ySegment(out, row);
    }

    return out;
}

inline std::wstring buildWifiMismatchA11yText(bool showWifiMismatch, ResolvedLanguage lang = getActiveLanguage()) {
    if (!showWifiMismatch) return L"";
    return tr(StrId::WifiMismatchBannerText, lang);
}

inline std::wstring buildSensorTelemetryA11yText(bool showPanel, const SensorPanelConfig& cfg,
                                                 const SensorLiveSnapshot& snap, const EngineStatus& st,
                                                 bool roomCalBusy, StrId roomCalStatusId, bool roomEqEnabled,
                                                 const std::array<float, RoomEqBank::kNumBands>& roomEqGainsDb,
                                                 ResolvedLanguage lang = getActiveLanguage()) {
    if (!showPanel) return L"";

    std::wstring out;
    if (cfg.showLight) {
        const SensorRowState lightState = resolveSensorRowState(st.connected, snap.lightValid, snap.capabilitiesKnown,
                                                                snap.lightSupported, snap.pausedOnWatch);
        std::wstring readout = tr(StrId::SensorWaiting, lang);
        if (lightState == SensorRowState::PausedOnWatch) {
            readout = tr(StrId::SensorPausedOnWatch, lang);
        } else if (lightState == SensorRowState::Unsupported) {
            readout = tr(StrId::SensorUnsupported, lang);
        } else if (lightState == SensorRowState::Live) {
            wchar_t buf[48]{};
            std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%u / %u lux", static_cast<unsigned>(snap.currentLux),
                          static_cast<unsigned>(snap.baselineLux));
            readout = buf;
        }
        appendA11ySegment(out, std::wstring(tr(StrId::SensorLblLight, lang)) + L": " + readout);
    }

    if (cfg.showBaro) {
        const SensorRowState baroState = resolveSensorRowState(st.connected, snap.baroValid, snap.capabilitiesKnown,
                                                               snap.baroSupported, snap.pausedOnWatch);
        std::wstring readout = tr(StrId::SensorWaiting, lang);
        if (baroState == SensorRowState::PausedOnWatch) {
            readout = tr(StrId::SensorPausedOnWatch, lang);
        } else if (baroState == SensorRowState::Unsupported) {
            readout = tr(StrId::SensorUnsupported, lang);
        } else if (baroState == SensorRowState::Live) {
            wchar_t buf[64]{};
            std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%+.1fPa %.1fhPa", snap.baroDeltaPa, snap.baroBaseHpa);
            readout = buf;
        }
        appendA11ySegment(out, std::wstring(tr(StrId::SensorLblBaro, lang)) + L": " + readout);
    }

    if (cfg.showRoomEq) {
        const bool usbReady = (st.activeTransport == ActiveTransport::Usb);
        const bool watchMuted = st.connected && st.muted;
        std::wstring statusHeadline;
        if (roomCalBusy) {
            statusHeadline = tr(StrId::RoomEqStatusCalibrating, lang);
        } else if (roomCalStatusId != StrId::Count) {
            statusHeadline = tr(roomCalStatusId, lang);
        } else if (!usbReady) {
            statusHeadline = tr(StrId::RoomEqHintUsbRequired, lang);
        } else if (watchMuted) {
            statusHeadline = tr(StrId::RoomEqErrWatchMuted, lang);
        } else if (roomEqEnabled && hasNonFlatA11yRoomEqGains(roomEqGainsDb)) {
            statusHeadline = tr(StrId::RoomEqStatusActive, lang);
        } else {
            statusHeadline = tr(StrId::RoomEqStatusIdleFlat, lang);
        }
        appendA11ySegment(out, std::wstring(tr(StrId::SensorLblRoomEq, lang)) + L": " + statusHeadline);
    }

    return out;
}

struct LiveRegionNotifyDecision {
    bool notifyStatusHeader = false;
    bool notifyWifiMismatch = false;
};

class LiveRegionAnnouncer {
public:
    static constexpr uint64_t kThrottleMs = 500ULL;

    void reset() {
        initialized_ = false;
        lastConnected_ = false;
        lastMuted_ = false;
        lastWifiMismatch_ = false;
        lastFooterTone_ = StatusFooterTone::Subtle;
        lastFooterText_.clear();
        lastHeaderNotifyMs_ = 0ULL;
        lastMismatchNotifyMs_ = 0ULL;
    }

    LiveRegionNotifyDecision evaluate(bool connected, bool effectiveMuted, bool showWifiMismatch,
                                      const StatusFooterDisplay& footer, uint64_t nowMs) {
        LiveRegionNotifyDecision decision;
        if (!initialized_) {
            initialized_ = true;
            lastConnected_ = connected;
            lastMuted_ = effectiveMuted;
            lastWifiMismatch_ = showWifiMismatch;
            lastFooterTone_ = footer.tone;
            lastFooterText_ = footer.text;
            return decision;
        }

        const bool connChanged = (connected != lastConnected_);
        const bool muteChanged = (effectiveMuted != lastMuted_);
        const bool mismatchAppeared = (showWifiMismatch && !lastWifiMismatch_);
        const bool footerAlertChanged = (footer.tone != StatusFooterTone::Subtle) &&
                                        (footer.tone != lastFooterTone_ || footer.text != lastFooterText_);

        lastConnected_ = connected;
        lastMuted_ = effectiveMuted;
        lastWifiMismatch_ = showWifiMismatch;
        lastFooterTone_ = footer.tone;
        lastFooterText_ = footer.text;

        if (connChanged || muteChanged) {
            decision.notifyStatusHeader = true;
            lastHeaderNotifyMs_ = nowMs;
        } else if (footerAlertChanged && (nowMs - lastHeaderNotifyMs_ >= kThrottleMs || lastHeaderNotifyMs_ == 0ULL)) {
            decision.notifyStatusHeader = true;
            lastHeaderNotifyMs_ = nowMs;
        }

        if (mismatchAppeared && (nowMs - lastMismatchNotifyMs_ >= kThrottleMs || lastMismatchNotifyMs_ == 0ULL)) {
            decision.notifyWifiMismatch = true;
            lastMismatchNotifyMs_ = nowMs;
        }

        return decision;
    }

private:
    bool initialized_ = false;
    bool lastConnected_ = false;
    bool lastMuted_ = false;
    bool lastWifiMismatch_ = false;
    StatusFooterTone lastFooterTone_ = StatusFooterTone::Subtle;
    std::wstring lastFooterText_;
    uint64_t lastHeaderNotifyMs_ = 0ULL;
    uint64_t lastMismatchNotifyMs_ = 0ULL;
};

enum class FocusedControlKind {
    Other,
    RoomEqCal,
    RoomEqCancel,
    RoomEqReset,
    NoiseLevel,
    OtherHiddenControl,
};

enum class FocusMigrationTarget {
    KeepCurrent,
    RoomEqCancel,
    RoomEqCal,
    ActiveModeRadio,
};

inline FocusMigrationTarget resolveFocusTargetOnLayoutHide(FocusedControlKind focusedKind, bool showRoomEq,
                                                           bool roomCalBusy, bool showNoiseLevel) {
    switch (focusedKind) {
    case FocusedControlKind::RoomEqCal:
        if (!showRoomEq) return FocusMigrationTarget::ActiveModeRadio;
        if (roomCalBusy) return FocusMigrationTarget::RoomEqCancel;
        return FocusMigrationTarget::KeepCurrent;
    case FocusedControlKind::RoomEqCancel:
        if (!showRoomEq) return FocusMigrationTarget::ActiveModeRadio;
        if (!roomCalBusy) return FocusMigrationTarget::RoomEqCal;
        return FocusMigrationTarget::KeepCurrent;
    case FocusedControlKind::RoomEqReset:
        return showRoomEq ? FocusMigrationTarget::KeepCurrent : FocusMigrationTarget::ActiveModeRadio;
    case FocusedControlKind::NoiseLevel:
        return showNoiseLevel ? FocusMigrationTarget::KeepCurrent : FocusMigrationTarget::ActiveModeRadio;
    case FocusedControlKind::OtherHiddenControl:
        return FocusMigrationTarget::ActiveModeRadio;
    case FocusedControlKind::Other:
        return FocusMigrationTarget::KeepCurrent;
    }
    return FocusMigrationTarget::KeepCurrent;
}

} // namespace nomi
