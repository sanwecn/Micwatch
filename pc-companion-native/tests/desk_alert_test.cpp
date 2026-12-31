#include "../src/desk_alert.hpp"

#include <cassert>
#include <iostream>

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
            DeskAlertStatus::IoError,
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
        assert(parseDeskAlertPipeReply("") == DeskAlertStatus::IoError);
        assert(parseDeskAlertPipeReply("ERR:UNKNOWN\n") == DeskAlertStatus::IoError);
        DeskAlertSendResult errRes{DeskAlertStatus::Disconnected, "ERR:DISCONNECTED"};
        std::string errMsg = formatDeskAlertCliError(errRes);
        assert(errMsg.find("watch_disconnected") != std::string::npos);
        assert(errMsg.find("ERR:DISCONNECTED") != std::string::npos);
    }

#ifdef _WIN32
    // 5. Bidirectional named pipe round-trip (Windows CI)
    {
        DeskAlertPipeServer server;
        DeskAlertStatus nextReply = DeskAlertStatus::Ok;
        DeskAlertRequest lastReq{};
        server.start([&](const DeskAlertRequest& req) -> DeskAlertStatus {
            lastReq = req;
            return nextReply;
        });

        DeskAlertRequest okReq{DESK_ALERT_INFO, "Connected test"};
        DeskAlertSendResult r1 = sendDeskAlertViaPipeEx(okReq, 1500u);
        assert(r1.ok());
        assert(r1.status == DeskAlertStatus::Ok);
        assert(r1.rawReply == "OK");
        assert(lastReq.kind == DESK_ALERT_INFO);
        assert(lastReq.utf8Label == "Connected test");

        nextReply = DeskAlertStatus::Disconnected;
        DeskAlertSendResult r2 = sendDeskAlertViaPipeEx(DeskAlertRequest{DESK_ALERT_DOOR, "Door test"}, 1500u);
        assert(!r2.ok());
        assert(r2.status == DeskAlertStatus::Disconnected);
        assert(r2.rawReply == "ERR:DISCONNECTED");

        nextReply = DeskAlertStatus::QueueFull;
        DeskAlertSendResult r3 = sendDeskAlertViaPipeEx(DeskAlertRequest{DESK_ALERT_ERROR, "Queue test"}, 1500u);
        assert(!r3.ok());
        assert(r3.status == DeskAlertStatus::QueueFull);
        assert(r3.rawReply == "ERR:QUEUE_FULL");

        server.stop();
    }
#endif

    std::cout << "desk_alert_test PASSED\n";
    return 0;
}
