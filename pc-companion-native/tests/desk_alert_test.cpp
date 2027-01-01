#include "../src/desk_alert.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>

#ifdef _WIN32
namespace {

std::wstring makeIsolatedTestPipeName(int testId) {
    return L"\\\\.\\pipe\\NomiWatchMic_Alert_Test_" + std::to_wstring(GetCurrentProcessId()) + L"_" +
           std::to_wstring(testId);
}

} // namespace
#endif

int main() {
    using namespace nomi;

    // 1. Pipe line parse & format round-trip
    {
        DeskAlertRequest req{};
        assert(parseDeskAlertPipeLine("success|Build OK!\r\n", req));
        assert(req.kind == DESK_ALERT_SUCCESS);
        assert(req.utf8Label == "Build OK!");

        assert(parseDeskAlertPipeLine("fail|Tests red\t3 failed\n", req));
        assert(req.kind == DESK_ALERT_ERROR);
        assert(req.utf8Label == "Tests red 3 failed");

        assert(parseDeskAlertPipeLine("door|DOOR -6.5Pa", req));
        assert(req.kind == DESK_ALERT_DOOR);
        assert(req.utf8Label == "DOOR -6.5Pa");

        // Plain line without prefix defaults to info
        assert(parseDeskAlertPipeLine("Claude finished task", req));
        assert(req.kind == DESK_ALERT_INFO);
        assert(req.utf8Label == "Claude finished task");

        assert(!parseDeskAlertPipeLine("   \r\n", req));
    }

    // 2. CLI argument parsing
    {
        DeskAlertRequest req{};
        assert(parseDeskAlertCliArgs({L"NomiWatchMic.exe", L"--alert", L"success", L"Cargo", L"Build", L"OK"}, req));
        assert(req.kind == DESK_ALERT_SUCCESS);
        assert(req.utf8Label == "Cargo Build OK");

        assert(parseDeskAlertCliArgs({L"NomiWatchMic.exe", L"--alert", L"error", L"Lint", L"Failed"}, req));
        assert(req.kind == DESK_ALERT_ERROR);
        assert(req.utf8Label == "Lint Failed");

        assert(parseDeskAlertCliArgs({L"NomiWatchMic.exe", L"--alert", L"Deploy", L"Done"}, req));
        assert(req.kind == DESK_ALERT_INFO);
        assert(req.utf8Label == "Deploy Done");

        assert(!parseDeskAlertCliArgs({L"NomiWatchMic.exe", L"--minimized"}, req));
    }

    // 3. UTF-8 multi-byte truncation safety on encodeDeskAlertPayload (<= 64 bytes)
    {
        // 30 Chinese characters = 90 bytes in UTF-8 -> must truncate cleanly on 3-byte boundary (63 bytes = 21 chars)
        std::string zh;
        for (int i = 0; i < 30; ++i) {
            zh.append("\xE7\xBC\x96"); // U+7F16 '编' (3 bytes)
        }
        uint8_t buf[DESK_ALERT_HEADER_LEN + DESK_ALERT_MAX_LABEL_BYTES]{};
        size_t n = encodeDeskAlertPayload(DESK_ALERT_SUCCESS, zh, buf, sizeof(buf));
        assert(n == DESK_ALERT_HEADER_LEN + 63);
        assert(buf[0] == DESK_ALERT_VERSION);
        assert(buf[1] == DESK_ALERT_SUCCESS);
        assert(buf[2] == 63);
    }

    // 4. Pipe reply formatting & parsing round-trips
    {
        const DeskAlertStatus statuses[] = {
            DeskAlertStatus::Ok,      DeskAlertStatus::Disconnected, DeskAlertStatus::QueueFull,
            DeskAlertStatus::Invalid, DeskAlertStatus::Timeout,      DeskAlertStatus::ServerUnavailable,
            DeskAlertStatus::IoError, DeskAlertStatus::SendFailed,
        };
        for (DeskAlertStatus st : statuses) {
            std::string wire = formatDeskAlertPipeReply(st);
            assert(!wire.empty() && wire.back() == '\n');
            assert(parseDeskAlertPipeReply(wire) == st);
            assert(deskAlertStatusReasonAscii(st)[0] != '\0');
            assert(deskAlertStatusReasonWide(st)[0] != L'\0');
        }
        assert(parseDeskAlertPipeReply("OK\r\n") == DeskAlertStatus::Ok);
        assert(parseDeskAlertPipeReply("  ERR:DISCONNECTED \r\n") == DeskAlertStatus::Disconnected);
        assert(parseDeskAlertPipeReply("ERR:SEND_FAILED\n") == DeskAlertStatus::SendFailed);
        assert(parseDeskAlertPipeReply("") == DeskAlertStatus::IoError);
        assert(parseDeskAlertPipeReply("ERR:UNKNOWN\n") == DeskAlertStatus::IoError);
        DeskAlertSendResult errRes{DeskAlertStatus::Disconnected, "ERR:DISCONNECTED"};
        std::string errMsg = formatDeskAlertCliError(errRes);
        assert(errMsg.find("watch_disconnected") != std::string::npos);
        assert(errMsg.find("ERR:DISCONNECTED") != std::string::npos);
    }

#ifdef _WIN32
    // 5. Bidirectional named pipe round-trip on an isolated pipe name (never touches user's running companion)
    {
        const std::wstring pipeName = makeIsolatedTestPipeName(1);
        DeskAlertPipeServer server;
        DeskAlertStatus nextReply = DeskAlertStatus::Ok;
        DeskAlertRequest lastReq{};
        server.start(
            [&](const DeskAlertRequest& req) -> DeskAlertStatus {
                lastReq = req;
                return nextReply;
            },
            pipeName);

        DeskAlertRequest okReq{DESK_ALERT_INFO, "Connected test"};
        DeskAlertSendResult r1 = sendDeskAlertViaPipeEx(okReq, 1500u, pipeName.c_str());
        assert(r1.ok());
        assert(r1.status == DeskAlertStatus::Ok);
        assert(r1.rawReply == "OK");
        assert(lastReq.kind == DESK_ALERT_INFO);
        assert(lastReq.utf8Label == "Connected test");

        nextReply = DeskAlertStatus::Disconnected;
        DeskAlertSendResult r2 =
            sendDeskAlertViaPipeEx(DeskAlertRequest{DESK_ALERT_DOOR, "Door test"}, 1500u, pipeName.c_str());
        assert(!r2.ok());
        assert(r2.status == DeskAlertStatus::Disconnected);
        assert(r2.rawReply == "ERR:DISCONNECTED");

        nextReply = DeskAlertStatus::QueueFull;
        DeskAlertSendResult r3 =
            sendDeskAlertViaPipeEx(DeskAlertRequest{DESK_ALERT_ERROR, "Queue test"}, 1500u, pipeName.c_str());
        assert(!r3.ok());
        assert(r3.status == DeskAlertStatus::QueueFull);
        assert(r3.rawReply == "ERR:QUEUE_FULL");

        nextReply = DeskAlertStatus::SendFailed;
        DeskAlertSendResult r4 =
            sendDeskAlertViaPipeEx(DeskAlertRequest{DESK_ALERT_INFO, "SendFail test"}, 1500u, pipeName.c_str());
        assert(!r4.ok());
        assert(r4.status == DeskAlertStatus::SendFailed);
        assert(r4.rawReply == "ERR:SEND_FAILED");

        server.stop();
    }

    // 6. Unread receipt must NOT block server.stop() (regression test for synchronous FlushFileBuffers)
    {
        const std::wstring pipeName = makeIsolatedTestPipeName(2);
        DeskAlertPipeServer server;
        server.start([](const DeskAlertRequest&) -> DeskAlertStatus { return DeskAlertStatus::Ok; }, pipeName);

        HANDLE hClient =
            CreateFileW(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        assert(hClient != INVALID_HANDLE_VALUE);

        const char msg[] = "info|test\n";
        DWORD written = 0;
        assert(WriteFile(hClient, msg, sizeof(msg) - 1, &written, nullptr) != FALSE);
        assert(written == sizeof(msg) - 1);

        // Wait until the 3-byte "OK\n" receipt is buffered on the pipe, then deliberately do NOT read it.
        DWORD avail = 0;
        const auto peekDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
        while (std::chrono::steady_clock::now() < peekDeadline) {
            if (PeekNamedPipe(hClient, nullptr, 0, nullptr, &avail, nullptr) && avail >= 3) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        assert(avail >= 3);

        // Keep client handle open for 1800ms on a helper thread without reading the receipt.
        std::thread holdClient([hClient]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(1800));
            CloseHandle(hClient);
        });

        const auto stopStart = std::chrono::steady_clock::now();
        server.stop();
        const auto stopMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - stopStart).count();
        assert(stopMs < 400);

        holdClient.join();
    }

    // 7. Unread receipt must still allow server to recover within bounded timeout and serve next client
    {
        const std::wstring pipeName = makeIsolatedTestPipeName(3);
        DeskAlertPipeServer server;
        server.start([](const DeskAlertRequest&) -> DeskAlertStatus { return DeskAlertStatus::Ok; }, pipeName);

        HANDLE hStuck =
            CreateFileW(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        assert(hStuck != INVALID_HANDLE_VALUE);
        const char msg[] = "info|unread\n";
        DWORD written = 0;
        assert(WriteFile(hStuck, msg, sizeof(msg) - 1, &written, nullptr) != FALSE);

        DWORD avail = 0;
        const auto peekDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
        while (std::chrono::steady_clock::now() < peekDeadline) {
            if (PeekNamedPipe(hStuck, nullptr, 0, nullptr, &avail, nullptr) && avail >= 3) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        assert(avail >= 3);

        std::thread holdStuck([hStuck]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            CloseHandle(hStuck);
        });

        DeskAlertSendResult nextRes =
            sendDeskAlertViaPipeEx(DeskAlertRequest{DESK_ALERT_SUCCESS, "After unread"}, 1500u, pipeName.c_str());
        assert(nextRes.ok());
        assert(nextRes.rawReply == "OK");

        server.stop();
        holdStuck.join();
    }

    // 8. Client cancellation/timeout safety when server does not reply within timeoutMs
    {
        const std::wstring pipeName = makeIsolatedTestPipeName(4);
        std::atomic<bool> releaseServer{false};
        HANDLE hRawServer = CreateNamedPipeW(pipeName.c_str(), PIPE_ACCESS_DUPLEX,
                                             PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 256, 512, 0, nullptr);
        assert(hRawServer != INVALID_HANDLE_VALUE);

        std::thread silentServer([hRawServer, &releaseServer]() {
            if (ConnectNamedPipe(hRawServer, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
                char buf[128]{};
                DWORD got = 0;
                ReadFile(hRawServer, buf, sizeof(buf), &got, nullptr);
                while (!releaseServer.load(std::memory_order_acquire)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
            }
            DisconnectNamedPipe(hRawServer);
            CloseHandle(hRawServer);
        });

        const auto t0 = std::chrono::steady_clock::now();
        DeskAlertSendResult res =
            sendDeskAlertViaPipeEx(DeskAlertRequest{DESK_ALERT_INFO, "Timeout check"}, 150u, pipeName.c_str());
        const auto elapsedMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        assert(!res.ok());
        assert(res.status == DeskAlertStatus::Timeout);
        assert(elapsedMs < 600);

        releaseServer.store(true, std::memory_order_release);
        silentServer.join();
    }

    // 9. Rapid reconnect stress test on isolated pipe
    {
        const std::wstring pipeName = makeIsolatedTestPipeName(5);
        std::atomic<int> receivedCount{0};
        DeskAlertPipeServer server;
        server.start(
            [&](const DeskAlertRequest&) -> DeskAlertStatus {
                receivedCount.fetch_add(1, std::memory_order_relaxed);
                return DeskAlertStatus::Ok;
            },
            pipeName);

        constexpr int kIterations = 20;
        for (int i = 0; i < kIterations; ++i) {
            DeskAlertSendResult res = sendDeskAlertViaPipeEx(
                DeskAlertRequest{DESK_ALERT_INFO, "Rapid " + std::to_string(i)}, 1500u, pipeName.c_str());
            assert(res.ok());
            assert(res.status == DeskAlertStatus::Ok);
            assert(res.rawReply == "OK");
        }
        assert(receivedCount.load(std::memory_order_relaxed) == kIterations);

        server.stop();
    }
#endif

    std::cout << "desk_alert_test PASSED\n";
    return 0;
}
