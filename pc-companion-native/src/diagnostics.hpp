#pragma once

#include "protocol.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cwchar>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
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
    std::swprintf(buf, std::size(buf), L"0x%08X", static_cast<unsigned>(hr));
    return std::wstring(buf);
}

namespace diag_detail {

inline bool isAsciiDigit(wchar_t c) {
    return c >= L'0' && c <= L'9';
}

inline bool isAsciiAlpha(wchar_t c) {
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
}

inline bool isAsciiAlnum(wchar_t c) {
    return isAsciiAlpha(c) || isAsciiDigit(c);
}

inline bool isAsciiHex(wchar_t c) {
    return isAsciiDigit(c) || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
}

inline wchar_t toAsciiLower(wchar_t c) {
    return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
}

inline bool isAsciiSpace(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

inline bool isTokenDelimiter(wchar_t c) {
    return isAsciiSpace(c) || c == L',' || c == L';' || c == L')' || c == L']' || c == L'}' || c == L'"' || c == L'\'';
}

inline bool isPathSegmentBreak(wchar_t c) {
    return c == L'\r' || c == L'\n' || c == L'\t' || c == L'"' || c == L'\'' || c == L'=' || c == L',' || c == L';' ||
           c == L')' || c == L']' || c == L'}';
}

inline bool equalsIgnoreCaseAscii(std::wstring_view text, size_t pos, std::wstring_view literal) {
    if (pos + literal.size() > text.size()) return false;
    for (size_t i = 0; i < literal.size(); ++i) {
        if (toAsciiLower(text[pos + i]) != toAsciiLower(literal[i])) return false;
    }
    return true;
}

inline size_t findUserSegmentEnd(std::wstring_view text, size_t segStart, bool allowBackslash) {
    const size_t n = text.size();
    // First look ahead for a path separator before any structural delimiter (supports usernames with spaces).
    for (size_t k = segStart; k < n; ++k) {
        wchar_t c = text[k];
        if (c == L'/' || (allowBackslash && c == L'\\')) {
            return k;
        }
        if (isPathSegmentBreak(c)) {
            break;
        }
    }
    // No trailing path separator found: consume up to the next whitespace or token delimiter.
    size_t k = segStart;
    while (k < n && !isTokenDelimiter(text[k])) {
        ++k;
    }
    return k;
}

inline bool matchWindowsUserProfile(std::wstring_view text, size_t pos, size_t& outPrefixEnd, size_t& outSegEnd) {
    // Matches <Drive>:\Users\<name> or <Drive>:/Users/<name> (case-insensitive "Users").
    if (pos + 9 > text.size()) return false;
    if (pos > 0 && isAsciiAlnum(text[pos - 1])) return false;
    if (!isAsciiAlpha(text[pos]) || text[pos + 1] != L':') return false;
    wchar_t sep1 = text[pos + 2];
    if (sep1 != L'\\' && sep1 != L'/') return false;
    if (!equalsIgnoreCaseAscii(text, pos + 3, L"users")) return false;
    wchar_t sep2 = text[pos + 8];
    if (sep2 != L'\\' && sep2 != L'/') return false;
    size_t segStart = pos + 9;
    size_t segEnd = findUserSegmentEnd(text, segStart, true);
    if (segEnd <= segStart) return false;
    outPrefixEnd = segStart;
    outSegEnd = segEnd;
    return true;
}

inline bool matchPosixUserProfile(std::wstring_view text, size_t pos, size_t& outPrefixEnd, size_t& outSegEnd) {
    // Matches /Users/<name> or /home/<name> (case-insensitive).
    if (pos >= text.size() || text[pos] != L'/') return false;
    if (pos > 0 && isAsciiAlnum(text[pos - 1])) return false;
    size_t segStart = 0;
    if (equalsIgnoreCaseAscii(text, pos, L"/users/")) {
        segStart = pos + 7;
    } else if (equalsIgnoreCaseAscii(text, pos, L"/home/")) {
        segStart = pos + 6;
    } else {
        return false;
    }
    size_t segEnd = findUserSegmentEnd(text, segStart, false);
    if (segEnd <= segStart) return false;
    outPrefixEnd = segStart;
    outSegEnd = segEnd;
    return true;
}

inline bool matchKeyedSerialToken(std::wstring_view text, size_t pos, size_t& outPrefixEnd, size_t& outValEnd) {
    if (pos > 0 && (isAsciiAlnum(text[pos - 1]) || text[pos - 1] == L'_')) return false;
    size_t prefixLen = 0;
    if (equalsIgnoreCaseAscii(text, pos, L"serial=")) {
        prefixLen = 7;
    } else if (equalsIgnoreCaseAscii(text, pos, L"usb:")) {
        prefixLen = 4;
    } else {
        return false;
    }
    size_t valStart = pos + prefixLen;
    size_t valEnd = valStart;
    while (valEnd < text.size() && !isTokenDelimiter(text[valEnd])) {
        ++valEnd;
    }
    if (valEnd <= valStart) return false;
    outPrefixEnd = valStart;
    outValEnd = valEnd;
    return true;
}

inline bool matchMacAddress(std::wstring_view text, size_t pos, size_t& outEnd) {
    // 6 hex octets separated by consistent ':' or '-' (17 chars total).
    constexpr size_t kMacLen = 17;
    if (pos + kMacLen > text.size()) return false;
    if (pos > 0 && isAsciiAlnum(text[pos - 1])) return false;
    wchar_t sep = text[pos + 2];
    if (sep != L':' && sep != L'-') return false;
    if (pos >= 3 && text[pos - 1] == sep && isAsciiHex(text[pos - 2]) && isAsciiHex(text[pos - 3]) &&
        (pos == 3 || !isAsciiAlnum(text[pos - 4]))) {
        return false;
    }
    for (size_t octet = 0; octet < 6; ++octet) {
        size_t base = pos + octet * 3;
        if (!isAsciiHex(text[base]) || !isAsciiHex(text[base + 1])) return false;
        if (octet < 5 && text[base + 2] != sep) return false;
    }
    size_t end = pos + kMacLen;
    if (end < text.size()) {
        if (isAsciiAlnum(text[end])) return false;
        if (text[end] == sep && end + 1 < text.size() && isAsciiHex(text[end + 1])) return false;
    }
    outEnd = end;
    return true;
}

inline bool matchIpv4Address(std::wstring_view text, size_t pos, size_t& outEnd) {
    if (pos >= text.size() || !isAsciiDigit(text[pos])) return false;
    if (pos > 0 && (isAsciiAlnum(text[pos - 1]) || text[pos - 1] == L'.')) return false;
    size_t cur = pos;
    for (int octet = 0; octet < 4; ++octet) {
        if (octet > 0) {
            if (cur >= text.size() || text[cur] != L'.') return false;
            ++cur;
        }
        size_t digitStart = cur;
        int val = 0;
        while (cur < text.size() && isAsciiDigit(text[cur]) && (cur - digitStart) < 3) {
            val = val * 10 + static_cast<int>(text[cur] - L'0');
            ++cur;
        }
        if (cur == digitStart || val > 255) return false;
        if (cur < text.size() && isAsciiDigit(text[cur])) return false;
    }
    if (cur < text.size()) {
        if (isAsciiAlnum(text[cur])) return false;
        if (text[cur] == L'.' && cur + 1 < text.size() && isAsciiDigit(text[cur + 1])) return false;
    }
    outEnd = cur;
    return true;
}

inline bool isKnownSafeDiagnosticEndpoint(std::wstring_view detail) {
    if (detail == L"paused" || detail == L"usb" || detail == L"adb-missing" || detail == L"usb-bridge-starting" ||
        detail == L"wifi-unpaired" || detail == L"bt-list-empty" || detail == L"<ip>" || detail == L"<mac>" ||
        detail == L"<redacted>") {
        return true;
    }
    if (detail.size() > 5 && detail.substr(0, 5) == L"port:") {
        return std::all_of(detail.begin() + 5, detail.end(), isAsciiDigit);
    }
    if (detail.size() > 5 && detail.substr(0, 5) == L"<ip>:") {
        return std::all_of(detail.begin() + 5, detail.end(), isAsciiDigit);
    }
    return false;
}

} // namespace diag_detail

inline std::wstring scrubDiagnosticText(const std::wstring& input) {
    if (input.empty()) return input;
    std::wstring_view view(input);
    std::wstring out;
    out.reserve(input.size());

    size_t i = 0;
    const size_t n = view.size();
    while (i < n) {
        size_t prefixEnd = 0;
        size_t segEnd = 0;
        size_t matchEnd = 0;

        if (diag_detail::matchWindowsUserProfile(view, i, prefixEnd, segEnd)) {
            out.append(view.substr(i, prefixEnd - i));
            out.append(L"<redacted>");
            i = segEnd;
            continue;
        }
        if (diag_detail::matchPosixUserProfile(view, i, prefixEnd, segEnd)) {
            out.append(view.substr(i, prefixEnd - i));
            out.append(L"<redacted>");
            i = segEnd;
            continue;
        }
        if (diag_detail::matchKeyedSerialToken(view, i, prefixEnd, segEnd)) {
            out.append(view.substr(i, prefixEnd - i));
            out.append(L"<redacted>");
            i = segEnd;
            continue;
        }
        if (diag_detail::matchMacAddress(view, i, matchEnd)) {
            out.append(L"<mac>");
            i = matchEnd;
            continue;
        }
        if (diag_detail::matchIpv4Address(view, i, matchEnd)) {
            out.append(L"<ip>");
            i = matchEnd;
            continue;
        }

        out.push_back(view[i]);
        ++i;
    }
    return out;
}

inline std::wstring scrubDiagnosticEndpoint(const std::wstring& detail) {
    if (detail.empty()) return detail;
    std::wstring scrubbed = scrubDiagnosticText(detail);
    if (scrubbed != detail) return scrubbed;
    if (diag_detail::isKnownSafeDiagnosticEndpoint(scrubbed)) return scrubbed;
    const bool hasWhitespace = std::any_of(scrubbed.begin(), scrubbed.end(), diag_detail::isAsciiSpace);
    if (!hasWhitespace) {
        return L"<redacted>";
    }
    return scrubbed;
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
    std::swprintf(buf, std::size(buf), L"%04d-%02d-%02d %02d:%02d:%02d.%03d", tmLocal.tm_year + 1900,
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
        const std::wstring scrubbedMessage = scrubDiagnosticText(message);
        std::lock_guard<std::mutex> lk(mtx_);

        if (severity == DiagSeverity::Error) {
            activeErrorSubsystem_ = subsystem;
            activeErrorCode_ = code;
            activeErrorSummary_ = scrubbedMessage;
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
                    size_t slot = pushLocked(severity, subsystem, code, scrubbedMessage);
                    entry.lastSlot = slot;
                    entry.lastSeq = buf_[slot].seq;
                    return true;
                }
            }
            size_t slot = pushLocked(severity, subsystem, code, scrubbedMessage);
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

        pushLocked(severity, subsystem, code, scrubbedMessage);
        return true;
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
    case VbCableHealthStatus::InputDisabled:
        return L"CABLE Input Disabled";
    case VbCableHealthStatus::InputMutedOrLowVolume:
        return L"CABLE Input Muted or Low Volume";
    case VbCableHealthStatus::OutputDisabledOrMissing:
        return L"CABLE Output Disabled or Missing";
    case VbCableHealthStatus::OutputMutedOrLowVolume:
        return L"CABLE Output Muted or Low Volume";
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
        const wchar_t* inMuted = h.inputMuteKnown ? (h.inputMuted ? L"Yes" : L"No") : L"Unknown";
        const wchar_t* outMuted = h.outputMuteKnown ? (h.outputMuted ? L"Yes" : L"No") : L"Unknown";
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
        line(L"Transport Detail: " + scrubDiagnosticText(ctx.detail));
    }
    if (!ctx.diagnosticDetail.empty()) {
        line(L"Diagnostic Endpoint: " + scrubDiagnosticEndpoint(ctx.diagnosticDetail));
    }
    if (ctx.lastErrorCode.empty()) {
        line(L"Last Error: None");
    } else {
        std::wstring errLine = L"Last Error: " + ctx.lastErrorCode;
        if (!ctx.lastErrorSummary.empty()) {
            errLine += L" (" + scrubDiagnosticText(ctx.lastErrorSummary) + L")";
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
                row += L": " + scrubDiagnosticText(ev.message);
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
