// Portable C++20 unit tests for watch telemetry binary decoding, privacy-safe rolling
// Stitch Loop context JSON serialization, context ID extraction, and Windows argv quoting.

#include "../src/diagnostics.hpp"
#include "../src/protocol.hpp"
#include "../src/telemetry.hpp"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fstream>
#endif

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

    // Reject CLI option flags, whitespace, control characters, traversal, and overlong IDs
    assert(nomi::extractStitchContextIdFromJson(R"({"id":"--inert-flag-check"})").empty());
    assert(nomi::extractStitchContextIdFromJson(R"({"id":"-w"})").empty());
    assert(nomi::extractStitchContextIdFromJson(R"({"name":"workspaces/ws-1/contexts/--inert-name-flag"})").empty());
    assert(nomi::extractStitchContextIdFromJson(R"({"id":"ctx with space"})").empty());
    assert(nomi::extractStitchContextIdFromJson(R"({"id":"../escape"})").empty());
    assert(nomi::extractStitchContextIdFromJson(R"({"name":"workspaces/ws-1/contexts/.."})").empty());
    assert(nomi::extractStitchContextIdFromJson(std::string("{\"id\":\"ctx\x01"
                                                            "bad\"}"))
               .empty());
    assert(nomi::extractStitchContextIdFromJson("{\"id\":\"" + std::string(nomi::kMaxStitchIdentifierLen + 1u, 'a') +
                                                "\"}")
               .empty());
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

void testStitchCliTrustedPathFiltering() {
    const std::wstring appDir = L"C:\\Users\\alice\\Downloads";

    // isPathInsideDirectory boundary and case-insensitivity checks
    assert(nomi::isPathInsideDirectory(L"C:\\Users\\alice\\Downloads", appDir));
    assert(nomi::isPathInsideDirectory(L"c:/users/alice/downloads/node.exe", appDir));
    assert(nomi::isPathInsideDirectory(L"C:\\Users\\alice\\Downloads\\sub\\stitch.js", appDir));
    assert(!nomi::isPathInsideDirectory(L"C:\\Users\\alice\\Downloads2\\node.exe", appDir));
    assert(!nomi::isPathInsideDirectory(L"C:\\Program Files\\nodejs\\node.exe", appDir));
    assert(!nomi::isPathInsideDirectory(L"C:\\Program Files\\nodejs\\node.exe", L"C:\\"));

    // Reject relative paths, UNC/device paths, traversal segments, drive roots, single-level root dirs, and appDir
    assert(!nomi::isTrustedStitchCandidatePath(L"", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L".\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"..\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"nodejs\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"C:nodejs\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"\\Program Files\\nodejs\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"\\\\attacker\\share\\nodejs\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"//attacker/share/nodejs/node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"\\\\?\\C:\\Program Files\\nodejs\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"C:\\Program Files\\nodejs\\..\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"C:\\Program Files\\..\\nodejs\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"C:\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"C:\\nodejs\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"D:\\node\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"C:\\Users\\alice\\Downloads\\node.exe", appDir));
    assert(!nomi::isTrustedStitchCandidatePath(L"C:\\Users\\alice\\Downloads\\sub\\stitch.js", appDir));

    // Accept standard trusted install roots
    assert(nomi::isTrustedStitchCandidatePath(L"C:\\Program Files\\nodejs\\node.exe", appDir));
    assert(nomi::isTrustedStitchCandidatePath(
        L"C:\\Users\\alice\\AppData\\Roaming\\npm\\node_modules\\@google\\stitch\\dist\\stitch.js", appDir));
    assert(nomi::isTrustedStitchCandidatePath(
        L"C:\\Users\\alice\\AppData\\Local\\hermes\\tools\\node-v22.14.0-win-x64\\node.exe", appDir));

    // PATH extraction filters out untrusted entries and appDir while preserving trusted entries
    const std::wstring pathEnv = L";.;..;.\\bin;C:\\;C:\\nodejs;\\\\attacker\\share\\bin;"
                                 L"C:\\Users\\alice\\Downloads;C:\\Users\\alice\\Downloads\\tools;"
                                 L"C:\\Program Files\\..\\nodejs;"
                                 L"\"C:\\Program Files\\nodejs\\\";"
                                 L"C:/Users/alice/AppData/Roaming/npm/;";
    const std::vector<std::wstring> trustedDirs = nomi::extractTrustedStitchPathDirectories(pathEnv, appDir);
    assert(trustedDirs.size() == 2);
    assert(trustedDirs[0] == L"C:\\Program Files\\nodejs");
    assert(trustedDirs[1] == L"C:\\Users\\alice\\AppData\\Roaming\\npm");

    std::printf("[PASS] stitchCliTrustedPathFiltering\n");
}

void testSelectStitchCliLocation() {
    auto makeMockResolver = [](std::vector<std::pair<std::wstring, std::wstring>> files) {
        return [files = std::move(files)](const std::wstring& path) -> std::wstring {
            const std::wstring norm = nomi::normalizePathEntry(path);
            for (const auto& kv : files) {
                if (nomi::detail::equalsIgnoreCaseAscii(nomi::normalizePathEntry(kv.first), norm)) {
                    return kv.second;
                }
            }
            return {};
        };
    };

    const std::wstring appDir = L"C:\\Users\\alice\\Downloads";
    const std::wstring pfNode = L"C:\\Program Files\\nodejs\\node.exe";
    const std::wstring appDataJs =
        L"C:\\Users\\alice\\AppData\\Roaming\\npm\\node_modules\\@google\\stitch\\dist\\stitch.js";
    const std::wstring plantedNode = L"C:\\Users\\alice\\Downloads\\node.exe";
    const std::wstring plantedCmd = L"C:\\Users\\alice\\Downloads\\stitch.cmd";
    const std::wstring plantedJs = L"C:\\Users\\alice\\Downloads\\node_modules\\@google\\stitch\\dist\\stitch.js";
    const std::wstring pathNode = L"D:\\Tools\\nodejs\\node.exe";
    const std::wstring pathCmd = L"D:\\Tools\\nodejs\\stitch.cmd";
    const std::wstring pathJs = L"D:\\Tools\\nodejs\\node_modules\\@google\\stitch\\dist\\stitch.js";

    // 1. Trusted install root (%ProgramFiles%\nodejs + %APPDATA%\npm) takes precedence over PATH and ignores appDir
    {
        nomi::StitchCliSearchEnv env;
        env.programFiles = L"C:\\Program Files";
        env.appData = L"C:\\Users\\alice\\AppData\\Roaming";
        env.pathEnv = L".;C:\\Users\\alice\\Downloads;C:\\nodejs;D:\\Tools\\nodejs";
        env.appDir = appDir;

        auto resolver = makeMockResolver({
            {plantedNode, plantedNode},
            {plantedCmd, plantedCmd},
            {plantedJs, plantedJs},
            {pathNode, pathNode},
            {pathCmd, pathCmd},
            {pathJs, pathJs},
            {pfNode, pfNode},
            {appDataJs, appDataJs},
        });
        nomi::StitchCliLocation loc = nomi::selectStitchCliLocation(env, resolver);
        assert(loc.valid());
        assert(loc.nodeExe == pfNode);
        assert(loc.stitchJs == appDataJs);
    }

    // 2. %LOCALAPPDATA%\hermes\tools\node-* picks highest version before falling back to PATH
    {
        const std::wstring hermesOld = L"C:\\Users\\alice\\AppData\\Local\\hermes\\tools\\node-v20.11.0-win-x64";
        const std::wstring hermesNew = L"C:\\Users\\alice\\AppData\\Local\\hermes\\tools\\node-v22.14.0-win-x64";
        nomi::StitchCliSearchEnv env;
        env.programFiles = L"C:\\Program Files";
        env.appData = L"C:\\Users\\alice\\AppData\\Roaming";
        env.localAppData = L"C:\\Users\\alice\\AppData\\Local";
        env.pathEnv = L"D:\\Tools\\nodejs";
        env.appDir = appDir;
        env.hermesNodeDirs = {hermesOld, hermesNew};

        auto resolver = makeMockResolver({
            {hermesOld + L"\\node.exe", hermesOld + L"\\node.exe"},
            {hermesOld + L"\\node_modules\\@google\\stitch\\dist\\stitch.js",
             hermesOld + L"\\node_modules\\@google\\stitch\\dist\\stitch.js"},
            {hermesNew + L"\\node.exe", hermesNew + L"\\node.exe"},
            {hermesNew + L"\\node_modules\\@google\\stitch\\dist\\stitch.js",
             hermesNew + L"\\node_modules\\@google\\stitch\\dist\\stitch.js"},
            {pathNode, pathNode},
            {pathCmd, pathCmd},
            {pathJs, pathJs},
        });
        nomi::StitchCliLocation loc = nomi::selectStitchCliLocation(env, resolver);
        assert(loc.valid());
        assert(loc.nodeExe == hermesNew + L"\\node.exe");
        assert(loc.stitchJs == hermesNew + L"\\node_modules\\@google\\stitch\\dist\\stitch.js");
    }

    // 3. Trusted PATH fallback ignores untrusted PATH entries (relative, UNC, C:\nodejs, appDir)
    {
        const std::wstring rootNode = L"C:\\nodejs\\node.exe";
        const std::wstring rootCmd = L"C:\\nodejs\\stitch.cmd";
        const std::wstring rootJs = L"C:\\nodejs\\node_modules\\@google\\stitch\\dist\\stitch.js";
        nomi::StitchCliSearchEnv env;
        env.programFiles = L"C:\\Program Files";
        env.appData = L"C:\\Users\\alice\\AppData\\Roaming";
        env.pathEnv = L".;C:\\Users\\alice\\Downloads;C:\\nodejs;\\\\attacker\\share\\node;D:\\Tools\\nodejs";
        env.appDir = appDir;

        auto resolver = makeMockResolver({
            {plantedNode, plantedNode},
            {plantedCmd, plantedCmd},
            {plantedJs, plantedJs},
            {rootNode, rootNode},
            {rootCmd, rootCmd},
            {rootJs, rootJs},
            {pathNode, pathNode},
            {pathCmd, pathCmd},
            {pathJs, pathJs},
        });
        nomi::StitchCliLocation loc = nomi::selectStitchCliLocation(env, resolver);
        assert(loc.valid());
        assert(loc.nodeExe == pathNode);
        assert(loc.stitchJs == pathJs);
    }

    // 4. Rejects candidates whose canonicalized path resolves inside appDir
    {
        nomi::StitchCliSearchEnv env;
        env.programFiles = L"C:\\Program Files";
        env.appData = L"C:\\Users\\alice\\AppData\\Roaming";
        env.pathEnv = L"D:\\Tools\\nodejs";
        env.appDir = appDir;

        auto resolver = makeMockResolver({
            // Simulate a canonicalized path redirecting into the untrusted Downloads appDir
            {pathNode, plantedNode},
            {pathCmd, pathCmd},
            {pathJs, pathJs},
        });
        nomi::StitchCliLocation loc = nomi::selectStitchCliLocation(env, resolver);
        assert(!loc.valid());
    }

    // 5. Returns invalid location when only untrusted / appDir binaries exist
    {
        nomi::StitchCliSearchEnv env;
        env.programFiles = L"C:\\Program Files";
        env.appData = L"C:\\Users\\alice\\AppData\\Roaming";
        env.pathEnv = L".;..;C:\\nodejs;C:\\Users\\alice\\Downloads;\\\\attacker\\share\\node";
        env.appDir = appDir;

        auto resolver = makeMockResolver({
            {plantedNode, plantedNode},
            {plantedCmd, plantedCmd},
            {plantedJs, plantedJs},
            {L"C:\\nodejs\\node.exe", L"C:\\nodejs\\node.exe"},
            {L"C:\\nodejs\\stitch.cmd", L"C:\\nodejs\\stitch.cmd"},
            {L"C:\\nodejs\\node_modules\\@google\\stitch\\dist\\stitch.js",
             L"C:\\nodejs\\node_modules\\@google\\stitch\\dist\\stitch.js"},
        });
        nomi::StitchCliLocation loc = nomi::selectStitchCliLocation(env, resolver);
        assert(!loc.valid());
    }

    std::printf("[PASS] selectStitchCliLocation\n");
}

void testBoundedStdoutAndTimeoutBudget() {
    std::string out;
    const std::string chunk(10000, 'x');
    for (int i = 0; i < 8; ++i) {
        nomi::appendBoundedStdout(out, chunk.data(), chunk.size());
    }
    assert(out.size() == nomi::kMaxTelemetrySubprocessStdoutBytes);
    assert(out.size() == 65536u);

    // Partial chunk boundary check
    std::string small;
    nomi::appendBoundedStdout(small, "abcdef", 6, 4);
    assert(small == "abcd");
    nomi::appendBoundedStdout(small, "gh", 2, 4);
    assert(small == "abcd");

    assert(nomi::computeRemainingTimeoutMs(1000ULL, 1250ULL) == 250ULL);
    assert(nomi::computeRemainingTimeoutMs(1250ULL, 1250ULL) == 0ULL);
    assert(nomi::computeRemainingTimeoutMs(2000ULL, 1250ULL) == 0ULL);

    std::printf("[PASS] boundedStdoutAndTimeoutBudget\n");
}

void testStitchUploadFallbackAndCancellation() {
    // 1. Successful edit does not invoke create fallback
    {
        int editCalls = 0;
        int createCalls = 0;
        auto exec = nomi::executeStitchUploadWithFallback(
            L"ctx-1", []() { return false; },
            [&](bool isEdit, const std::wstring& ctxId, uint32_t& code, std::string& out, bool& cancelled) -> bool {
                cancelled = false;
                if (isEdit) {
                    ++editCalls;
                    assert(ctxId == L"ctx-1");
                    code = 0;
                    out = "{\"data\":{\"id\":\"ctx-1\"}}";
                    return true;
                }
                ++createCalls;
                return false;
            });
        assert(exec.ran && !exec.cancelled && exec.usedEdit && exec.exitCode == 0);
        assert(editCalls == 1 && createCalls == 0);
    }

    // 2. Failed edit (non-cancelled) falls back to create
    {
        int editCalls = 0;
        int createCalls = 0;
        auto exec = nomi::executeStitchUploadWithFallback(
            L"ctx-stale", []() { return false; },
            [&](bool isEdit, const std::wstring& ctxId, uint32_t& code, std::string& out, bool& cancelled) -> bool {
                cancelled = false;
                if (isEdit) {
                    ++editCalls;
                    assert(ctxId == L"ctx-stale");
                    code = 1;
                    out = "NOT_FOUND";
                    return true;
                }
                ++createCalls;
                assert(ctxId.empty());
                code = 0;
                out = "{\"data\":{\"id\":\"ctx-new\"}}";
                return true;
            });
        assert(exec.ran && !exec.cancelled && !exec.usedEdit && exec.exitCode == 0);
        assert(editCalls == 1 && createCalls == 1);
        assert(nomi::extractStitchContextIdFromJson(exec.stdoutStr) == "ctx-new");
    }

    // 3. Cancellation already signalled before edit skips all subprocesses
    {
        int calls = 0;
        auto exec = nomi::executeStitchUploadWithFallback(
            L"ctx-1", []() { return true; },
            [&](bool, const std::wstring&, uint32_t&, std::string&, bool&) -> bool {
                ++calls;
                return true;
            });
        assert(exec.cancelled && !exec.ran && calls == 0);
    }

    // 4. Cancellation during edit skips fallback create call
    {
        int editCalls = 0;
        int createCalls = 0;
        bool stopping = false;
        auto exec = nomi::executeStitchUploadWithFallback(
            L"ctx-1", [&]() { return stopping; },
            [&](bool isEdit, const std::wstring&, uint32_t& code, std::string&, bool& cancelled) -> bool {
                if (isEdit) {
                    ++editCalls;
                    stopping = true;
                    cancelled = true;
                    code = 1;
                    return false;
                }
                ++createCalls;
                return true;
            });
        assert(exec.cancelled && !exec.ran);
        assert(editCalls == 1 && createCalls == 0);
    }

    // 5. Asynchronous stop detected right after edit returns also skips fallback create
    {
        int editCalls = 0;
        int createCalls = 0;
        bool stopping = false;
        auto exec = nomi::executeStitchUploadWithFallback(
            L"ctx-1", [&]() { return stopping; },
            [&](bool isEdit, const std::wstring&, uint32_t& code, std::string&, bool& cancelled) -> bool {
                cancelled = false;
                if (isEdit) {
                    ++editCalls;
                    stopping = true;
                    code = 1;
                    return true;
                }
                ++createCalls;
                return true;
            });
        assert(exec.cancelled && !exec.ran);
        assert(editCalls == 1 && createCalls == 0);
    }

    // 6. Cancellation during create when no contextId exists
    {
        int createCalls = 0;
        auto exec = nomi::executeStitchUploadWithFallback(
            L"", []() { return false; },
            [&](bool isEdit, const std::wstring&, uint32_t& code, std::string&, bool& cancelled) -> bool {
                assert(!isEdit);
                ++createCalls;
                cancelled = true;
                code = 1;
                return false;
            });
        assert(exec.cancelled && !exec.ran && createCalls == 1);
    }

    // 7. Invalid contextId (e.g. leading hyphen CLI flag) fails closed: 0 edit calls, 0 create calls
    {
        int editCalls = 0;
        int createCalls = 0;
        auto exec = nomi::executeStitchUploadWithFallback(
            L"--inert-flag-check", []() { return false; },
            [&](bool isEdit, const std::wstring&, uint32_t& code, std::string& out, bool& cancelled) -> bool {
                cancelled = false;
                if (isEdit) {
                    ++editCalls;
                } else {
                    ++createCalls;
                }
                code = 0;
                out = "{\"data\":{\"id\":\"should-not-run\"}}";
                return true;
            });
        assert(!exec.ran && !exec.cancelled && !exec.usedEdit && exec.invalidContextId);
        assert(editCalls == 0 && createCalls == 0);
    }

    std::printf("[PASS] stitchUploadFallbackAndCancellation\n");
}

void testConfigIniToStitchUploadDecision() {
    auto runDecision = [](const std::wstring& iniText, bool editSucceeds, int& editCalls, int& createCalls,
                          std::wstring& lastEditCtxId, nomi::AppConfig& outParsed) {
        editCalls = 0;
        createCalls = 0;
        lastEditCtxId.clear();
        outParsed = nomi::parseAppConfigIni(iniText);
        return nomi::executeStitchUploadWithFallback(
            outParsed.telemetryContextId, []() { return false; },
            [&](bool isEdit, const std::wstring& ctxId, uint32_t& code, std::string& out, bool& cancelled) -> bool {
                cancelled = false;
                if (isEdit) {
                    ++editCalls;
                    lastEditCtxId = ctxId;
                    if (!editSucceeds) {
                        code = 1;
                        return true;
                    }
                    code = 0;
                    out = "{\"data\":{\"id\":\"ctx-edited\"}}";
                    return true;
                }
                ++createCalls;
                assert(ctxId.empty());
                code = 0;
                out = "{\"data\":{\"id\":\"ctx-created\"}}";
                return true;
            });
    };

    // 1. Configured invalid contextId (--inert-flag-check) must fail closed: 0 edit, 0 create,
    //    and remain invalid even after saving unrelated config changes (serialize + re-parse).
    {
        const std::wstring ini = L"[Settings]\r\n"
                                 L"telemetry_enabled=1\r\n"
                                 L"telemetry_workspace_id=ws-test\r\n"
                                 L"telemetry_context_id=--inert-flag-check\r\n";
        int editCalls = 0;
        int createCalls = 0;
        std::wstring lastEditCtxId;
        nomi::AppConfig parsed;
        auto exec = runDecision(ini, true, editCalls, createCalls, lastEditCtxId, parsed);
        assert(parsed.telemetryEnabled);
        assert(parsed.telemetryWorkspaceId == L"ws-test");
        assert(parsed.telemetryContextId == L"--inert-flag-check");
        assert(nomi::classifyStitchIdentifier(parsed.telemetryContextId) == nomi::StitchIdentifierState::Invalid);
        assert(exec.invalidContextId && !exec.ran && !exec.usedEdit);
        assert(editCalls == 0 && createCalls == 0);

        // Save config (e.g. unrelated setting change) and re-parse: must NOT silently become empty/create!
        parsed.micGain = 1.5f;
        const std::wstring savedIni = nomi::serializeAppConfigIni(parsed);
        nomi::AppConfig reparsed;
        auto execAfterSave = runDecision(savedIni, true, editCalls, createCalls, lastEditCtxId, reparsed);
        assert(reparsed.telemetryContextId == L"--inert-flag-check");
        assert(execAfterSave.invalidContextId && !execAfterSave.ran && !execAfterSave.usedEdit);
        assert(editCalls == 0 && createCalls == 0);
    }

    // 2. Other invalid contextIds (bare "..", shell metacharacters, spaces) also yield 0 edit, 0 create
    for (const wchar_t* badCtx : {L".", L"..", L"bad&id", L"ctx with space", L"../escape"}) {
        const std::wstring ini = L"[Settings]\r\n"
                                 L"telemetry_enabled=1\r\n"
                                 L"telemetry_workspace_id=ws-test\r\n"
                                 L"telemetry_context_id=" +
                                 std::wstring(badCtx) + L"\r\n";
        int editCalls = 0;
        int createCalls = 0;
        std::wstring lastEditCtxId;
        nomi::AppConfig parsed;
        auto exec = runDecision(ini, true, editCalls, createCalls, lastEditCtxId, parsed);
        assert(exec.invalidContextId && !exec.ran && !exec.usedEdit);
        assert(editCalls == 0 && createCalls == 0);
    }

    // 3. Truly unconfigured contextId (empty or omitted) performs first-time create (0 edit, 1 create)
    {
        const std::wstring ini = L"[Settings]\r\n"
                                 L"telemetry_enabled=1\r\n"
                                 L"telemetry_workspace_id=ws-test\r\n"
                                 L"telemetry_context_id=\r\n";
        int editCalls = 0;
        int createCalls = 0;
        std::wstring lastEditCtxId;
        nomi::AppConfig parsed;
        auto exec = runDecision(ini, true, editCalls, createCalls, lastEditCtxId, parsed);
        assert(parsed.telemetryContextId.empty());
        assert(exec.ran && !exec.invalidContextId && !exec.usedEdit && exec.exitCode == 0);
        assert(editCalls == 0 && createCalls == 1);
    }

    // 4. Valid contextId (ctx-123) edits in place (1 edit, 0 create)
    {
        const std::wstring ini = L"[Settings]\r\n"
                                 L"telemetry_enabled=1\r\n"
                                 L"telemetry_workspace_id=ws-test\r\n"
                                 L"telemetry_context_id=ctx-123\r\n";
        int editCalls = 0;
        int createCalls = 0;
        std::wstring lastEditCtxId;
        nomi::AppConfig parsed;
        auto exec = runDecision(ini, true, editCalls, createCalls, lastEditCtxId, parsed);
        assert(exec.ran && !exec.invalidContextId && exec.usedEdit && exec.exitCode == 0);
        assert(editCalls == 1 && createCalls == 0 && lastEditCtxId == L"ctx-123");
    }

    // 5. Dotted contextId (ctx..123) matches Node.js validation rules: valid -> 1 edit, 0 create
    {
        const std::wstring ini = L"[Settings]\r\n"
                                 L"telemetry_enabled=1\r\n"
                                 L"telemetry_workspace_id=ws-test\r\n"
                                 L"telemetry_context_id=ctx..123\r\n";
        int editCalls = 0;
        int createCalls = 0;
        std::wstring lastEditCtxId;
        nomi::AppConfig parsed;
        auto exec = runDecision(ini, true, editCalls, createCalls, lastEditCtxId, parsed);
        assert(exec.ran && !exec.invalidContextId && exec.usedEdit && exec.exitCode == 0);
        assert(editCalls == 1 && createCalls == 0 && lastEditCtxId == L"ctx..123");
    }

    // 6. Valid contextId whose remote edit fails still falls back to create (1 edit, 1 create)
    {
        const std::wstring ini = L"[Settings]\r\n"
                                 L"telemetry_enabled=1\r\n"
                                 L"telemetry_workspace_id=ws-test\r\n"
                                 L"telemetry_context_id=ctx-123\r\n";
        int editCalls = 0;
        int createCalls = 0;
        std::wstring lastEditCtxId;
        nomi::AppConfig parsed;
        auto exec = runDecision(ini, false, editCalls, createCalls, lastEditCtxId, parsed);
        assert(exec.ran && !exec.invalidContextId && !exec.usedEdit && exec.exitCode == 0);
        assert(editCalls == 1 && createCalls == 1 && lastEditCtxId == L"ctx-123");
    }

    std::printf("[PASS] configIniToStitchUploadDecision\n");
}

#ifdef _WIN32

std::wstring getSelfExePathWin32() {
    std::wstring buf(MAX_PATH, L'\0');
    while (true) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        assert(n > 0);
        if (n < buf.size()) {
            buf.resize(n);
            return buf;
        }
        buf.resize(buf.size() * 2u);
    }
}

void signalNamedEventWin32(const char* nameUtf8) {
    if (!nameUtf8 || !nameUtf8[0]) return;
    std::wstring nameW = nomi::utf8ToWide(nameUtf8);
    HANDLE hEv = OpenEventW(EVENT_MODIFY_STATE, FALSE, nameW.c_str());
    if (hEv) {
        SetEvent(hEv);
        CloseHandle(hEv);
    }
}

int maybeRunWin32ChildMode(int argc, char** argv) {
    if (argc < 2) return -1;
    const std::string mode = argv[1];
    if (mode == "--child-echo") {
        std::fputs("STDOUT_LINE_1\n", stdout);
        std::fflush(stdout);
        std::fputs("STDERR_LINE_2\n", stderr);
        std::fflush(stderr);
        return 0;
    }
    if (mode == "--child-large") {
        std::string payload(80000u, 'A');
        std::fwrite(payload.data(), 1, payload.size(), stdout);
        std::fflush(stdout);
        return 0;
    }
    if (mode == "--child-sleep") {
        if (argc >= 3) {
            signalNamedEventWin32(argv[2]);
        }
        Sleep(30000);
        return 0;
    }
    if (mode == "--child-tree" && argc >= 4) {
        const std::wstring selfExe = getSelfExePathWin32();
        std::vector<std::wstring> gcArgs = {selfExe, L"--child-sleep"};
        std::wstring cmdLine = nomi::buildWindowsCommandLine(gcArgs);
        std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
        cmdBuf.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(selfExe.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                           &si, &pi)) {
            std::ofstream ofs(argv[3], std::ios::binary | std::ios::trunc);
            ofs << pi.dwProcessId;
            ofs.close();
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        signalNamedEventWin32(argv[2]);
        Sleep(30000);
        return 0;
    }
    if (mode == "--child-stitch-sleep" && argc >= 5) {
        // argv: self --child-stitch-sleep edit context <readyEventName> ...
        signalNamedEventWin32(argv[4]);
        Sleep(30000);
        return 0;
    }
    return -1;
}

void testWin32OverlappedStdoutCaptureAndCap() {
    const std::wstring selfExe = getSelfExePathWin32();

    // Normal stdout + stderr capture over overlapped named pipe
    {
        DWORD exitCode = 99;
        std::string out;
        bool cancelled = true;
        const bool ran =
            nomi::runHiddenProcessCaptureStdout({selfExe, L"--child-echo"}, 5000, exitCode, out, nullptr, &cancelled);
        assert(ran);
        assert(!cancelled);
        assert(exitCode == 0);
        assert(out.find("STDOUT_LINE_1") != std::string::npos);
        assert(out.find("STDERR_LINE_2") != std::string::npos);
    }

    // Output > 65,536 bytes is capped strictly at 65,536 bytes without deadlocking the child
    {
        DWORD exitCode = 99;
        std::string out;
        bool cancelled = true;
        const bool ran =
            nomi::runHiddenProcessCaptureStdout({selfExe, L"--child-large"}, 5000, exitCode, out, nullptr, &cancelled);
        assert(ran);
        assert(!cancelled);
        assert(exitCode == 0);
        assert(out.size() == nomi::kMaxTelemetrySubprocessStdoutBytes);
        for (char c : out) {
            assert(c == 'A');
        }
    }

    std::printf("[PASS] win32OverlappedStdoutCaptureAndCap\n");
}

void testWin32CancelSubprocessAndProcessTree() {
    const std::wstring selfExe = getSelfExePathWin32();

    // 1. Cancel a 30s child that spawns a 30s grandchild -> returns < 250 ms and kills entire tree
    {
        const std::wstring readyName = L"Local\\NomiWatchMicTestTreeReady_" + std::to_wstring(GetCurrentProcessId());
        wchar_t tempDir[MAX_PATH]{};
        DWORD tdLen = GetTempPathW(MAX_PATH, tempDir);
        assert(tdLen > 0 && tdLen < MAX_PATH);
        const std::wstring pidFile =
            std::wstring(tempDir) + L"nomi_test_gc_" + std::to_wstring(GetCurrentProcessId()) + L".pid";
        DeleteFileW(pidFile.c_str());

        HANDLE readyEvent = CreateEventW(nullptr, TRUE, FALSE, readyName.c_str());
        HANDLE stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        assert(readyEvent != nullptr && stopEvent != nullptr);

        std::atomic<ULONGLONG> cancelStartedAt{0};
        std::atomic<DWORD> grandchildPid{0};
        HANDLE hGrandchild = nullptr;

        std::thread canceller([&]() {
            DWORD wr = WaitForSingleObject(readyEvent, 5000);
            assert(wr == WAIT_OBJECT_0);
            std::ifstream ifs(nomi::wideToUtf8(pidFile));
            DWORD pid = 0;
            ifs >> pid;
            ifs.close();
            grandchildPid.store(pid, std::memory_order_release);
            if (pid != 0) {
                hGrandchild = OpenProcess(SYNCHRONIZE, FALSE, pid);
            }
            cancelStartedAt.store(GetTickCount64(), std::memory_order_release);
            SetEvent(stopEvent);
        });

        DWORD exitCode = 0;
        std::string out;
        bool cancelled = false;
        const bool ran = nomi::runHiddenProcessCaptureStdout({selfExe, L"--child-tree", readyName, pidFile}, 30000,
                                                             exitCode, out, stopEvent, &cancelled);
        const ULONGLONG finishedAt = GetTickCount64();
        canceller.join();

        assert(!ran);
        assert(cancelled);
        const ULONGLONG startedAt = cancelStartedAt.load(std::memory_order_acquire);
        assert(startedAt != 0);
        const ULONGLONG cancelLatencyMs = (finishedAt >= startedAt) ? (finishedAt - startedAt) : 0ULL;
        assert(cancelLatencyMs < 250ULL);

        assert(grandchildPid.load(std::memory_order_acquire) != 0);
        if (hGrandchild) {
            // Grandchild must also be terminated via Job Object
            assert(WaitForSingleObject(hGrandchild, 1000) == WAIT_OBJECT_0);
            CloseHandle(hGrandchild);
        }

        DeleteFileW(pidFile.c_str());
        CloseHandle(stopEvent);
        CloseHandle(readyEvent);
    }

    // 2. Timeout terminates blocked child promptly without cancellation event
    {
        const ULONGLONG t0 = GetTickCount64();
        DWORD exitCode = 0;
        std::string out;
        bool cancelled = true;
        const bool ran =
            nomi::runHiddenProcessCaptureStdout({selfExe, L"--child-sleep"}, 150, exitCode, out, nullptr, &cancelled);
        const ULONGLONG elapsed = GetTickCount64() - t0;
        assert(!ran);
        assert(!cancelled);
        assert(elapsed >= 100ULL && elapsed < 2000ULL);
    }

    std::printf("[PASS] win32CancelSubprocessAndProcessTree\n");
}

void testWin32UploaderStopCancelsInFlightUpload() {
    const std::wstring selfExe = getSelfExePathWin32();
    const std::wstring readyName = L"NomiWatchMicTestUploaderReady_" + std::to_wstring(GetCurrentProcessId());
    HANDLE readyEvent = CreateEventW(nullptr, TRUE, FALSE, readyName.c_str());
    assert(readyEvent != nullptr);

    std::atomic<int> editCalls{0};
    std::atomic<int> createCalls{0};
    std::atomic<bool> contextIdSavedCalled{false};
    std::atomic<bool> manualDoneCalled{false};

    nomi::StitchTelemetryUploader uploader;
    uploader.configure(
        L"", true, L"test-workspace", readyName, nullptr,
        [&](const std::wstring&) { contextIdSavedCalled.store(true, std::memory_order_release); },
        [&](const nomi::StitchTelemetryUploader::UploadResult&) {
            manualDoneCalled.store(true, std::memory_order_release);
        });
    uploader.setTestHooks([&]() -> nomi::StitchCliLocation { return {selfExe, L"--child-stitch-sleep"}; },
                          [&](const std::vector<std::wstring>& args, DWORD timeoutMs, DWORD& exitCodeOut,
                              std::string& stdoutOut, HANDLE stopEvent, bool* cancelledOut) -> bool {
                              if (args.size() >= 3) {
                                  if (args[2] == L"edit") {
                                      editCalls.fetch_add(1, std::memory_order_relaxed);
                                  } else if (args[2] == L"create") {
                                      createCalls.fetch_add(1, std::memory_order_relaxed);
                                  }
                              }
                              return nomi::runHiddenProcessCaptureStdout(args, timeoutMs, exitCodeOut, stdoutOut,
                                                                         stopEvent, cancelledOut);
                          });

    uploader.start();
    nomi::TelemetrySessionSummary summary;
    summary.transport = nomi::ActiveTransport::Usb;
    summary.durationSec = 10;
    uploader.submitSession(summary, true);

    // Wait until the 30-second edit-context child subprocess is actively running
    assert(WaitForSingleObject(readyEvent, 5000) == WAIT_OBJECT_0);

    const ULONGLONG t0 = GetTickCount64();
    uploader.stop();
    const ULONGLONG stopMs = GetTickCount64() - t0;

    assert(stopMs < 250ULL);
    assert(editCalls.load(std::memory_order_acquire) == 1);
    assert(createCalls.load(std::memory_order_acquire) == 0);
    assert(!contextIdSavedCalled.load(std::memory_order_acquire));
    assert(!manualDoneCalled.load(std::memory_order_acquire));

    CloseHandle(readyEvent);
    std::printf("[PASS] win32UploaderStopCancelsInFlightUpload (stopMs=%llu)\n",
                static_cast<unsigned long long>(stopMs));
}

#endif // _WIN32

void testDevTelemetryOptInAndUploadStatus() {
    // Hidden by default when neither CLI flag nor non-empty workspace ID is set
    assert(!nomi::shouldShowDevTelemetryUi(false, L""));
    assert(!nomi::shouldShowDevTelemetryUi(false, L"   \t\r\n "));
    assert(nomi::trimTelemetryWorkspaceId(L"   \t\r\n ").empty());

    // Shown when explicit CLI flag is set, even if workspace ID is empty
    assert(nomi::shouldShowDevTelemetryUi(true, L""));
    assert(nomi::shouldShowDevTelemetryUi(true, L"   "));

    // Shown when workspace ID is non-empty and valid after trimming
    assert(nomi::shouldShowDevTelemetryUi(false, L"ws-dev-123"));
    assert(nomi::shouldShowDevTelemetryUi(false, L"  ws-dev-123\t "));
    assert(nomi::trimTelemetryWorkspaceId(L"  ws-dev-123\t ") == L"ws-dev-123");

    // Rejected when workspace ID starts with '-' or contains invalid characters
    assert(nomi::trimTelemetryWorkspaceId(L"--inert-ws-check").empty());
    assert(nomi::trimTelemetryWorkspaceId(L"  --inert-ws-check  ").empty());
    assert(nomi::trimTelemetryWorkspaceId(L"../ws-dev").empty());
    assert(nomi::trimTelemetryWorkspaceId(L"ws bad").empty());
    assert(!nomi::shouldShowDevTelemetryUi(false, L"--inert-ws-check"));
    assert(!nomi::shouldShowDevTelemetryUi(false, L"ws&whoami"));

    // CLI flag parser matches exact --dev-telemetry argument (ignoring argv[0])
    assert(!nomi::hasDevTelemetryCliFlag({}));
    assert(!nomi::hasDevTelemetryCliFlag({L"--dev-telemetry"}));
    assert(!nomi::hasDevTelemetryCliFlag({L"NomiWatchMic.exe", L"--minimized"}));
    assert(!nomi::hasDevTelemetryCliFlag({L"NomiWatchMic.exe", L"--dev-telemetry-extra"}));
    assert(nomi::hasDevTelemetryCliFlag({L"NomiWatchMic.exe", L"--dev-telemetry"}));
    assert(nomi::hasDevTelemetryCliFlag({L"NomiWatchMic.exe", L"--minimized", L"--dev-telemetry"}));

    // All UploadStatus enum values map to distinct localized StrId entries
    assert(nomi::telemetryUploadStatusStrId(nomi::UploadStatus::Updated) == nomi::StrId::TrayTelemetryUpdatedBody);
    assert(nomi::telemetryUploadStatusStrId(nomi::UploadStatus::Created) == nomi::StrId::TrayTelemetryCreatedBody);
    assert(nomi::telemetryUploadStatusStrId(nomi::UploadStatus::CliMissing) ==
           nomi::StrId::TrayTelemetryCliMissingBody);
    assert(nomi::telemetryUploadStatusStrId(nomi::UploadStatus::Unauthenticated) ==
           nomi::StrId::TrayTelemetryUnauthenticatedBody);
    assert(nomi::telemetryUploadStatusStrId(nomi::UploadStatus::MissingWorkspaceId) ==
           nomi::StrId::TrayTelemetryMissingWorkspaceBody);
    assert(nomi::telemetryUploadStatusStrId(nomi::UploadStatus::InvalidWorkspaceId) ==
           nomi::StrId::TrayTelemetryInvalidWorkspaceBody);
    assert(nomi::telemetryUploadStatusStrId(nomi::UploadStatus::InvalidContextId) ==
           nomi::StrId::TrayTelemetryInvalidContextBody);
    assert(nomi::telemetryUploadStatusStrId(nomi::UploadStatus::UploadFailed) ==
           nomi::StrId::TrayTelemetryUploadFailedBody);

    std::printf("[PASS] devTelemetryOptInAndUploadStatus\n");
}

void testWatchTelemetryEnumWireCodeDecoding() {
    // Mode wire codes (watch-app Mode.java wireCode 0..4)
    assert(std::string(nomi::watchModeTelemetryName(0)) == "none");
    assert(std::string(nomi::watchModeTelemetryName(1)) == "usb");
    assert(std::string(nomi::watchModeTelemetryName(2)) == "wifi");
    assert(std::string(nomi::watchModeTelemetryName(3)) == "wifi_mic");
    assert(std::string(nomi::watchModeTelemetryName(4)) == "bluetooth");
    assert(std::string(nomi::watchModeTelemetryName(0xFF)) == "none");

    // BridgeError wire codes (watch-app BridgeError.java wireCode 0..4, 0xFF sentinel)
    assert(std::string(nomi::watchBridgeErrorName(0)) == "MIC_PERMISSION_DENIED");
    assert(std::string(nomi::watchBridgeErrorName(1)) == "BLUETOOTH_UNAVAILABLE");
    assert(std::string(nomi::watchBridgeErrorName(2)) == "BLUETOOTH_DISABLED");
    assert(std::string(nomi::watchBridgeErrorName(3)) == "AUDIO_INIT_FAILED");
    assert(std::string(nomi::watchBridgeErrorName(4)) == "NETWORK_BIND_FAILED");
    assert(std::string(nomi::watchBridgeErrorName(0xFF)) == "NONE");

    std::printf("[PASS] watchTelemetryEnumWireCodeDecoding\n");
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    if (int childRc = maybeRunWin32ChildMode(argc, argv); childRc >= 0) {
        return childRc;
    }
#else
    (void)argc;
    (void)argv;
#endif
    testParseWatchTelemetryPayload();
    testRollingTelemetryStoreAndPayloadJson();
    testExtractStitchContextId();
    testDiagErrorAggregationAndPiiSanitization();
    testWindowsCommandQuoting();
    testPeriodicUploadPolicy();
    testStitchCliTrustedPathFiltering();
    testSelectStitchCliLocation();
    testBoundedStdoutAndTimeoutBudget();
    testStitchUploadFallbackAndCancellation();
    testConfigIniToStitchUploadDecision();
#ifdef _WIN32
    testWin32OverlappedStdoutCaptureAndCap();
    testWin32CancelSubprocessAndProcessTree();
    testWin32UploaderStopCancelsInFlightUpload();
#endif
    testDevTelemetryOptInAndUploadStatus();
    testWatchTelemetryEnumWireCodeDecoding();
    std::printf("ALL TELEMETRY TESTS PASSED\n");
    return 0;
}
