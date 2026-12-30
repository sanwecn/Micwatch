#pragma once

#include "adb_path.hpp"
#include "config.hpp"
#include "diagnostics.hpp"
#include "protocol.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <deque>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace nomi {

constexpr const char* kTelemetryDataSource = "micwatch-telemetry";
constexpr const char* kTelemetrySchemaName = "micwatch.telemetry.snapshot.v1";
constexpr const char* kTelemetryDescription =
    "Micwatch rolling operational telemetry snapshot (Wear OS watch + Windows PC companion, PII-free)";
constexpr const char* kDefaultStitchWorkspaceId = "99e359e4-4724-4360-bb4c-0edc1726944e";

inline const char* activeTransportTelemetryName(ActiveTransport t) {
    switch (t) {
    case ActiveTransport::None:
        return "none";
    case ActiveTransport::Usb:
        return "usb";
    case ActiveTransport::WifiDuplex:
        return "wifi_duplex";
    case ActiveTransport::WifiMic:
        return "wifi_mic";
    case ActiveTransport::Bluetooth:
        return "bluetooth";
    }
    return "none";
}

inline const char* modePrefTelemetryName(ModePref mode) {
    switch (mode) {
    case ModePref::Auto:
        return "auto";
    case ModePref::Usb:
        return "usb";
    case ModePref::Wifi:
        return "wifi";
    case ModePref::WifiMic:
        return "wifi_mic";
    case ModePref::Bluetooth:
        return "bluetooth";
    }
    return "auto";
}

inline const char* bufferPresetTelemetryName(BufferPreset preset) {
    switch (preset) {
    case BufferPreset::Low:
        return "low";
    case BufferPreset::Balanced:
        return "balanced";
    case BufferPreset::Stable:
        return "stable";
    }
    return "balanced";
}

inline const char* noiseSuppressionTelemetryName(NoiseSuppressionMode mode) {
    switch (mode) {
    case NoiseSuppressionMode::Off:
        return "off";
    case NoiseSuppressionMode::Rnnoise:
        return "rnnoise";
    case NoiseSuppressionMode::LegacyGate:
        return "legacy_gate";
    }
    return "off";
}

inline const char* watchModeTelemetryName(uint8_t modeCode) {
    switch (modeCode) {
    case 1:
        return "usb";
    case 2:
        return "wifi";
    case 3:
        return "wifi_mic";
    case 4:
        return "bluetooth";
    default:
        return "none";
    }
}

inline const char* watchBridgeErrorName(uint8_t ordinal) {
    switch (ordinal) {
    case 0:
        return "MIC_PERMISSION_DENIED";
    case 1:
        return "BLUETOOTH_UNAVAILABLE";
    case 2:
        return "BLUETOOTH_DISABLED";
    case 3:
        return "AUDIO_INIT_FAILED";
    case 4:
        return "NETWORK_BIND_FAILED";
    default:
        return "NONE";
    }
}

inline std::string escapeJsonString(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char c : input) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20) {
                char buf[8]{};
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

inline std::string sanitizeTelemetryCode(const std::wstring& raw) {
    std::string out;
    out.reserve(std::min<size_t>(raw.size(), 64u));
    for (wchar_t ch : raw) {
        if (out.size() >= 64u) break;
        if ((ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9') || ch == L'_' ||
            ch == L'-' || ch == L'.' || ch == L':') {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

inline std::string formatUtcTimestampNow() {
    using namespace std::chrono;
    auto now = system_clock::now();
    std::time_t tt = system_clock::to_time_t(now);
    std::tm tmUtc{};
#ifdef _WIN32
    gmtime_s(&tmUtc, &tt);
#else
    gmtime_r(&tt, &tmUtc);
#endif
    char buf[80]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ", tmUtc.tm_year + 1900, tmUtc.tm_mon + 1,
                  tmUtc.tm_mday, tmUtc.tm_hour, tmUtc.tm_min, tmUtc.tm_sec);
    return std::string(buf);
}

inline std::string formatFixed1(float value) {
    if (!std::isfinite(value)) value = 0.0f;
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(std::clamp(value, -1e9f, 1e9f)));
    return std::string(buf);
}

/**
 * Privacy-safe session telemetry record (watch + PC companion).
 * Never contains audio samples, IPs, MAC addresses, USB serials, or host paths.
 */
struct TelemetrySessionSummary {
    std::string endedAtUtc;
    ActiveTransport transport = ActiveTransport::None;
    ModePref modePref = ModePref::Auto;
    BufferPreset bufferPreset = BufferPreset::Balanced;
    uint32_t durationSec = 0;
    bool expectedDisconnect = true;
    bool liveSnapshot = false;
    float bufferMsAvg = 0.0f;
    float bufferMsMax = 0.0f;
    uint32_t overflowDrops = 0;
    uint32_t underruns = 0;
    uint32_t dropouts = 0;
    int batteryStart = -1;
    int batteryEnd = -1;
    NoiseSuppressionMode noiseSuppression = NoiseSuppressionMode::Off;
    bool noiseGate = false;
    bool echoInterlock = true;
    bool presenceWakeEnabled = true;
    uint32_t presenceWakeSignals = 0;
    uint32_t presenceDisplayWakes = 0;
    bool vbcableFound = false;
    bool adbReachable = false;
    bool watchTelemetryReceived = false;
    WatchTelemetrySnapshot watch{};
    std::map<std::string, uint32_t> pcErrorCounts;
};

inline std::string serializeSessionSummaryJson(const TelemetrySessionSummary& s) {
    std::string out;
    out.reserve(512);
    out += "{";
    out += "\"endedAtUtc\":\"" + escapeJsonString(s.endedAtUtc) + "\",";
    out += "\"transport\":\"" + std::string(activeTransportTelemetryName(s.transport)) + "\",";
    out += "\"modePref\":\"" + std::string(modePrefTelemetryName(s.modePref)) + "\",";
    out += "\"bufferPreset\":\"" + std::string(bufferPresetTelemetryName(s.bufferPreset)) + "\",";
    out += "\"durationSec\":" + std::to_string(s.durationSec) + ",";
    out += "\"expectedDisconnect\":" + std::string(s.expectedDisconnect ? "true" : "false") + ",";
    out += "\"liveSnapshot\":" + std::string(s.liveSnapshot ? "true" : "false") + ",";
    out += "\"pc\":{";
    out += "\"bufferMsAvg\":" + formatFixed1(s.bufferMsAvg) + ",";
    out += "\"bufferMsMax\":" + formatFixed1(s.bufferMsMax) + ",";
    out += "\"overflowDrops\":" + std::to_string(s.overflowDrops) + ",";
    out += "\"underruns\":" + std::to_string(s.underruns) + ",";
    out += "\"dropouts\":" + std::to_string(s.dropouts) + ",";
    out += "\"batteryStart\":" + std::to_string(s.batteryStart) + ",";
    out += "\"batteryEnd\":" + std::to_string(s.batteryEnd) + ",";
    out += "\"noiseSuppression\":\"" + std::string(noiseSuppressionTelemetryName(s.noiseSuppression)) + "\",";
    out += "\"noiseGate\":" + std::string(s.noiseGate ? "true" : "false") + ",";
    out += "\"echoInterlock\":" + std::string(s.echoInterlock ? "true" : "false") + ",";
    out += "\"presenceWakeEnabled\":" + std::string(s.presenceWakeEnabled ? "true" : "false") + ",";
    out += "\"presenceWakeSignals\":" + std::to_string(s.presenceWakeSignals) + ",";
    out += "\"presenceDisplayWakes\":" + std::to_string(s.presenceDisplayWakes) + ",";
    out += "\"vbcableFound\":" + std::string(s.vbcableFound ? "true" : "false") + ",";
    out += "\"adbReachable\":" + std::string(s.adbReachable ? "true" : "false");
    out += "},";
    out += "\"watch\":{";
    out += "\"received\":" + std::string(s.watchTelemetryReceived ? "true" : "false");
    if (s.watchTelemetryReceived) {
        out += ",\"version\":" + std::to_string(s.watch.version);
        out += ",\"mode\":\"" + std::string(watchModeTelemetryName(s.watch.modeCode)) + "\"";
        out += ",\"muted\":" + std::string((s.watch.flags & TELEMETRY_FLAG_MUTED) != 0 ? "true" : "false");
        out += ",\"duplex\":" + std::string((s.watch.flags & TELEMETRY_FLAG_DUPLEX) != 0 ? "true" : "false");
        out += ",\"lowLatencyTrack\":" +
               std::string((s.watch.flags & TELEMETRY_FLAG_LOW_LATENCY_TRACK) != 0 ? "true" : "false");
        out += ",\"echoSuppressed\":" +
               std::string((s.watch.flags & TELEMETRY_FLAG_ECHO_SUPPRESSED) != 0 ? "true" : "false");
        out += ",\"presenceLightActive\":" +
               std::string((s.watch.flags & TELEMETRY_FLAG_PRESENCE_LIGHT_ACTIVE) != 0 ? "true" : "false");
        out += ",\"batteryPct\":" + std::to_string(s.watch.batteryPct);
        out += ",\"batteryDropPct\":" + std::to_string(s.watch.batteryDropPct);
        out += ",\"sampleRateHz\":" + std::to_string(s.watch.sampleRateHz);
        out += ",\"sessionDurationSec\":" + std::to_string(s.watch.sessionDurationSec);
        out += ",\"audioReadErrors\":" + std::to_string(s.watch.audioReadErrors);
        out += ",\"audioTrackUnderruns\":" + std::to_string(s.watch.audioTrackUnderruns);
        out += ",\"dtxPermille\":" + std::to_string(s.watch.dtxPermille);
        out += ",\"wifiRehandshakes\":" + std::to_string(s.watch.wifiRehandshakes);
        out += ",\"bridgeErrorCount\":" + std::to_string(s.watch.bridgeErrorCount);
        out += ",\"lastBridgeError\":\"" + std::string(watchBridgeErrorName(s.watch.lastBridgeErrorOrdinal)) + "\"";
        out += ",\"micGain\":" + formatFixed1(static_cast<float>(s.watch.micGainDeci) / 10.0f);
        out += ",\"appVersionCode\":" + std::to_string(s.watch.watchVersionCode);
    }
    out += "},";
    out += "\"errorCounts\":{";
    bool firstErr = true;
    for (const auto& kv : s.pcErrorCounts) {
        if (kv.first.empty() || kv.second == 0) continue;
        if (!firstErr) out += ",";
        firstErr = false;
        out += "\"" + escapeJsonString(kv.first) + "\":" + std::to_string(kv.second);
    }
    out += "}}";
    return out;
}

/**
 * Aggregates privacy-safe rolling telemetry snapshots for Stitch Loop context upload.
 */
class TelemetryStore {
public:
    static constexpr size_t kMaxRecentSessions = 20;

    void recordSession(const TelemetrySessionSummary& raw) {
        std::lock_guard<std::mutex> lk(mtx_);
        TelemetrySessionSummary s = raw;
        if (s.endedAtUtc.empty()) {
            s.endedAtUtc = formatUtcTimestampNow();
        }
        latest_ = s;
        hasLatest_ = true;

        if (!s.liveSnapshot) {
            ++totalSessions_;
            if (!s.expectedDisconnect) {
                ++unexpectedDisconnects_;
            }
            ++transportCounts_[activeTransportTelemetryName(s.transport)];
            totalDropouts_ += s.dropouts;
            totalAudioTrackUnderruns_ += s.watchTelemetryReceived ? s.watch.audioTrackUnderruns : 0u;
            totalWatchAudioReadErrors_ += s.watchTelemetryReceived ? s.watch.audioReadErrors : 0u;
            totalPresenceWakeSignals_ += s.presenceWakeSignals;
            totalPresenceDisplayWakes_ += s.presenceDisplayWakes;
            for (const auto& kv : s.pcErrorCounts) {
                if (!kv.first.empty() && kv.second > 0) {
                    errorCodeCounts_[kv.first] += kv.second;
                }
            }
            recentSessions_.push_back(s);
            while (recentSessions_.size() > kMaxRecentSessions) {
                recentSessions_.pop_front();
            }
        }
    }

    bool hasData() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return hasLatest_;
    }

    std::string buildStitchContextPayloadJson(const std::string& updatedAtUtc = "") const {
        std::lock_guard<std::mutex> lk(mtx_);
        std::string ts = updatedAtUtc.empty() ? formatUtcTimestampNow() : updatedAtUtc;

        std::string out;
        out.reserve(4096);
        out += "{";
        out += "\"dataSource\":\"" + std::string(kTelemetryDataSource) + "\",";
        out += "\"description\":\"" + std::string(kTelemetryDescription) + "\",";
        out += "\"schema\":\"" + std::string(kTelemetrySchemaName) + "\",";
        out += "\"annotations\":{\"app\":\"micwatch\",\"platform\":\"wearos-windows\",\"stream\":\"audio-bridge\"},";
        out += "\"data\":{";
        out += "\"schemaVersion\":1,";
        out += "\"updatedAtUtc\":\"" + escapeJsonString(ts) + "\",";
        out += "\"totals\":{";
        out += "\"sessions\":" + std::to_string(totalSessions_) + ",";
        out += "\"unexpectedDisconnects\":" + std::to_string(unexpectedDisconnects_) + ",";
        out += "\"pcDropouts\":" + std::to_string(totalDropouts_) + ",";
        out += "\"watchAudioReadErrors\":" + std::to_string(totalWatchAudioReadErrors_) + ",";
        out += "\"watchAudioTrackUnderruns\":" + std::to_string(totalAudioTrackUnderruns_) + ",";
        out += "\"presenceWakeSignals\":" + std::to_string(totalPresenceWakeSignals_) + ",";
        out += "\"presenceDisplayWakes\":" + std::to_string(totalPresenceDisplayWakes_) + ",";
        out += "\"sessionsByTransport\":{";
        bool firstTr = true;
        for (const auto& kv : transportCounts_) {
            if (!firstTr) out += ",";
            firstTr = false;
            out += "\"" + escapeJsonString(kv.first) + "\":" + std::to_string(kv.second);
        }
        out += "}},";
        out += "\"errorCodeCounts\":{";
        bool firstErr = true;
        for (const auto& kv : errorCodeCounts_) {
            if (!firstErr) out += ",";
            firstErr = false;
            out += "\"" + escapeJsonString(kv.first) + "\":" + std::to_string(kv.second);
        }
        out += "},";
        if (hasLatest_) {
            out += "\"latestSession\":" + serializeSessionSummaryJson(latest_) + ",";
        } else {
            out += "\"latestSession\":null,";
        }
        out += "\"recentSessions\":[";
        for (size_t i = 0; i < recentSessions_.size(); ++i) {
            if (i > 0) out += ",";
            out += serializeSessionSummaryJson(recentSessions_[i]);
        }
        out += "]}}";
        return out;
    }

private:
    mutable std::mutex mtx_;
    uint64_t totalSessions_ = 0;
    uint64_t unexpectedDisconnects_ = 0;
    uint64_t totalDropouts_ = 0;
    uint64_t totalWatchAudioReadErrors_ = 0;
    uint64_t totalAudioTrackUnderruns_ = 0;
    uint64_t totalPresenceWakeSignals_ = 0;
    uint64_t totalPresenceDisplayWakes_ = 0;
    std::map<std::string, uint64_t> transportCounts_;
    std::map<std::string, uint64_t> errorCodeCounts_;
    bool hasLatest_ = false;
    TelemetrySessionSummary latest_;
    std::deque<TelemetrySessionSummary> recentSessions_;
};

/**
 * Extracts the context ID from a Stitch CLI JSON response.
 * Supports {"data":{"id":"..."}} or {"id":"..."} or {"name":"workspaces/.../contexts/<id>"}.
 */
inline std::string extractStitchContextIdFromJson(const std::string& json) {
    auto extractStringField = [&](const char* key) -> std::string {
        std::string needle = std::string("\"") + key + "\"";
        size_t pos = 0;
        while ((pos = json.find(needle, pos)) != std::string::npos) {
            pos += needle.size();
            while (pos < json.size() &&
                   (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n'))
                ++pos;
            if (pos >= json.size() || json[pos] != ':') continue;
            ++pos;
            while (pos < json.size() &&
                   (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n'))
                ++pos;
            if (pos >= json.size() || json[pos] != '"') continue;
            ++pos;
            std::string val;
            while (pos < json.size() && json[pos] != '"') {
                if (json[pos] == '\\' && pos + 1 < json.size()) {
                    ++pos;
                }
                val.push_back(json[pos++]);
            }
            if (!val.empty()) {
                return val;
            }
        }
        return "";
    };

    std::string id = extractStringField("id");
    if (!id.empty()) {
        return id;
    }
    std::string name = extractStringField("name");
    const std::string marker = "/contexts/";
    size_t idx = name.rfind(marker);
    if (idx != std::string::npos) {
        return name.substr(idx + marker.size());
    }
    return "";
}

/**
 * Quotes a single command-line argument using standard Windows CommandLineToArgvW rules.
 */
inline std::wstring quoteWindowsCommandArg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out;
    out.push_back(L'"');
    for (auto it = arg.begin();; ++it) {
        size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == arg.end()) {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (*it == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(*it);
        }
    }
    out.push_back(L'"');
    return out;
}

inline std::wstring buildWindowsCommandLine(const std::vector<std::wstring>& args) {
    std::wstring cmd;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) cmd.push_back(L' ');
        cmd += quoteWindowsCommandArg(args[i]);
    }
    return cmd;
}

inline std::map<std::string, uint32_t> aggregateDiagErrorCodes(const std::vector<DiagEvent>& events,
                                                               uint64_t sinceSeq) {
    std::map<std::string, uint32_t> counts;
    for (const auto& ev : events) {
        if (ev.seq <= sinceSeq) continue;
        if (ev.severity == DiagSeverity::Info) continue;
        std::string sub = sanitizeTelemetryCode(ev.subsystem);
        std::string code = sanitizeTelemetryCode(ev.code);
        if (code.empty()) continue;
        std::string key = sub.empty() ? code : (sub + ":" + code);
        counts[key] += std::max<uint32_t>(1u, ev.repeatCount);
    }
    return counts;
}

/**
 * Deterministic scheduling policy for periodic telemetry uploads.
 * - While disabled: zero periodic wakeups (msUntilNextTick == 0).
 * - While enabled: checks every 30 minutes; skips upload when idle (not dirty and no live session).
 * - Failed uploads retain dirty=true so data retries on the next cycle.
 * - Manual uploads clear dirty and push out the next periodic tick by a full interval.
 */
struct TelemetryUploadPolicy {
    static constexpr uint64_t kDefaultIntervalMs = 30ULL * 60ULL * 1000ULL; // 30 minutes

    uint64_t intervalMs = kDefaultIntervalMs;
    bool enabled = false;
    bool dirty = false;
    uint64_t nextScheduledMs = 0;

    void setEnabled(bool en, uint64_t nowMs) {
        if (enabled == en) return;
        enabled = en;
        nextScheduledMs = en ? (nowMs + intervalMs) : 0ULL;
    }

    void markDirty() { dirty = true; }

    bool isPeriodicDue(uint64_t nowMs) const { return enabled && nextScheduledMs != 0ULL && nowMs >= nextScheduledMs; }

    bool shouldPeriodicUpload(uint64_t nowMs, bool liveActive) const {
        return isPeriodicDue(nowMs) && (dirty || liveActive);
    }

    void onPeriodicTickHandled(uint64_t nowMs, bool uploaded) {
        if (!enabled) {
            nextScheduledMs = 0ULL;
            return;
        }
        if (uploaded) {
            dirty = false;
        }
        nextScheduledMs = nowMs + intervalMs;
    }

    void onManualUploadSucceeded(uint64_t nowMs) {
        dirty = false;
        if (enabled) {
            nextScheduledMs = nowMs + intervalMs;
        }
    }

    uint64_t msUntilNextTick(uint64_t nowMs) const {
        if (!enabled || nextScheduledMs == 0ULL) return 0ULL;
        return (nowMs >= nextScheduledMs) ? 0ULL : (nextScheduledMs - nowMs);
    }
};

struct StitchCliLocation {
    std::wstring nodeExe;
    std::wstring stitchJs;

    bool valid() const { return !nodeExe.empty() && !stitchJs.empty(); }
};

struct StitchCliSearchEnv {
    std::wstring programFiles;
    std::wstring appData;
    std::wstring localAppData;
    std::wstring pathEnv;
    std::wstring appDir;
    std::vector<std::wstring> hermesNodeDirs;
};

/**
 * Returns true if candidatePath resolves to directoryPath itself or any descendant inside it
 * (case-insensitive ASCII comparison with path-separator boundary enforcement).
 * Bare drive roots (e.g. "C:\") are ignored as directoryPath so launching from a drive root
 * does not block unrelated trusted installation roots on the same drive.
 */
inline bool isPathInsideDirectory(std::wstring_view candidatePath, std::wstring_view directoryPath) {
    const std::wstring normCandidate = normalizePathEntry(candidatePath);
    const std::wstring normDir = normalizePathEntry(directoryPath);
    if (normCandidate.empty() || normDir.size() <= 3) {
        return false;
    }
    if (normCandidate.size() < normDir.size()) {
        return false;
    }
    if (!detail::equalsIgnoreCaseAscii(std::wstring_view(normCandidate).substr(0, normDir.size()), normDir)) {
        return false;
    }
    return normCandidate.size() == normDir.size() || normCandidate[normDir.size()] == L'\\';
}

/**
 * Validates that a candidate executable/script file path for Stitch CLI resides in a trusted
 * directory (absolute drive-qualified path with >= 2 directory levels below the drive root,
 * no relative/UNC/device/traversal components) and does not reside inside appDir.
 */
inline bool isTrustedStitchCandidatePath(std::wstring_view candidatePath, std::wstring_view appDir = {}) {
    const std::wstring norm = normalizePathEntry(candidatePath);
    if (norm.empty()) {
        return false;
    }
    const size_t slash = norm.find_last_of(L'\\');
    if (slash == std::wstring::npos || slash + 1 >= norm.size()) {
        return false;
    }
    const std::wstring_view fileName = std::wstring_view(norm).substr(slash + 1);
    if (fileName.empty() || fileName == L"." || fileName == L"..") {
        return false;
    }
    const std::wstring_view parentDir = (slash == 2 && norm[1] == L':') ? std::wstring_view(norm).substr(0, 3)
                                                                        : std::wstring_view(norm).substr(0, slash);
    if (!isTrustedAdbPathDirectory(parentDir)) {
        return false;
    }
    if (!appDir.empty() && isPathInsideDirectory(norm, appDir)) {
        return false;
    }
    return true;
}

/**
 * Extracts trusted, deduplicated PATH directories suitable for Stitch CLI lookup, excluding
 * untrusted entries and any directory inside the application load directory.
 */
inline std::vector<std::wstring> extractTrustedStitchPathDirectories(std::wstring_view pathEnv,
                                                                     std::wstring_view appDir = {}) {
    std::vector<std::wstring> trusted = extractTrustedPathDirectories(pathEnv);
    if (appDir.empty()) {
        return trusted;
    }
    std::vector<std::wstring> filtered;
    filtered.reserve(trusted.size());
    std::copy_if(trusted.begin(), trusted.end(), std::back_inserter(filtered),
                 [appDir](const std::wstring& dir) { return !isPathInsideDirectory(dir, appDir); });
    return filtered;
}

/**
 * Portable Stitch CLI candidate selector:
 * 1. Checks explicit trusted installation roots first (%ProgramFiles%\nodejs,
 *    %LOCALAPPDATA%\hermes\tools\node-*, paired with %APPDATA%\npm or local node_modules).
 * 2. Falls back to trusted PATH directories filtered via extractTrustedPathDirectories,
 *    never searching the application load directory or current working directory.
 * 3. Canonicalizes every candidate via resolveExistingFile and rejects any candidate whose
 *    resolved path fails trusted-directory validation or lies inside env.appDir.
 */
template <typename ResolveExistingFileFn>
inline StitchCliLocation selectStitchCliLocation(const StitchCliSearchEnv& env,
                                                 ResolveExistingFileFn&& resolveExistingFile) {
    auto resolveTrustedFile = [&](const std::wstring& rawCandidate) -> std::wstring {
        if (!isTrustedStitchCandidatePath(rawCandidate, env.appDir)) {
            return {};
        }
        std::wstring resolved = resolveExistingFile(rawCandidate);
        if (resolved.empty() || !isTrustedStitchCandidatePath(resolved, env.appDir)) {
            return {};
        }
        return resolved;
    };

    auto tryPair = [&](const std::wstring& nodeCandidate, const std::wstring& jsCandidate) -> StitchCliLocation {
        std::wstring resolvedNode = resolveTrustedFile(nodeCandidate);
        if (resolvedNode.empty()) {
            return {};
        }
        std::wstring resolvedJs = resolveTrustedFile(jsCandidate);
        if (resolvedJs.empty()) {
            return {};
        }
        return {std::move(resolvedNode), std::move(resolvedJs)};
    };

    const std::wstring normAppData = normalizePathEntry(env.appData);
    const std::wstring appDataStitchJs =
        normAppData.empty() ? std::wstring() : (normAppData + L"\\npm\\node_modules\\@google\\stitch\\dist\\stitch.js");

    // 1. Check explicit trusted Node.js install roots before PATH
    const std::wstring normProgFiles = normalizePathEntry(env.programFiles);
    if (!normProgFiles.empty()) {
        const std::wstring pfNode = normProgFiles + L"\\nodejs\\node.exe";
        if (!appDataStitchJs.empty()) {
            if (auto loc = tryPair(pfNode, appDataStitchJs); loc.valid()) return loc;
        }
        if (auto loc = tryPair(pfNode, normProgFiles + L"\\nodejs\\node_modules\\@google\\stitch\\dist\\stitch.js");
            loc.valid()) {
            return loc;
        }
    }

    if (!env.hermesNodeDirs.empty()) {
        std::vector<std::wstring> sortedDirs;
        sortedDirs.reserve(env.hermesNodeDirs.size());
        std::transform(env.hermesNodeDirs.begin(), env.hermesNodeDirs.end(), std::back_inserter(sortedDirs),
                       [](const std::wstring& dir) { return normalizePathEntry(dir); });
        std::sort(sortedDirs.begin(), sortedDirs.end(), std::greater<std::wstring>());
        for (const auto& dir : sortedDirs) {
            if (dir.empty()) continue;
            const std::wstring hermesNode = dir + L"\\node.exe";
            if (auto loc = tryPair(hermesNode, dir + L"\\node_modules\\@google\\stitch\\dist\\stitch.js");
                loc.valid()) {
                return loc;
            }
            if (!appDataStitchJs.empty()) {
                if (auto loc = tryPair(hermesNode, appDataStitchJs); loc.valid()) return loc;
            }
        }
    }

    // 2. Fall back to trusted PATH directories (never CWD or application load directory)
    const std::vector<std::wstring> trustedPathDirs = extractTrustedStitchPathDirectories(env.pathEnv, env.appDir);
    std::wstring foundNode;
    for (const auto& dir : trustedPathDirs) {
        std::wstring resolved = resolveTrustedFile(dir + L"\\node.exe");
        if (!resolved.empty()) {
            foundNode = std::move(resolved);
            break;
        }
    }

    for (const auto& dir : trustedPathDirs) {
        if (resolveTrustedFile(dir + L"\\stitch.cmd").empty()) {
            continue;
        }
        const std::wstring js = dir + L"\\node_modules\\@google\\stitch\\dist\\stitch.js";
        if (auto loc = tryPair(dir + L"\\node.exe", js); loc.valid()) return loc;
        if (!foundNode.empty()) {
            if (auto loc = tryPair(foundNode, js); loc.valid()) return loc;
        }
    }

    if (!foundNode.empty() && !appDataStitchJs.empty()) {
        if (auto loc = tryPair(foundNode, appDataStitchJs); loc.valid()) return loc;
    }

    return {};
}

#ifdef _WIN32

inline std::wstring resolveCanonicalExistingFileWin32(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return L"";
    }
    DWORD reqLen = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (reqLen == 0) {
        return L"";
    }
    std::wstring full(reqLen, L'\0');
    DWORD written = GetFullPathNameW(path.c_str(), reqLen, full.data(), nullptr);
    if (written == 0 || written >= reqLen) {
        return L"";
    }
    full.resize(written);
    return full;
}

inline std::wstring getApplicationDirectoryWin32() {
    std::wstring buf(MAX_PATH, L'\0');
    while (true) {
        DWORD written = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (written == 0) {
            return L"";
        }
        if (written < buf.size()) {
            buf.resize(written);
            break;
        }
        if (buf.size() >= 32768u) {
            return L"";
        }
        buf.resize(buf.size() * 2u);
    }
    size_t slash = buf.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return L"";
    }
    if (slash == 2 && buf[1] == L':') {
        buf.resize(3);
    } else {
        buf.resize(slash);
    }
    return normalizePathEntry(buf);
}

inline std::wstring getEnvVarWin32(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return L"";
    std::wstring out(needed, L'\0');
    DWORD written = GetEnvironmentVariableW(name, out.data(), needed);
    if (written == 0 || written >= needed) return L"";
    out.resize(written);
    return out;
}

inline StitchCliLocation locateStitchCli() {
    StitchCliSearchEnv env;
    env.programFiles = getEnvVarWin32(L"ProgramFiles");
    env.appData = getEnvVarWin32(L"APPDATA");
    env.localAppData = getEnvVarWin32(L"LOCALAPPDATA");
    env.pathEnv = getEnvVarWin32(L"PATH");
    env.appDir = getApplicationDirectoryWin32();

    const std::wstring normLocalAppData = normalizePathEntry(env.localAppData);
    if (!normLocalAppData.empty() && isTrustedAdbPathDirectory(normLocalAppData)) {
        std::wstring searchDir = normLocalAppData + L"\\hermes\\tools\\node-*";
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileW(searchDir.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                    env.hermesNodeDirs.push_back(normLocalAppData + L"\\hermes\\tools\\" + fd.cFileName);
                }
            } while (FindNextFileW(hFind, &fd));
            FindClose(hFind);
        }
    }

    return selectStitchCliLocation(env, resolveCanonicalExistingFileWin32);
}

inline bool writeUtf8FileAtomic(const std::wstring& path, const std::string& utf8) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0) {
        CreateDirectoryW(path.substr(0, slash).c_str(), nullptr);
    }
    std::wstring tmpPath = path + L".tmp";
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t total = 0;
    bool ok = true;
    while (total < utf8.size()) {
        DWORD wr = 0;
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(utf8.size() - total, 65536u));
        if (!WriteFile(h, utf8.data() + total, chunk, &wr, nullptr) || wr == 0) {
            ok = false;
            break;
        }
        total += wr;
    }
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    if (!MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

inline void appendBoundedJsonlFile(const std::wstring& path, const std::string& line, size_t maxBytes = 131072u) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0) {
        CreateDirectoryW(path.substr(0, slash).c_str(), nullptr);
    }
    // Rotate when exceeding maxBytes so local telemetry never grows unbounded
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        uint64_t sz = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | static_cast<uint64_t>(fad.nFileSizeLow);
        if (sz >= maxBytes) {
            std::wstring prev = path + L".prev";
            MoveFileExW(path.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    }
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::string record = line + "\n";
    DWORD wr = 0;
    WriteFile(h, record.data(), static_cast<DWORD>(record.size()), &wr, nullptr);
    CloseHandle(h);
}

inline bool runHiddenProcessCaptureStdout(const std::vector<std::wstring>& args, DWORD timeoutMs, DWORD& exitCodeOut,
                                          std::string& stdoutOut) {
    exitCodeOut = static_cast<DWORD>(-1);
    stdoutOut.clear();
    if (args.empty()) return false;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hRead = nullptr;
    HANDLE hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
        return false;
    }
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    si.hStdInput = INVALID_HANDLE_VALUE;

    std::wstring cmdLine = buildWindowsCommandLine(args);
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    PROCESS_INFORMATION pi{};
    BOOL created = CreateProcessW(args[0].c_str(), cmdBuf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                  nullptr, &si, &pi);
    CloseHandle(hWrite);

    if (!created) {
        CloseHandle(hRead);
        return false;
    }

    // Drain stdout asynchronously on a small reader or loop with PeekNamedPipe + timeout
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    char buf[1024];
    bool exited = false;
    while (true) {
        DWORD avail = 0;
        if (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD rd = 0;
            DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(sizeof(buf)));
            if (ReadFile(hRead, buf, toRead, &rd, nullptr) && rd > 0 && stdoutOut.size() < 65536u) {
                stdoutOut.append(buf, rd);
            }
            continue;
        }
        DWORD waitRes = WaitForSingleObject(pi.hProcess, 40);
        if (waitRes == WAIT_OBJECT_0) {
            exited = true;
            // Drain any remaining buffered output
            while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                DWORD rd = 0;
                DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(sizeof(buf)));
                if (!ReadFile(hRead, buf, toRead, &rd, nullptr) || rd == 0) break;
                if (stdoutOut.size() < 65536u) stdoutOut.append(buf, rd);
            }
            break;
        }
        if (GetTickCount64() >= deadline) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 1000);
            break;
        }
    }

    if (exited) {
        GetExitCodeProcess(pi.hProcess, &exitCodeOut);
    }
    CloseHandle(hRead);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return exited;
}

/**
 * Dedicated low-priority background uploader that persists sanitized rolling telemetry snapshots
 * locally on session completion and pushes them to Stitch Loop every 30 minutes when opted in
 * (skipping idle windows with no new data, and supporting manual immediate push from tray).
 */
class StitchTelemetryUploader {
public:
    static constexpr uint64_t kPeriodicUploadIntervalMs = TelemetryUploadPolicy::kDefaultIntervalMs;

    struct UploadResult {
        bool savedLocally = false;
        bool uploaded = false;
        bool stitchFound = false;
        std::wstring localSnapshotPath;
        std::string contextId;
        std::wstring detail;
    };

    StitchTelemetryUploader() = default;
    ~StitchTelemetryUploader() { stop(); }

    void configure(const std::wstring& telemetryDir, bool enabled, const std::wstring& workspaceId,
                   const std::wstring& contextId, DiagRingBuffer* diag,
                   std::function<void(const std::wstring&)> onContextIdSaved,
                   std::function<void(const UploadResult&)> onManualUploadDone = nullptr,
                   std::function<TelemetrySessionSummary()> liveSnapshotProvider = nullptr) {
        std::lock_guard<std::mutex> lk(mtx_);
        telemetryDir_ = telemetryDir;
        policy_.intervalMs = kPeriodicUploadIntervalMs;
        policy_.setEnabled(enabled, GetTickCount64());
        workspaceId_ = workspaceId;
        contextId_ = contextId;
        diag_ = diag;
        onContextIdSaved_ = std::move(onContextIdSaved);
        onManualUploadDone_ = std::move(onManualUploadDone);
        liveSnapshotProvider_ = std::move(liveSnapshotProvider);
    }

    void setEnabled(bool enabled) {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            policy_.setEnabled(enabled, GetTickCount64());
        }
        cv_.notify_one();
    }

    void start() {
        std::lock_guard<std::mutex> lk(mtx_);
        if (running_) return;
        running_ = true;
        worker_ = std::thread(&StitchTelemetryUploader::workerLoop, this);
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (!running_) return;
            running_ = false;
        }
        cv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    void submitSession(const TelemetrySessionSummary& summary, bool forceUpload = false) {
        store_.recordSession(summary);
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (!running_) return;
            if (!policy_.enabled && !forceUpload) return;
            policy_.markDirty();
            pendingSessionLines_.push_back(serializeSessionSummaryJson(summary));
            pendingLocalSave_ = true;
            if (forceUpload) {
                pendingForce_ = true;
            }
        }
        cv_.notify_one();
    }

private:
    static std::wstring utf8ToWideSimple(const std::string& s) {
        if (s.empty()) return L"";
        int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        if (len <= 0) return L"";
        std::wstring out(static_cast<size_t>(len), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
        return out;
    }

    void workerLoop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        while (true) {
            bool force = false;
            bool needLocalSave = false;
            bool periodicDue = false;
            bool wasDirty = false;
            std::vector<std::string> sessionLines;
            std::wstring dir;
            std::wstring workspaceId;
            std::wstring contextId;
            DiagRingBuffer* diag = nullptr;
            std::function<void(const std::wstring&)> onContextIdSaved;
            std::function<void(const UploadResult&)> onManualDone;
            std::function<TelemetrySessionSummary()> liveProvider;

            {
                std::unique_lock<std::mutex> lk(mtx_);
                while (running_ && !pendingLocalSave_ && !pendingForce_) {
                    const uint64_t now = GetTickCount64();
                    if (policy_.isPeriodicDue(now)) {
                        break;
                    }
                    const uint64_t waitMs = policy_.msUntilNextTick(now);
                    if (waitMs == 0ULL) {
                        cv_.wait(lk);
                    } else {
                        cv_.wait_for(lk, std::chrono::milliseconds(waitMs));
                    }
                }
                if (!running_) break;

                const uint64_t now = GetTickCount64();
                force = pendingForce_;
                needLocalSave = pendingLocalSave_;
                periodicDue = policy_.isPeriodicDue(now);
                wasDirty = policy_.dirty;
                sessionLines.swap(pendingSessionLines_);
                pendingLocalSave_ = false;
                pendingForce_ = false;

                dir = telemetryDir_;
                workspaceId = workspaceId_;
                contextId = contextId_;
                diag = diag_;
                onContextIdSaved = onContextIdSaved_;
                onManualDone = onManualUploadDone_;
                liveProvider = liveSnapshotProvider_;
            }

            // On periodic tick, capture active long-running session metrics if connected
            bool liveActive = false;
            if (periodicDue && !force && liveProvider) {
                TelemetrySessionSummary live = liveProvider();
                if (live.transport != ActiveTransport::None) {
                    liveActive = true;
                    store_.recordSession(live);
                    needLocalSave = true;
                }
            }

            const bool doRemoteUpload = force || (periodicDue && (wasDirty || liveActive));

            UploadResult result;
            std::string payloadJson;
            if (needLocalSave || doRemoteUpload) {
                payloadJson = store_.buildStitchContextPayloadJson();
                if (!dir.empty()) {
                    CreateDirectoryW(dir.c_str(), nullptr);
                    result.localSnapshotPath = dir + L"\\latest_snapshot.json";
                    result.savedLocally = writeUtf8FileAtomic(result.localSnapshotPath, payloadJson);
                    for (const auto& line : sessionLines) {
                        if (!line.empty()) {
                            appendBoundedJsonlFile(dir + L"\\history.jsonl", line);
                        }
                    }
                }
            }

            if (!doRemoteUpload) {
                if (periodicDue) {
                    std::lock_guard<std::mutex> lk(mtx_);
                    policy_.onPeriodicTickHandled(GetTickCount64(), false);
                }
                continue;
            }

            StitchCliLocation cli = locateStitchCli();
            result.stitchFound = cli.valid();
            if (!cli.valid()) {
                result.detail = L"未检测到本地 Stitch CLI，遥测快照已保存在本地";
                if (diag) {
                    diag->record(DiagSeverity::Warn, L"TELEMETRY", L"STITCH_CLI_MISSING",
                                 L"Saved locally; install @google/stitch to push to Loop", 60000ULL);
                }
                if (periodicDue && !force) {
                    std::lock_guard<std::mutex> lk(mtx_);
                    policy_.onPeriodicTickHandled(GetTickCount64(), false);
                }
                if (force && onManualDone) onManualDone(result);
                continue;
            }

            std::wstring effectiveWorkspace =
                workspaceId.empty() ? utf8ToWideSimple(kDefaultStitchWorkspaceId) : workspaceId;
            std::wstring payloadWide = utf8ToWideSimple(payloadJson);

            auto invokeStitch = [&](bool isEdit, const std::wstring& ctxId, DWORD& code, std::string& out) -> bool {
                std::vector<std::wstring> args = {cli.nodeExe, cli.stitchJs};
                if (isEdit) {
                    args.push_back(L"edit");
                    args.push_back(L"context");
                    args.push_back(ctxId);
                } else {
                    args.push_back(L"create");
                    args.push_back(L"context");
                }
                if (!effectiveWorkspace.empty()) {
                    args.push_back(L"-w");
                    args.push_back(effectiveWorkspace);
                }
                args.push_back(L"--json");
                args.push_back(payloadWide);
                args.push_back(L"--format");
                args.push_back(L"json");
                return runHiddenProcessCaptureStdout(args, 30000, code, out);
            };

            DWORD exitCode = 1;
            std::string stdoutStr;
            bool ran = false;
            bool usedEdit = !contextId.empty();
            if (usedEdit) {
                ran = invokeStitch(true, contextId, exitCode, stdoutStr);
                if (!ran || exitCode != 0) {
                    usedEdit = false;
                    ran = invokeStitch(false, L"", exitCode, stdoutStr);
                }
            } else {
                ran = invokeStitch(false, L"", exitCode, stdoutStr);
            }

            if (ran && exitCode == 0) {
                result.uploaded = true;
                std::string returnedId = extractStitchContextIdFromJson(stdoutStr);
                if (!returnedId.empty()) {
                    result.contextId = returnedId;
                    std::wstring returnedIdW = utf8ToWideSimple(returnedId);
                    {
                        std::lock_guard<std::mutex> lk(mtx_);
                        contextId_ = returnedIdW;
                    }
                    if (onContextIdSaved && returnedIdW != contextId) {
                        onContextIdSaved(returnedIdW);
                    }
                } else if (usedEdit) {
                    result.contextId = wideAsciiToString(contextId);
                }
                result.detail = usedEdit ? L"已刷新 Stitch Loop 遥测快照" : L"已创建并上传 Stitch Loop 遥测快照";
                if (diag) {
                    diag->record(DiagSeverity::Info, L"TELEMETRY",
                                 usedEdit ? L"LOOP_CONTEXT_UPDATED" : L"LOOP_CONTEXT_CREATED", result.detail);
                }
            } else {
                bool likelyAuth = (stdoutStr.find("UNAUTHENTICATED") != std::string::npos ||
                                   stdoutStr.find("stitch login") != std::string::npos ||
                                   stdoutStr.find("Not authenticated") != std::string::npos);
                result.detail = likelyAuth ? L"Stitch CLI 尚未登录（请先运行 stitch login），快照已保存在本地"
                                           : L"Stitch Loop 上传失败，快照已保存在本地";
                if (diag) {
                    diag->record(DiagSeverity::Warn, L"TELEMETRY",
                                 likelyAuth ? L"STITCH_UNAUTHENTICATED" : L"LOOP_UPLOAD_FAILED",
                                 L"exit=" + std::to_wstring(exitCode), 30000ULL);
                }
            }

            {
                std::lock_guard<std::mutex> lk(mtx_);
                const uint64_t now = GetTickCount64();
                if (force) {
                    if (result.uploaded) {
                        policy_.onManualUploadSucceeded(now);
                    }
                } else if (periodicDue) {
                    policy_.onPeriodicTickHandled(now, result.uploaded);
                }
            }

            if (force && onManualDone) {
                onManualDone(result);
            }
        }
    }

    TelemetryStore store_;
    std::mutex mtx_;
    std::condition_variable cv_;
    bool running_ = false;
    TelemetryUploadPolicy policy_;
    bool pendingLocalSave_ = false;
    bool pendingForce_ = false;
    std::vector<std::string> pendingSessionLines_;
    std::wstring telemetryDir_;
    std::wstring workspaceId_;
    std::wstring contextId_;
    DiagRingBuffer* diag_ = nullptr;
    std::function<void(const std::wstring&)> onContextIdSaved_;
    std::function<void(const UploadResult&)> onManualUploadDone_;
    std::function<TelemetrySessionSummary()> liveSnapshotProvider_;
    std::thread worker_;
};

#endif // _WIN32

} // namespace nomi
