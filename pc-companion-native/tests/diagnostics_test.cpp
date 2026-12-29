// Unit tests for DiagRingBuffer, rate-limiting/deduplication, active error lifecycle,
// HRESULT formatting, and plain-text diagnostic report generation.
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra -fno-rtti -pthread pc-companion-native/tests/diagnostics_test.cpp -o /tmp/diagnostics_test && /tmp/diagnostics_test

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
        buf.recordAt(
            nomi::DiagSeverity::Info,
            L"TEST",
            L"EVT_" + std::to_wstring(i),
            L"msg " + std::to_wstring(i),
            0ULL,
            static_cast<uint64_t>(i * 10));
    }
    assert(buf.size() == nomi::DiagRingBuffer::kCapacity);
    auto snap = buf.snapshot();
    assert(snap.size() == 256);
    // Oldest retained should be EVT_54 (310 - 256 = 54)
    assert(snap.front().code == L"EVT_54");
    assert(snap.back().code == L"EVT_309");
    for (size_t i = 1; i < snap.size(); ++i) {
        assert(snap[i].seq == snap[i - 1].seq + 1);
    }
    std::printf("[PASS] testRingBufferWrapAround (256-slot FIFO wrap)\n");
}

void testInterleavedRateLimiting() {
    nomi::DiagRingBuffer buf;
    // Simulate interleaved WASAPI render (every 500ms) and loopback (every 400ms) open failures over 9 seconds.
    for (uint64_t t = 0; t < 9000; t += 500) {
        buf.recordAt(nomi::DiagSeverity::Error, L"WASAPI_RENDER", L"WASAPI_OPEN_FAIL",
                     L"GetDevice hr=0x88890004", 5000ULL, t);
    }
    for (uint64_t t = 100; t < 9000; t += 400) {
        buf.recordAt(nomi::DiagSeverity::Error, L"WASAPI_LOOPBACK", L"WASAPI_LOOPBACK_OPEN_FAIL",
                     L"Initialize hr=0x88890008", 5000ULL, t);
    }
    auto snap = buf.snapshot();
    // Over 9s with a 5s cooldown, each key should produce only 2 entries (total 4 instead of 40+).
    assert(snap.size() == 4);
    assert(snap[0].code == L"WASAPI_OPEN_FAIL");
    assert(snap[0].repeatCount == 10); // t=0..4500ms -> 10 attempts collapsed into first slot
    assert(snap[1].code == L"WASAPI_OPEN_FAIL");
    assert(snap[1].repeatCount == 8);  // t=5000..8500ms -> 8 attempts collapsed into second slot
    assert(snap[2].code == L"WASAPI_LOOPBACK_OPEN_FAIL");
    assert(snap[3].code == L"WASAPI_LOOPBACK_OPEN_FAIL");
    std::printf("[PASS] testInterleavedRateLimiting (40+ retries collapsed to %zu events)\n", snap.size());
}

void testActiveErrorSetAndClear() {
    nomi::DiagRingBuffer buf;
    std::wstring code, summary;
    buf.getActiveError(code, summary);
    assert(code.empty() && summary.empty());

    buf.recordAt(nomi::DiagSeverity::Error, L"WIFI", L"UDP_BIND_FAIL",
                 L"port 19679 WSA=10048", 5000ULL, 1000ULL);
    buf.getActiveError(code, summary);
    assert(code == L"UDP_BIND_FAIL");
    assert(summary == L"port 19679 WSA=10048");

    // Clearing another subsystem must not clear the WIFI error
    buf.clearActiveErrorForSubsystem(L"WASAPI_RENDER");
    buf.getActiveError(code, summary);
    assert(code == L"UDP_BIND_FAIL");

    // Clearing WIFI subsystem clears the active error
    buf.clearActiveErrorForSubsystem(L"WIFI");
    buf.getActiveError(code, summary);
    assert(code.empty() && summary.empty());

    // Warn/Info events do not set active error
    buf.recordAt(nomi::DiagSeverity::Warn, L"WIFI", L"UDP_DISC_BIND_FAIL",
                 L"port 19678 WSA=10048", 5000ULL, 2000ULL);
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
                buf.record(nomi::DiagSeverity::Info, L"T" + std::to_wstring(t),
                           L"EV", L"n=" + std::to_wstring(i));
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
    buf.recordAt(nomi::DiagSeverity::Error, L"WIFI", L"UDP_BIND_FAIL",
                 L"port 19679 WSA=10048", 5000ULL, 100ULL);
    buf.recordAt(nomi::DiagSeverity::Error, L"WIFI", L"UDP_BIND_FAIL",
                 L"port 19679 WSA=10048", 5000ULL, 500ULL);

    nomi::DiagReportContext ctx;
    ctx.mode = nomi::ModePref::Wifi;
    ctx.vbcableFound = true;
    ctx.outputDeviceName = L"CABLE Input (VB-Audio Virtual Cable)";
    ctx.loopbackDeviceName = L"Speakers (Realtek High Definition Audio)";
    ctx.connected = false;
    ctx.transport = L"未连接";
    ctx.detail = L"局域网搜索手表 Wi-Fi...";
    buf.getActiveError(ctx.lastErrorCode, ctx.lastErrorSummary);

    std::wstring report = nomi::formatDiagnosticReport(ctx, buf.snapshot());
    assert(report.find(L"App Mode: wifi") != std::wstring::npos);
    assert(report.find(L"VB-Cable Detected: Yes") != std::wstring::npos);
    assert(report.find(L"Selected Output Device: CABLE Input (VB-Audio Virtual Cable)") != std::wstring::npos);
    assert(report.find(L"Selected Loopback Device: Speakers (Realtek High Definition Audio)") != std::wstring::npos);
    assert(report.find(L"Transport State: Disconnected") != std::wstring::npos);
    assert(report.find(L"Last Error: UDP_BIND_FAIL (port 19679 WSA=10048)") != std::wstring::npos);
    assert(report.find(L"[ERROR] [WIFI] UDP_BIND_FAIL: port 19679 WSA=10048 (x2)") != std::wstring::npos);
    std::printf("[PASS] testHresultAndReportFormatting\n");
}

} // namespace

int main() {
    testRingBufferWrapAround();
    testInterleavedRateLimiting();
    testActiveErrorSetAndClear();
    testThreadSafety();
    testHresultAndReportFormatting();
    std::printf("ALL DIAGNOSTICS TESTS PASSED\n");
    return 0;
}
