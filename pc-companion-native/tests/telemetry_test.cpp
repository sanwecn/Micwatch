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

void testDevTelemetryOptInAndUploadStatus() {
    // Hidden by default when neither CLI flag nor non-empty workspace ID is set
    assert(!nomi::shouldShowDevTelemetryUi(false, L""));
    assert(!nomi::shouldShowDevTelemetryUi(false, L"   \t\r\n "));
    assert(nomi::trimTelemetryWorkspaceId(L"   \t\r\n ").empty());

    // Shown when explicit CLI flag is set, even if workspace ID is empty
    assert(nomi::shouldShowDevTelemetryUi(true, L""));
    assert(nomi::shouldShowDevTelemetryUi(true, L"   "));

    // Shown when workspace ID is non-empty after trimming
    assert(nomi::shouldShowDevTelemetryUi(false, L"ws-dev-123"));
    assert(nomi::shouldShowDevTelemetryUi(false, L"  ws-dev-123\t "));
    assert(nomi::trimTelemetryWorkspaceId(L"  ws-dev-123\t ") == L"ws-dev-123");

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
    assert(nomi::telemetryUploadStatusStrId(nomi::UploadStatus::UploadFailed) ==
           nomi::StrId::TrayTelemetryUploadFailedBody);

    std::printf("[PASS] devTelemetryOptInAndUploadStatus\n");
}

} // namespace

int main() {
    testParseWatchTelemetryPayload();
    testRollingTelemetryStoreAndPayloadJson();
    testExtractStitchContextId();
    testDiagErrorAggregationAndPiiSanitization();
    testWindowsCommandQuoting();
    testPeriodicUploadPolicy();
    testStitchCliTrustedPathFiltering();
    testSelectStitchCliLocation();
    testDevTelemetryOptInAndUploadStatus();
    std::printf("ALL TELEMETRY TESTS PASSED\n");
    return 0;
}
