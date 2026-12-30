// Portable C++20 unit tests for watch telemetry binary decoding, privacy-safe rolling
// Stitch Loop context JSON serialization, context ID extraction, and Windows argv quoting.

#include "../src/diagnostics.hpp"
#include "../src/protocol.hpp"
#include "../src/telemetry.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {

void testParseWatchTelemetryPayload() {
    uint8_t raw[nomi::TELEMETRY_PAYLOAD_LEN]{};
    raw[0] = nomi::TELEMETRY_VERSION;
    raw[1] = 2; // WIFI
    raw[2] = nomi::TELEMETRY_FLAG_MUTED | nomi::TELEMETRY_FLAG_DUPLEX | nomi::TELEMETRY_FLAG_LOW_LATENCY_TRACK;
    raw[3] = 84;
    raw[4] = 0x00;
    raw[5] = 0xA0; // 160 -> 16000 Hz
    raw[6] = 0x01;
    raw[7] = 0x45; // 325s
    raw[8] = 0x00;
    raw[9] = 0x02; // 2 read errors
    raw[10] = 0x00;
    raw[11] = 0x07; // 7 underruns
    raw[12] = 0x01;
    raw[13] = 0x9C; // 412 permille
    raw[14] = 0x00;
    raw[15] = 0x03; // 3 rehandshakes
    raw[16] = 0x00;
    raw[17] = 0x01; // 1 bridge error
    raw[18] = 3;    // AUDIO_INIT_FAILED
    raw[19] = 5;    // 5% battery drop
    raw[20] = 0x00;
    raw[21] = 0xF5; // 24.5x
    raw[22] = 0x00;
    raw[23] = 0x06; // versionCode 6

    nomi::WatchTelemetrySnapshot snap{};
    assert(nomi::parseWatchTelemetryPayload(raw, sizeof(raw), snap));
    assert(snap.version == 1);
    assert(snap.modeCode == 2);
    assert((snap.flags & nomi::TELEMETRY_FLAG_LOW_LATENCY_TRACK) != 0);
    assert(snap.batteryPct == 84);
    assert(snap.sampleRateHz == 16000u);
    assert(snap.sessionDurationSec == 325u);
    assert(snap.audioReadErrors == 2u);
    assert(snap.audioTrackUnderruns == 7u);
    assert(snap.dtxPermille == 412u);
    assert(snap.wifiRehandshakes == 3u);
    assert(snap.bridgeErrorCount == 1u);
    assert(snap.lastBridgeErrorOrdinal == 3u);
    assert(snap.batteryDropPct == 5u);
    assert(snap.micGainDeci == 245u);
    assert(snap.watchVersionCode == 6u);

    // Reject truncated or unknown version payloads
    assert(!nomi::parseWatchTelemetryPayload(raw, sizeof(raw) - 1, snap));
    raw[0] = 99;
    assert(!nomi::parseWatchTelemetryPayload(raw, sizeof(raw), snap));

    std::printf("[PASS] parseWatchTelemetryPayload\n");
}

void testRollingTelemetryStoreAndPayloadJson() {
    nomi::TelemetryStore store;
    assert(!store.hasData());

    for (int i = 0; i < 25; ++i) {
        nomi::TelemetrySessionSummary s;
        s.endedAtUtc = "2026-12-30T00:00:00Z";
        s.transport = (i % 2 == 0) ? nomi::ActiveTransport::WifiDuplex : nomi::ActiveTransport::Usb;
        s.modePref = nomi::ModePref::Auto;
        s.bufferPreset = nomi::BufferPreset::Balanced;
        s.durationSec = static_cast<uint32_t>(60 + i);
        s.expectedDisconnect = (i != 24);
        s.bufferMsAvg = 42.5f;
        s.bufferMsMax = 78.0f;
        s.overflowDrops = 1;
        s.underruns = 2;
        s.dropouts = 3;
        s.batteryStart = 90;
        s.batteryEnd = 86;
        s.noiseSuppression = nomi::NoiseSuppressionMode::Rnnoise;
        s.presenceWakeEnabled = true;
        s.presenceWakeSignals = 2;
        s.presenceDisplayWakes = 1;
        s.vbcableFound = true;
        s.adbReachable = true;
        s.watchTelemetryReceived = true;
        s.watch.version = 1;
        s.watch.modeCode = 2;
        s.watch.flags = nomi::TELEMETRY_FLAG_DUPLEX | nomi::TELEMETRY_FLAG_LOW_LATENCY_TRACK |
                        nomi::TELEMETRY_FLAG_PRESENCE_LIGHT_ACTIVE;
        s.watch.batteryPct = 86;
        s.watch.batteryDropPct = 4;
        s.watch.sampleRateHz = 16000;
        s.watch.sessionDurationSec = 84;
        s.watch.audioTrackUnderruns = 1;
        s.watch.dtxPermille = 320;
        s.watch.lastBridgeErrorOrdinal = 0xFF;
        s.watch.micGainDeci = 240;
        s.watch.watchVersionCode = 6;
        if (i == 24) {
            s.pcErrorCounts["WIFI:WIFI_TIMEOUT"] = 2;
        }
        store.recordSession(s);
    }

    assert(store.hasData());
    std::string payload = store.buildStitchContextPayloadJson("2026-12-30T01:00:00Z");

    assert(payload.find("\"dataSource\":\"micwatch-telemetry\"") != std::string::npos);
    assert(payload.find("\"schema\":\"micwatch.telemetry.snapshot.v1\"") != std::string::npos);
    assert(payload.find("\"sessions\":25") != std::string::npos);
    assert(payload.find("\"unexpectedDisconnects\":1") != std::string::npos);
    assert(payload.find("\"pcDropouts\":75") != std::string::npos);
    assert(payload.find("\"presenceWakeSignals\":50") != std::string::npos);
    assert(payload.find("\"presenceDisplayWakes\":25") != std::string::npos);
    assert(payload.find("\"noiseSuppression\":\"rnnoise\"") != std::string::npos);
    assert(payload.find("\"presenceWakeEnabled\":true") != std::string::npos);
    assert(payload.find("\"presenceLightActive\":true") != std::string::npos);
    assert(payload.find("\"WIFI:WIFI_TIMEOUT\":2") != std::string::npos);
    assert(payload.find("\"lowLatencyTrack\":true") != std::string::npos);
    assert(payload.find("\"lastBridgeError\":\"NONE\"") != std::string::npos);

    // Ensure rolling recentSessions is bounded to kMaxRecentSessions (20)
    size_t countEndedAt = 0;
    size_t pos = 0;
    while ((pos = payload.find("\"endedAtUtc\"", pos)) != std::string::npos) {
        ++countEndedAt;
        pos += 12;
    }
    // 1 in latestSession + 20 in recentSessions = 21
    assert(countEndedAt == nomi::TelemetryStore::kMaxRecentSessions + 1);

    std::printf("[PASS] rollingTelemetryStoreAndPayloadJson\n");
}

void testExtractStitchContextId() {
    assert(nomi::extractStitchContextIdFromJson("{\"success\":true,\"data\":{\"id\":\"ctx-abc-123\"}}") ==
           "ctx-abc-123");
    assert(nomi::extractStitchContextIdFromJson("{\"name\":\"workspaces/99e359e4/contexts/ctx_999\"}") == "ctx_999");
    assert(nomi::extractStitchContextIdFromJson("{\"success\":false}") == "");
    std::printf("[PASS] extractStitchContextId\n");
}

void testDiagErrorAggregationAndPiiSanitization() {
    nomi::DiagRingBuffer diag;
    diag.recordAt(nomi::DiagSeverity::Info, L"USB", L"USB_CONNECTED", L"serial=SECRET123", 0, 100);
    diag.recordAt(nomi::DiagSeverity::Warn, L"WIFI", L"WIFI_BIND_FALLBACK", L"192.168.1.99", 0, 200);
    diag.recordAt(nomi::DiagSeverity::Error, L"WASAPI", L"WASAPI_INIT_FAILED", L"hr=0x88890004", 5000, 300);
    diag.recordAt(nomi::DiagSeverity::Error, L"WASAPI", L"WASAPI_INIT_FAILED", L"hr=0x88890004", 5000, 400);

    auto counts = nomi::aggregateDiagErrorCodes(diag.snapshot(), 0);
    assert(counts.count("USB:USB_CONNECTED") == 0); // Info events excluded
    assert(counts["WIFI:WIFI_BIND_FALLBACK"] == 1);
    assert(counts["WASAPI:WASAPI_INIT_FAILED"] == 2); // Repeat count honored
    // Messages containing serial/IP never appear in keys
    for (const auto& kv : counts) {
        assert(kv.first.find("SECRET123") == std::string::npos);
        assert(kv.first.find("192.168") == std::string::npos);
    }

    std::printf("[PASS] diagErrorAggregationAndPiiSanitization\n");
}

void testWindowsCommandQuoting() {
    std::vector<std::wstring> args = {L"C:\\Program Files\\nodejs\\node.exe",
                                      L"stitch.js",
                                      L"create",
                                      L"context",
                                      L"--json",
                                      L"{\"a\":\"hello world\"}"};
    std::wstring cmd = nomi::buildWindowsCommandLine(args);
    assert(cmd.find(L"\"C:\\Program Files\\nodejs\\node.exe\"") == 0);
    assert(cmd.find(L"\"{\\\"a\\\":\\\"hello world\\\"}\"") != std::wstring::npos);
    std::printf("[PASS] windowsCommandQuoting\n");
}

void testPeriodicUploadPolicy() {
    nomi::TelemetryUploadPolicy p;
    assert(p.intervalMs == 30ULL * 60ULL * 1000ULL);
    assert(!p.enabled);
    assert(p.msUntilNextTick(1000) == 0ULL);
    assert(!p.shouldPeriodicUpload(1000, true));

    // Enabling schedules first check at now + 30 minutes
    const uint64_t t0 = 10'000ULL;
    const uint64_t interval = p.intervalMs;
    p.setEnabled(true, t0);
    assert(p.msUntilNextTick(t0) == interval);
    assert(!p.isPeriodicDue(t0 + interval - 1));
    assert(p.isPeriodicDue(t0 + interval));

    // Idle skip: no dirty data and no live session -> skip upload, advance next deadline
    assert(!p.shouldPeriodicUpload(t0 + interval, false));
    p.onPeriodicTickHandled(t0 + interval, false);
    assert(p.msUntilNextTick(t0 + interval) == interval);

    // Session finishes -> marks dirty; still waits until next 30-min deadline
    p.markDirty();
    const uint64_t t2 = t0 + interval * 2ULL;
    assert(!p.shouldPeriodicUpload(t2 - 1, false));
    assert(p.shouldPeriodicUpload(t2, false));

    // Failed upload retains dirty=true for retry on next 30-min tick
    p.onPeriodicTickHandled(t2, false);
    assert(p.dirty);
    const uint64_t t3 = t2 + interval;
    assert(p.shouldPeriodicUpload(t3, false));

    // Successful upload clears dirty
    p.onPeriodicTickHandled(t3, true);
    assert(!p.dirty);

    // Active long session uploads even when dirty==false
    const uint64_t t4 = t3 + interval;
    assert(p.shouldPeriodicUpload(t4, true));
    p.onPeriodicTickHandled(t4, true);

    // Manual upload clears dirty and resets next periodic deadline by 30 minutes
    p.markDirty();
    const uint64_t tManual = t4 + 5000ULL;
    p.onManualUploadSucceeded(tManual);
    assert(!p.dirty);
    assert(p.msUntilNextTick(tManual) == interval);

    // Disabling parks timer (0 wakeups)
    p.setEnabled(false, tManual + 100ULL);
    assert(p.msUntilNextTick(tManual + 100ULL) == 0ULL);
    assert(!p.isPeriodicDue(tManual + interval * 10ULL));

    std::printf("[PASS] periodicUploadPolicy (30-min cadence, idle skip, retry, long-session, manual reset)\n");
}

} // namespace

int main() {
    testParseWatchTelemetryPayload();
    testRollingTelemetryStoreAndPayloadJson();
    testExtractStitchContextId();
    testDiagErrorAggregationAndPiiSanitization();
    testWindowsCommandQuoting();
    testPeriodicUploadPolicy();
    std::printf("ALL TELEMETRY TESTS PASSED\n");
    return 0;
}
