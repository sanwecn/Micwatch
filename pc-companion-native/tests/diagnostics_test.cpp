// Unit tests for DiagRingBuffer, rate-limiting/deduplication, active error lifecycle,
// HRESULT formatting, and plain-text diagnostic report generation.

#include "../src/diagnostics.hpp"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace {

void testRingBufferWrapAround() {
    nomi::DiagRingBuffer buf;
    constexpr int kTotal = 310;
    for (int i = 0; i < kTotal; ++i) {
        buf.recordAt(nomi::DiagSeverity::Info, L"TEST", L"EVT_" + std::to_wstring(i), L"msg " + std::to_wstring(i),
                     0ULL, static_cast<uint64_t>(i * 10));
    }
    assert(buf.size() == nomi::DiagRingBuffer::kCapacity);
    auto snap = buf.snapshot();
    assert(snap.size() == 256);
    assert(snap.front().code == L"EVT_54");
    assert(snap.back().code == L"EVT_309");
    for (size_t i = 1; i < snap.size(); ++i) {
        assert(snap[i].seq == snap[i - 1].seq + 1);
    }
    std::printf("[PASS] testRingBufferWrapAround (256-slot FIFO wrap)\n");
}

void testInterleavedRateLimiting() {
    nomi::DiagRingBuffer buf;
    for (uint64_t t = 0; t < 9000; t += 500) {
        buf.recordAt(nomi::DiagSeverity::Error, L"WASAPI_RENDER", L"WASAPI_OPEN_FAIL", L"GetDevice hr=0x88890004",
                     5000ULL, t);
    }
    for (uint64_t t = 100; t < 9000; t += 400) {
        buf.recordAt(nomi::DiagSeverity::Error, L"WASAPI_LOOPBACK", L"WASAPI_LOOPBACK_OPEN_FAIL",
                     L"Initialize hr=0x88890008", 5000ULL, t);
    }
    auto snap = buf.snapshot();
    assert(snap.size() == 4);
    assert(snap[0].code == L"WASAPI_OPEN_FAIL");
    assert(snap[0].repeatCount == 10);
    assert(snap[1].code == L"WASAPI_OPEN_FAIL");
    assert(snap[1].repeatCount == 8);
    assert(snap[2].code == L"WASAPI_LOOPBACK_OPEN_FAIL");
    assert(snap[3].code == L"WASAPI_LOOPBACK_OPEN_FAIL");
    std::printf("[PASS] testInterleavedRateLimiting (40+ retries collapsed to %zu events)\n", snap.size());
}

void testActiveErrorSetAndClear() {
    nomi::DiagRingBuffer buf;
    std::wstring code, summary;
    buf.getActiveError(code, summary);
    assert(code.empty() && summary.empty());

    buf.recordAt(nomi::DiagSeverity::Error, L"WIFI", L"UDP_BIND_FAIL", L"port 19679 WSA=10048", 5000ULL, 1000ULL);
    buf.getActiveError(code, summary);
    assert(code == L"UDP_BIND_FAIL");
    assert(summary == L"port 19679 WSA=10048");

    buf.clearActiveErrorForSubsystem(L"WASAPI_RENDER");
    buf.getActiveError(code, summary);
    assert(code == L"UDP_BIND_FAIL");

    buf.clearActiveErrorForSubsystem(L"WIFI");
    buf.getActiveError(code, summary);
    assert(code.empty() && summary.empty());

    buf.recordAt(nomi::DiagSeverity::Warn, L"WIFI", L"UDP_DISC_BIND_FAIL", L"port 19678 WSA=10048", 5000ULL, 2000ULL);
    buf.getActiveError(code, summary);
    assert(code.empty());
    std::printf("[PASS] testActiveErrorSetAndClear\n");
}

void testThreadSafety() {
    nomi::DiagRingBuffer buf;
    constexpr int kThreads = 4;
    constexpr int kPerThread = 200;
    std::vector<std::thread> workers;
    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([&buf, t]() {
            for (int i = 0; i < kPerThread; ++i) {
                buf.record(nomi::DiagSeverity::Info, L"T" + std::to_wstring(t), L"EV", L"n=" + std::to_wstring(i));
            }
        });
    }
    for (auto& w : workers) w.join();
    auto snap = buf.snapshot();
    assert(snap.size() == nomi::DiagRingBuffer::kCapacity);
    assert(snap.back().seq == static_cast<uint64_t>(kThreads * kPerThread));
    std::printf("[PASS] testThreadSafety (%d concurrent events, 256 retained)\n", kThreads * kPerThread);
}

void testHresultAndReportFormatting() {
    assert(nomi::formatHresultHex(0x88890004u) == L"0x88890004");
    assert(nomi::formatHresultHex(0x80070005u) == L"0x80070005");

    nomi::DiagRingBuffer buf;
    buf.recordAt(nomi::DiagSeverity::Error, L"WIFI", L"UDP_BIND_FAIL", L"port 19679 WSA=10048", 5000ULL, 100ULL);
    buf.recordAt(nomi::DiagSeverity::Error, L"WIFI", L"UDP_BIND_FAIL", L"port 19679 WSA=10048", 5000ULL, 500ULL);

    nomi::DiagReportContext ctx;
    ctx.mode = nomi::ModePref::Wifi;
    ctx.vbcableFound = true;
    ctx.outputDeviceName = L"CABLE Input (VB-Audio Virtual Cable)";
    ctx.loopbackDeviceName = L"Speakers (Realtek High Definition Audio)";
    ctx.connected = false;
    ctx.transport = L"未连接";
    ctx.detail = L"局域网搜索手表 Wi-Fi...";
    ctx.diagnosticDetail = L"192.168.1.42";
    buf.getActiveError(ctx.lastErrorCode, ctx.lastErrorSummary);

    std::wstring report = nomi::formatDiagnosticReport(ctx, buf.snapshot());
    assert(report.find(L"App Mode: wifi") != std::wstring::npos);
    assert(report.find(L"VB-Cable Detected: Yes") != std::wstring::npos);
    assert(report.find(L"Selected Output Device: CABLE Input (VB-Audio Virtual Cable)") != std::wstring::npos);
    assert(report.find(L"Selected Loopback Device: Speakers (Realtek High Definition Audio)") != std::wstring::npos);
    assert(report.find(L"Transport State: Disconnected") != std::wstring::npos);
    assert(report.find(L"Diagnostic Endpoint: <ip>") != std::wstring::npos);
    assert(report.find(L"192.168.1.42") == std::wstring::npos);
    assert(report.find(L"Last Error: UDP_BIND_FAIL (port 19679 WSA=10048)") != std::wstring::npos);
    assert(report.find(L"[ERROR] [WIFI] UDP_BIND_FAIL: port 19679 WSA=10048 (x2)") != std::wstring::npos);
    std::printf("[PASS] testHresultAndReportFormatting\n");
}

void testDiagnosticScrubbing() {
    // 1. Windows and POSIX user profile paths (preserve basename, redact username)
    {
        const std::wstring winPath = L"C:\\Users\\AliceExample\\Downloads\\Micwatch\\watch-app.apk";
        const std::wstring scrubbedWin = nomi::scrubDiagnosticText(winPath);
        assert(scrubbedWin == L"C:\\Users\\<redacted>\\Downloads\\Micwatch\\watch-app.apk");
        assert(scrubbedWin.find(L"AliceExample") == std::wstring::npos);
        assert(scrubbedWin.find(L"watch-app.apk") != std::wstring::npos);
        assert(nomi::scrubDiagnosticText(scrubbedWin) == scrubbedWin);

        const std::wstring winSpacePath = L"C:\\Users\\Alice Smith\\AppData\\Local\\Micwatch\\watch-app.apk";
        const std::wstring scrubbedSpace = nomi::scrubDiagnosticText(winSpacePath);
        assert(scrubbedSpace == L"C:\\Users\\<redacted>\\AppData\\Local\\Micwatch\\watch-app.apk");
        assert(scrubbedSpace.find(L"Alice Smith") == std::wstring::npos);

        const std::wstring extPath = L"\\\\?\\D:\\Users\\BobUser\\watch-app.apk";
        const std::wstring scrubbedExt = nomi::scrubDiagnosticText(extPath);
        assert(scrubbedExt == L"\\\\?\\D:\\Users\\<redacted>\\watch-app.apk");
        assert(scrubbedExt.find(L"BobUser") == std::wstring::npos);

        const std::wstring macOsPath = L"/Users/alice/Downloads/watch-app.apk";
        const std::wstring scrubbedMacOs = nomi::scrubDiagnosticText(macOsPath);
        assert(scrubbedMacOs == L"/Users/<redacted>/Downloads/watch-app.apk");
        assert(scrubbedMacOs.find(L"alice") == std::wstring::npos);

        const std::wstring linuxPath = L"/home/bob/micwatch/watch-app.apk";
        const std::wstring scrubbedLinux = nomi::scrubDiagnosticText(linuxPath);
        assert(scrubbedLinux == L"/home/<redacted>/micwatch/watch-app.apk");
        assert(scrubbedLinux.find(L"bob") == std::wstring::npos);
    }

    // 2. IPv4 literals (preserve port suffixes and punctuation)
    {
        assert(nomi::scrubDiagnosticText(L"peer=192.0.2.10") == L"peer=<ip>");
        assert(nomi::scrubDiagnosticText(L"192.168.1.42:19679") == L"<ip>:19679");
        assert(nomi::scrubDiagnosticText(L"Direct watch 192.168.1.42...") == L"Direct watch <ip>...");
        assert(nomi::scrubDiagnosticText(L"bindIp=10.0.0.5 WSA=10049") == L"bindIp=<ip> WSA=10049");
        // Non-IPv4 tokens must remain untouched
        assert(nomi::scrubDiagnosticText(L"port 19679 WSA=10048") == L"port 19679 WSA=10048");
        assert(nomi::scrubDiagnosticText(L"version 1.2.3.4.5") == L"version 1.2.3.4.5");
        assert(nomi::scrubDiagnosticText(L"invalid 999.1.2.3") == L"invalid 999.1.2.3");
    }

    // 3. Bluetooth MAC addresses (colon-separated and dash-separated)
    {
        assert(nomi::scrubDiagnosticText(L"mac=AA:BB:CC:DD:EE:FF") == L"mac=<mac>");
        assert(nomi::scrubDiagnosticText(L"aa-bb-cc-dd-ee-ff") == L"<mac>");
        assert(nomi::scrubDiagnosticText(L"bt 12:34:56:78:9A:BC connected") == L"bt <mac> connected");
        // Non-MAC tokens must remain untouched
        assert(nomi::scrubDiagnosticText(L"GetDevice hr=0x88890004") == L"GetDevice hr=0x88890004");
        assert(nomi::scrubDiagnosticText(L"2026-12-31 11:11:29.000") == L"2026-12-31 11:11:29.000");
    }

    // 4. USB serial tokens (serial=, usb:, and bare diagnosticDetail)
    {
        assert(nomi::scrubDiagnosticText(L"serial=TESTSERIAL12345") == L"serial=<redacted>");
        assert(nomi::scrubDiagnosticText(L"serial=TESTSERIAL12345 step=install") == L"serial=<redacted> step=install");
        assert(nomi::scrubDiagnosticText(L"serial=TESTSERIAL12345 exit=1") == L"serial=<redacted> exit=1");
        assert(nomi::scrubDiagnosticText(L"usb:TESTSERIAL12345") == L"usb:<redacted>");
        assert(nomi::scrubDiagnosticText(L"serial=<redacted>") == L"serial=<redacted>");
        assert(nomi::scrubDiagnosticText(L"usb:<redacted>") == L"usb:<redacted>");

        // Bare USB serial passed directly in ctx.diagnosticDetail (ui_layout.hpp:L942,L986)
        assert(nomi::scrubDiagnosticEndpoint(L"TESTSERIAL12345") == L"<redacted>");
        assert(nomi::scrubDiagnosticEndpoint(L"R3CN80ABCDE") == L"<redacted>");
        assert(nomi::scrubDiagnosticEndpoint(L"emulator-5554") == L"<redacted>");
        assert(nomi::scrubDiagnosticEndpoint(L"usb:TESTSERIAL12345") == L"usb:<redacted>");
        assert(nomi::scrubDiagnosticEndpoint(L"192.168.1.42:19680") == L"<ip>:19680");
        assert(nomi::scrubDiagnosticEndpoint(L"AA:BB:CC:DD:EE:FF") == L"<mac>");

        // Fixed status keywords in diagnosticDetail remain readable
        assert(nomi::scrubDiagnosticEndpoint(L"paused") == L"paused");
        assert(nomi::scrubDiagnosticEndpoint(L"usb") == L"usb");
        assert(nomi::scrubDiagnosticEndpoint(L"adb-missing") == L"adb-missing");
        assert(nomi::scrubDiagnosticEndpoint(L"usb-bridge-starting") == L"usb-bridge-starting");
        assert(nomi::scrubDiagnosticEndpoint(L"wifi-unpaired") == L"wifi-unpaired");
        assert(nomi::scrubDiagnosticEndpoint(L"bt-list-empty") == L"bt-list-empty");
        assert(nomi::scrubDiagnosticEndpoint(L"port:19680") == L"port:19680");
    }

    // 5. Ring buffer ingestion scrubbing + full report formatting verification
    {
        nomi::DiagRingBuffer ring;
        ring.record(nomi::DiagSeverity::Warn, L"USB", L"WATCH_APK_MISSING",
                    L"C:\\Users\\AliceExample\\Downloads\\Micwatch\\watch-app.apk");
        ring.record(nomi::DiagSeverity::Info, L"USB", L"USB_CONNECTED", L"serial=TESTSERIAL12345");
        ring.record(nomi::DiagSeverity::Info, L"WIFI", L"WIFI_CONNECTED", L"peer=192.0.2.10");
        ring.record(nomi::DiagSeverity::Info, L"BT", L"BT_CONNECTED", L"mac=AA:BB:CC:DD:EE:FF");
        ring.record(nomi::DiagSeverity::Error, L"WIFI", L"UDP_BIND_IP_INVALID",
                    L"bindIp=192.0.2.10 hr=0x88890004 WSA=10048");

        // In-memory active error and snapshot must already be scrubbed
        std::wstring errCode, errSummary;
        ring.getActiveError(errCode, errSummary);
        assert(errCode == L"UDP_BIND_IP_INVALID");
        assert(errSummary == L"bindIp=<ip> hr=0x88890004 WSA=10048");
        assert(errSummary.find(L"192.0.2.10") == std::wstring::npos);

        auto snap = ring.snapshot();
        assert(snap.size() == 5);
        assert(snap[0].message == L"C:\\Users\\<redacted>\\Downloads\\Micwatch\\watch-app.apk");
        assert(snap[1].message == L"serial=<redacted>");
        assert(snap[2].message == L"peer=<ip>");
        assert(snap[3].message == L"mac=<mac>");

        nomi::DiagReportContext ctx;
        ctx.mode = nomi::ModePref::Auto;
        ctx.connected = true;
        ctx.transport = L"USB";
        ctx.detail = L"peer=192.0.2.10";
        ctx.diagnosticDetail = L"usb:TESTSERIAL12345";
        ctx.lastErrorCode = L"WATCH_APK_MISSING";
        ctx.lastErrorSummary = L"C:\\Users\\AliceExample\\Downloads\\Micwatch\\watch-app.apk";

        std::wstring report = nomi::formatDiagnosticReport(ctx, snap);
        assert(report.find(L"AliceExample") == std::wstring::npos);
        assert(report.find(L"TESTSERIAL12345") == std::wstring::npos);
        assert(report.find(L"192.0.2.10") == std::wstring::npos);
        assert(report.find(L"AA:BB:CC:DD:EE:FF") == std::wstring::npos);
        assert(report.find(L"watch-app.apk") != std::wstring::npos);
        assert(report.find(L"hr=0x88890004 WSA=10048") != std::wstring::npos);
        assert(report.find(L"Diagnostic Endpoint: usb:<redacted>") != std::wstring::npos);

        // Also test bare USB serial in ctx.diagnosticDetail
        ctx.diagnosticDetail = L"TESTSERIAL12345";
        std::wstring bareReport = nomi::formatDiagnosticReport(ctx, {});
        assert(bareReport.find(L"TESTSERIAL12345") == std::wstring::npos);
        assert(bareReport.find(L"Diagnostic Endpoint: <redacted>") != std::wstring::npos);
    }

    std::printf("[PASS] testDiagnosticScrubbing\n");
}

void testVbCableHealthReportFormatting() {
    // 1. Healthy VB-Cable with both Console and Communications default capture
    {
        nomi::DiagReportContext ctx;
        ctx.mode = nomi::ModePref::Usb;
        ctx.vbcableFound = true;
        ctx.vbCableHealth.probed = true;
        ctx.vbCableHealth.inputFound = true;
        ctx.vbCableHealth.inputActive = true;
        ctx.vbCableHealth.inputMuteKnown = true;
        ctx.vbCableHealth.inputMuted = false;
        ctx.vbCableHealth.inputVolumeKnown = true;
        ctx.vbCableHealth.inputVolumeScalar = 1.0f;
        ctx.vbCableHealth.outputFound = true;
        ctx.vbCableHealth.outputActive = true;
        ctx.vbCableHealth.outputMuteKnown = true;
        ctx.vbCableHealth.outputMuted = false;
        ctx.vbCableHealth.outputVolumeKnown = true;
        ctx.vbCableHealth.outputVolumeScalar = 0.85f;
        ctx.vbCableHealth.outputIsDefaultConsole = true;
        ctx.vbCableHealth.outputIsDefaultComm = true;
        ctx.vbCableHealth.status = nomi::classifyVbCableHealth(ctx.vbCableHealth);

        std::wstring report = nomi::formatDiagnosticReport(ctx, {});
        assert(report.find(L"Virtual Mic Health: Healthy") != std::wstring::npos);
        assert(report.find(L"CABLE Input: Active, Muted=No, Volume=100%") != std::wstring::npos);
        assert(report.find(L"CABLE Output: Active, Muted=No, Volume=85%, DefaultCapture=Console+Communications") !=
               std::wstring::npos);
    }

    // 2. CABLE Input disabled (driver installed)
    {
        nomi::DiagReportContext ctx;
        ctx.vbcableFound = false;
        ctx.vbCableHealth.probed = true;
        ctx.vbCableHealth.inputFound = true;
        ctx.vbCableHealth.inputActive = false;
        ctx.vbCableHealth.outputFound = true;
        ctx.vbCableHealth.outputActive = true;
        ctx.vbCableHealth.status = nomi::classifyVbCableHealth(ctx.vbCableHealth);

        std::wstring report = nomi::formatDiagnosticReport(ctx, {});
        assert(report.find(L"Virtual Mic Health: CABLE Input Disabled") != std::wstring::npos);
        assert(report.find(L"CABLE Input: Disabled, Muted=Unknown, Volume=Unknown") != std::wstring::npos);
    }

    // 3. Partial COM probe failure: muteKnown and volumeKnown reported independently (no fabricated defaults)
    {
        nomi::DiagReportContext ctx;
        ctx.vbcableFound = true;
        ctx.vbCableHealth.probed = true;
        ctx.vbCableHealth.inputFound = true;
        ctx.vbCableHealth.inputActive = true;
        ctx.vbCableHealth.inputMuteKnown = true;
        ctx.vbCableHealth.inputMuted = true;
        ctx.vbCableHealth.inputVolumeKnown = false;
        ctx.vbCableHealth.inputVolumeScalar = 1.0f;
        ctx.vbCableHealth.outputFound = true;
        ctx.vbCableHealth.outputActive = true;
        ctx.vbCableHealth.outputMuteKnown = false;
        ctx.vbCableHealth.outputMuted = false;
        ctx.vbCableHealth.outputVolumeKnown = true;
        ctx.vbCableHealth.outputVolumeScalar = 0.75f;
        ctx.vbCableHealth.status = nomi::classifyVbCableHealth(ctx.vbCableHealth);

        std::wstring report = nomi::formatDiagnosticReport(ctx, {});
        assert(report.find(L"Virtual Mic Health: CABLE Input Muted or Low Volume") != std::wstring::npos);
        assert(report.find(L"CABLE Input: Active, Muted=Yes, Volume=Unknown") != std::wstring::npos);
        assert(report.find(L"CABLE Output: Active, Muted=Unknown, Volume=75%, DefaultCapture=No") !=
               std::wstring::npos);
    }

    // 4. CABLE Output active and audible, not default capture device -> Healthy with DefaultCapture=No telemetry
    {
        nomi::DiagReportContext ctx;
        ctx.vbcableFound = true;
        ctx.vbCableHealth.probed = true;
        ctx.vbCableHealth.inputFound = true;
        ctx.vbCableHealth.inputActive = true;
        ctx.vbCableHealth.inputMuteKnown = true;
        ctx.vbCableHealth.inputVolumeKnown = true;
        ctx.vbCableHealth.inputVolumeScalar = 0.9f;
        ctx.vbCableHealth.outputFound = true;
        ctx.vbCableHealth.outputActive = true;
        ctx.vbCableHealth.outputMuteKnown = true;
        ctx.vbCableHealth.outputVolumeKnown = true;
        ctx.vbCableHealth.outputVolumeScalar = 0.75f;
        ctx.vbCableHealth.outputIsDefaultConsole = false;
        ctx.vbCableHealth.outputIsDefaultComm = false;
        ctx.vbCableHealth.status = nomi::classifyVbCableHealth(ctx.vbCableHealth);

        std::wstring report = nomi::formatDiagnosticReport(ctx, {});
        assert(report.find(L"Virtual Mic Health: Healthy") != std::wstring::npos);
        assert(report.find(L"CABLE Input: Active, Muted=No, Volume=90%") != std::wstring::npos);
        assert(report.find(L"CABLE Output: Active, Muted=No, Volume=75%, DefaultCapture=No") != std::wstring::npos);
    }

    std::printf("[PASS] testVbCableHealthReportFormatting\n");
}

} // namespace

int main() {
    testRingBufferWrapAround();
    testInterleavedRateLimiting();
    testActiveErrorSetAndClear();
    testThreadSafety();
    testHresultAndReportFormatting();
    testDiagnosticScrubbing();
    testVbCableHealthReportFormatting();
    std::printf("ALL DIAGNOSTICS TESTS PASSED\n");
    return 0;
}
