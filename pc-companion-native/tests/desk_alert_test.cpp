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

    // 4. Duplex pipe synchronous status replies (OK / ERR:DISCONNECTED / ERR:INVALID)
    {
        assert(formatDeskAlertPipeReply(DeskAlertStatus::Ok) == "OK\n");
        assert(formatDeskAlertPipeReply(DeskAlertStatus::Disconnected) == "ERR:DISCONNECTED\n");
        assert(formatDeskAlertPipeReply(DeskAlertStatus::Invalid) == "ERR:INVALID\n");

        assert(parseDeskAlertPipeReply("OK\n") == DeskAlertStatus::Ok);
        assert(parseDeskAlertPipeReply("OK\r\n") == DeskAlertStatus::Ok);
        assert(parseDeskAlertPipeReply("ERR:DISCONNECTED\n") == DeskAlertStatus::Disconnected);
        assert(parseDeskAlertPipeReply("ERR:INVALID\n") == DeskAlertStatus::Invalid);
        assert(parseDeskAlertPipeReply("") == DeskAlertStatus::PipeError);
        assert(parseDeskAlertPipeReply("GARBAGE") == DeskAlertStatus::PipeError);

        assert(!deskAlertErrorMessage(DeskAlertStatus::Disconnected).empty());
        assert(!deskAlertErrorMessage(DeskAlertStatus::Invalid).empty());
        assert(deskAlertErrorMessage(DeskAlertStatus::Ok).empty());

        // Connected handler returns OK
        std::string rOk = handleDeskAlertPipeLine("success|Build OK\n", [](const DeskAlertRequest& req) {
            assert(req.kind == DESK_ALERT_SUCCESS);
            assert(req.utf8Label == "Build OK");
            return DeskAlertStatus::Ok;
        });
        assert(rOk == "OK\n");

        // Disconnected handler returns ERR:DISCONNECTED
        std::string rDisc = handleDeskAlertPipeLine(
            "info|Test\n", [](const DeskAlertRequest&) { return DeskAlertStatus::Disconnected; });
        assert(rDisc == "ERR:DISCONNECTED\n");

        // Blank/invalid request returns ERR:INVALID without invoking handler
        bool handlerCalled = false;
        std::string rInv = handleDeskAlertPipeLine("   \r\n", [&](const DeskAlertRequest&) {
            handlerCalled = true;
            return DeskAlertStatus::Ok;
        });
        assert(!handlerCalled);
        assert(rInv == "ERR:INVALID\n");
    }

    std::cout << "desk_alert_test PASSED\n";
    return 0;
}
