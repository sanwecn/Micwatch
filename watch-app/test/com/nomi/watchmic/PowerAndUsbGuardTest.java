package com.nomi.watchmic;

import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothServerSocket;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit tests verifying:
 * 1. USB auto-switch gating (only allowed when activeMode == Mode.NONE and no recovery overlay).
 * 2. Keep-screen-on creation policy (USB dock or explicit user opt-in, never mutated at runtime).
 * 3. Saved preference parsing & micGain clamping (PREF_LAST_MODE, PREF_MIC_GAIN).
 * 4. Mute preservation across active mode transitions and reset on fresh start from Mode.NONE.
 * 5. Bounded WakeLock acquisition, renewal in BT accept(1000) loop, BT idle auto-stop, and
 *    guaranteed lock + foreground cleanup on early worker exits.
 * 6. Disconnected Wi-Fi gating (no AudioRecord, no DSP, no WifiLock), exponential discovery backoff,
 *    and automatic idle session timeout passing stoppedMode to onSessionStopped(Mode).
 */
public class PowerAndUsbGuardTest {

    public static void main(String[] args) throws Exception {
        testUsbAutoSwitchOnlyWhenIdle();
        testWifiPairingPromptPolicy();
        testResumeFaceAnimationPolicy();
        testKeepScreenOnOnCreatePolicy();
        testKeepScreenOnReconciliationPolicy();
        testServiceReattachmentPrecedencePolicy();
        testOnDestroyServiceTeardownPolicy();
        testSavedPreferencesAndMicGainClamping();
        testDiscoveryBackoffProgression();
        testMutePreservedAcrossActiveModeSwitchAndResetFromNone();
        testBluetoothBoundedAcceptRenewsWakeLockAndTimesOut();
        testWifiInitErrorReleasesLocksAndDispatchesError();
        testWifiDisconnectedGatesAudioAndWifiLockAndBacksOffAndTimesOut();
        testWifiPeerSnapshotLockFreeFastPathAndLifecycle();
        testAsyncWakeLockRenewalDoesNotBlockWifiAudioLoops();
        testStaleSessionAndDestroyGuardAsyncWakeLockRenewal();
        System.out.println("PowerAndUsbGuardTest: ALL TESTS PASSED");
    }

    private static void testUsbAutoSwitchOnlyWhenIdle() {
        TestSupport.assertTrue("USB auto-switch must be allowed when idle (Mode.NONE)",
                WatchPolicy.shouldAutoEnterUsb(Mode.NONE));
        TestSupport.assertTrue("USB auto-switch must be allowed when idle and suppressAutoUsb=false",
                WatchPolicy.shouldAutoEnterUsb(Mode.NONE, false, false));
        TestSupport.assertTrue("USB auto-switch must be blocked when suppressAutoUsb=true",
                !WatchPolicy.shouldAutoEnterUsb(Mode.NONE, false, true));
        TestSupport.assertTrue("USB auto-switch must be blocked while RecoveryOverlayView is visible",
                !WatchPolicy.shouldAutoEnterUsb(Mode.NONE, true, false));
        TestSupport.assertTrue("USB auto-switch must be blocked while RecoveryOverlayView is visible and suppressed",
                !WatchPolicy.shouldAutoEnterUsb(Mode.NONE, true, true));
        TestSupport.assertTrue("USB auto-switch must be blocked while RecoveryOverlayView is visible",
                !WatchPolicy.shouldAutoEnterUsb(Mode.NONE, true));
        TestSupport.assertTrue("USB auto-switch must be blocked during Mode.WIFI",
                !WatchPolicy.shouldAutoEnterUsb(Mode.WIFI));
        TestSupport.assertTrue("USB auto-switch must be blocked during Mode.WIFI even with suppressAutoUsb=false",
                !WatchPolicy.shouldAutoEnterUsb(Mode.WIFI, false, false));
        TestSupport.assertTrue("USB auto-switch must be blocked during Mode.WIFI_MIC",
                !WatchPolicy.shouldAutoEnterUsb(Mode.WIFI_MIC));
        TestSupport.assertTrue("USB auto-switch must be blocked during Mode.BLUETOOTH",
                !WatchPolicy.shouldAutoEnterUsb(Mode.BLUETOOTH));
        TestSupport.assertTrue("USB auto-switch must not re-enter when already in Mode.USB",
                !WatchPolicy.shouldAutoEnterUsb(Mode.USB));
        System.out.println("PASS testUsbAutoSwitchOnlyWhenIdle");
    }

    private static void testWifiPairingPromptPolicy() {
        TestSupport.assertTrue("Unpaired Mode.WIFI must prompt pairing keypad",
                WatchPolicy.shouldPromptWifiPairing(Mode.WIFI, false));
        TestSupport.assertTrue("Unpaired Mode.WIFI_MIC must prompt pairing keypad",
                WatchPolicy.shouldPromptWifiPairing(Mode.WIFI_MIC, false));
        TestSupport.assertTrue("Paired Mode.WIFI must not prompt pairing keypad",
                !WatchPolicy.shouldPromptWifiPairing(Mode.WIFI, true));
        TestSupport.assertTrue("Paired Mode.WIFI_MIC must not prompt pairing keypad",
                !WatchPolicy.shouldPromptWifiPairing(Mode.WIFI_MIC, true));
        TestSupport.assertTrue("Mode.USB must not prompt Wi-Fi pairing keypad",
                !WatchPolicy.shouldPromptWifiPairing(Mode.USB, false));
        TestSupport.assertTrue("Mode.BLUETOOTH must not prompt Wi-Fi pairing keypad",
                !WatchPolicy.shouldPromptWifiPairing(Mode.BLUETOOTH, false));
        TestSupport.assertTrue("Mode.NONE must not prompt Wi-Fi pairing keypad",
                !WatchPolicy.shouldPromptWifiPairing(Mode.NONE, false));
        TestSupport.assertTrue("Mode.WIFI must defer start while wifiPskReady is false",
                WatchPolicy.shouldDeferWifiModeStart(Mode.WIFI, false));
        TestSupport.assertTrue("Mode.WIFI_MIC must defer start while wifiPskReady is false",
                WatchPolicy.shouldDeferWifiModeStart(Mode.WIFI_MIC, false));
        TestSupport.assertTrue("Mode.WIFI must not defer start once wifiPskReady is true",
                !WatchPolicy.shouldDeferWifiModeStart(Mode.WIFI, true));
        TestSupport.assertTrue("Mode.WIFI_MIC must not defer start once wifiPskReady is true",
                !WatchPolicy.shouldDeferWifiModeStart(Mode.WIFI_MIC, true));
        TestSupport.assertTrue("Mode.USB must never defer start while wifiPskReady is false",
                !WatchPolicy.shouldDeferWifiModeStart(Mode.USB, false));
        TestSupport.assertTrue("Mode.BLUETOOTH must never defer start while wifiPskReady is false",
                !WatchPolicy.shouldDeferWifiModeStart(Mode.BLUETOOTH, false));
        TestSupport.assertTrue("Mode.NONE must never defer start while wifiPskReady is false",
                !WatchPolicy.shouldDeferWifiModeStart(Mode.NONE, false));
        System.out.println("PASS testWifiPairingPromptPolicy");
    }

    private static void testResumeFaceAnimationPolicy() {
        TestSupport.assertTrue("Face animation must not resume when activeMode is null",
                !WatchPolicy.shouldResumeFaceAnimation(null, false));
        TestSupport.assertTrue("Face animation must not resume when activeMode is Mode.NONE",
                !WatchPolicy.shouldResumeFaceAnimation(Mode.NONE, false));
        TestSupport.assertTrue("Face animation must not resume while RecoveryOverlayView is visible",
                !WatchPolicy.shouldResumeFaceAnimation(Mode.WIFI, true));
        TestSupport.assertTrue("Face animation must not resume in USB mode while RecoveryOverlayView is visible",
                !WatchPolicy.shouldResumeFaceAnimation(Mode.USB, true));
        TestSupport.assertTrue("Face animation must resume in USB mode when recovery overlay is hidden",
                WatchPolicy.shouldResumeFaceAnimation(Mode.USB, false));
        TestSupport.assertTrue("Face animation must resume in WIFI mode when recovery overlay is hidden",
                WatchPolicy.shouldResumeFaceAnimation(Mode.WIFI, false));
        TestSupport.assertTrue("Face animation must resume in WIFI_MIC mode when recovery overlay is hidden",
                WatchPolicy.shouldResumeFaceAnimation(Mode.WIFI_MIC, false));
        TestSupport.assertTrue("Face animation must resume in BLUETOOTH mode when recovery overlay is hidden",
                WatchPolicy.shouldResumeFaceAnimation(Mode.BLUETOOTH, false));
        System.out.println("PASS testResumeFaceAnimationPolicy");
    }

    private static void testKeepScreenOnOnCreatePolicy() {
        TestSupport.assertTrue("Wireless startup with pref=false must NOT keep screen on",
                !WatchPolicy.shouldKeepScreenOnOnCreate(false, false));
        TestSupport.assertTrue("USB dock startup with pref=false MUST keep screen on",
                WatchPolicy.shouldKeepScreenOnOnCreate(true, false));
        TestSupport.assertTrue("Wireless startup with pref=true MUST keep screen on",
                WatchPolicy.shouldKeepScreenOnOnCreate(false, true));
        TestSupport.assertTrue("USB dock startup with pref=true MUST keep screen on",
                WatchPolicy.shouldKeepScreenOnOnCreate(true, true));
        System.out.println("PASS testKeepScreenOnOnCreatePolicy");
    }

    private static void testKeepScreenOnReconciliationPolicy() {
        // Docking after wireless launch with pref=false must recreate to apply FLAG_KEEP_SCREEN_ON
        TestSupport.assertTrue("Docking with applied=false and pref=false must trigger recreate",
                WatchPolicy.shouldRecreateForKeepScreenOn(false, true, false));
        // Undocking after USB launch with pref=false must recreate to clear FLAG_KEEP_SCREEN_ON
        TestSupport.assertTrue("Undocking with applied=true and pref=false must trigger recreate",
                WatchPolicy.shouldRecreateForKeepScreenOn(true, false, false));
        // Steady states must not recreate
        TestSupport.assertTrue("Staying on battery with applied=false and pref=false must not recreate",
                !WatchPolicy.shouldRecreateForKeepScreenOn(false, false, false));
        TestSupport.assertTrue("Staying docked with applied=true and pref=false must not recreate",
                !WatchPolicy.shouldRecreateForKeepScreenOn(true, true, false));
        TestSupport.assertTrue("Undocking with applied=true and pref=true must not recreate",
                !WatchPolicy.shouldRecreateForKeepScreenOn(true, false, true));
        TestSupport.assertTrue("Docking with applied=true and pref=true must not recreate",
                !WatchPolicy.shouldRecreateForKeepScreenOn(true, true, true));
        // Manual pref toggles on battery vs dock
        TestSupport.assertTrue("Enabling pref on battery with applied=false must trigger recreate",
                WatchPolicy.shouldRecreateForKeepScreenOn(false, false, true));
        TestSupport.assertTrue("Disabling pref while docked with applied=true must not recreate",
                !WatchPolicy.shouldRecreateForKeepScreenOn(true, true, false));
        System.out.println("PASS testKeepScreenOnReconciliationPolicy");
    }

    private static void testServiceReattachmentPrecedencePolicy() {
        // Reopening Activity after background reclamation while service is streaming -> re-attach without restart
        TestSupport.assertTrue("Running service with idle Activity must re-attach",
                WatchPolicy.resolveServiceAttachAction(Mode.WIFI, Mode.NONE)
                        == WatchPolicy.ServiceAttachAction.REATTACH_RUNNING);
        TestSupport.assertTrue("Running service mode must be resolved when Activity is idle",
                WatchPolicy.resolveModeOnServiceConnected(Mode.WIFI, Mode.NONE) == Mode.WIFI);

        // Activity recreated during active session with saved activeMode matching service -> re-attach without restart
        TestSupport.assertTrue("Running service matching saved Activity mode must re-attach",
                WatchPolicy.resolveServiceAttachAction(Mode.USB, Mode.USB)
                        == WatchPolicy.ServiceAttachAction.REATTACH_RUNNING);
        TestSupport.assertTrue("Matching running service mode must be resolved",
                WatchPolicy.resolveModeOnServiceConnected(Mode.USB, Mode.USB) == Mode.USB);

        // Running service takes precedence over a different Activity-local mode
        TestSupport.assertTrue("Running service must take precedence over Activity mode",
                WatchPolicy.resolveServiceAttachAction(Mode.BLUETOOTH, Mode.WIFI)
                        == WatchPolicy.ServiceAttachAction.REATTACH_RUNNING);
        TestSupport.assertTrue("Running service mode must win when modes differ",
                WatchPolicy.resolveModeOnServiceConnected(Mode.BLUETOOTH, Mode.WIFI) == Mode.BLUETOOTH);

        // Idle service with requested Activity mode -> start requested mode
        TestSupport.assertTrue("Idle service with active Activity mode must start requested mode",
                WatchPolicy.resolveServiceAttachAction(Mode.NONE, Mode.WIFI_MIC)
                        == WatchPolicy.ServiceAttachAction.START_REQUESTED);
        TestSupport.assertTrue("Null service mode with active Activity mode must start requested mode",
                WatchPolicy.resolveServiceAttachAction(null, Mode.WIFI_MIC)
                        == WatchPolicy.ServiceAttachAction.START_REQUESTED);
        TestSupport.assertTrue("Activity mode must be resolved when service is idle",
                WatchPolicy.resolveModeOnServiceConnected(Mode.NONE, Mode.WIFI_MIC) == Mode.WIFI_MIC);

        // Both idle -> NONE
        TestSupport.assertTrue("Idle service and idle Activity must resolve to NONE action",
                WatchPolicy.resolveServiceAttachAction(Mode.NONE, Mode.NONE)
                        == WatchPolicy.ServiceAttachAction.NONE);
        TestSupport.assertTrue("Null service and null Activity must resolve to NONE action",
                WatchPolicy.resolveServiceAttachAction(null, null)
                        == WatchPolicy.ServiceAttachAction.NONE);
        TestSupport.assertTrue("Idle service and idle Activity must resolve to Mode.NONE",
                WatchPolicy.resolveModeOnServiceConnected(Mode.NONE, Mode.NONE) == Mode.NONE);
        System.out.println("PASS testServiceReattachmentPrecedencePolicy");
    }

    private static void testOnDestroyServiceTeardownPolicy() {
        // Explicit close while idle -> stopService allowed
        TestSupport.assertTrue("Explicit finish while idle must stop service",
                WatchPolicy.shouldStopServiceOnDestroy(true, false, false, Mode.NONE, Mode.NONE));
        TestSupport.assertTrue("Explicit finish when service unbound (null) and idle must stop service",
                WatchPolicy.shouldStopServiceOnDestroy(true, false, false, null, Mode.NONE));

        // Background reclamation (isFinishing=false) must NEVER stop service
        TestSupport.assertTrue("Background destruction during active session must not stop service",
                !WatchPolicy.shouldStopServiceOnDestroy(false, false, false, Mode.WIFI, Mode.WIFI));
        TestSupport.assertTrue("Background destruction even while idle must not stop service",
                !WatchPolicy.shouldStopServiceOnDestroy(false, false, false, Mode.NONE, Mode.NONE));

        // Configuration change or window-flag recreation must NEVER stop service
        TestSupport.assertTrue("Configuration change must not stop service",
                !WatchPolicy.shouldStopServiceOnDestroy(true, true, false, Mode.NONE, Mode.NONE));
        TestSupport.assertTrue("Recreating for window flag must not stop service",
                !WatchPolicy.shouldStopServiceOnDestroy(true, false, true, Mode.NONE, Mode.NONE));

        // Explicit finish while a foreground session is still active must NOT stop service
        TestSupport.assertTrue("Explicit finish while service session is active must not stop service",
                !WatchPolicy.shouldStopServiceOnDestroy(true, false, false, Mode.USB, Mode.NONE));
        TestSupport.assertTrue("Explicit finish while activity session is active must not stop service",
                !WatchPolicy.shouldStopServiceOnDestroy(true, false, false, Mode.NONE, Mode.BLUETOOTH));
        TestSupport.assertTrue("Explicit finish while both service and activity are active must not stop service",
                !WatchPolicy.shouldStopServiceOnDestroy(true, false, false, Mode.WIFI_MIC, Mode.WIFI_MIC));
        System.out.println("PASS testOnDestroyServiceTeardownPolicy");
    }

    private static void testSavedPreferencesAndMicGainClamping() {
        AudioBridgeService service = new AudioBridgeService();
        try {
            TestSupport.assertFloatNear("Default micGain", AudioBridgeService.DEFAULT_MIC_GAIN, service.getMicGain(), 0.0001f);
            TestSupport.assertFloatNear("Low gain clamps to MIN", AudioBridgeService.MIC_GAIN_MIN, service.setMicGain(0.0f), 0.0001f);
            TestSupport.assertFloatNear("High gain clamps to MAX", AudioBridgeService.MIC_GAIN_MAX, service.setMicGain(99.5f), 0.0001f);
            TestSupport.assertFloatNear("NaN falls back to default", AudioBridgeService.DEFAULT_MIC_GAIN, service.setMicGain(Float.NaN), 0.0001f);
            TestSupport.assertFloatNear("+Inf falls back to default",
                    AudioBridgeService.DEFAULT_MIC_GAIN, service.setMicGain(Float.POSITIVE_INFINITY), 0.0001f);
            TestSupport.assertFloatNear("-Inf falls back to default",
                    AudioBridgeService.DEFAULT_MIC_GAIN, service.setMicGain(Float.NEGATIVE_INFINITY), 0.0001f);
            TestSupport.assertFloatNear("Valid gain preserved", 33.0f, service.setMicGain(33.0f), 0.0001f);
            TestSupport.assertFloatNear("adjustMicGain steps cleanly", 36.0f, service.adjustMicGain(3.0f), 0.0001f);

            TestSupport.assertTrue("Null mode falls back", WatchPolicy.parseSavedMode(null, Mode.WIFI) == Mode.WIFI);
            TestSupport.assertTrue("Empty mode falls back", WatchPolicy.parseSavedMode("", Mode.WIFI) == Mode.WIFI);
            TestSupport.assertTrue("Invalid mode falls back", WatchPolicy.parseSavedMode("CORRUPT_MODE", Mode.WIFI) == Mode.WIFI);
            TestSupport.assertTrue("NONE mode falls back", WatchPolicy.parseSavedMode("NONE", Mode.WIFI) == Mode.WIFI);
            TestSupport.assertTrue("USB mode parses", WatchPolicy.parseSavedMode("USB", Mode.WIFI) == Mode.USB);
            TestSupport.assertTrue("WIFI_MIC mode parses", WatchPolicy.parseSavedMode("WIFI_MIC", Mode.WIFI) == Mode.WIFI_MIC);
            TestSupport.assertTrue("BLUETOOTH mode parses", WatchPolicy.parseSavedMode("BLUETOOTH", Mode.WIFI) == Mode.BLUETOOTH);

            TestSupport.assertFloatNear("Negative saved gain clamps to MIN",
                    AudioBridgeService.MIC_GAIN_MIN, WatchPolicy.parseSavedMicGain(-10.0f), 0.0001f);
            TestSupport.assertFloatNear("Oversized saved gain clamps to MAX",
                    AudioBridgeService.MIC_GAIN_MAX, WatchPolicy.parseSavedMicGain(120.0f), 0.0001f);
            TestSupport.assertFloatNear("NaN saved gain falls back to default",
                    AudioBridgeService.DEFAULT_MIC_GAIN, WatchPolicy.parseSavedMicGain(Float.NaN), 0.0001f);
            TestSupport.assertFloatNear("Valid saved gain preserved", 18.5f, WatchPolicy.parseSavedMicGain(18.5f), 0.0001f);
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testSavedPreferencesAndMicGainClamping");
    }

    private static void testDiscoveryBackoffProgression() {
        TestSupport.assertEquals("backoff from 0", 1000L, AudioBridgeService.nextDiscoveryBackoffMs(0L));
        TestSupport.assertEquals("backoff from 1s", 2000L, AudioBridgeService.nextDiscoveryBackoffMs(1000L));
        TestSupport.assertEquals("backoff from 2s", 4000L, AudioBridgeService.nextDiscoveryBackoffMs(2000L));
        TestSupport.assertEquals("backoff from 4s", 8000L, AudioBridgeService.nextDiscoveryBackoffMs(4000L));
        TestSupport.assertEquals("backoff from 8s caps at 15s", 15_000L, AudioBridgeService.nextDiscoveryBackoffMs(8000L));
        TestSupport.assertEquals("backoff at 15s stays capped", 15_000L, AudioBridgeService.nextDiscoveryBackoffMs(15_000L));
        System.out.println("PASS testDiscoveryBackoffProgression");
    }

    private static void testMutePreservedAcrossActiveModeSwitchAndResetFromNone() throws Exception {
        TestableAudioBridgeService service = new TestableAudioBridgeService();
        service.wifiIdleTimeoutMs = 60_000L;
        service.wifiIdlePollMs = 20L;
        service.wifiDiscoverySocketTimeoutMs = 20;

        List<Boolean> muteEvents = Collections.synchronizedList(new ArrayList<>());

        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {}

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {
                muteEvents.add(muted);
            }
        });

        try {
            // 1. Fresh start from Mode.NONE -> muted must be false
            service.setMuted(true);
            service.startMode(Mode.WIFI);
            TestSupport.waitUntil(() -> service.getCurrentMode() == Mode.WIFI, 2000, "Mode.WIFI should start");
            TestSupport.assertTrue("Starting fresh from Mode.NONE must reset muted to false", !service.isMuted());

            // 2. Mute during active session, then switch to Mode.WIFI_MIC -> muted must be preserved
            service.setMuted(true);
            TestSupport.assertTrue("Service should be muted before mode switch", service.isMuted());
            service.startMode(Mode.WIFI_MIC);
            TestSupport.waitUntil(() -> service.getCurrentMode() == Mode.WIFI_MIC, 2000, "Mode.WIFI_MIC should start");
            TestSupport.assertTrue("Switching from active Mode.WIFI to Mode.WIFI_MIC must preserve muted=true", service.isMuted());
            TestSupport.assertTrue("Callback must be synced with muted=true", muteEvents.get(muteEvents.size() - 1));

            // 3. Stop session (returns to Mode.NONE), then start fresh -> muted must reset to false
            service.stopBridge();
            TestSupport.waitUntil(() -> service.getCurrentMode() == Mode.NONE, 2000, "stopBridge should return to Mode.NONE");
            service.startMode(Mode.WIFI);
            TestSupport.waitUntil(() -> service.getCurrentMode() == Mode.WIFI, 2000, "Fresh Mode.WIFI should start");
            TestSupport.assertTrue("Fresh start after Mode.NONE must reset muted to false", !service.isMuted());
            TestSupport.assertTrue("Callback must be synced with muted=false", !muteEvents.get(muteEvents.size() - 1));
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testMutePreservedAcrossActiveModeSwitchAndResetFromNone");
    }

    private static void testBluetoothBoundedAcceptRenewsWakeLockAndTimesOut() throws Exception {
        TestableAudioBridgeService service = new TestableAudioBridgeService();
        // Configure BT idle timeout slightly past 1 renewal interval (2 min) so we verify BOTH
        // bounded accept(1000) WakeLock renewal AND idle auto-stop!
        service.btIdleTimeoutMs = AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS + 3_000L;

        BluetoothAdapter adapter = new BluetoothAdapter();
        BluetoothServerSocket serverSocket = new BluetoothServerSocket();
        serverSocket.onAcceptTimeoutHook = () -> {
            if (service.fakeClockMs.get() >= AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS) {
                long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(500);
                while (service.testWakeLock.acquireCalls.get() < 2 && System.nanoTime() < deadline) {
                    try {
                        Thread.sleep(5);
                    } catch (InterruptedException ignored) {
                        break;
                    }
                }
            }
            service.fakeClockMs.addAndGet(30_000L);
        };
        adapter.setEnabledForTest(true);
        adapter.setNextServerSocketForTest(serverSocket);
        service.bluetoothAdapter = adapter;

        CountDownLatch stoppedLatch = new CountDownLatch(1);
        AtomicReference<Mode> stoppedModeRef = new AtomicReference<>();
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {}

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {}

            @Override
            public void onSessionStopped(Mode stoppedMode) {
                stoppedModeRef.set(stoppedMode);
                stoppedLatch.countDown();
            }
        });

        try {
            service.startMode(Mode.BLUETOOTH);
            TestSupport.assertTrue("onSessionStopped must fire after BT idle timeout",
                    stoppedLatch.await(3, TimeUnit.SECONDS));
            TestSupport.assertTrue("onSessionStopped must report Mode.BLUETOOTH, got " + stoppedModeRef.get(),
                    stoppedModeRef.get() == Mode.BLUETOOTH);
            TestSupport.assertEquals("unbounded accept() must never be called",
                    0L, serverSocket.acceptWithoutTimeoutCalls.get());
            TestSupport.assertTrue("bounded adaptive accept(timeout) should iterate until idle timeout, got "
                            + serverSocket.acceptWithTimeoutCalls.get(),
                    serverSocket.acceptWithTimeoutCalls.get() >= 4);
            TestSupport.assertTrue("BT accept timeout ms must be bounded and adaptive, got "
                            + serverSocket.lastAcceptTimeoutMs.get(),
                    serverSocket.lastAcceptTimeoutMs.get() > 0
                            && serverSocket.lastAcceptTimeoutMs.get() <= service.btAcceptMaxTimeoutMs);
            TestSupport.assertEquals("final BT accept timeout ms should clamp to remaining idle window",
                    3_000L, serverSocket.lastAcceptTimeoutMs.get());
            TestSupport.assertTrue("WakeLock must be renewed inside BT accept loop (acquires="
                            + service.testWakeLock.acquireCalls.get() + ")",
                    service.testWakeLock.acquireCalls.get() >= 2);
            TestSupport.assertEquals("renewed BT WakeLock must remain bounded",
                    AudioBridgeService.WAKE_LOCK_TIMEOUT_MS, service.testWakeLock.lastAcquireTimeoutMs);
            TestSupport.assertTrue("wakeLock must be released on BT idle timeout", !service.testWakeLock.isHeld());
            TestSupport.assertTrue("stopForeground must be called on BT idle timeout",
                    service.stopForegroundCalls.get() >= 1);
            TestSupport.assertTrue("currentMode must reset to Mode.NONE on BT idle timeout",
                    service.getCurrentMode() == Mode.NONE);
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testBluetoothBoundedAcceptRenewsWakeLockAndTimesOut");
    }

    private static void testWifiInitErrorReleasesLocksAndDispatchesError() throws Exception {
        TestableAudioBridgeService service = new TestableAudioBridgeService();
        service.failWifiSocketBind = true;

        CountDownLatch errorLatch = new CountDownLatch(1);
        AtomicReference<BridgeError> receivedError = new AtomicReference<>();
        AtomicInteger stoppedCount = new AtomicInteger(0);
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {}

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {}

            @Override
            public void onBridgeError(BridgeError error, boolean recoverable) {
                receivedError.set(error);
                errorLatch.countDown();
            }

            @Override
            public void onSessionStopped(Mode stoppedMode) {
                stoppedCount.incrementAndGet();
            }
        });

        try {
            service.startMode(Mode.WIFI);
            TestSupport.assertTrue("onBridgeError must fire when runWifiLoop throws bind error",
                    errorLatch.await(3, TimeUnit.SECONDS));
            TestSupport.assertTrue("Expected NETWORK_BIND_FAILED, got " + receivedError.get(),
                    receivedError.get() == BridgeError.NETWORK_BIND_FAILED);
            TestSupport.assertTrue("lastFailedMode must record Mode.WIFI for retry",
                    service.getLastFailedMode() == Mode.WIFI);
            TestSupport.assertEquals("onSessionStopped must not fire after failSession", 0L, stoppedCount.get());
            TestSupport.assertEquals("wakeLock acquire count", 1L, service.testWakeLock.acquireCalls.get());
            TestSupport.assertEquals("wakeLock bounded timeout",
                    AudioBridgeService.WAKE_LOCK_TIMEOUT_MS, service.testWakeLock.lastAcquireTimeoutMs);
            TestSupport.assertTrue("wakeLock must be released on Wi-Fi init error", !service.testWakeLock.isHeld());
            TestSupport.assertTrue("wakeLock.release() must be called", service.testWakeLock.releaseCalls.get() >= 1);
            TestSupport.assertEquals("wifiLock must never be acquired without peer", 0L, service.testWifiLock.acquireCalls.get());
            TestSupport.assertTrue("wifiLock must not be held on Wi-Fi init error", !service.testWifiLock.isHeld());
            TestSupport.assertTrue("stopForeground must be called on Wi-Fi init error",
                    service.stopForegroundCalls.get() >= 1);
            TestSupport.assertTrue("currentMode must reset to Mode.NONE on Wi-Fi init error",
                    service.getCurrentMode() == Mode.NONE);
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testWifiInitErrorReleasesLocksAndDispatchesError");
    }

    private static void testWifiDisconnectedGatesAudioAndWifiLockAndBacksOffAndTimesOut() throws Exception {
        TestableAudioBridgeService service = new TestableAudioBridgeService();
        service.wifiIdleTimeoutMs = 130_000L;
        service.wifiIdlePollMs = 15L;
        service.wifiDiscoverySocketTimeoutMs = 15;

        CountDownLatch stoppedLatch = new CountDownLatch(1);
        AtomicReference<Mode> stoppedModeRef = new AtomicReference<>();
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {}

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {}

            @Override
            public void onSessionStopped(Mode stoppedMode) {
                stoppedModeRef.set(stoppedMode);
                stoppedLatch.countDown();
            }
        });

        try {
            service.startMode(Mode.WIFI);
            TestSupport.waitUntil(() -> service.broadcastTimestamps.size() >= 1, 2000,
                    "Initial discovery broadcast should be sent immediately");

            // Advance synthetic clock step-by-step and verify backoff intervals: 1s, 2s, 4s, 8s, 15s
            long[] expectedTimes = new long[]{1000L, 3000L, 7000L, 15_000L, 30_000L};
            for (int i = 0; i < expectedTimes.length; i++) {
                long target = expectedTimes[i];
                // Just before target: no new broadcast should be sent
                service.fakeClockMs.set(target - 100L);
                Thread.sleep(35);
                TestSupport.assertEquals("no premature broadcast before " + target + "ms",
                        i + 1, service.broadcastTimestamps.size());

                // At target: next broadcast should be sent
                service.fakeClockMs.set(target);
                final int expectedCount = i + 2;
                TestSupport.waitUntil(() -> service.broadcastTimestamps.size() >= expectedCount, 2000,
                        "Broadcast #" + expectedCount + " should fire at " + target + "ms");
            }

            // Verify no audio capture, no DSP, and no WifiLock while disconnected
            TestSupport.assertEquals("AudioRecord must not be created while disconnected",
                    0L, service.audioRecordCreateCalls.get());
            TestSupport.assertEquals("processShortsToLeBytes must not be called while disconnected",
                    0L, service.dspCalls.get());
            TestSupport.assertEquals("wifiLock must not be acquired while disconnected",
                    0L, service.testWifiLock.acquireCalls.get());
            TestSupport.assertTrue("wifiLock must remain released while disconnected", !service.testWifiLock.isHeld());
            TestSupport.assertTrue("wakeLock should remain held while session is active", service.testWakeLock.isHeld());

            // Advance past WAKE_LOCK_RENEW_INTERVAL_MS (2 min) and verify bounded renewal
            service.fakeClockMs.set(AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS + 100L);
            TestSupport.waitUntil(() -> service.testWakeLock.acquireCalls.get() >= 2, 2000,
                    "wakeLock should be renewed while session remains active");
            TestSupport.assertEquals("renewed wakeLock must remain bounded",
                    AudioBridgeService.WAKE_LOCK_TIMEOUT_MS, service.testWakeLock.lastAcquireTimeoutMs);

            // Advance past idle timeout -> session must stop cleanly
            service.fakeClockMs.set(130_500L);
            TestSupport.assertTrue("onSessionStopped must fire after disconnected idle timeout",
                    stoppedLatch.await(3, TimeUnit.SECONDS));
            TestSupport.assertTrue("onSessionStopped must report Mode.WIFI, got " + stoppedModeRef.get(),
                    stoppedModeRef.get() == Mode.WIFI);
            TestSupport.assertTrue("currentMode must reset to Mode.NONE after idle timeout",
                    service.getCurrentMode() == Mode.NONE);
            TestSupport.assertTrue("wakeLock must be released after idle timeout", !service.testWakeLock.isHeld());
            TestSupport.assertTrue("wifiLock must not be held after idle timeout", !service.testWifiLock.isHeld());
            TestSupport.assertTrue("stopForeground must be called after idle timeout",
                    service.stopForegroundCalls.get() >= 1);
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testWifiDisconnectedGatesAudioAndWifiLockAndBacksOffAndTimesOut");
    }

    private static void testWifiPeerSnapshotLockFreeFastPathAndLifecycle() throws Exception {
        TestableAudioBridgeService service = new TestableAudioBridgeService();
        try {
            ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
            ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(1);
            TestSupport.setField(service, "currentMode", Mode.WIFI);

            InetAddress peer1 = InetAddress.getByAddress(new byte[]{10, 0, 0, 11});
            InetAddress peer1Copy = InetAddress.getByAddress(new byte[]{10, 0, 0, 11});
            InetAddress peer2 = InetAddress.getByAddress(new byte[]{10, 0, 0, 22});

            TestSupport.assertTrue("wifiPeerSnapshot must start null", TestSupport.getField(service, "wifiPeerSnapshot") == null);
            TestSupport.assertEquals("wifiLock must not be acquired before peer connect",
                    0L, service.testWifiLock.acquireCalls.get());

            // Initial connect enters slow path once, publishes snapshot, and acquires wifiLock once
            service.fakeClockMs.set(100L);
            service.onWifiPeerSeen(peer1, 20001, 1);

            AudioBridgeService.WifiPeerSnapshot snap =
                    (AudioBridgeService.WifiPeerSnapshot) TestSupport.getField(service, "wifiPeerSnapshot");
            TestSupport.assertTrue("Initial connect must publish immutable WifiPeerSnapshot",
                    snap != null && peer1.equals(snap.address) && snap.uplinkPort == 20001);
            TestSupport.assertEquals("wifiLock must be acquired once on initial connect",
                    1L, service.testWifiLock.acquireCalls.get());
            TestSupport.assertTrue("Service must report connected after peer seen", service.isConnected());
            TestSupport.assertTrue("wifiLockAcquired flag must be set after initial connect",
                    ((AtomicBoolean) TestSupport.getField(service, "wifiLockAcquired")).get());

            int isHeldBeforeSteadyState = service.testWifiLock.isHeldCalls.get();

            // Hold BOTH wifiPeerMonitor and lockStateMonitor on another thread.
            // If onWifiPeerSeen attempts to enter either monitor on the steady-state path,
            // it will block and fail this concurrency check.
            Object wifiPeerMonitor = TestSupport.getField(service, "wifiPeerMonitor");
            Object lockStateMonitor = TestSupport.getField(service, "lockStateMonitor");
            CountDownLatch monitorsHeld = new CountDownLatch(1);
            CountDownLatch releaseMonitors = new CountDownLatch(1);
            Thread holder = new Thread(() -> {
                synchronized (wifiPeerMonitor) {
                    synchronized (lockStateMonitor) {
                        monitorsHeld.countDown();
                        try {
                            releaseMonitors.await(5, TimeUnit.SECONDS);
                        } catch (InterruptedException ignored) {}
                    }
                }
            }, "test-monitor-holder");
            holder.setDaemon(true);
            holder.start();
            TestSupport.assertTrue("Monitor holder thread must acquire both monitors",
                    monitorsHeld.await(2, TimeUnit.SECONDS));

            try {
                // Downlink steady-state packet (advertisedUplinkPort = -1) with equal address instance
                service.fakeClockMs.set(500L);
                CountDownLatch downlinkDone = new CountDownLatch(1);
                Thread t1 = new Thread(() -> {
                    service.onWifiPeerSeen(peer1Copy, -1, 1);
                    downlinkDone.countDown();
                }, "test-fast-downlink");
                t1.setDaemon(true);
                t1.start();
                TestSupport.assertTrue("Steady-state onWifiPeerSeen(downlink) must not acquire wifiPeerMonitor or lockStateMonitor",
                        downlinkDone.await(500, TimeUnit.MILLISECONDS));
                TestSupport.assertEquals("lastWifiPeerSeenMs refreshed on lock-free downlink path",
                        500L, ((Long) TestSupport.getField(service, "lastWifiPeerSeenMs")).longValue());

                // Discovery steady-state packet with identical address and port
                service.fakeClockMs.set(520L);
                CountDownLatch discoveryDone = new CountDownLatch(1);
                Thread t2 = new Thread(() -> {
                    service.onWifiPeerSeen(peer1Copy, 20001, 1);
                    discoveryDone.countDown();
                }, "test-fast-discovery");
                t2.setDaemon(true);
                t2.start();
                TestSupport.assertTrue("Steady-state onWifiPeerSeen(same port) must not acquire monitors",
                        discoveryDone.await(500, TimeUnit.MILLISECONDS));
                TestSupport.assertEquals("lastWifiPeerSeenMs refreshed on lock-free discovery path",
                        520L, ((Long) TestSupport.getField(service, "lastWifiPeerSeenMs")).longValue());

                TestSupport.assertEquals("Steady-state onWifiPeerSeen must make zero wifiLock.isHeld() calls",
                        isHeldBeforeSteadyState, service.testWifiLock.isHeldCalls.get());
                TestSupport.assertEquals("Steady-state onWifiPeerSeen must not re-acquire wifiLock",
                        1L, service.testWifiLock.acquireCalls.get());
            } finally {
                releaseMonitors.countDown();
                holder.join(2000);
            }

            // Port update enters slow path, updates snapshot, and does not touch wifiLock again
            service.fakeClockMs.set(600L);
            service.onWifiPeerSeen(peer1, 20002, 1);
            AudioBridgeService.WifiPeerSnapshot updatedPortSnap =
                    (AudioBridgeService.WifiPeerSnapshot) TestSupport.getField(service, "wifiPeerSnapshot");
            TestSupport.assertTrue("Port update must publish new WifiPeerSnapshot with updated port",
                    updatedPortSnap != null
                            && peer1.equals(updatedPortSnap.address)
                            && updatedPortSnap.uplinkPort == 20002);
            TestSupport.assertEquals("Port update must not call wifiLock.isHeld() when already acquired",
                    isHeldBeforeSteadyState, service.testWifiLock.isHeldCalls.get());
            TestSupport.assertEquals("Port update must not re-acquire wifiLock",
                    1L, service.testWifiLock.acquireCalls.get());

            // Address change with -1 port preserves previous uplinkPort
            service.fakeClockMs.set(620L);
            service.onWifiPeerSeen(peer2, -1, 1);
            AudioBridgeService.WifiPeerSnapshot updatedAddrSnap =
                    (AudioBridgeService.WifiPeerSnapshot) TestSupport.getField(service, "wifiPeerSnapshot");
            TestSupport.assertTrue("Address change with -1 port must preserve previous uplinkPort",
                    updatedAddrSnap != null
                            && peer2.equals(updatedAddrSnap.address)
                            && updatedAddrSnap.uplinkPort == 20002);
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testWifiPeerSnapshotLockFreeFastPathAndLifecycle");
    }

    private static void testAsyncWakeLockRenewalDoesNotBlockWifiAudioLoops() throws Exception {
        TestableAudioBridgeService service = new TestableAudioBridgeService();
        service.allowWifiAudioRecord = true;
        service.wifiIdleTimeoutMs = 600_000L;
        service.wifiIdlePollMs = 15L;
        service.wifiDiscoverySocketTimeoutMs = 20;
        service.wifiPeerTimeoutMs = 600_000L;

        DatagramSocket pcPeerSocket = new DatagramSocket(0, InetAddress.getLoopbackAddress());
        pcPeerSocket.setSoTimeout(1000);
        try {
            service.startMode(Mode.WIFI);
            TestSupport.waitUntil(() -> service.boundDownlinkPort.get() > 0 && service.testWakeLock.acquireCalls.get() == 1,
                    2000, "Wi-Fi mode must bind downlink socket and acquire initial wakeLock");

            int gen = ((AtomicInteger) TestSupport.getField(service, "sessionGen")).get();
            InetAddress loopback = InetAddress.getLoopbackAddress();

            // Connect peer with an active encrypted Wi-Fi session so uplink targets pcPeerSocket
            byte[] psk = WifiCrypto.generatePsk();
            byte[] wn = WifiCrypto.generateHandshakeNonce();
            byte[] pn = WifiCrypto.generateHandshakeNonce();
            WifiCrypto.Session watchSession = new WifiCrypto.Session(psk, wn, pn);
            WifiCrypto.Session pcSession = new WifiCrypto.Session(psk, wn, pn);
            TestSupport.setField(service, "wifiCryptoSession", watchSession);
            service.fakeClockMs.set(1000L);
            service.onWifiPeerSeen(loopback, pcPeerSocket.getLocalPort(), gen);
            TestSupport.waitUntil(() -> service.isConnected() && service.testWifiLock.acquireCalls.get() == 1,
                    2000, "Peer connect must acquire wifiLock once");

            // Confirm uplink is actively streaming encrypted frames to pcPeerSocket
            byte[] rxBuf = new byte[1024];
            DatagramPacket rxPkt = new DatagramPacket(rxBuf, rxBuf.length);
            pcPeerSocket.receive(rxPkt);
            TestSupport.assertTrue("Initial encrypted uplink packet should be received",
                    rxPkt.getLength() >= Protocol.WIFI_CRYPTO_MIN_PACKET_LEN);

            int isHeldAfterConnect = service.testWifiLock.isHeldCalls.get();

            // Block wakeLock.acquire(WAKE_LOCK_TIMEOUT_MS) to simulate slow PowerManagerService Binder IPC
            CountDownLatch acquireEntered = new CountDownLatch(1);
            CountDownLatch releaseAcquire = new CountDownLatch(1);
            service.testWakeLock.onAcquireHook = () -> {
                acquireEntered.countDown();
                try {
                    releaseAcquire.await(5, TimeUnit.SECONDS);
                } catch (InterruptedException ignored) {}
            };

            try {
                // Cross WAKE_LOCK_RENEW_INTERVAL_MS: maybeRenewWakeLock must return immediately on caller thread
                long renewTime = AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS + 200L;
                service.fakeClockMs.set(renewTime);

                long callStartNs = System.nanoTime();
                service.maybeRenewWakeLock(gen);
                long callElapsedMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - callStartNs);
                TestSupport.assertTrue("maybeRenewWakeLock must return immediately without waiting for wakeLock.acquire, took "
                                + callElapsedMs + "ms",
                        callElapsedMs < 50);

                TestSupport.assertTrue("controlExecutor must enter blocked wakeLock.acquire(WAKE_LOCK_TIMEOUT_MS)",
                        acquireEntered.await(2, TimeUnit.SECONDS));

                // Trigger duplicate calls while renewal is in flight: must be deduplicated by wakeLockRenewPending
                for (int i = 0; i < 5; i++) {
                    service.maybeRenewWakeLock(gen);
                }

                // While wakeLock.acquire is blocked (holding lockStateMonitor), send encrypted downlink packets and
                // receive uplink packets to prove neither URGENT_AUDIO loop stalls!
                int downPort = service.boundDownlinkPort.get();
                byte[] downWire = new byte[128];

                for (int i = 1; i <= 4; i++) {
                    long pktTime = renewTime + (i * 20L);
                    service.fakeClockMs.set(pktTime);
                    int downLen = pcSession.encryptDownlinkForTest(
                            Protocol.TYPE_HEARTBEAT, (byte) 0, (byte) 0, (byte) 16, i, null, 0, 0, downWire);
                    TestSupport.assertTrue("Encrypted downlink heartbeat should be built",
                            downLen >= Protocol.WIFI_CRYPTO_MIN_PACKET_LEN);
                    DatagramPacket downDp = new DatagramPacket(downWire, downLen, loopback, downPort);
                    pcPeerSocket.send(downDp);
                    final long expectedTs = pktTime;
                    TestSupport.waitUntil(() -> {
                        try {
                            return ((Long) TestSupport.getField(service, "lastWifiPeerSeenMs")).longValue() >= expectedTs;
                        } catch (Exception e) {
                            return false;
                        }
                    }, 1000, "runWifiDownlinkLoop must process packet #" + i + " while wakeLock.acquire is blocked");
                }

                // Uplink loop must continue streaming frames while wakeLock.acquire is blocked
                for (int i = 0; i < 3; i++) {
                    rxPkt.setLength(rxBuf.length);
                    pcPeerSocket.receive(rxPkt);
                    TestSupport.assertTrue("runWifiLoop must keep sending uplink frames while wakeLock.acquire is blocked",
                            rxPkt.getLength() >= Protocol.WIFI_CRYPTO_MIN_PACKET_LEN);
                }

                TestSupport.assertEquals("Steady-state Wi-Fi audio loops must make zero wifiLock.isHeld() calls",
                        isHeldAfterConnect, service.testWifiLock.isHeldCalls.get());
                TestSupport.assertEquals("Blocked wakeLock.acquire must still be in flight",
                        1L, service.testWakeLock.acquireCalls.get());
            } finally {
                service.testWakeLock.onAcquireHook = null;
                releaseAcquire.countDown();
            }

            // Once unblocked, controlExecutor must finish the single bounded renewal
            TestSupport.waitUntil(() -> service.testWakeLock.acquireCalls.get() == 2, 2000,
                    "controlExecutor must complete bounded wakeLock.acquire");
            TestSupport.assertEquals("Offloaded wakeLock renewal must use bounded timeout",
                    AudioBridgeService.WAKE_LOCK_TIMEOUT_MS, service.testWakeLock.lastAcquireTimeoutMs);
            Thread.sleep(40);
            TestSupport.assertEquals("Duplicate maybeRenewWakeLock calls during in-flight renewal must be deduplicated",
                    2L, service.testWakeLock.acquireCalls.get());

            // Peer timeout must release wifiLock and clear wifiLockAcquired; reconnect must re-acquire once
            service.fakeClockMs.addAndGet(service.wifiPeerTimeoutMs + 200L);
            TestSupport.waitUntil(() -> !service.isConnected() && service.testWifiLock.releaseCalls.get() >= 1,
                    2000, "Peer timeout must disconnect and release wifiLock");
            TestSupport.assertTrue("wifiLockAcquired must be cleared on peer timeout",
                    !((AtomicBoolean) TestSupport.getField(service, "wifiLockAcquired")).get());

            service.onWifiPeerSeen(loopback, pcPeerSocket.getLocalPort(), gen);
            TestSupport.waitUntil(() -> service.testWifiLock.acquireCalls.get() == 2, 2000,
                    "Reconnecting after peer timeout must re-acquire wifiLock once");
        } finally {
            pcPeerSocket.close();
            service.onDestroy();
        }
        System.out.println("PASS testAsyncWakeLockRenewalDoesNotBlockWifiAudioLoops");
    }

    private static void testStaleSessionAndDestroyGuardAsyncWakeLockRenewal() throws Exception {
        TestableAudioBridgeService service = new TestableAudioBridgeService();
        try {
            service.wifiIdleTimeoutMs = 600_000L;
            service.wifiIdlePollMs = 20L;
            service.wifiDiscoverySocketTimeoutMs = 20;

            service.startMode(Mode.WIFI);
            TestSupport.waitUntil(() -> service.getCurrentMode() == Mode.WIFI && service.testWakeLock.acquireCalls.get() == 1,
                    2000, "Wi-Fi session should start with initial wakeLock");
            int gen = ((AtomicInteger) TestSupport.getField(service, "sessionGen")).get();

            // Hold controlExecutor so queued renewal executes after the session is invalidated
            ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
            CountDownLatch blockerEntered = new CountDownLatch(1);
            CountDownLatch releaseBlocker = new CountDownLatch(1);
            exec.execute(() -> {
                blockerEntered.countDown();
                try {
                    releaseBlocker.await(3, TimeUnit.SECONDS);
                } catch (InterruptedException ignored) {}
            });
            TestSupport.assertTrue("Blocker task should start", blockerEntered.await(2, TimeUnit.SECONDS));

            AtomicBoolean wakeLockRenewPending = (AtomicBoolean) TestSupport.getField(service, "wakeLockRenewPending");
            service.fakeClockMs.set(AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS + 100L);
            service.maybeRenewWakeLock(gen);
            TestSupport.assertTrue("wakeLockRenewPending must be true while renewal is queued",
                    wakeLockRenewPending.get());

            // Invalidate session and release wakeLock before queued renewal task runs
            service.failSession(gen, BridgeError.AUDIO_INIT_FAILED);
            TestSupport.assertTrue("wakeLock must be released on failSession", !service.testWakeLock.isHeld());

            releaseBlocker.countDown();
            TestSupport.waitUntil(() -> !wakeLockRenewPending.get(),
                    2000, "Queued stale renewal task must clear wakeLockRenewPending");

            TestSupport.assertEquals("Stale offloaded renewal must never call wakeLock.acquire",
                    1L, service.testWakeLock.acquireCalls.get());
            TestSupport.assertTrue("Stale offloaded renewal must never re-acquire a released wakeLock",
                    !service.testWakeLock.isHeld());

            // After onDestroy(), maybeRenewWakeLock must be a safe no-op (no RejectedExecutionException)
            service.onDestroy();
            service.maybeRenewWakeLock(gen);
            TestSupport.assertTrue("Post-destroy maybeRenewWakeLock must leave wakeLockRenewPending=false",
                    !wakeLockRenewPending.get());
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testStaleSessionAndDestroyGuardAsyncWakeLockRenewal");
    }

    private static class TestableAudioBridgeService extends AudioBridgeService {
        final PowerManager.WakeLock testWakeLock = new PowerManager().createTestWakeLock();
        final WifiManager.WifiLock testWifiLock = new WifiManager().createTestWifiLock();
        final AudioManager testAudioManager = new AudioManager();
        final AtomicLong fakeClockMs = new AtomicLong(0L);
        final AtomicInteger audioRecordCreateCalls = new AtomicInteger(0);
        final AtomicInteger dspCalls = new AtomicInteger(0);
        final AtomicInteger boundDownlinkPort = new AtomicInteger(0);
        final List<Long> broadcastTimestamps = Collections.synchronizedList(new ArrayList<>());
        volatile BluetoothAdapter bluetoothAdapter = null;
        volatile boolean failWifiSocketBind = false;
        volatile boolean allowWifiAudioRecord = false;

        TestableAudioBridgeService() throws Exception {
            TestSupport.setField(this, "wakeLock", testWakeLock);
            TestSupport.setField(this, "wifiLock", testWifiLock);
            TestSupport.setField(this, "audioManager", testAudioManager);
        }

        @Override
        long clockElapsedMs() {
            return fakeClockMs.get();
        }

        @Override
        BluetoothAdapter getBluetoothAdapter() {
            return bluetoothAdapter;
        }

        @Override
        DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen) throws IOException {
            if (failWifiSocketBind) {
                throw new IOException("simulated UDP bind error");
            }
            DatagramSocket sock = new DatagramSocket(0);
            if (broadcast) {
                sock.setBroadcast(true);
            }
            sock.setSoTimeout(timeoutMs);
            if (port == Protocol.UDP_DOWNLINK_PORT) {
                boundDownlinkPort.set(sock.getLocalPort());
            }
            return sock;
        }

        @Override
        AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
            audioRecordCreateCalls.incrementAndGet();
            if (!allowWifiAudioRecord) {
                throw new AssertionError("AudioRecord should not be created while disconnected");
            }
            return new AudioRecord(0, AudioRecord.STATE_INITIALIZED) {
                @Override
                public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
                    try {
                        Thread.sleep(2);
                    } catch (InterruptedException e) {
                        return 0;
                    }
                    return sizeInShorts;
                }
            };
        }

        @Override
        float processShortsToLeBytes(short[] src, int samples, byte[] dst, int dstOffset, float baseGain, float postScale) {
            dspCalls.incrementAndGet();
            return 0f;
        }

        @Override
        void sendDiscoveryBroadcast() {
            broadcastTimestamps.add(clockElapsedMs());
        }
    }

}
