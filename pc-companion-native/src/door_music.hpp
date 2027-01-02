#pragma once

#include "i18n.hpp"
#include "transport_helpers.hpp"

#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nomi {

#define NOMI_DOOR_MUSIC_DEVICE_DIR "/sdcard/Android/data/com.nomi.watchmic/files"
#define NOMI_DOOR_MUSIC_FILE_NAME "door-alert.audio"
#define NOMI_DOOR_MUSIC_DEVICE_PATH NOMI_DOOR_MUSIC_DEVICE_DIR "/" NOMI_DOOR_MUSIC_FILE_NAME

inline constexpr wchar_t kDoorMusicFilter[] = L"*.mp3;*.m4a;*.aac;*.wav;*.ogg;*.flac";
inline constexpr char kDoorMusicDeviceDir[] = NOMI_DOOR_MUSIC_DEVICE_DIR;
inline constexpr char kDoorMusicFileName[] = NOMI_DOOR_MUSIC_FILE_NAME;
inline constexpr char kDoorMusicDevicePath[] = NOMI_DOOR_MUSIC_DEVICE_PATH;
inline constexpr char kDoorMusicProbeAdbShellCmd[] =
    "shell:if [ -f " NOMI_DOOR_MUSIC_DEVICE_PATH " ]; then echo CUSTOM; else echo DEFAULT; fi";

#undef NOMI_DOOR_MUSIC_DEVICE_PATH
#undef NOMI_DOOR_MUSIC_FILE_NAME
#undef NOMI_DOOR_MUSIC_DEVICE_DIR

enum class DoorMusicPresence {
    Unknown = 0,
    Default,
    Custom,
};

enum class DoorMusicOp {
    Idle = 0,
    Uploading,
    Restoring,
};

struct DoorMusicProbeSnapshot {
    DoorMusicPresence presence = DoorMusicPresence::Unknown;
    uint64_t connectionEpoch = 0;
};

struct DoorMusicDeviceRecord {
    DoorMusicPresence presence = DoorMusicPresence::Unknown;
    std::wstring customFileName;
    uint64_t connectionEpoch = 0;
};

enum class WatchAlertEnqueueResult {
    Queued = 0,
    NotConnected,
    QueueRejected,
};

struct WatchLabTrayGate {
    std::string usbTargetSerial;
    bool hasUsbTarget = false;
    bool hasMultipleUsbWatches = false;
    bool canUploadOrReset = false;
    bool canDryRun = false;
    bool canTestAlert = false;
};

inline bool validDoorMusicFile(const std::wstring& path, uint64_t bytes) {
    if (!bytes || bytes > 20u * 1024u * 1024u || path.find(L'"') != std::wstring::npos) return false;
    const auto dot = path.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = path.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return ext == L".mp3" || ext == L".m4a" || ext == L".aac" || ext == L".wav" || ext == L".ogg" || ext == L".flac";
}

// Only fixed paths reach the device shell. Keep the previous sound until the push succeeds.
template <typename RunAdb> bool updateDoorMusic(const std::wstring& path, uint64_t bytes, RunAdb run) {
    const std::string_view dirUtf8(kDoorMusicDeviceDir);
    const std::string_view soundUtf8(kDoorMusicDevicePath);
    const std::wstring dir(dirUtf8.begin(), dirUtf8.end());
    const std::wstring sound(soundUtf8.begin(), soundUtf8.end());
    const std::wstring part = sound + L".part";
    if (path.empty()) return run(L"shell rm -f " + sound + L" " + part);
    if (!validDoorMusicFile(path, bytes) || !run(L"shell mkdir -p " + dir)) return false;
    if (run(L"push \"" + path + L"\" " + part) && run(L"shell test $(stat -c %s " + part + L") = " +
                                                      std::to_wstring(bytes) + L" && mv -f " + part + L" " + sound))
        return true;
    run(L"shell rm -f " + part);
    return false;
}

inline DoorMusicPresence parseDoorMusicProbeOutput(const std::string& output) {
    if (output.find("CUSTOM") != std::string::npos) return DoorMusicPresence::Custom;
    if (output.find("DEFAULT") != std::string::npos) return DoorMusicPresence::Default;
    return DoorMusicPresence::Unknown;
}

inline std::wstring extractDoorMusicDisplayName(const std::wstring& path, size_t maxChars = 32) {
    if (path.empty()) return {};
    const size_t sep = path.find_last_of(L"\\/");
    std::wstring name = (sep == std::wstring::npos) ? path : path.substr(sep + 1);
    if (maxChars >= 2 && name.size() > maxChars) {
        name.resize(maxChars - 1);
        name.push_back(L'\u2026');
    }
    return name;
}

class DoorMusicStateStore {
public:
    void recordUploadSuccess(const std::string& serial, const std::wstring& filePath, uint64_t connectionEpoch = 0) {
        if (serial.empty()) return;
        DoorMusicDeviceRecord& rec = records_[serial];
        rec.presence = DoorMusicPresence::Custom;
        rec.customFileName = extractDoorMusicDisplayName(filePath);
        if (connectionEpoch != 0) {
            rec.connectionEpoch = connectionEpoch;
        }
    }

    void recordResetSuccess(const std::string& serial, uint64_t connectionEpoch = 0) {
        if (serial.empty()) return;
        DoorMusicDeviceRecord& rec = records_[serial];
        rec.presence = DoorMusicPresence::Default;
        rec.customFileName.clear();
        if (connectionEpoch != 0) {
            rec.connectionEpoch = connectionEpoch;
        }
    }

    void recordProbeResult(const std::string& serial, DoorMusicPresence probed, uint64_t connectionEpoch = 0) {
        if (serial.empty()) return;
        DoorMusicDeviceRecord& rec = records_[serial];
        if (connectionEpoch != 0 && rec.connectionEpoch != 0 && rec.connectionEpoch != connectionEpoch) {
            rec.presence = DoorMusicPresence::Unknown;
            rec.customFileName.clear();
            rec.connectionEpoch = connectionEpoch;
        } else if (connectionEpoch != 0 && rec.connectionEpoch == 0) {
            rec.connectionEpoch = connectionEpoch;
        }
        if (probed == DoorMusicPresence::Unknown) return;
        if (probed == DoorMusicPresence::Default) {
            rec.presence = DoorMusicPresence::Default;
            rec.customFileName.clear();
        } else {
            rec.presence = DoorMusicPresence::Custom;
        }
    }

    void invalidateSerial(const std::string& serial) {
        if (serial.empty()) return;
        records_.erase(serial);
    }

    void invalidateDisconnectedSerials(const std::vector<UsbDeviceInfo>& onlineDevices) {
        for (auto it = records_.begin(); it != records_.end();) {
            const bool stillOnline = std::any_of(onlineDevices.begin(), onlineDevices.end(),
                                                 [&](const UsbDeviceInfo& d) { return d.serial == it->first; });
            if (!stillOnline) {
                it = records_.erase(it);
            } else {
                ++it;
            }
        }
    }

    DoorMusicDeviceRecord lookup(const std::string& serial) const {
        if (serial.empty()) return {};
        const auto it = records_.find(serial);
        return (it != records_.end()) ? it->second : DoorMusicDeviceRecord{};
    }

private:
    std::unordered_map<std::string, DoorMusicDeviceRecord> records_;
};

inline std::wstring formatDoorDryRunDiagDetail(const std::wstring& deltaStr, WatchAlertEnqueueResult res) {
    if (res == WatchAlertEnqueueResult::Queued) {
        return L"delta=" + deltaStr + L" action_suppressed=1 queued=1";
    }
    if (res == WatchAlertEnqueueResult::NotConnected) {
        return L"delta=" + deltaStr + L" queued=0 reason=not_connected";
    }
    return L"delta=" + deltaStr + L" queued=0 reason=queue_rejected";
}

inline StrId doorDryRunFailureBalloonStrId(WatchAlertEnqueueResult res) {
    if (res == WatchAlertEnqueueResult::NotConnected) {
        return StrId::BalloonDoorDryRunNotConnected;
    }
    if (res == WatchAlertEnqueueResult::QueueRejected) {
        return StrId::BalloonDoorDryRunQueueBusy;
    }
    return StrId::BalloonDoorDryRunBodyFmt;
}

inline WatchLabTrayGate computeWatchLabTrayGate(const std::vector<UsbDeviceInfo>& usbDevices,
                                                const std::string& savedUsbSerial, bool connected, bool doorMusicBusy) {
    WatchLabTrayGate gate;
    gate.usbTargetSerial = resolveApkInstallTarget(usbDevices, savedUsbSerial);
    gate.hasUsbTarget = !gate.usbTargetSerial.empty();
    const auto watchCount =
        std::count_if(usbDevices.begin(), usbDevices.end(), [](const UsbDeviceInfo& d) { return d.isWatch; });
    gate.hasMultipleUsbWatches = (watchCount > 1);
    gate.canUploadOrReset = gate.hasUsbTarget && !doorMusicBusy;
    gate.canDryRun = connected;
    gate.canTestAlert = connected;
    return gate;
}

inline std::wstring formatDoorMusicStatusMenuLabel(const WatchLabTrayGate& gate, DoorMusicOp op,
                                                   const DoorMusicDeviceRecord& record,
                                                   ResolvedLanguage lang = getActiveLanguage()) {
    if (op == DoorMusicOp::Uploading) {
        return tr(StrId::DoorMusicStatusUploading, lang);
    }
    if (op == DoorMusicOp::Restoring) {
        return tr(StrId::DoorMusicStatusRestoring, lang);
    }
    if (!gate.hasUsbTarget) {
        return tr(gate.hasMultipleUsbWatches ? StrId::DoorMusicStatusSelectUsbWatch : StrId::DoorMusicStatusUsbRequired,
                  lang);
    }
    if (record.presence == DoorMusicPresence::Default) {
        return tr(StrId::DoorMusicStatusDefault, lang);
    }
    if (record.presence == DoorMusicPresence::Custom) {
        if (record.customFileName.empty()) {
            return tr(StrId::DoorMusicStatusCustom, lang);
        }
        std::wstring fmt = tr(StrId::DoorMusicStatusCustomNamedFmt, lang);
        const size_t pos = fmt.find(L"%ls");
        if (pos != std::wstring::npos) {
            fmt.replace(pos, 3, record.customFileName);
            return fmt;
        }
        return fmt;
    }
    return tr(StrId::DoorMusicStatusUnknown, lang);
}

} // namespace nomi
