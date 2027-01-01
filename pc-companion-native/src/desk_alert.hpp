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

enum class DeskAlertStatus : uint8_t {
    Ok = 0,
    Disconnected = 1,
    QueueFull = 2,
    Invalid = 3,
    Timeout = 4,
    ServerUnavailable = 5,
    IoError = 6,
    SendFailed = 7,
};

struct DeskAlertSendResult {
    DeskAlertStatus status = DeskAlertStatus::IoError;
    std::string rawReply;

    // True when the companion accepted and dispatched the alert packet to the active watch
    // transport (USB/Wi-Fi/BT). Note: TYPE_DESK_ALERT has no watch-side delivery ACK.
    bool ok() const noexcept { return status == DeskAlertStatus::Ok; }
};

inline std::string formatDeskAlertPipeReply(DeskAlertStatus status) {
    switch (status) {
    case DeskAlertStatus::Ok:
        return "OK\n";
    case DeskAlertStatus::Disconnected:
        return "ERR:DISCONNECTED\n";
    case DeskAlertStatus::QueueFull:
        return "ERR:QUEUE_FULL\n";
    case DeskAlertStatus::Invalid:
        return "ERR:INVALID\n";
    case DeskAlertStatus::Timeout:
        return "ERR:TIMEOUT\n";
    case DeskAlertStatus::ServerUnavailable:
        return "ERR:UNAVAILABLE\n";
    case DeskAlertStatus::SendFailed:
        return "ERR:SEND_FAILED\n";
    case DeskAlertStatus::IoError:
    default:
        return "ERR:INTERNAL\n";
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
    if (s == "ERR:QUEUE_FULL") {
        return DeskAlertStatus::QueueFull;
    }
    if (s == "ERR:INVALID") {
        return DeskAlertStatus::Invalid;
    }
    if (s == "ERR:TIMEOUT") {
        return DeskAlertStatus::Timeout;
    }
    if (s == "ERR:UNAVAILABLE") {
        return DeskAlertStatus::ServerUnavailable;
    }
    if (s == "ERR:SEND_FAILED") {
        return DeskAlertStatus::SendFailed;
    }
    return DeskAlertStatus::IoError;
}

inline const char* deskAlertStatusReasonAscii(DeskAlertStatus status) {
    switch (status) {
    case DeskAlertStatus::Ok:
        return "OK";
    case DeskAlertStatus::Disconnected:
        return "watch_disconnected";
    case DeskAlertStatus::QueueFull:
        return "queue_full";
    case DeskAlertStatus::Invalid:
        return "invalid_alert";
    case DeskAlertStatus::Timeout:
        return "timeout";
    case DeskAlertStatus::ServerUnavailable:
        return "companion_not_running";
    case DeskAlertStatus::SendFailed:
        return "transport_send_failed";
    case DeskAlertStatus::IoError:
    default:
        return "pipe_io_error";
    }
}

inline const wchar_t* deskAlertStatusReasonWide(DeskAlertStatus status) {
    switch (status) {
    case DeskAlertStatus::Ok:
        return L"ok";
    case DeskAlertStatus::Disconnected:
        return L"disconnected";
    case DeskAlertStatus::QueueFull:
        return L"queue_full";
    case DeskAlertStatus::Invalid:
        return L"invalid";
    case DeskAlertStatus::Timeout:
        return L"timeout";
    case DeskAlertStatus::ServerUnavailable:
        return L"unavailable";
    case DeskAlertStatus::SendFailed:
        return L"send_failed";
    case DeskAlertStatus::IoError:
    default:
        return L"io_error";
    }
}

inline std::string formatDeskAlertCliError(const DeskAlertSendResult& res) {
    std::string errLine = std::string("Micwatch --alert failed: ") + deskAlertStatusReasonAscii(res.status);
    if (!res.rawReply.empty()) {
        errLine += " (" + res.rawReply + ")";
    }
    errLine.push_back('\n');
    return errLine;
}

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
            std::string firstUtf8 = wideToUtf8(args[i + 1]);
            if (parseDeskAlertKindAscii(firstUtf8, parsedKind)) {
                out.kind = parsedKind;
                msgStart = i + 2;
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
    }
    return false;
}

#ifdef _WIN32

inline void cancelOverlappedIoAndWait(HANDLE hPipe, OVERLAPPED& ov) {
    // Request cancellation of this specific overlapped operation and block until the kernel
    // finishes unwinding the IRP (or returns immediately if it already completed), ensuring
    // the kernel no longer references ov, its event handle, or the caller's I/O buffer before
    // they are reused or go out of scope.
    CancelIoEx(hPipe, &ov);
    DWORD dummy = 0;
    GetOverlappedResult(hPipe, &ov, &dummy, TRUE);
}

inline DeskAlertSendResult sendDeskAlertViaPipeEx(const DeskAlertRequest& req, uint32_t timeoutMs = 1500u,
                                                  const wchar_t* pipeName = kDeskAlertPipeName) {
    DeskAlertSendResult result{};
    const wchar_t* targetPipe = (pipeName && pipeName[0] != L'\0') ? pipeName : kDeskAlertPipeName;
    std::string line = formatDeskAlertPipeLine(req);
    if (line.empty()) {
        result.status = DeskAlertStatus::Invalid;
        return result;
    }

    const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(timeoutMs);
    auto remainingMs = [deadline]() -> DWORD {
        const ULONGLONG now = GetTickCount64();
        return (now >= deadline) ? 0u : static_cast<DWORD>(deadline - now);
    };

    HANDLE hPipe = INVALID_HANDLE_VALUE;
    while (true) {
        hPipe = CreateFileW(targetPipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED,
                            nullptr);
        if (hPipe != INVALID_HANDLE_VALUE) {
            break;
        }
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND) {
            result.status = DeskAlertStatus::ServerUnavailable;
            return result;
        }
        if (err != ERROR_PIPE_BUSY) {
            result.status = DeskAlertStatus::IoError;
            return result;
        }
        DWORD waitMs = remainingMs();
        if (waitMs == 0 || !WaitNamedPipeW(targetPipe, waitMs)) {
            DWORD werr = GetLastError();
            result.status =
                (werr == ERROR_FILE_NOT_FOUND) ? DeskAlertStatus::ServerUnavailable : DeskAlertStatus::Timeout;
            return result;
        }
    }

    HANDLE ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ioEvent) {
        CloseHandle(hPipe);
        result.status = DeskAlertStatus::IoError;
        return result;
    }

    bool writeOk = false;
    {
        if (remainingMs() == 0) {
            CloseHandle(ioEvent);
            CloseHandle(hPipe);
            result.status = DeskAlertStatus::Timeout;
            return result;
        }
        OVERLAPPED wov{};
        wov.hEvent = ioEvent;
        ResetEvent(ioEvent);
        DWORD written = 0;
        BOOL ok = WriteFile(hPipe, line.data(), static_cast<DWORD>(line.size()), &written, &wov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                DWORD waitMs = remainingMs();
                DWORD wr = WaitForSingleObject(ioEvent, waitMs);
                if (wr == WAIT_OBJECT_0) {
                    ok = GetOverlappedResult(hPipe, &wov, &written, FALSE);
                } else {
                    cancelOverlappedIoAndWait(hPipe, wov);
                    result.status = DeskAlertStatus::Timeout;
                    CloseHandle(ioEvent);
                    CloseHandle(hPipe);
                    return result;
                }
            }
        }
        writeOk = (ok != FALSE && written == static_cast<DWORD>(line.size()));
    }

    if (!writeOk) {
        CloseHandle(ioEvent);
        CloseHandle(hPipe);
        result.status = DeskAlertStatus::IoError;
        return result;
    }

    char replyBuf[128]{};
    size_t total = 0;
    bool timedOut = false;
    while (total < sizeof(replyBuf) - 1) {
        DWORD waitMs = remainingMs();
        if (waitMs == 0) {
            timedOut = true;
            break;
        }
        OVERLAPPED rov{};
        rov.hEvent = ioEvent;
        ResetEvent(ioEvent);
        DWORD got = 0;
        BOOL rdOk = ReadFile(hPipe, replyBuf + total, static_cast<DWORD>(sizeof(replyBuf) - 1 - total), &got, &rov);
        if (!rdOk) {
            DWORD rerr = GetLastError();
            if (rerr == ERROR_IO_PENDING) {
                DWORD wr = WaitForSingleObject(ioEvent, waitMs);
                if (wr != WAIT_OBJECT_0) {
                    cancelOverlappedIoAndWait(hPipe, rov);
                    timedOut = true;
                    break;
                }
                if (!GetOverlappedResult(hPipe, &rov, &got, FALSE)) {
                    break;
                }
            } else {
                break;
            }
        }
        if (got == 0) {
            break;
        }
        total += static_cast<size_t>(got);
        if (std::find(replyBuf, replyBuf + total, '\n') != replyBuf + total) {
            break;
        }
    }

    CloseHandle(ioEvent);
    CloseHandle(hPipe);

    if (total == 0) {
        result.status = timedOut ? DeskAlertStatus::Timeout : DeskAlertStatus::IoError;
        return result;
    }

    result.rawReply.assign(replyBuf, total);
    while (!result.rawReply.empty() && (result.rawReply.back() == '\r' || result.rawReply.back() == '\n')) {
        result.rawReply.pop_back();
    }
    result.status = parseDeskAlertPipeReply(result.rawReply);
    return result;
}

inline bool sendDeskAlertViaPipe(const DeskAlertRequest& req, uint32_t timeoutMs = 1500u,
                                 const wchar_t* pipeName = kDeskAlertPipeName) {
    return sendDeskAlertViaPipeEx(req, timeoutMs, pipeName).ok();
}

/**
 * Local-only bidirectional Windows Named Pipe server (PIPE_ACCESS_DUPLEX | PIPE_REJECT_REMOTE_CLIENTS)
 * using overlapped I/O so it consumes zero idle CPU, returns synchronous single-line receipts,
 * keeps teardown bounded even if a peer does not read the receipt, and shuts down immediately
 * when stop() is called.
 */
class DeskAlertPipeServer {
public:
    using Callback = std::function<DeskAlertStatus(const DeskAlertRequest&)>;

    DeskAlertPipeServer() = default;
    ~DeskAlertPipeServer() { stop(); }

    DeskAlertPipeServer(const DeskAlertPipeServer&) = delete;
    DeskAlertPipeServer& operator=(const DeskAlertPipeServer&) = delete;

    void start(Callback cb, std::wstring pipeName = kDeskAlertPipeName) {
        stop();
        callback_ = std::move(cb);
        pipeName_ = pipeName.empty() ? std::wstring(kDeskAlertPipeName) : std::move(pipeName);
        stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        readyEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stopEvent_ || !readyEvent_) {
            if (stopEvent_) {
                CloseHandle(stopEvent_);
                stopEvent_ = nullptr;
            }
            if (readyEvent_) {
                CloseHandle(readyEvent_);
                readyEvent_ = nullptr;
            }
            return;
        }
        running_.store(true, std::memory_order_release);
        worker_ = std::thread(&DeskAlertPipeServer::serveLoop, this);
        WaitForSingleObject(readyEvent_, 500);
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
        if (readyEvent_) {
            CloseHandle(readyEvent_);
            readyEvent_ = nullptr;
        }
        callback_ = nullptr;
    }

private:
    static constexpr DWORD kPipeIoTimeoutMs = 500u;

    bool writeReply(HANDLE hPipe, HANDLE ioEvent, DeskAlertStatus status) {
        const std::string reply = formatDeskAlertPipeReply(status);
        OVERLAPPED wov{};
        wov.hEvent = ioEvent;
        ResetEvent(ioEvent);
        DWORD written = 0;
        BOOL wrOk = WriteFile(hPipe, reply.data(), static_cast<DWORD>(reply.size()), &written, &wov);
        if (!wrOk) {
            DWORD werr = GetLastError();
            if (werr == ERROR_IO_PENDING) {
                HANDLE waits[2] = {stopEvent_, ioEvent};
                DWORD wr = WaitForMultipleObjects(2, waits, FALSE, kPipeIoTimeoutMs);
                if (wr != WAIT_OBJECT_0 + 1) {
                    cancelOverlappedIoAndWait(hPipe, wov);
                    return false;
                }
                if (!GetOverlappedResult(hPipe, &wov, &written, FALSE)) {
                    return false;
                }
            } else {
                return false;
            }
        }
        return written == static_cast<DWORD>(reply.size());
    }

    void waitForClientCloseBounded(HANDLE hPipe, HANDLE ioEvent) {
        if (!running_.load(std::memory_order_acquire)) {
            return;
        }
        // Wait boundedly for the client to finish reading the reply and close its handle
        // (completing ReadFile immediately with ERROR_BROKEN_PIPE). Unlike FlushFileBuffers,
        // this wakes immediately on stopEvent_ and caps teardown at kPipeIoTimeoutMs when a
        // client never reads the receipt.
        char drainByte = 0;
        OVERLAPPED eofOv{};
        eofOv.hEvent = ioEvent;
        ResetEvent(ioEvent);
        DWORD got = 0;
        BOOL rdOk = ReadFile(hPipe, &drainByte, 1, &got, &eofOv);
        if (!rdOk) {
            DWORD rerr = GetLastError();
            if (rerr == ERROR_IO_PENDING) {
                HANDLE waits[2] = {stopEvent_, ioEvent};
                DWORD wr = WaitForMultipleObjects(2, waits, FALSE, kPipeIoTimeoutMs);
                if (wr != WAIT_OBJECT_0 + 1) {
                    cancelOverlappedIoAndWait(hPipe, eofOv);
                    return;
                }
                GetOverlappedResult(hPipe, &eofOv, &got, FALSE);
            }
        }
    }

    void serveLoop() {
        HANDLE ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ioEvent) {
            if (readyEvent_) {
                SetEvent(readyEvent_);
            }
            return;
        }
        bool signaledReady = false;
        HANDLE hPipe = INVALID_HANDLE_VALUE;
        while (running_.load(std::memory_order_acquire)) {
            if (hPipe == INVALID_HANDLE_VALUE) {
                DWORD openMode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED;
                DWORD pipeMode = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS;
                hPipe = CreateNamedPipeW(pipeName_.c_str(), openMode, pipeMode, PIPE_UNLIMITED_INSTANCES, 256, 512, 0,
                                         nullptr);
                if (!signaledReady && readyEvent_) {
                    SetEvent(readyEvent_);
                    signaledReady = true;
                }
                if (hPipe == INVALID_HANDLE_VALUE) {
                    WaitForSingleObject(stopEvent_, 500);
                    continue;
                }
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
                        cancelOverlappedIoAndWait(hPipe, ov);
                        break;
                    }
                    DWORD dummy = 0;
                    connected = GetOverlappedResult(hPipe, &ov, &dummy, FALSE);
                } else if (err == ERROR_PIPE_CONNECTED) {
                    connected = TRUE;
                } else {
                    CloseHandle(hPipe);
                    hPipe = INVALID_HANDLE_VALUE;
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
                            DWORD wr = WaitForMultipleObjects(2, waits, FALSE, kPipeIoTimeoutMs);
                            if (wr != WAIT_OBJECT_0 + 1) {
                                cancelOverlappedIoAndWait(hPipe, rov);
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
                if (total > 0 && running_.load(std::memory_order_acquire)) {
                    DeskAlertRequest req{};
                    DeskAlertStatus replyStatus = DeskAlertStatus::Invalid;
                    if (parseDeskAlertPipeLine(std::string(buf, total), req)) {
                        replyStatus = callback_ ? callback_(req) : DeskAlertStatus::ServerUnavailable;
                    }
                    if (writeReply(hPipe, ioEvent, replyStatus)) {
                        waitForClientCloseBounded(hPipe, ioEvent);
                    }
                }
            }
            if (!DisconnectNamedPipe(hPipe)) {
                CloseHandle(hPipe);
                hPipe = INVALID_HANDLE_VALUE;
            }
        }
        if (hPipe != INVALID_HANDLE_VALUE) {
            DisconnectNamedPipe(hPipe);
            CloseHandle(hPipe);
        }
        CloseHandle(ioEvent);
    }

    std::atomic<bool> running_{false};
    HANDLE stopEvent_ = nullptr;
    HANDLE readyEvent_ = nullptr;
    std::wstring pipeName_{kDeskAlertPipeName};
    std::thread worker_;
    Callback callback_;
};

#endif // _WIN32

} // namespace nomi
