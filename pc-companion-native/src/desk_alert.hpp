#pragma once

#include "protocol.hpp"
#include "win32_text_file_utils.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <functional>
#include <string>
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
#endif

namespace nomi {

constexpr wchar_t kDeskAlertPipeName[] = L"\\\\.\\pipe\\NomiWatchMic_Alert_v1";

struct DeskAlertRequest {
    uint8_t kind = DESK_ALERT_INFO;
    std::string utf8Label;
};

inline const char* deskAlertKindToAscii(uint8_t kind) {
    switch (kind) {
    case DESK_ALERT_SUCCESS:
        return "success";
    case DESK_ALERT_ERROR:
        return "error";
    case DESK_ALERT_DOOR:
        return "door";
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

inline std::string wideToUtf8Portable(const std::wstring& w) {
    if (w.empty()) return "";
#ifdef _WIN32
    return wideToUtf8(w);
#else
    std::string out;
    out.reserve(w.size());
    for (wchar_t wc : w) {
        uint32_t cp = static_cast<uint32_t>(wc);
        if (cp < 0x80u) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800u) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }
    return out;
#endif
}

/**
 * Parses CLI arguments for one-shot alert delivery:
 *   --alert <success|error|info|door> [label...]
 *   --alert <label...>  (defaults kind to info)
 */
inline bool parseDeskAlertCliArgs(const std::vector<std::wstring>& args, DeskAlertRequest& out) {
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == L"--alert") {
            if (i + 1 >= args.size()) {
                out.kind = DESK_ALERT_INFO;
                out.utf8Label = "Alert";
                return true;
            }
            size_t msgStart = i + 1;
            uint8_t parsedKind = DESK_ALERT_INFO;
            std::string firstUtf8 = wideToUtf8Portable(args[i + 1]);
            if (parseDeskAlertKindAscii(firstUtf8, parsedKind)) {
                out.kind = parsedKind;
                msgStart = i + 2;
            } else {
                out.kind = DESK_ALERT_INFO;
            }
            std::string combined;
            for (size_t j = msgStart; j < args.size(); ++j) {
                if (!combined.empty()) combined.push_back(' ');
                combined.append(wideToUtf8Portable(args[j]));
            }
            out.utf8Label = sanitizeDeskAlertLabelUtf8(combined);
            if (out.utf8Label.empty()) {
                out.utf8Label = deskAlertKindToAscii(out.kind);
            }
            return true;
        }
    }
    return false;
}

enum class DeskAlertStatus {
    Ok,
    Disconnected,
    Invalid,
    PipeError,
};

struct DeskAlertPipeResult {
    DeskAlertStatus status = DeskAlertStatus::PipeError;
    std::string errorMessage;

    bool ok() const { return status == DeskAlertStatus::Ok; }
};

inline std::string formatDeskAlertPipeReply(DeskAlertStatus status) {
    switch (status) {
    case DeskAlertStatus::Ok:
        return "OK\n";
    case DeskAlertStatus::Disconnected:
        return "ERR:DISCONNECTED\n";
    case DeskAlertStatus::Invalid:
        return "ERR:INVALID\n";
    case DeskAlertStatus::PipeError:
    default:
        return "ERR:PIPE\n";
    }
}

inline DeskAlertStatus parseDeskAlertPipeReply(const std::string& rawReply) {
    std::string s = rawReply;
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == '\0' ||
                          std::isspace(static_cast<unsigned char>(s.back())))) {
        s.pop_back();
    }
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    s = s.substr(start);
    if (s == "OK") {
        return DeskAlertStatus::Ok;
    }
    if (s == "ERR:DISCONNECTED") {
        return DeskAlertStatus::Disconnected;
    }
    if (s == "ERR:INVALID") {
        return DeskAlertStatus::Invalid;
    }
    return DeskAlertStatus::PipeError;
}

inline std::string deskAlertErrorMessage(DeskAlertStatus status) {
    switch (status) {
    case DeskAlertStatus::Ok:
        return "";
    case DeskAlertStatus::Disconnected:
        return "ERR:DISCONNECTED: No watch transport is currently connected.";
    case DeskAlertStatus::Invalid:
        return "ERR:INVALID: Alert payload was rejected by Micwatch companion.";
    case DeskAlertStatus::PipeError:
    default:
        return "ERR:PIPE: Failed to communicate with Micwatch companion alert pipe.";
    }
}

inline std::string handleDeskAlertPipeLine(const std::string& rawLine,
                                           const std::function<DeskAlertStatus(const DeskAlertRequest&)>& handler) {
    DeskAlertRequest req{};
    if (!parseDeskAlertPipeLine(rawLine, req)) {
        return formatDeskAlertPipeReply(DeskAlertStatus::Invalid);
    }
    if (!handler) {
        return formatDeskAlertPipeReply(DeskAlertStatus::Disconnected);
    }
    return formatDeskAlertPipeReply(handler(req));
}

#ifdef _WIN32

inline DeskAlertPipeResult sendDeskAlertViaPipe(const DeskAlertRequest& req, uint32_t timeoutMs = 1500u) {
    std::string line = formatDeskAlertPipeLine(req);
    if (line.empty()) {
        return {DeskAlertStatus::Invalid, deskAlertErrorMessage(DeskAlertStatus::Invalid)};
    }

    if (!WaitNamedPipeW(kDeskAlertPipeName, static_cast<DWORD>(timeoutMs))) {
        return {DeskAlertStatus::PipeError, "ERR:PIPE: Micwatch companion is not running or alert pipe timed out."};
    }
    HANDLE hPipe = CreateFileW(kDeskAlertPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hPipe == INVALID_HANDLE_VALUE) {
        return {DeskAlertStatus::PipeError, "ERR:PIPE: Unable to open Micwatch alert pipe."};
    }
    DWORD written = 0;
    BOOL ok = WriteFile(hPipe, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    if (!ok || written != static_cast<DWORD>(line.size())) {
        CloseHandle(hPipe);
        return {DeskAlertStatus::PipeError, "ERR:PIPE: Failed to write alert request to Micwatch companion."};
    }
    FlushFileBuffers(hPipe);

    char replyBuf[128]{};
    size_t totalRead = 0;
    while (totalRead < sizeof(replyBuf) - 1) {
        DWORD got = 0;
        BOOL rdOk =
            ReadFile(hPipe, replyBuf + totalRead, static_cast<DWORD>(sizeof(replyBuf) - 1 - totalRead), &got, nullptr);
        if (!rdOk || got == 0) {
            break;
        }
        totalRead += static_cast<size_t>(got);
        if (std::find(replyBuf, replyBuf + totalRead, '\n') != replyBuf + totalRead) {
            break;
        }
    }
    CloseHandle(hPipe);

    DeskAlertStatus status = parseDeskAlertPipeReply(std::string(replyBuf, totalRead));
    return {status, deskAlertErrorMessage(status)};
}

/**
 * Local-only Windows Named Pipe server (PIPE_REJECT_REMOTE_CLIENTS) using overlapped I/O
 * so it consumes zero idle CPU and shuts down immediately when stop() is called.
 * Uses PIPE_ACCESS_DUPLEX to return a synchronous single-line delivery status to callers.
 */
class DeskAlertPipeServer {
public:
    using Callback = std::function<DeskAlertStatus(const DeskAlertRequest&)>;

    DeskAlertPipeServer() = default;
    ~DeskAlertPipeServer() { stop(); }

    DeskAlertPipeServer(const DeskAlertPipeServer&) = delete;
    DeskAlertPipeServer& operator=(const DeskAlertPipeServer&) = delete;

    void start(Callback cb) {
        stop();
        callback_ = std::move(cb);
        stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stopEvent_) {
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
        callback_ = nullptr;
    }

private:
    bool writeReplyOverlapped(HANDLE hPipe, HANDLE ioEvent, const std::string& reply) {
        size_t sent = 0;
        while (sent < reply.size() && running_.load(std::memory_order_acquire)) {
            OVERLAPPED wov{};
            wov.hEvent = ioEvent;
            ResetEvent(ioEvent);
            DWORD wrote = 0;
            BOOL wrOk = WriteFile(hPipe, reply.data() + sent, static_cast<DWORD>(reply.size() - sent), &wrote, &wov);
            if (!wrOk) {
                DWORD werr = GetLastError();
                if (werr == ERROR_IO_PENDING) {
                    HANDLE waits[2] = {stopEvent_, ioEvent};
                    DWORD wr = WaitForMultipleObjects(2, waits, FALSE, 500);
                    if (wr != WAIT_OBJECT_0 + 1) {
                        CancelIoEx(hPipe, &wov);
                        return false;
                    }
                    if (!GetOverlappedResult(hPipe, &wov, &wrote, FALSE)) {
                        return false;
                    }
                } else {
                    return false;
                }
            }
            if (wrote == 0) {
                return false;
            }
            sent += static_cast<size_t>(wrote);
        }
        FlushFileBuffers(hPipe);
        return sent == reply.size();
    }

    void serveLoop() {
        HANDLE ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ioEvent) {
            return;
        }
        while (running_.load(std::memory_order_acquire)) {
            DWORD openMode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED;
            DWORD pipeMode = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS;
            HANDLE hPipe = CreateNamedPipeW(kDeskAlertPipeName, openMode, pipeMode, 4, 512, 512, 0, nullptr);
            if (hPipe == INVALID_HANDLE_VALUE) {
                WaitForSingleObject(stopEvent_, 500);
                continue;
            }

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
                        CloseHandle(hPipe);
                        break;
                    }
                    DWORD dummy = 0;
                    connected = GetOverlappedResult(hPipe, &ov, &dummy, FALSE);
                } else if (err == ERROR_PIPE_CONNECTED) {
                    connected = TRUE;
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
                std::string reply = (total > 0) ? handleDeskAlertPipeLine(std::string(buf, total), callback_)
                                                : formatDeskAlertPipeReply(DeskAlertStatus::Invalid);
                writeReplyOverlapped(hPipe, ioEvent, reply);
            }
            DisconnectNamedPipe(hPipe);
            CloseHandle(hPipe);
        }
        CloseHandle(ioEvent);
    }

    std::atomic<bool> running_{false};
    HANDLE stopEvent_ = nullptr;
    std::thread worker_;
    Callback callback_;
};

#endif // _WIN32

} // namespace nomi
