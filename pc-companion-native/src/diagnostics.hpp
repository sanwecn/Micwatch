#pragma once

#include "protocol.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cwchar>
#include <mutex>
#include <string>
#include <vector>

namespace nomi {

enum class DiagSeverity : uint8_t { Info = 0, Warn = 1, Error = 2 };

inline const wchar_t* diagSeverityToString(DiagSeverity sev) {
    switch (sev) {
    case DiagSeverity::Info:
        return L"INFO";
    case DiagSeverity::Warn:
        return L"WARN";
    case DiagSeverity::Error:
        return L"ERROR";
    }
    return L"INFO";
}

inline const wchar_t* diagModePrefLabel(ModePref mode) {
    switch (mode) {
    case ModePref::Auto:
        return L"auto";
    case ModePref::Usb:
        return L"usb";
    case ModePref::Wifi:
        return L"wifi";
    case ModePref::WifiMic:
        return L"wifi_mic";
    case ModePref::Bluetooth:
        return L"bluetooth";
    }
    return L"auto";
}

inline std::wstring formatHresultHex(uint32_t hr) {
    wchar_t buf[16]{};
    std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"0x%08X", static_cast<unsigned>(hr));
    return std::wstring(buf);
}

inline std::wstring formatLocalTimestampNow() {
    using namespace std::chrono;
    auto now = system_clock::now();
    auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;
    std::time_t tt = system_clock::to_time_t(now);
    std::tm tmLocal{};
#ifdef _WIN32
    localtime_s(&tmLocal, &tt);
#else
    localtime_r(&tt, &tmLocal);
#endif
    wchar_t buf[40]{};
    std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%04d-%02d-%02d %02d:%02d:%02d.%03d", tmLocal.tm_year + 1900,
                  tmLocal.tm_mon + 1, tmLocal.tm_mday, tmLocal.tm_hour, tmLocal.tm_min, tmLocal.tm_sec,
                  static_cast<int>(ms.count()));
    return std::wstring(buf);
}

struct DiagEvent {
    uint64_t seq = 0;
    std::wstring timestamp;
    DiagSeverity severity = DiagSeverity::Info;
    std::wstring subsystem;
    std::wstring code;
    std::wstring message;
    uint32_t repeatCount = 1;
};

/**
 * Thread-safe, fixed-size 256-entry in-memory diagnostic ring buffer.
 * - Zero disk I/O during normal operation.
 * - Built-in per-(subsystem, code) rate limiting to prevent retry loops from flooding the buffer.
 * - Tracks the latest active error for UI status surfacing.
 */
class DiagRingBuffer {
public:
    static constexpr size_t kCapacity = 256;
    static constexpr uint64_t kDefaultRetryCooldownMs = 5000ULL;

    bool record(DiagSeverity severity, const std::wstring& subsystem, const std::wstring& code,
                const std::wstring& message, uint64_t minIntervalMs = 0ULL) {
        return recordAt(severity, subsystem, code, message, minIntervalMs, monotonicNowMs());
    }

    bool recordAt(DiagSeverity severity, const std::wstring& subsystem, const std::wstring& code,
                  const std::wstring& message, uint64_t minIntervalMs, uint64_t nowMs) {
        std::lock_guard<std::mutex> lk(mtx_);

        if (severity == DiagSeverity::Error) {
            activeErrorSubsystem_ = subsystem;
            activeErrorCode_ = code;
            activeErrorSummary_ = message;
        }

        if (minIntervalMs > 0ULL) {
            for (auto& entry : rateLimits_) {
                if (entry.subsystem == subsystem && entry.code == code) {
                    if (nowMs >= entry.lastRecordedMs && (nowMs - entry.lastRecordedMs) < minIntervalMs) {
                        if (count_ > 0 && entry.lastSlot < kCapacity) {
                            DiagEvent& prev = buf_[entry.lastSlot];
                            if (prev.seq == entry.lastSeq) {
                                ++prev.repeatCount;
                            }
                        }
                        return false;
                    }
                    entry.lastRecordedMs = nowMs;
                    size_t slot = pushLocked(severity, subsystem, code, message);
                    entry.lastSlot = slot;
                    entry.lastSeq = buf_[slot].seq;
                    return true;
                }
            }
            size_t slot = pushLocked(severity, subsystem, code, message);
            RateLimitEntry rl;
            rl.subsystem = subsystem;
            rl.code = code;
            rl.lastRecordedMs = nowMs;
            rl.lastSlot = slot;
            rl.lastSeq = buf_[slot].seq;
            if (rateLimits_.size() >= kMaxRateLimitKeys) {
                rateLimits_.erase(rateLimits_.begin());
            }
            rateLimits_.push_back(std::move(rl));
            return true;
        }

        pushLocked(severity, subsystem, code, message);
        return true;
    }

    void clearActiveError() {
        std::lock_guard<std::mutex> lk(mtx_);
        activeErrorSubsystem_.clear();
        activeErrorCode_.clear();
        activeErrorSummary_.clear();
    }

    void clearActiveErrorForSubsystem(const std::wstring& subsystem) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (activeErrorSubsystem_ == subsystem) {
            activeErrorSubsystem_.clear();
            activeErrorCode_.clear();
            activeErrorSummary_.clear();
        }
    }

    void getActiveError(std::wstring& outCode, std::wstring& outSummary) const {
        std::lock_guard<std::mutex> lk(mtx_);
        outCode = activeErrorCode_;
        outSummary = activeErrorSummary_;
    }

    std::vector<DiagEvent> snapshot() const {
        std::lock_guard<std::mutex> lk(mtx_);
        std::vector<DiagEvent> out;
        out.reserve(count_);
        size_t start = (count_ < kCapacity) ? 0 : writeIdx_;
        for (size_t i = 0; i < count_; ++i) {
            out.push_back(buf_[(start + i) % kCapacity]);
        }
        return out;
    }

    size_t size() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return count_;
    }

private:
    static constexpr size_t kMaxRateLimitKeys = 32;

    struct RateLimitEntry {
        std::wstring subsystem;
        std::wstring code;
        uint64_t lastRecordedMs = 0;
        size_t lastSlot = 0;
        uint64_t lastSeq = 0;
    };

    static uint64_t monotonicNowMs() {
        using namespace std::chrono;
        return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
    }

    size_t pushLocked(DiagSeverity severity, const std::wstring& subsystem, const std::wstring& code,
                      const std::wstring& message) {
        size_t slot = writeIdx_;
        DiagEvent& ev = buf_[slot];
        ev.seq = ++nextSeq_;
        ev.timestamp = formatLocalTimestampNow();
        ev.severity = severity;
        ev.subsystem = subsystem;
        ev.code = code;
        ev.message = message;
        ev.repeatCount = 1;

        writeIdx_ = (writeIdx_ + 1) % kCapacity;
        if (count_ < kCapacity) {
            ++count_;
        }
        return slot;
    }

    mutable std::mutex mtx_;
    std::array<DiagEvent, kCapacity> buf_{};
    size_t writeIdx_ = 0;
    size_t count_ = 0;
    uint64_t nextSeq_ = 0;

    std::wstring activeErrorSubsystem_;
    std::wstring activeErrorCode_;
    std::wstring activeErrorSummary_;
    std::vector<RateLimitEntry> rateLimits_;
};

inline const wchar_t* vbCableHealthStatusLabel(VbCableHealthStatus status) {
    switch (status) {
    case VbCableHealthStatus::Healthy:
        return L"Healthy";
    case VbCableHealthStatus::MissingDriver:
        return L"Missing Driver";
    case VbCableHealthStatus::InputMutedOrLowVolume:
        return L"CABLE Input Muted or Low Volume";
    case VbCableHealthStatus::OutputDisabledOrMissing:
        return L"CABLE Output Disabled or Missing";
    case VbCableHealthStatus::OutputMutedOrLowVolume:
        return L"CABLE Output Muted or Low Volume";
    case VbCableHealthStatus::OutputNotDefault:
        return L"CABLE Output Not Default Capture Device";
    }
    return L"Unknown";
}

inline std::wstring formatEndpointVolumePct(bool known, float scalar) {
    if (!known) return L"Unknown";
    float clamped = std::clamp(scalar, 0.0f, 1.0f);
    int pct = static_cast<int>(clamped * 100.0f + 0.5f);
    return std::to_wstring(pct) + L"%";
}

inline const wchar_t* formatDefaultCaptureRole(bool isConsole, bool isComm) {
    if (isConsole && isComm) return L"Console+Communications";
    if (isConsole) return L"Console";
    if (isComm) return L"Communications";
    return L"No";
}

struct DiagReportContext {
    ModePref mode = ModePref::Auto;
    bool vbcableFound = false;
    VbCableHealth vbCableHealth;
    std::wstring outputDeviceName;
    std::wstring loopbackDeviceName;
    bool connected = false;
    std::wstring transport;
    std::wstring detail;
    std::wstring diagnosticDetail;
    std::wstring lastErrorCode;
    std::wstring lastErrorSummary;
};

inline std::wstring formatDiagnosticReport(const DiagReportContext& ctx, const std::vector<DiagEvent>& events) {
    std::wstring out;
    out.reserve(1024 + events.size() * 96);

    auto line = [&](const std::wstring& s) {
        out += s;
        out += L"\r\n";
    };

    line(L"=== Micwatch Diagnostics Report ===");
    line(L"Generated: " + formatLocalTimestampNow());
    line(L"App Mode: " + std::wstring(diagModePrefLabel(ctx.mode)));
    line(L"VB-Cable Detected: " + std::wstring(ctx.vbcableFound ? L"Yes" : L"No"));
    if (ctx.vbCableHealth.probed) {
        const auto& h = ctx.vbCableHealth;
        const wchar_t* inState = h.inputActive ? L"Active" : (h.inputFound ? L"Disabled" : L"Missing");
        const wchar_t* outState = h.outputActive ? L"Active" : (h.outputFound ? L"Disabled" : L"Missing");
        const wchar_t* inMuted = h.inputVolumeKnown ? (h.inputMuted ? L"Yes" : L"No") : L"Unknown";
        const wchar_t* outMuted = h.outputVolumeKnown ? (h.outputMuted ? L"Yes" : L"No") : L"Unknown";
        line(L"Virtual Mic Health: " + std::wstring(vbCableHealthStatusLabel(h.status)));
        line(L"CABLE Input: " + std::wstring(inState) + L", Muted=" + inMuted + L", Volume=" +
             formatEndpointVolumePct(h.inputVolumeKnown, h.inputVolumeScalar));
        line(L"CABLE Output: " + std::wstring(outState) + L", Muted=" + outMuted + L", Volume=" +
             formatEndpointVolumePct(h.outputVolumeKnown, h.outputVolumeScalar) + L", DefaultCapture=" +
             formatDefaultCaptureRole(h.outputIsDefaultConsole, h.outputIsDefaultComm));
    } else {
        line(L"Virtual Mic Health: Not Probed");
    }
    line(L"Selected Output Device: " + (ctx.outputDeviceName.empty() ? L"(None)" : ctx.outputDeviceName));
    line(L"Selected Loopback Device: " + (ctx.loopbackDeviceName.empty() ? L"(None)" : ctx.loopbackDeviceName));
    line(L"Transport State: " + std::wstring(ctx.connected ? L"Connected" : L"Disconnected") + L" (" +
         (ctx.transport.empty() ? L"N/A" : ctx.transport) + L")");
    if (!ctx.detail.empty()) {
        line(L"Transport Detail: " + ctx.detail);
    }
    if (!ctx.diagnosticDetail.empty()) {
        line(L"Diagnostic Endpoint: " + ctx.diagnosticDetail);
    }
    if (ctx.lastErrorCode.empty()) {
        line(L"Last Error: None");
    } else {
        std::wstring errLine = L"Last Error: " + ctx.lastErrorCode;
        if (!ctx.lastErrorSummary.empty()) {
            errLine += L" (" + ctx.lastErrorSummary + L")";
        }
        line(errLine);
    }
    line(L"");
    line(L"--- Recent Diagnostic Events (" + std::to_wstring(events.size()) + L" / " +
         std::to_wstring(DiagRingBuffer::kCapacity) + L") ---");

    if (events.empty()) {
        line(L"(No diagnostic events recorded)");
    } else {
        for (const auto& ev : events) {
            std::wstring row = L"[" + ev.timestamp + L"] [" + diagSeverityToString(ev.severity) + L"] [" +
                               ev.subsystem + L"] " + ev.code;
            if (!ev.message.empty()) {
                row += L": " + ev.message;
            }
            if (ev.repeatCount > 1) {
                row += L" (x" + std::to_wstring(ev.repeatCount) + L")";
            }
            line(row);
        }
    }

    return out;
}

} // namespace nomi
