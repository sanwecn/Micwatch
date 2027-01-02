#include "../src/desk_alert.hpp"

#include <cassert>
#include <iostream>
#ifdef _WIN32
#include <chrono>
#include <condition_variable>
#include <mutex>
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

        assert(parseDeskAlertCliArgs({L"NomiWatchMic.exe", L"--alert", L"strong", L"Meeting"}, req));
        assert(req.kind == DESK_ALERT_STRONG);
        assert(formatDeskAlertPipeLine(req) == "strong|Meeting\n");
        assert(parseDeskAlertPipeLine("strong|Meeting\n", req));
        assert(req.kind == DESK_ALERT_STRONG && req.utf8Label == "Meeting");
        uint8_t payload[DESK_ALERT_HEADER_LEN + DESK_ALERT_MAX_LABEL_BYTES]{};
        assert(encodeDeskAlertPayload(req.kind, req.utf8Label, payload, sizeof(payload)) == DESK_ALERT_HEADER_LEN + 7);
        assert(payload[1] == 0x05);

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

        // 2b. Optional --alert-timeout-ms parsing before --alert
        uint32_t timeoutMs = 0;
        bool invalidOpt = false;
        assert(parseDeskAlertCliArgs({L"NomiWatchMic.exe", L"--alert", L"strong", L"Default"}, req, &timeoutMs,
                                     &invalidOpt));
        assert(!invalidOpt);
        assert(timeoutMs == kDefaultDeskAlertTimeoutMs);
        assert(req.kind == DESK_ALERT_STRONG && req.utf8Label == "Default");

        assert(
            parseDeskAlertCliArgs({L"NomiWatchMic.exe", L"--alert-timeout-ms", L"50", L"--alert", L"strong", L"Fast"},
                                  req, &timeoutMs, &invalidOpt));
        assert(!invalidOpt);
        assert(timeoutMs == 50u);
        assert(req.kind == DESK_ALERT_STRONG && req.utf8Label == "Fast");

        assert(parseDeskAlertCliArgs({L"NomiWatchMic.exe", L"--alert-timeout-ms=5000", L"--alert", L"strong", L"Long"},
                                     req, &timeoutMs, &invalidOpt));
        assert(!invalidOpt);
        assert(timeoutMs == 5000u);
        assert(req.kind == DESK_ALERT_STRONG && req.utf8Label == "Long");

        assert(parseDeskAlertCliArgs(
            {L"NomiWatchMic.exe", L"--alert-timeout-ms", L"0", L"--alert", L"strong", L"Immediate"}, req, &timeoutMs,
            &invalidOpt));
        assert(!invalidOpt);
        assert(timeoutMs == 0u);
        assert(req.kind == DESK_ALERT_STRONG && req.utf8Label == "Immediate");

        // Alert message text starting with --alert-timeout-ms after --alert must remain message text
        assert(parseDeskAlertCliArgs({L"NomiWatchMic.exe", L"--alert", L"strong", L"--alert-timeout-ms", L"50"}, req,
                                     &timeoutMs, &invalidOpt));
        assert(!invalidOpt);
        assert(timeoutMs == kDefaultDeskAlertTimeoutMs);
        assert(req.kind == DESK_ALERT_STRONG && req.utf8Label == "--alert-timeout-ms 50");

        // Invalid timeout values before --alert must flag invalidOpt without falling through to GUI
        const std::vector<std::vector<std::wstring>> invalidTimeoutCases = {
            {L"NomiWatchMic.exe", L"--alert-timeout-ms", L"--alert", L"strong", L"Missing"},
            {L"NomiWatchMic.exe", L"--alert-timeout-ms", L"-1", L"--alert", L"strong", L"Neg"},
            {L"NomiWatchMic.exe", L"--alert-timeout-ms", L"abc", L"--alert", L"strong", L"Alpha"},
            {L"NomiWatchMic.exe", L"--alert-timeout-ms=", L"--alert", L"strong", L"Empty"},
            {L"NomiWatchMic.exe", L"--alert-timeout-ms=4294967295", L"--alert", L"strong", L"Infinite"},
            {L"NomiWatchMic.exe", L"--alert-timeout-ms=99999999999999999999", L"--alert", L"strong", L"Overflow"},
        };
        for (const auto& badCase : invalidTimeoutCases) {
            invalidOpt = false;
            assert(parseDeskAlertCliArgs(badCase, req, &timeoutMs, &invalidOpt));
            assert(invalidOpt);
        }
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

    // 4. Per-user SID pipe name and SDDL formatting & validation
    {
        const std::wstring localSid = L"S-1-5-21-3623811015-3361044348-30300820-1013";
        assert(isValidDeskAlertUserSid(localSid));
        assert(formatDeskAlertPipeNameForSid(localSid) ==
               L"\\\\.\\pipe\\NomiWatchMic_Alert_v1_S-1-5-21-3623811015-3361044348-30300820-1013");
        assert(formatDeskAlertPipeSddlForSid(localSid) ==
               L"D:P(A;;GA;;;SY)(A;;GA;;;S-1-5-21-3623811015-3361044348-30300820-1013)");

        // Entra ID / Azure AD user SID and short well-known SID
        const std::wstring entraSid = L"S-1-12-1-123456-789012-345678-901234";
        assert(isValidDeskAlertUserSid(entraSid));
        assert(formatDeskAlertPipeNameForSid(entraSid) ==
               L"\\\\.\\pipe\\NomiWatchMic_Alert_v1_S-1-12-1-123456-789012-345678-901234");
        assert(formatDeskAlertPipeSddlForSid(entraSid) ==
               L"D:P(A;;GA;;;SY)(A;;GA;;;S-1-12-1-123456-789012-345678-901234)");

        assert(isValidDeskAlertUserSid(L"S-1-5-18"));
        assert(isValidDeskAlertUserSid(L"S-1-0x1234abcd-5"));

        // Reject empty, malformed, path traversal, SDDL injection, and oversized SIDs
        const std::vector<std::wstring> invalidSids = {
            L"",
            L"S-",
            L"S-1",
            L"S-1-",
            L"S-1--5",
            L"S--1-5",
            L"s-1-5-18",
            L"1-5-18",
            L"S-1-0x-5",
            L"S-1-0xGHIJ-5",
            L"S-1-5-18 ",
            L" S-1-5-18",
            L"S-1-5-18\\..\\evil",
            L"S-1-5-18/evil",
            L"S-1-5-18)(A;;GA;;;WD)",
            L"S-1-5-18;foo",
            std::wstring(L"S-1-5-") + std::wstring(200, L'1'),
        };
        for (const auto& bad : invalidSids) {
            assert(!isValidDeskAlertUserSid(bad));
            assert(formatDeskAlertPipeNameForSid(bad).empty());
            assert(formatDeskAlertPipeSddlForSid(bad).empty());
        }
    }

#ifdef _WIN32
    // 5. Windows live named pipe isolation, single-instance occupation, first-instance flag, and multi-request delivery
    {
        const std::wstring currentSid = queryCurrentUserSidString();
        assert(isValidDeskAlertUserSid(currentSid));
        const std::wstring prodPipeName = buildCurrentUserDeskAlertPipeName();
        assert(prodPipeName == formatDeskAlertPipeNameForSid(currentSid));

        // Use independent per-run pipe names so tests never collide with a live companion instance
        const auto uniqueTick = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        const std::wstring uniqueSuffix =
            L"_test_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(uniqueTick);
        const std::wstring serverPipeName = prodPipeName + uniqueSuffix + L"_srv";
        const std::wstring firstInstPipeName = prodPipeName + uniqueSuffix + L"_first";

        std::mutex mtx;
        std::condition_variable cv;
        std::vector<DeskAlertRequest> received;

        DeskAlertPipeServer server;
        server.start(
            [&](const DeskAlertRequest& req) {
                std::lock_guard<std::mutex> lock(mtx);
                received.push_back(req);
                cv.notify_all();
            },
            serverPipeName);

        // Wait until the server has created the pipe instance
        bool ready = false;
        for (int attempt = 0; attempt < 40; ++attempt) {
            if (WaitNamedPipeW(serverPipeName.c_str(), 50)) {
                ready = true;
                break;
            }
            Sleep(25);
        }
        assert(ready);

        // 5a. Single-instance pipe (nMaxInstances = 1): second creation fails with ERROR_PIPE_BUSY (231)
        const DWORD openMode = PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE;
        const DWORD pipeMode = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS;
        HANDLE dupPipe = CreateNamedPipeW(serverPipeName.c_str(), openMode, pipeMode, 1, 0, 512, 0, nullptr);
        const DWORD dupErr = GetLastError();
        assert(dupPipe == INVALID_HANDLE_VALUE);
        assert(dupErr == ERROR_PIPE_BUSY);

        // A second DeskAlertPipeServer targeting the occupied single-instance pipe must exit without retrying
        DeskAlertPipeServer dupServer;
        dupServer.start([](const DeskAlertRequest&) {}, serverPipeName);
        bool dupExited = false;
        for (int attempt = 0; attempt < 100; ++attempt) {
            if (!dupServer.isRunning()) {
                dupExited = true;
                break;
            }
            Sleep(10);
        }
        assert(dupExited);
        dupServer.stop();

        // Deliver two sequential alerts to verify handle reuse across ConnectNamedPipe/DisconnectNamedPipe
        assert(sendDeskAlertViaPipe({DESK_ALERT_SUCCESS, "First Alert"}, 1500u, serverPipeName));
        assert(sendDeskAlertViaPipe({DESK_ALERT_ERROR, "Second Alert"}, 1500u, serverPipeName));

        {
            std::unique_lock<std::mutex> lock(mtx);
            bool gotBoth = cv.wait_for(lock, std::chrono::seconds(2), [&]() { return received.size() >= 2; });
            assert(gotBoth);
            assert(received[0].kind == DESK_ALERT_SUCCESS);
            assert(received[0].utf8Label == "First Alert");
            assert(received[1].kind == DESK_ALERT_ERROR);
            assert(received[1].utf8Label == "Second Alert");
        }

        server.stop();

        // 5b. FILE_FLAG_FIRST_PIPE_INSTANCE protection (nMaxInstances = 2): second creation fails with
        // ERROR_ACCESS_DENIED (5)
        HANDLE firstPipe = CreateNamedPipeW(firstInstPipeName.c_str(), openMode, pipeMode, 2, 0, 512, 0, nullptr);
        assert(firstPipe != INVALID_HANDLE_VALUE);

        HANDLE secondPipe = CreateNamedPipeW(firstInstPipeName.c_str(), openMode, pipeMode, 2, 0, 512, 0, nullptr);
        const DWORD secondErr = GetLastError();
        assert(secondPipe == INVALID_HANDLE_VALUE);
        assert(secondErr == ERROR_ACCESS_DENIED);
        CloseHandle(firstPipe);

        // 5c. Explicit 0 ms and short 50 ms timeouts against a missing pipe fail promptly without blocking
        const std::wstring missingPipeName = prodPipeName + uniqueSuffix + L"_missing";
        assert(!sendDeskAlertViaPipe({DESK_ALERT_STRONG, "ImmediateFail"}, 0u, missingPipeName));
        assert(!sendDeskAlertViaPipe({DESK_ALERT_STRONG, "ShortFail"}, 50u, missingPipeName));
    }
#endif

    std::cout << "desk_alert_test PASSED\n";
    return 0;
}
