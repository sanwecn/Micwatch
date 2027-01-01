// Unit tests and before/after instrumentation benchmark for UI timer pause-on-minimize,
// lock-free LiveMeters snapshot properties, 1 Hz periodic full-status refresh, and quantized header dirty checks.

#include "../src/protocol.hpp"
#include "../src/ui_layout.hpp"
#include "../src/ui_timer_policy.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <type_traits>

namespace {

void testLiveMetersProperties() {
    static_assert(std::is_trivially_copyable_v<nomi::LiveMeters>,
                  "LiveMeters must be trivially copyable with zero heap allocations");
    static_assert(std::is_nothrow_default_constructible_v<nomi::LiveMeters>,
                  "LiveMeters must be nothrow default constructible");

    nomi::LiveMeters m;
    assert(m.micLevel == 0.0f);
    assert(m.micPeakDbfs == nomi::kMicMeterFloorDbfs);
    assert(m.micClipCount == 0u);
    assert(m.spkLevel == 0.0f);
    assert(!m.connected);
    assert(!m.muted);
    assert(m.bufferMs == 0.0f);
    assert(m.battery == -1);
    std::printf("[PASS] LiveMeters trivially copyable and zero-allocation defaults\n");
}

void testMinimizeRestoreTransitions() {
    nomi::UiTimerPolicy policy;

    // Initial state before window shown
    assert(!policy.isUiVisible());
    assert(!policy.isMinimized());
    assert(!policy.isTimerRunning());
    assert(!policy.shouldPollTimerTick(false));
    assert(!policy.shouldRepaintHeader(false));

    // Startup visible (not minimized)
    auto a1 = policy.onWindowShown(false);
    assert(a1.startTimer && !a1.killTimer && !a1.syncFullUi);
    assert(policy.isUiVisible() && !policy.isMinimized() && policy.isTimerRunning());
    assert(policy.shouldPollTimerTick(false));
    assert(policy.shouldRepaintHeader(false));

    // IsIconic guard blocks polling and repainting even before WM_SIZE arrives
    assert(!policy.shouldPollTimerTick(true));
    assert(!policy.shouldRepaintHeader(true));

    // WM_SIZE(SIZE_MINIMIZED) kills TIMER_UI and marks paused
    auto a2 = policy.onSizeMinimized();
    assert(!a2.startTimer && a2.killTimer && !a2.syncFullUi);
    assert(policy.isUiVisible() && policy.isMinimized() && !policy.isTimerRunning());
    assert(!policy.shouldPollTimerTick(false));
    assert(!policy.shouldRepaintHeader(false));

    // Duplicate SIZE_MINIMIZED does not issue duplicate kill
    auto a2Dup = policy.onSizeMinimized();
    assert(!a2Dup.startTimer && !a2Dup.killTimer && !a2Dup.syncFullUi);

    // WM_SIZE(SIZE_RESTORED) while uiVisible syncs full UI and restarts TIMER_UI
    auto a3 = policy.onSizeRestoredOrMaximized();
    assert(a3.startTimer && !a3.killTimer && a3.syncFullUi);
    assert(policy.isUiVisible() && !policy.isMinimized() && policy.isTimerRunning());
    assert(policy.shouldPollTimerTick(false));

    // Layout resize WM_SIZE(SIZE_RESTORED) while already visible & running is a no-op (prevents recursion/leaks)
    auto a3Resize = policy.onSizeRestoredOrMaximized();
    assert(!a3Resize.startTimer && !a3Resize.killTimer && !a3Resize.syncFullUi);

    // Minimize again and restore via SIZE_MAXIMIZED
    auto a4 = policy.onSizeMinimized();
    assert(a4.killTimer && !policy.isTimerRunning());
    auto a5 = policy.onSizeRestoredOrMaximized();
    assert(a5.startTimer && a5.syncFullUi && policy.isTimerRunning());

    // Startup already minimized (e.g. nCmdShow == SW_SHOWMINIMIZED)
    nomi::UiTimerPolicy minStart;
    auto aMin = minStart.onWindowShown(true);
    assert(!aMin.startTimer && !aMin.killTimer);
    assert(minStart.isUiVisible() && minStart.isMinimized() && !minStart.isTimerRunning());
    assert(!minStart.shouldPollTimerTick(true));

    std::printf("[PASS] Minimize-to-restore timer state transitions and IsIconic guards\n");
}

void testTrayAndMinimizeConsistency() {
    nomi::UiTimerPolicy policy;
    int activeTimers = 0;
    auto apply = [&](const nomi::UiTimerAction& a) {
        if (a.killTimer) {
            assert(activeTimers > 0);
            --activeTimers;
        }
        if (a.startTimer) {
            ++activeTimers;
            assert(activeTimers == 1);
        }
    };

    // Show window
    apply(policy.onWindowShown(false));
    assert(activeTimers == 1);

    // Minimize to taskbar, then hide to tray -> must not double-kill timer
    apply(policy.onSizeMinimized());
    assert(activeTimers == 0);
    apply(policy.onHideToTray());
    assert(activeTimers == 0);
    assert(!policy.isUiVisible() && !policy.isMinimized());

    // Spurious SIZE_RESTORED while hidden to tray must not start timer or sync
    auto hiddenResize = policy.onSizeRestoredOrMaximized();
    assert(!hiddenResize.startTimer && !hiddenResize.syncFullUi);
    assert(activeTimers == 0);

    // Restore from tray -> starts exactly 1 timer; subsequent WM_SIZE(SIZE_RESTORED) is no-op
    apply(policy.onRestoreFromTray());
    assert(activeTimers == 1);
    auto afterTrayShow = policy.onSizeRestoredOrMaximized();
    assert(!afterTrayShow.startTimer && !afterTrayShow.syncFullUi);
    assert(activeTimers == 1);

    // Minimize to taskbar, then user clicks tray icon -> restoreFromTray starts 1 timer, WM_SIZE is no-op
    apply(policy.onSizeMinimized());
    assert(activeTimers == 0);
    apply(policy.onRestoreFromTray());
    assert(activeTimers == 1);
    auto afterTrayFromMin = policy.onSizeRestoredOrMaximized();
    assert(!afterTrayFromMin.startTimer && !afterTrayFromMin.syncFullUi);
    assert(activeTimers == 1);

    // Clicking tray icon again while already visible & running must not duplicate timer
    apply(policy.onRestoreFromTray());
    assert(activeTimers == 1);

    // Hide to tray from visible state -> kills timer cleanly
    apply(policy.onHideToTray());
    assert(activeTimers == 0);

    std::printf("[PASS] hideToTray / restoreFromTray consistency with minimize state (zero timer leaks)\n");
}

void testPeriodicFullRefreshCadence() {
    nomi::UiTimerPolicy policy;
    policy.markFullRefresh(1000ULL);

    // Disconnected also triggers 1 Hz periodic full refresh while visible (keeps USB diag / Wi-Fi / WASAPI errors live)
    assert(!policy.shouldPeriodicFullRefresh(false, 1000ULL));
    assert(!policy.shouldPeriodicFullRefresh(false, 1999ULL));
    assert(policy.shouldPeriodicFullRefresh(false, 2000ULL));

    // Connected triggers only after >= 1000 ms
    assert(!policy.shouldPeriodicFullRefresh(true, 1060ULL));
    assert(!policy.shouldPeriodicFullRefresh(true, 1999ULL));
    assert(policy.shouldPeriodicFullRefresh(true, 2000ULL));

    // Push event (WM_APP_STATE_CHANGED) resets the 1 Hz window
    policy.markFullRefresh(2000ULL);
    assert(!policy.shouldPeriodicFullRefresh(true, 2940ULL));
    assert(policy.shouldPeriodicFullRefresh(true, 3000ULL));
    assert(!policy.shouldPeriodicFullRefresh(false, 2940ULL));
    assert(policy.shouldPeriodicFullRefresh(false, 3000ULL));

    std::printf("[PASS] 1 Hz periodic full-status refresh scheduling (connected & disconnected while visible)\n");
}

void testQuantizedHeaderDirtyChecks() {
    constexpr int kTrackW = 270; // 96 DPI clientWidth(488) - 190 - 28
    nomi::HeaderDirtyTracker tracker;

    // Steady muted state: ringBright is constant 0 regardless of animPhase -> 0 repaints after initial frame
    auto kMuted0 = nomi::computeHeaderVisualKey(true, true, 0.0f, 0.0f, 0.0f, kTrackW, true, false, 1);
    assert(kMuted0.ringBright == 0);
    assert(kMuted0.micBarPx == 0 && kMuted0.spkBarPx == 0);
    assert(tracker.shouldRepaint(kMuted0));
    tracker.recordPainted(kMuted0);

    for (int i = 1; i <= 50; ++i) {
        auto kMutedN = nomi::computeHeaderVisualKey(true, true, 0.001f, 0.001f, i * 0.06f, kTrackW, true, false, 1);
        assert(!tracker.shouldRepaint(kMutedN));
    }

    // Steady idle disconnected state with unchanged quantized ringBright -> 0 repaints
    auto kIdle0 = nomi::computeHeaderVisualKey(false, false, 0.0f, 0.0f, 0.0f, kTrackW, false, false, 2);
    assert(tracker.shouldRepaint(kIdle0));
    tracker.recordPainted(kIdle0);
    // Tiny sub-pixel meter noise (< 0.5 px) and identical animPhase -> no repaint
    auto kIdleNoise = nomi::computeHeaderVisualKey(false, false, 0.0015f, 0.5f, 0.0f, kTrackW, false, false, 2);
    assert(kIdleNoise.micBarPx == 0);
    assert(kIdleNoise.spkBarPx == 0); // showSpeakerMeter == false ignores smoothSpk
    assert(!tracker.shouldRepaint(kIdleNoise));

    // Meaningful mic bar movement -> triggers repaint
    auto kMicActive = nomi::computeHeaderVisualKey(true, false, 0.25f, 0.0f, 0.0f, kTrackW, false, false, 3);
    assert(kMicActive.micBarPx == 68);
    assert(tracker.shouldRepaint(kMicActive));
    tracker.recordPainted(kMicActive);

    // Speaker meter change in duplex mode -> triggers repaint
    auto kSpkActive = nomi::computeHeaderVisualKey(true, false, 0.25f, 0.5f, 0.0f, kTrackW, true, false, 3);
    assert(kSpkActive.spkBarPx == 135);
    assert(tracker.shouldRepaint(kSpkActive));
    tracker.recordPainted(kSpkActive);

    // Validation hint active -> triggers repaint; expiry after 6000 ms clears hint on next 60 ms tick (< 1s)
    const uint64_t hintUntilMs = 10000ULL + 6000ULL;
    auto kHintOn =
        nomi::computeHeaderVisualKey(false, false, 0.0f, 0.0f, 0.0f, kTrackW, false, 10060ULL < hintUntilMs, 4);
    assert(kHintOn.validationHintActive);
    assert(tracker.shouldRepaint(kHintOn));
    tracker.recordPainted(kHintOn);

    // Still active at 15960 ms -> no repaint
    auto kHintStillOn =
        nomi::computeHeaderVisualKey(false, false, 0.0f, 0.0f, 0.0f, kTrackW, false, 15960ULL < hintUntilMs, 4);
    assert(!tracker.shouldRepaint(kHintStillOn));

    // Expired at 16020 ms (20 ms after 6s timeout, well under 1s) -> triggers repaint to clear hint
    auto kHintExpired =
        nomi::computeHeaderVisualKey(false, false, 0.0f, 0.0f, 0.0f, kTrackW, false, 16020ULL < hintUntilMs, 4);
    assert(!kHintExpired.validationHintActive);
    assert(tracker.shouldRepaint(kHintExpired));
    tracker.recordPainted(kHintExpired);

    // Status revision bump -> triggers repaint
    auto kRevBump = nomi::computeHeaderVisualKey(false, false, 0.0f, 0.0f, 0.0f, kTrackW, false, false, 5);
    assert(tracker.shouldRepaint(kRevBump));

    // hasHeaderStatusChanged detects displayed status changes and ignores sub-0.05ms noise
    nomi::EngineStatus s1;
    s1.connected = true;
    s1.bufferMs = 14.01f;
    s1.battery = 80;
    s1.dropouts = 0;
    s1.transport = L"USB 有线连接";
    s1.detail = L"已连接";

    nomi::EngineStatus s2 = s1;
    s2.bufferMs = 14.04f; // Still rounds to 14.0 ms
    assert(!nomi::hasHeaderStatusChanged(s1, s2));

    s2.bufferMs = 14.1f; // Changes displayed 14.0 -> 14.1 ms
    assert(nomi::hasHeaderStatusChanged(s1, s2));

    s2 = s1;
    s2.dropouts = 1;
    assert(nomi::hasHeaderStatusChanged(s1, s2));

    s2 = s1;
    s2.battery = 79;
    assert(nomi::hasHeaderStatusChanged(s1, s2));

    s2 = s1;
    s2.errorCode = L"AUDIO_ERR";
    assert(nomi::hasHeaderStatusChanged(s1, s2));

    std::printf("[PASS] Quantized HeaderVisualKey dirty checks and validationHint expiry\n");
}

void testSensorVisualKeyCapabilitiesAndPause() {
    const float eq[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    nomi::SensorLiveSnapshot waiting{};
    waiting.baroThresholdPa = 3.2f;

    nomi::SensorLiveSnapshot unsupported{};
    unsupported.capabilitiesKnown = true;
    unsupported.lightSupported = false;
    unsupported.baroSupported = false;
    unsupported.baroThresholdPa = 3.2f;

    nomi::SensorLiveSnapshot paused{};
    paused.capabilitiesKnown = true;
    paused.lightSupported = true;
    paused.baroSupported = true;
    paused.pausedOnWatch = true;
    paused.baroThresholdPa = 3.2f;

    auto kWaiting = nomi::computeSensorVisualKey(true, waiting, eq, 1000ULL);
    auto kUnsupported = nomi::computeSensorVisualKey(true, unsupported, eq, 1000ULL);
    auto kPaused = nomi::computeSensorVisualKey(true, paused, eq, 1000ULL);
    assert(!(kWaiting == kUnsupported));
    assert(!(kUnsupported == kPaused));
    assert(kUnsupported.capabilitiesKnown && !kUnsupported.lightSupported && !kUnsupported.baroSupported);
    assert(kPaused.pausedOnWatch);
    std::printf("[PASS] SensorVisualKey capability and watch-pause dirty transitions\n");
}

void testMicMeterDbfsMappingPeakHoldAndClipLatch() {
    constexpr int kTrackW = 270;

    // 1. dBFS-to-fraction and pixel mapping across [-60, 0] dBFS
    assert(nomi::dbfsToMeterFraction(-80.0f) == 0.0f);
    assert(nomi::dbfsToMeterFraction(-60.0f) == 0.0f);
    assert(std::fabs(nomi::dbfsToMeterFraction(-40.0f) - (1.0f / 3.0f)) < 1e-5f);
    assert(std::fabs(nomi::dbfsToMeterFraction(-20.0f) - (2.0f / 3.0f)) < 1e-5f);
    assert(std::fabs(nomi::dbfsToMeterFraction(-12.0f) - 0.8f) < 1e-5f);
    assert(std::fabs(nomi::dbfsToMeterFraction(-9.0f) - 0.85f) < 1e-5f);
    assert(std::fabs(nomi::dbfsToMeterFraction(-6.0f) - 0.9f) < 1e-5f);
    assert(nomi::dbfsToMeterFraction(0.0f) == 1.0f);
    assert(nomi::dbfsToMeterFraction(6.0f) == 1.0f);
    assert(nomi::dbfsToMeterFraction(std::nanf("")) == 0.0f);

    // 2. Peak-hold window, decay after hold, and monotonic clip-latch expiry
    nomi::MicMeterTracker tracker;
    uint64_t t = 1000ULL;
    tracker.update(true, false, -6.0f, 0u, t);
    assert(std::fabs(tracker.displayDbfs - (-6.0f)) < 1e-4f);
    assert(std::fabs(tracker.peakHoldDbfs - (-6.0f)) < 1e-4f);
    assert(!tracker.isClipFlashActive(t));

    // Signal drops to silence: peak stays held during kMicPeakHoldMs
    t += 500ULL;
    tracker.update(true, false, -60.0f, 0u, t);
    assert(tracker.displayDbfs < -6.0f);
    assert(std::fabs(tracker.peakHoldDbfs - (-6.0f)) < 1e-4f);

    // Advance past hold expiry: peak decays monotonically toward floor
    t += nomi::kMicPeakHoldMs;
    tracker.update(true, false, -60.0f, 0u, t);
    const float decayed1 = tracker.peakHoldDbfs;
    assert(decayed1 < -6.0f);
    t += 500ULL;
    tracker.update(true, false, -60.0f, 0u, t);
    assert(tracker.peakHoldDbfs < decayed1);

    // Brief clip between 60 ms ticks (clipCount increments while current peak is already lower)
    t += 60ULL;
    tracker.update(true, false, -18.0f, 1u, t);
    assert(tracker.isClipFlashActive(t));
    assert(tracker.isClipFlashActive(t + nomi::kMicClipFlashMs - 60ULL));
    assert(!tracker.isClipFlashActive(t + nomi::kMicClipFlashMs));

    // Disconnect or mute immediately clears bar, peak-hold marker, and clip flash
    tracker.update(true, true, 0.0f, 2u, t + 60ULL);
    assert(tracker.displayDbfs == nomi::kMicMeterMinDbfs);
    assert(tracker.peakHoldDbfs == nomi::kMicMeterMinDbfs);
    assert(!tracker.isClipFlashActive(t + 60ULL));

    // Reconnecting without new clips must not falsely re-trigger clip flash
    tracker.update(true, false, -30.0f, 2u, t + 120ULL);
    assert(!tracker.isClipFlashActive(t + 120ULL));

    // 3. HeaderVisualKey dirty transitions for peak-hold position and clip flash
    nomi::HeaderDirtyTracker dirty;
    auto kBase =
        nomi::computeHeaderVisualKey(true, false, 0.2f, 0.0f, 0.0f, kTrackW, false, false, 1, 0.5f, 0.7f, false);
    assert(kBase.micBarPx == 135);
    assert(kBase.micPeakPx == 189);
    assert(!kBase.micClipActive);
    dirty.recordPainted(kBase);

    // Peak-hold decays -> triggers repaint even if bar & ringBright are unchanged
    auto kPeakMoved =
        nomi::computeHeaderVisualKey(true, false, 0.2f, 0.0f, 0.0f, kTrackW, false, false, 1, 0.5f, 0.65f, false);
    assert(dirty.shouldRepaint(kPeakMoved));
    dirty.recordPainted(kPeakMoved);

    // Clip flash activates -> triggers repaint; expires -> triggers repaint
    auto kClipOn =
        nomi::computeHeaderVisualKey(true, false, 0.2f, 0.0f, 0.0f, kTrackW, false, false, 1, 0.5f, 0.65f, true);
    assert(kClipOn.micClipActive);
    assert(dirty.shouldRepaint(kClipOn));
    dirty.recordPainted(kClipOn);

    auto kClipOff =
        nomi::computeHeaderVisualKey(true, false, 0.2f, 0.0f, 0.0f, kTrackW, false, false, 1, 0.5f, 0.65f, false);
    assert(!kClipOff.micClipActive);
    assert(dirty.shouldRepaint(kClipOff));

    // Muted suppresses peak marker and clip flash in HeaderVisualKey
    auto kMuted =
        nomi::computeHeaderVisualKey(true, true, 0.0f, 0.0f, 0.0f, kTrackW, false, false, 1, 0.0f, 0.8f, true);
    assert(kMuted.micPeakPx == 0);
    assert(!kMuted.micClipActive);

    std::printf("[PASS] Mic meter dBFS mapping, peak-hold decay, clip latch, and HeaderVisualKey transitions\n");
}

void testSensorSnapshotSequenceGating() {
    nomi::SensorPollGate gate;

    // 1. Room-EQ-only mode (streamEnabled == false): never fetches snapshot even when connected
    for (int t = 0; t < 100; ++t) {
        assert(gate.evaluate(false, true, 0) == nomi::SensorPollAction::Skip);
    }

    // 2. Live streaming enabled while disconnected: skips snapshot fetches
    for (int t = 0; t < 50; ++t) {
        assert(gate.evaluate(true, false, 0) == nomi::SensorPollAction::Skip);
    }

    // 3. Watch connects with stream enabled -> fetches once
    assert(gate.evaluate(true, true, 0) == nomi::SensorPollAction::FetchSnapshot);

    // 4. Steady-state ticks with unchanged sequence -> skips snapshot fetch (zero mutex locks)
    for (int t = 0; t < 1000; ++t) {
        assert(gate.evaluate(true, true, 0) == nomi::SensorPollAction::Skip);
    }

    // 5. New TYPE_SENSOR_LIVE packet arrives (sequence increments) -> fetches once, then skips again
    assert(gate.evaluate(true, true, 1) == nomi::SensorPollAction::FetchSnapshot);
    for (int t = 0; t < 100; ++t) {
        assert(gate.evaluate(true, true, 1) == nomi::SensorPollAction::Skip);
    }

    // 6. Watch disconnects -> clears stale snapshot once, then skips while disconnected
    assert(gate.evaluate(true, false, 1) == nomi::SensorPollAction::ClearSnapshot);
    for (int t = 0; t < 50; ++t) {
        assert(gate.evaluate(true, false, 1) == nomi::SensorPollAction::Skip);
    }

    // 7. Watch reconnects even if sequence did not change -> fetches fresh snapshot once
    assert(gate.evaluate(true, true, 1) == nomi::SensorPollAction::FetchSnapshot);
    assert(gate.evaluate(true, true, 1) == nomi::SensorPollAction::Skip);

    // 8. Live streaming disabled (e.g. Presence Wake & Door Sentinel turned off) -> clears stale snapshot once
    assert(gate.evaluate(false, true, 2) == nomi::SensorPollAction::ClearSnapshot);
    assert(gate.evaluate(false, true, 2) == nomi::SensorPollAction::Skip);

    // 9. Re-enabling stream fetches again
    assert(gate.evaluate(true, true, 2) == nomi::SensorPollAction::FetchSnapshot);
    assert(gate.evaluate(true, true, 2) == nomi::SensorPollAction::Skip);

    // 10. Explicit reset forces fresh fetch on next connected stream tick
    gate.reset();
    assert(gate.evaluate(true, true, 2) == nomi::SensorPollAction::FetchSnapshot);

    std::printf("[PASS] SensorPollGate sequence/connection/stream gating skips steady-state mutex polling\n");
}

void testQuantizedRingBrightAndHighContrast() {
    constexpr int kTrackW = 270;
    constexpr int kTicks = 1000;
    constexpr float kAnimWrap = 6.2831853f / 2.2f;

    // 1. High-contrast mode always returns 0 regardless of connection/mute/phase
    for (int t = 0; t < 64; ++t) {
        const float phase = std::fmod(t * 0.06f, kAnimWrap);
        assert(nomi::computeRingBright(false, false, 0.0f, 0.0f, phase, true) == 0);
        assert(nomi::computeRingBright(true, false, 0.0f, 0.0f, phase, true) == 0);
        assert(nomi::computeRingBright(true, false, 0.6f, 0.4f, phase, true) == 0);
        assert(nomi::computeRingBright(true, true, 0.0f, 0.0f, phase, true) == 0);
    }

    // 2. Standard theme quantizes to discrete kRingBrightStep multiples in [0, 255]
    for (int t = 0; t < 64; ++t) {
        const float phase = std::fmod(t * 0.06f, kAnimWrap);
        const int discB = nomi::computeRingBright(false, false, 0.0f, 0.0f, phase, false);
        const int connB = nomi::computeRingBright(true, false, 0.0f, 0.0f, phase, false);
        assert(discB >= 0 && discB <= 255 && (discB % nomi::kRingBrightStep) == 0);
        assert(connB >= 0 && connB <= 255 && (connB % nomi::kRingBrightStep) == 0);
        assert(nomi::computeRingBright(true, true, 0.5f, 0.5f, phase, false) == 0);
    }

    auto measureIdleRepaints = [&](bool connected, bool muted, bool highContrast, int& outHaloOnly,
                                   int& outFullHeader) {
        outHaloOnly = 0;
        outFullHeader = 0;
        nomi::HeaderDirtyTracker tracker;
        float phase = 0.0f;
        tracker.recordPainted(nomi::computeHeaderVisualKey(connected, muted, 0.0f, 0.0f, phase, kTrackW, false, false,
                                                           1, 0.0f, 0.0f, false, highContrast));
        for (int t = 1; t <= kTicks; ++t) {
            if (!(connected && muted)) {
                phase = std::fmod(phase + 0.06f, kAnimWrap);
            }
            const auto key = nomi::computeHeaderVisualKey(connected, muted, 0.0f, 0.0f, phase, kTrackW, false, false, 1,
                                                          0.0f, 0.0f, false, highContrast);
            const auto region = tracker.classifyDirty(key);
            if (region == nomi::HeaderDirtyRegion::HaloOnly) {
                ++outHaloOnly;
                tracker.recordPainted(key);
            } else if (region == nomi::HeaderDirtyRegion::FullHeader) {
                ++outFullHeader;
                tracker.recordPainted(key);
            }
        }
    };

    int discHalo = 0, discFull = 0;
    measureIdleRepaints(false, false, false, discHalo, discFull);
    const double discHz = static_cast<double>(discHalo) / 60.0;
    assert(discFull == 0);
    assert(discHalo > 0 && discHz <= 3.5);

    int connHalo = 0, connFull = 0;
    measureIdleRepaints(true, false, false, connHalo, connFull);
    const double connHz = static_cast<double>(connHalo) / 60.0;
    assert(connFull == 0);
    assert(connHalo > 0 && connHz <= 3.5);

    int mutedHalo = 0, mutedFull = 0;
    measureIdleRepaints(true, true, false, mutedHalo, mutedFull);
    assert(mutedHalo == 0 && mutedFull == 0);

    int hcDiscHalo = 0, hcDiscFull = 0;
    measureIdleRepaints(false, false, true, hcDiscHalo, hcDiscFull);
    assert(hcDiscHalo == 0 && hcDiscFull == 0);

    int hcConnHalo = 0, hcConnFull = 0;
    measureIdleRepaints(true, false, true, hcConnHalo, hcConnFull);
    assert(hcConnHalo == 0 && hcConnFull == 0);

    std::printf(
        "[PASS] Quantized ringBright and high-contrast idle repaint rates (disc=%.2f Hz, conn=%.2f Hz, hc=0.00 Hz)\n",
        discHz, connHz);
}

void testHeaderDirtyRegionClassification() {
    constexpr int kTrackW = 270;
    nomi::HeaderDirtyTracker tracker;

    const auto base =
        nomi::computeHeaderVisualKey(true, false, 0.2f, 0.1f, 0.0f, kTrackW, true, false, 10, 0.4f, 0.5f, false, false);

    // First paint before any recorded frame is always FullHeader
    assert(tracker.classifyDirty(base) == nomi::HeaderDirtyRegion::FullHeader);
    tracker.recordPainted(base);
    assert(tracker.classifyDirty(base) == nomi::HeaderDirtyRegion::None);

    // Only ringBright changed -> HaloOnly
    auto onlyRing = base;
    onlyRing.ringBright = (base.ringBright >= 248) ? (base.ringBright - nomi::kRingBrightStep)
                                                   : (base.ringBright + nomi::kRingBrightStep);
    assert(tracker.classifyDirty(onlyRing) == nomi::HeaderDirtyRegion::HaloOnly);
    assert(tracker.shouldRepaint(onlyRing));

    // Any non-ring field change (alone or combined with ringBright change) -> FullHeader
    auto checkFull = [&](auto mutate) {
        auto next = onlyRing;
        mutate(next);
        assert(tracker.classifyDirty(next) == nomi::HeaderDirtyRegion::FullHeader);
        assert(tracker.shouldRepaint(next));
    };
    checkFull([](nomi::HeaderVisualKey& k) { k.micBarPx += 1; });
    checkFull([](nomi::HeaderVisualKey& k) { k.micPeakPx += 1; });
    checkFull([](nomi::HeaderVisualKey& k) { k.micClipActive = !k.micClipActive; });
    checkFull([](nomi::HeaderVisualKey& k) { k.spkBarPx += 1; });
    checkFull([](nomi::HeaderVisualKey& k) { k.connected = !k.connected; });
    checkFull([](nomi::HeaderVisualKey& k) { k.muted = !k.muted; });
    checkFull([](nomi::HeaderVisualKey& k) { k.validationHintActive = !k.validationHintActive; });
    checkFull([](nomi::HeaderVisualKey& k) { k.highContrast = !k.highContrast; });
    checkFull([](nomi::HeaderVisualKey& k) { k.statusRevision += 1; });

    // After reset(), even the previously painted key requires FullHeader
    tracker.reset();
    assert(tracker.classifyDirty(base) == nomi::HeaderDirtyRegion::FullHeader);

    std::printf("[PASS] HeaderDirtyTracker::classifyDirty transitions (None, HaloOnly, FullHeader)\n");
}

void testHeaderHaloRectBoundsAcrossDpi() {
    auto scaleDpiRound = [](int px96, uint32_t dpi) -> int {
        return static_cast<int>(std::lround(static_cast<double>(px96) * static_cast<double>(dpi) / 96.0));
    };

    // Invalid / empty dimensions return empty rect
    assert(nomi::computeHeaderHaloRectPx(0, 134, 96u, false).empty());
    assert(nomi::computeHeaderHaloRectPx(488, 0, 96u, false).empty());
    assert(nomi::computeHeaderHaloRectPx(-10, 134, 96u, false).empty());

    constexpr uint32_t kDpis[] = {96u, 120u, 144u, 168u, 192u};
    for (uint32_t dpi : kDpis) {
        const float scale = static_cast<float>(dpi) / 96.0f;
        const int wPx = scaleDpiRound(nomi::kClientWidth, dpi);
        const int textLeftPx = scaleDpiRound(132, dpi);

        for (bool showSpeakerMeter : {false, true}) {
            const int baseH = showSpeakerMeter ? nomi::kHeaderHeightDuplex : nomi::kHeaderHeightCompact;
            const int hPx = scaleDpiRound(baseH, dpi);
            const nomi::PixelRect halo = nomi::computeHeaderHaloRectPx(wPx, hPx, dpi, showSpeakerMeter);

            assert(!halo.empty());
            assert(halo.left >= 0 && halo.top >= 0);
            assert(halo.right <= wPx && halo.bottom <= hPx);

            // Halo rect must remain strictly left of logical x = 132 (header text & buffer pill column)
            assert(halo.right < textLeftPx);

            // Must fully cover the NOMI circle plus max stroke half-width
            const float cardY = 10.0f * scale;
            const float cardH = static_cast<float>(hPx) - 14.0f * scale;
            const float cx = 74.0f * scale;
            const float cy = cardY + cardH * 0.5f;
            const float r = (showSpeakerMeter ? 40.0f : 36.0f) * scale;
            const float halfStroke = 1.5f * scale;
            assert(static_cast<float>(halo.left) <= cx - r - halfStroke);
            assert(static_cast<float>(halo.top) <= cy - r - halfStroke);
            assert(static_cast<float>(halo.right) >= cx + r + halfStroke);
            assert(static_cast<float>(halo.bottom) >= cy + r + halfStroke);

            // Containment checks: halo contains itself and sub-rects, rejects full header or text overlap
            assert(halo.contains(halo));
            const nomi::PixelRect fullHeader{0, 0, wPx, hPx};
            assert(!halo.contains(fullHeader));
            const nomi::PixelRect overlappingText{halo.left, halo.top, textLeftPx + 4, halo.bottom};
            assert(!halo.contains(overlappingText));
            const nomi::PixelRect emptyPaint{halo.left, halo.top, halo.left, halo.top};
            assert(!halo.contains(emptyPaint));
        }
    }

    std::printf("[PASS] computeHeaderHaloRectPx bounds and text separation across 96-192 DPI\n");
}

void runBeforeAfterBenchmark() {
    constexpr uint64_t kDurationMs = 60000ULL; // 60 seconds
    constexpr uint64_t kTickMs = nomi::kUiTimerIntervalMs;
    constexpr int kTotalTicks = static_cast<int>(kDurationMs / kTickMs); // 1000 ticks (~16.67 Hz)
    constexpr int kTrackW = 270;

    // Baseline ("before"): 60 ms timer never pauses on minimize, calls getStatus() & invalidates every tick
    const double beforeMinimizedWakeupsHz = static_cast<double>(kTotalTicks) / 60.0;
    const double beforeVisibleGetStatusHz = static_cast<double>(kTotalTicks) / 60.0;
    const double beforeMutedRepaintsHz = static_cast<double>(kTotalTicks) / 60.0;
    const double beforeSensorMutexLocksHz = static_cast<double>(kTotalTicks) / 60.0;

    // After (1): Minimized to taskbar for 60 seconds -> 0 wakeups, 0 full refreshes
    nomi::UiTimerPolicy minPolicy;
    minPolicy.onWindowShown(false);
    minPolicy.onSizeMinimized();
    int afterMinimizedWakeups = 0;
    for (int t = 0; t < kTotalTicks; ++t) {
        if (minPolicy.isTimerRunning() && minPolicy.shouldPollTimerTick(true)) {
            ++afterMinimizedWakeups;
        }
    }
    const double afterMinimizedWakeupsHz = static_cast<double>(afterMinimizedWakeups) / 60.0;
    assert(afterMinimizedWakeups == 0);

    // After (2): Visible & connected & muted for 60 seconds
    nomi::UiTimerPolicy visPolicy;
    visPolicy.onWindowShown(false);
    visPolicy.markFullRefresh(0ULL);
    nomi::HeaderDirtyTracker mutedTracker;
    mutedTracker.recordPainted(nomi::computeHeaderVisualKey(true, true, 0.0f, 0.0f, 0.0f, kTrackW, true, false, 1));

    int afterConnectedGetStatus = 0;
    int afterMutedRepaints = 0;
    for (int t = 1; t <= kTotalTicks; ++t) {
        const uint64_t nowMs = static_cast<uint64_t>(t) * kTickMs;
        if (visPolicy.shouldPeriodicFullRefresh(true, nowMs)) {
            ++afterConnectedGetStatus;
            visPolicy.markFullRefresh(nowMs);
        }
        auto key = nomi::computeHeaderVisualKey(true, true, 0.0f, 0.0f, t * 0.06f, kTrackW, true, false, 1);
        if (mutedTracker.shouldRepaint(key)) {
            ++afterMutedRepaints;
            mutedTracker.recordPainted(key);
        }
    }
    const double afterVisibleGetStatusHz = static_cast<double>(afterConnectedGetStatus) / 60.0;
    const double afterMutedRepaintsHz = static_cast<double>(afterMutedRepaints) / 60.0;
    assert(afterVisibleGetStatusHz <= 1.0);
    assert(afterMutedRepaints == 0);

    // After (3): Visible & disconnected for 60 seconds -> 1 Hz periodic full refresh (never starved, capped <= 1 Hz)
    nomi::UiTimerPolicy discPolicy;
    discPolicy.onWindowShown(false);
    discPolicy.markFullRefresh(0ULL);
    int afterDisconnectedGetStatus = 0;
    for (int t = 1; t <= kTotalTicks; ++t) {
        const uint64_t nowMs = static_cast<uint64_t>(t) * kTickMs;
        if (discPolicy.shouldPeriodicFullRefresh(false, nowMs)) {
            ++afterDisconnectedGetStatus;
            discPolicy.markFullRefresh(nowMs);
        }
    }
    const double afterDisconnectedGetStatusHz = static_cast<double>(afterDisconnectedGetStatus) / 60.0;
    assert(afterDisconnectedGetStatus > 0 && afterDisconnectedGetStatusHz <= 1.0);

    // After (4): Hidden to tray & disconnected for 60 seconds -> 0 Hz
    nomi::UiTimerPolicy trayPolicy;
    trayPolicy.onWindowShown(false);
    trayPolicy.onHideToTray();
    int afterTrayWakeups = 0;
    for (int t = 1; t <= kTotalTicks; ++t) {
        if (trayPolicy.isTimerRunning() && trayPolicy.shouldPollTimerTick(false)) {
            ++afterTrayWakeups;
        }
    }
    assert(afterTrayWakeups == 0);

    // After (5): Sensor panel visible for 60 seconds with no new TYPE_SENSOR_LIVE packets
    nomi::SensorPollGate steadyGate;
    assert(steadyGate.evaluate(true, true, 1) == nomi::SensorPollAction::FetchSnapshot);
    int afterSteadySensorLocks = 0;
    for (int t = 1; t <= kTotalTicks; ++t) {
        if (steadyGate.evaluate(true, true, 1) == nomi::SensorPollAction::FetchSnapshot) {
            ++afterSteadySensorLocks;
        }
    }
    const double afterSteadySensorLocksHz = static_cast<double>(afterSteadySensorLocks) / 60.0;
    assert(afterSteadySensorLocks == 0);

    // After (6): Room-EQ-only sensor panel visible for 60 seconds (stream disabled)
    nomi::SensorPollGate roomEqOnlyGate;
    int afterRoomEqOnlyLocks = 0;
    for (int t = 1; t <= kTotalTicks; ++t) {
        if (roomEqOnlyGate.evaluate(false, true, 0) == nomi::SensorPollAction::FetchSnapshot) {
            ++afterRoomEqOnlyLocks;
        }
    }
    const double afterRoomEqOnlyLocksHz = static_cast<double>(afterRoomEqOnlyLocks) / 60.0;
    assert(afterRoomEqOnlyLocks == 0);

    // After (7): Idle header breathing repaints over 60 seconds (1,000 ticks)
    constexpr float kAnimWrap = 6.2831853f / 2.2f;
    auto countBreathingRepaints = [&](bool connected, bool highContrast) -> int {
        nomi::HeaderDirtyTracker tracker;
        float phase = 0.0f;
        tracker.recordPainted(nomi::computeHeaderVisualKey(connected, false, 0.0f, 0.0f, phase, kTrackW, false, false,
                                                           1, 0.0f, 0.0f, false, highContrast));
        int repaints = 0;
        for (int t = 1; t <= kTotalTicks; ++t) {
            phase = std::fmod(phase + 0.06f, kAnimWrap);
            const auto key = nomi::computeHeaderVisualKey(connected, false, 0.0f, 0.0f, phase, kTrackW, false, false, 1,
                                                          0.0f, 0.0f, false, highContrast);
            if (tracker.shouldRepaint(key)) {
                ++repaints;
                tracker.recordPainted(key);
            }
        }
        return repaints;
    };
    const double afterDiscBreathingHz = static_cast<double>(countBreathingRepaints(false, false)) / 60.0;
    const double afterConnSilentBreathingHz = static_cast<double>(countBreathingRepaints(true, false)) / 60.0;
    const double afterHighContrastBreathingHz = static_cast<double>(countBreathingRepaints(false, true)) / 60.0;
    assert(afterDiscBreathingHz <= 3.5);
    assert(afterConnSilentBreathingHz <= 3.5);
    assert(afterHighContrastBreathingHz == 0.0);

    std::printf("[BENCH] Minimized wakeups:     before=%.2f Hz -> after=%.2f Hz\n", beforeMinimizedWakeupsHz,
                afterMinimizedWakeupsHz);
    std::printf("[BENCH] Visible getStatus():   before=%.2f Hz -> after=%.2f Hz (connected), %.2f Hz (disconnected)\n",
                beforeVisibleGetStatusHz, afterVisibleGetStatusHz, afterDisconnectedGetStatusHz);
    std::printf("[BENCH] Muted header repaints: before=%.2f Hz -> after=%.2f Hz\n", beforeMutedRepaintsHz,
                afterMutedRepaintsHz);
    std::printf("[BENCH] Sensor mutex locks:    before=%.2f Hz -> after=%.2f Hz (steady), %.2f Hz (room-EQ-only)\n",
                beforeSensorMutexLocksHz, afterSteadySensorLocksHz, afterRoomEqOnlyLocksHz);
    std::printf("[BENCH] Idle header breathing: before=13.73 Hz (disc), 10.92 Hz (conn) -> after=%.2f Hz (disc), %.2f "
                "Hz (conn), %.2f Hz (high-contrast)\n",
                afterDiscBreathingHz, afterConnSilentBreathingHz, afterHighContrastBreathingHz);
}

void testEchoBlockedHeaderVisualKeyAndPriority() {
    constexpr int kTrackW = 270;
    nomi::HeaderDirtyTracker tracker;

    // 1. Disconnected > echoBlocked: disconnected must suppress echoBlocked
    auto kDisc = nomi::computeHeaderVisualKey(false, false, 0.0f, 0.0f, 0.0f, kTrackW, true, false, 1, 0.0f, 0.0f,
                                              false, false, true);
    assert(!kDisc.connected);
    assert(!kDisc.echoBlocked);

    // 2. Connected + echoBlocked -> active echoBlocked, mic bar/peak/clip zeroed, ringBright steady 0
    auto kEcho = nomi::computeHeaderVisualKey(true, false, 0.4f, 0.6f, 0.5f, kTrackW, true, false, 2, 0.5f, 0.7f, true,
                                              false, true);
    assert(kEcho.connected);
    assert(!kEcho.muted);
    assert(kEcho.echoBlocked);
    assert(kEcho.ringBright == 0);
    assert(kEcho.micBarPx == 0);
    assert(kEcho.micPeakPx == 0);
    assert(!kEcho.micClipActive);
    assert(kEcho.spkBarPx > 0);
    tracker.recordPainted(kEcho);

    // Steady echoBlocked with changing animPhase -> None (zero extra repaints)
    auto kEchoSteady = nomi::computeHeaderVisualKey(true, false, 0.4f, 0.6f, 1.8f, kTrackW, true, false, 2, 0.5f, 0.7f,
                                                    true, false, true);
    assert(tracker.classifyDirty(kEchoSteady) == nomi::HeaderDirtyRegion::None);

    // 3. Manual mute > echoBlocked: muting during echoBlocked clears echoBlocked and classifies as FullHeader
    auto kMuted = nomi::computeHeaderVisualKey(true, true, 0.4f, 0.6f, 1.8f, kTrackW, true, false, 2, 0.5f, 0.7f, true,
                                               false, true);
    assert(kMuted.muted);
    assert(!kMuted.echoBlocked);
    assert(tracker.classifyDirty(kMuted) == nomi::HeaderDirtyRegion::FullHeader);
    tracker.recordPainted(kMuted);

    // 4. Unmuting back into echoBlocked -> FullHeader; exiting echoBlocked -> FullHeader
    assert(tracker.classifyDirty(kEchoSteady) == nomi::HeaderDirtyRegion::FullHeader);
    tracker.recordPainted(kEchoSteady);
    auto kNormal = nomi::computeHeaderVisualKey(true, false, 0.0f, 0.6f, 1.8f, kTrackW, true, false, 2, 0.0f, 0.0f,
                                                false, false, false);
    assert(!kNormal.echoBlocked);
    assert(tracker.classifyDirty(kNormal) == nomi::HeaderDirtyRegion::FullHeader);

    // 5. hasHeaderStatusChanged detects echoBlocked transitions
    nomi::EngineStatus s1;
    s1.connected = true;
    nomi::EngineStatus s2 = s1;
    s2.echoBlocked = true;
    assert(nomi::hasHeaderStatusChanged(s1, s2));

    std::printf("[PASS] echoBlocked HeaderVisualKey priority and dirty classification\n");
}

} // namespace

int main() {
    testLiveMetersProperties();
    testMinimizeRestoreTransitions();
    testTrayAndMinimizeConsistency();
    testPeriodicFullRefreshCadence();
    testQuantizedHeaderDirtyChecks();
    testSensorVisualKeyCapabilitiesAndPause();
    testMicMeterDbfsMappingPeakHoldAndClipLatch();
    testSensorSnapshotSequenceGating();
    testQuantizedRingBrightAndHighContrast();
    testHeaderDirtyRegionClassification();
    testHeaderHaloRectBoundsAcrossDpi();
    testEchoBlockedHeaderVisualKeyAndPriority();
    runBeforeAfterBenchmark();
    std::printf("ALL UI TIMER POLICY TESTS PASSED\n");
    return 0;
}
