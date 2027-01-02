#pragma once

#include "protocol.hpp"
#include "win32_text_file_utils.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#endif

namespace nomi {

constexpr wchar_t kDeskAlertPipePrefix[] = L"\\\\.\\pipe\\NomiWatchMic_Alert_v1";
constexpr size_t kDeskAlertMaxSidChars = 184;

inline bool isValidDeskAlertUserSid(const std::wstring& sid) {
    if (sid.size() < 5 || sid.size() > kDeskAlertMaxSidChars) {
        return false;
    }
    if (sid[0] != L'S' || sid[1] != L'-' || sid.back() == L'-') {
        return false;
    }

    size_t pos = 2;
    size_t segmentIndex = 0;
    while (pos < sid.size()) {
        size_t nextDash = sid.find(L'-', pos);
        size_t segEnd = (nextDash == std::wstring::npos) ? sid.size() : nextDash;
        size_t segLen = segEnd - pos;
        if (segLen == 0) {
            return false;
        }

        if (segmentIndex == 1 && segLen >= 3 && sid[pos] == L'0' && (sid[pos + 1] == L'x' || sid[pos + 1] == L'X')) {
            for (size_t i = pos + 2; i < segEnd; ++i) {
                wchar_t c = sid[i];
                bool isHex = (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
                if (!isHex) {
                    return false;
                }
            }
        } else {
            for (size_t i = pos; i < segEnd; ++i) {
                if (sid[i] < L'0' || sid[i] > L'9') {
                    return false;
                }
            }
        }

        ++segmentIndex;
        if (nextDash == std::wstring::npos) {
            break;
        }
        pos = nextDash + 1;
    }

    return segmentIndex >= 2;
}

inline std::wstring formatDeskAlertPipeNameForSid(const std::wstring& userSid) {
    if (!isValidDeskAlertUserSid(userSid)) {
        return L"";
    }
    return std::wstring(kDeskAlertPipePrefix) + L"_" + userSid;
}

inline std::wstring formatDeskAlertPipeSddlForSid(const std::wstring& userSid) {
    if (!isValidDeskAlertUserSid(userSid)) {
        return L"";
    }
    return L"D:P(A;;GA;;;SY)(A;;GA;;;" + userSid + L")";
}

struct DeskAlertRequest {
    uint8_t kind = DESK_ALERT_INFO;
    std::string utf8Label;
};

constexpr uint32_t kDefaultDeskAlertTimeoutMs = 1500u;

inline const char* deskAlertKindToAscii(uint8_t kind) {
    switch (kind) {
    case DESK_ALERT_SUCCESS:
        return "success";
    case DESK_ALERT_ERROR:
        return "error";
    case DESK_ALERT_DOOR:
        return "door";
    case DESK_ALERT_STRONG:
        return "strong";
    case DESK_ALERT_INFO:
    default:
        return "info";
    }
}

inline bool parseDeskAlertKindAscii(const std::string& raw, uint8_t& outKind) {
    std::string s;
    s.reserve(raw.size());
    for (unsigned char c : raw) {
        if (!std::isspace(c)) {
            s.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    if (s == "success" || s == "ok" || s == "done" || s == "pass" || s == "1") {
        outKind = DESK_ALERT_SUCCESS;
        return true;
    }
    if (s == "error" || s == "err" || s == "fail" || s == "failed" || s == "2") {
        outKind = DESK_ALERT_ERROR;
        return true;
    }
    if (s == "info" || s == "notify" || s == "ping" || s == "3") {
        outKind = DESK_ALERT_INFO;
        return true;
    }
    if (s == "door" || s == "warn" || s == "warning" || s == "alert" || s == "4") {
        outKind = DESK_ALERT_DOOR;
        return true;
    }
    if (s == "strong" || s == "5") {
        outKind = DESK_ALERT_STRONG;
        return true;
    }
    return false;
}

inline std::string sanitizeDeskAlertLabelUtf8(const std::string& raw) {
    std::string out;
    out.reserve(std::min<size_t>(raw.size(), DESK_ALERT_MAX_LABEL_BYTES));
    for (unsigned char c : raw) {
        if (c >= 0x20u && c != 0x7Fu) {
            out.push_back(static_cast<char>(c));
        } else if (c == '\t' || c == '\n' || c == '\r') {
            out.push_back(' ');
        }
    }
    size_t start = 0;
    while (start < out.size() && out[start] == ' ') ++start;
    size_t end = out.size();
    while (end > start && out[end - 1] == ' ') --end;
    out = out.substr(start, end - start);

    // Clamp to protocol max label bytes without splitting UTF-8 codepoints
    uint8_t encoded[DESK_ALERT_HEADER_LEN + DESK_ALERT_MAX_LABEL_BYTES]{};
    size_t n = encodeDeskAlertPayload(DESK_ALERT_INFO, out, encoded, sizeof(encoded));
    if (n <= DESK_ALERT_HEADER_LEN) {
        return "";
    }
    return std::string(reinterpret_cast<const char*>(encoded + DESK_ALERT_HEADER_LEN), n - DESK_ALERT_HEADER_LEN);
}

inline std::string formatDeskAlertPipeLine(const DeskAlertRequest& req) {
    std::string clean = sanitizeDeskAlertLabelUtf8(req.utf8Label);
    std::string out = deskAlertKindToAscii(req.kind);
    out.push_back('|');
    out.append(clean);
    out.push_back('\n');
    return out;
}

inline bool parseDeskAlertPipeLine(const std::string& rawLine, DeskAlertRequest& out) {
    std::string line = rawLine;
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == '\0')) {
        line.pop_back();
    }
    if (line.empty()) {
        return false;
    }
    size_t bar = line.find('|');
    if (bar != std::string::npos) {
        uint8_t kind = DESK_ALERT_INFO;
        std::string prefix = line.substr(0, bar);
        if (parseDeskAlertKindAscii(prefix, kind)) {
            out.kind = kind;
            out.utf8Label = sanitizeDeskAlertLabelUtf8(line.substr(bar + 1));
            if (out.utf8Label.empty()) {
                out.utf8Label = deskAlertKindToAscii(out.kind);
            }
            return true;
        }
    }
    out.kind = DESK_ALERT_INFO;
    out.utf8Label = sanitizeDeskAlertLabelUtf8(line);
    return !out.utf8Label.empty();
}

inline bool parseDeskAlertTimeoutMsArg(const std::wstring& raw, uint32_t& outTimeoutMs) {
    if (raw.empty()) {
        return false;
    }
    uint64_t value = 0;
    for (wchar_t ch : raw) {
        if (ch < L'0' || ch > L'9') {
            return false;
        }
        value = (value * 10u) + static_cast<uint64_t>(ch - L'0');
        // Exclude 0xFFFFFFFFu (NMPWAIT_WAIT_FOREVER) so explicit numeric timeouts stay finite.
        if (value > 0xFFFFFFFEull) {
            return false;
        }
    }
    outTimeoutMs = static_cast<uint32_t>(value);
    return true;
}

/**
 * Parses CLI arguments for one-shot alert delivery:
 *   [--alert-timeout-ms <ms>] --alert <label...>
 * Legacy kind prefixes are accepted for compatibility with existing scripts.
 */
inline bool parseDeskAlertCliArgs(const std::vector<std::wstring>& args, DeskAlertRequest& out,
                                  uint32_t* outTimeoutMs = nullptr, bool* outInvalidOption = nullptr) {
    if (outTimeoutMs) {
        *outTimeoutMs = kDefaultDeskAlertTimeoutMs;
    }
    if (outInvalidOption) {
        *outInvalidOption = false;
    }

    size_t alertIdx = args.size();
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == L"--alert") {
            alertIdx = i;
            break;
        }
    }
    if (alertIdx == args.size()) {
        return false;
    }

    uint32_t parsedTimeoutMs = kDefaultDeskAlertTimeoutMs;
    bool invalidOption = false;
    constexpr std::wstring_view kTimeoutPrefix = L"--alert-timeout-ms=";
    for (size_t i = 1; i < alertIdx; ++i) {
        if (args[i] == L"--alert-timeout-ms") {
            if (i + 1 >= alertIdx || !parseDeskAlertTimeoutMsArg(args[i + 1], parsedTimeoutMs)) {
                invalidOption = true;
                break;
            }
            ++i;
        } else if (args[i].size() >= kTimeoutPrefix.size() &&
                   args[i].compare(0, kTimeoutPrefix.size(), kTimeoutPrefix) == 0) {
            if (!parseDeskAlertTimeoutMsArg(args[i].substr(kTimeoutPrefix.size()), parsedTimeoutMs)) {
                invalidOption = true;
                break;
            }
        }
    }
    if (outTimeoutMs) {
        *outTimeoutMs = parsedTimeoutMs;
    }
    if (outInvalidOption) {
        *outInvalidOption = invalidOption;
    }
    if (invalidOption) {
        return true;
    }

    if (alertIdx + 1 >= args.size()) {
        out.kind = DESK_ALERT_INFO;
        out.utf8Label = "Alert";
        return true;
    }
    size_t msgStart = alertIdx + 1;
    uint8_t parsedKind = DESK_ALERT_INFO;
    std::string firstUtf8 = wideToUtf8(args[alertIdx + 1]);
    if (parseDeskAlertKindAscii(firstUtf8, parsedKind)) {
        out.kind = parsedKind;
        msgStart = alertIdx + 2;
    } else {
        out.kind = DESK_ALERT_INFO;
    }
    std::string combined;
    for (size_t j = msgStart; j < args.size(); ++j) {
        if (!combined.empty()) combined.push_back(' ');
        combined.append(wideToUtf8(args[j]));
    }
    out.utf8Label = sanitizeDeskAlertLabelUtf8(combined);
    if (out.utf8Label.empty()) {
        out.utf8Label = deskAlertKindToAscii(out.kind);
    }
    return true;
}

#ifdef _WIN32

inline void logDeskAlertDiag(const wchar_t* message, DWORD err = 0) {
    std::wstring line = L"[Micwatch] DeskAlert: ";
    if (message) {
        line.append(message);
    }
    if (err != 0) {
        line.append(L" (err=");
        line.append(std::to_wstring(err));
        line.push_back(L')');
    }
    line.push_back(L'\n');
    OutputDebugStringW(line.c_str());
}

inline std::wstring queryCurrentUserSidString() {
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        logDeskAlertDiag(L"OpenProcessToken failed", GetLastError());
        return L"";
    }

    DWORD needed = 0;
    GetTokenInformation(hToken, TokenUser, nullptr, 0, &needed);
    DWORD infoErr = GetLastError();
    if (infoErr != ERROR_INSUFFICIENT_BUFFER || needed < sizeof(TOKEN_USER)) {
        logDeskAlertDiag(L"GetTokenInformation(TokenUser) size query failed", infoErr);
        CloseHandle(hToken);
        return L"";
    }

    std::vector<uint8_t> buf(needed);
    if (!GetTokenInformation(hToken, TokenUser, buf.data(), needed, &needed)) {
        logDeskAlertDiag(L"GetTokenInformation(TokenUser) failed", GetLastError());
        CloseHandle(hToken);
        return L"";
    }
    CloseHandle(hToken);

    const auto* tokenUser = reinterpret_cast<const TOKEN_USER*>(buf.data());
    if (!tokenUser->User.Sid) {
        logDeskAlertDiag(L"TokenUser SID is null");
        return L"";
    }

    LPWSTR rawSid = nullptr;
    if (!ConvertSidToStringSidW(tokenUser->User.Sid, &rawSid) || !rawSid) {
        logDeskAlertDiag(L"ConvertSidToStringSidW failed", GetLastError());
        return L"";
    }
    std::wstring sid(rawSid);
    LocalFree(rawSid);

    if (!isValidDeskAlertUserSid(sid)) {
        logDeskAlertDiag(L"Resolved current user SID failed validation");
        return L"";
    }
    return sid;
}

inline std::wstring buildCurrentUserDeskAlertPipeName() {
    std::wstring sid = queryCurrentUserSidString();
    if (sid.empty()) {
        return L"";
    }
    return formatDeskAlertPipeNameForSid(sid);
}

inline bool sendDeskAlertViaPipe(const DeskAlertRequest& req, uint32_t timeoutMs = kDefaultDeskAlertTimeoutMs,
                                 const std::wstring& pipeNameOverride = L"") {
    std::string line = formatDeskAlertPipeLine(req);
    if (line.empty()) return false;

    std::wstring pipeName = pipeNameOverride.empty() ? buildCurrentUserDeskAlertPipeName() : pipeNameOverride;
    if (pipeName.empty()) {
        return false;
    }

    if (timeoutMs > 0u) {
        const DWORD waitMs =
            timeoutMs == NMPWAIT_WAIT_FOREVER ? (NMPWAIT_WAIT_FOREVER - 1u) : static_cast<DWORD>(timeoutMs);
        if (!WaitNamedPipeW(pipeName.c_str(), waitMs)) {
            return false;
        }
    }
    HANDLE hPipe = CreateFileW(pipeName.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                               SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, nullptr);
    if (hPipe == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    BOOL ok = WriteFile(hPipe, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    FlushFileBuffers(hPipe);
    CloseHandle(hPipe);
    return ok != FALSE && written == static_cast<DWORD>(line.size());
}

/**
 * Local-only Windows Named Pipe server (PIPE_REJECT_REMOTE_CLIENTS) using overlapped I/O,
 * per-user SID isolation, explicit DACL (SYSTEM + current user), and FILE_FLAG_FIRST_PIPE_INSTANCE
 * so it consumes zero idle CPU and shuts down immediately when stop() is called.
 */
class DeskAlertPipeServer {
public:
    using Callback = std::function<void(const DeskAlertRequest&)>;

    DeskAlertPipeServer() = default;
    ~DeskAlertPipeServer() { stop(); }

    DeskAlertPipeServer(const DeskAlertPipeServer&) = delete;
    DeskAlertPipeServer& operator=(const DeskAlertPipeServer&) = delete;

    bool isRunning() const { return running_.load(std::memory_order_acquire); }

    void start(Callback cb, std::wstring pipeNameOverride = L"") {
        stop();
        callback_ = std::move(cb);
        pipeNameOverride_ = std::move(pipeNameOverride);
        stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stopEvent_) {
            pipeNameOverride_.clear();
            callback_ = nullptr;
            return;
        }
        running_.store(true, std::memory_order_release);
        worker_ = std::thread(&DeskAlertPipeServer::serveLoop, this);
    }

    void stop() {
        running_.store(false, std::memory_order_release);
        if (stopEvent_) {
            SetEvent(stopEvent_);
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        if (stopEvent_) {
            CloseHandle(stopEvent_);
            stopEvent_ = nullptr;
        }
        pipeNameOverride_.clear();
        callback_ = nullptr;
    }

private:
    void serveLoop() {
        struct RunningGuard {
            std::atomic<bool>& flag;
            ~RunningGuard() { flag.store(false, std::memory_order_release); }
        } runningGuard{running_};

        const std::wstring userSid = queryCurrentUserSidString();
        const std::wstring pipeName =
            pipeNameOverride_.empty() ? formatDeskAlertPipeNameForSid(userSid) : pipeNameOverride_;
        const std::wstring sddl = formatDeskAlertPipeSddlForSid(userSid);
        if (pipeName.empty() || sddl.empty()) {
            logDeskAlertDiag(L"Refusing to start pipe server without valid current user SID");
            return;
        }

        PSECURITY_DESCRIPTOR sd = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr) || !sd) {
            logDeskAlertDiag(L"ConvertStringSecurityDescriptorToSecurityDescriptorW failed", GetLastError());
            return;
        }

        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.lpSecurityDescriptor = sd;
        sa.bInheritHandle = FALSE;

        HANDLE ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ioEvent) {
            LocalFree(sd);
            return;
        }

        const DWORD openMode = PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE;
        const DWORD pipeMode = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS;
        HANDLE hPipe = INVALID_HANDLE_VALUE;
        while (running_.load(std::memory_order_acquire)) {
            hPipe = CreateNamedPipeW(pipeName.c_str(), openMode, pipeMode, 1, 0, 512, 0, &sa);
            if (hPipe != INVALID_HANDLE_VALUE) {
                break;
            }
            const DWORD err = GetLastError();
            logDeskAlertDiag(L"CreateNamedPipeW failed", err);
            if (err == ERROR_ACCESS_DENIED || err == ERROR_PIPE_BUSY) {
                break;
            }
            if (WaitForSingleObject(stopEvent_, 500) == WAIT_OBJECT_0) {
                break;
            }
        }
        LocalFree(sd);
        if (hPipe == INVALID_HANDLE_VALUE) {
            CloseHandle(ioEvent);
            return;
        }

        while (running_.load(std::memory_order_acquire)) {
            OVERLAPPED ov{};
            ov.hEvent = ioEvent;
            ResetEvent(ioEvent);
            BOOL connected = ConnectNamedPipe(hPipe, &ov);
            if (!connected) {
                DWORD err = GetLastError();
                if (err == ERROR_IO_PENDING) {
                    HANDLE waits[2] = {stopEvent_, ioEvent};
                    DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                    if (wr != WAIT_OBJECT_0 + 1) {
                        CancelIoEx(hPipe, &ov);
                        DWORD dummy = 0;
                        GetOverlappedResult(hPipe, &ov, &dummy, TRUE);
                        break;
                    }
                    DWORD dummy = 0;
                    connected = GetOverlappedResult(hPipe, &ov, &dummy, FALSE);
                } else if (err == ERROR_PIPE_CONNECTED) {
                    connected = TRUE;
                } else {
                    if (WaitForSingleObject(stopEvent_, 50) == WAIT_OBJECT_0) {
                        break;
                    }
                    continue;
                }
            }

            if (connected && running_.load(std::memory_order_acquire)) {
                char buf[256]{};
                size_t total = 0;
                while (total < sizeof(buf) - 1 && running_.load(std::memory_order_acquire)) {
                    OVERLAPPED rov{};
                    rov.hEvent = ioEvent;
                    ResetEvent(ioEvent);
                    DWORD got = 0;
                    BOOL rdOk = ReadFile(hPipe, buf + total, static_cast<DWORD>(sizeof(buf) - 1 - total), &got, &rov);
                    if (!rdOk) {
                        DWORD rerr = GetLastError();
                        if (rerr == ERROR_IO_PENDING) {
                            HANDLE waits[2] = {stopEvent_, ioEvent};
                            DWORD wr = WaitForMultipleObjects(2, waits, FALSE, 500);
                            if (wr != WAIT_OBJECT_0 + 1) {
                                CancelIoEx(hPipe, &rov);
                                DWORD dummy = 0;
                                GetOverlappedResult(hPipe, &rov, &dummy, TRUE);
                                break;
                            }
                            if (!GetOverlappedResult(hPipe, &rov, &got, FALSE)) {
                                break;
                            }
                        } else {
                            break;
                        }
                    }
                    if (got == 0) break;
                    total += static_cast<size_t>(got);
                    if (std::find(buf, buf + total, '\n') != buf + total) {
                        break;
                    }
                }
                if (total > 0 && callback_) {
                    DeskAlertRequest req{};
                    if (parseDeskAlertPipeLine(std::string(buf, total), req)) {
                        callback_(req);
                    }
                }
            }
            DisconnectNamedPipe(hPipe);
        }
        CloseHandle(hPipe);
        CloseHandle(ioEvent);
    }

    std::atomic<bool> running_{false};
    HANDLE stopEvent_ = nullptr;
    std::thread worker_;
    std::wstring pipeNameOverride_;
    Callback callback_;
};

#endif // _WIN32

} // namespace nomi
