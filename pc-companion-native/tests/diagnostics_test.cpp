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
    assert(report.find(L"Diagnostic Endpoint: 192.168.1.42") != std::wstring::npos);
    assert(report.find(L"Last Error: UDP_BIND_FAIL (port 19679 WSA=10048)") != std::wstring::npos);
    assert(report.find(L"[ERROR] [WIFI] UDP_BIND_FAIL: port 19679 WSA=10048 (x2)") != std::wstring::npos);
    std::printf("[PASS] testHresultAndReportFormatting\n");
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
    testVbCableHealthReportFormatting();
    std::printf("ALL DIAGNOSTICS TESTS PASSED\n");
    return 0;
}
