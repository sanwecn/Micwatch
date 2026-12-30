package com.nomi.watchmic;

import android.app.Notification;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothServerSocket;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

import java.io.IOException;
import java.lang.reflect.Field;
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
        assertTrue(WatchPolicy.shouldAutoEnterUsb(Mode.NONE),
                "USB auto-switch must be allowed when idle (Mode.NONE)");
        assertTrue(WatchPolicy.shouldAutoEnterUsb(Mode.NONE, false, false),
                "USB auto-switch must be allowed when idle and suppressAutoUsb=false");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.NONE, false, true),
                "USB auto-switch must be blocked when suppressAutoUsb=true");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.NONE, true, false),
                "USB auto-switch must be blocked while RecoveryOverlayView is visible");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.NONE, true, true),
                "USB auto-switch must be blocked while RecoveryOverlayView is visible and suppressed");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.NONE, true),
                "USB auto-switch must be blocked while RecoveryOverlayView is visible");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.WIFI),
                "USB auto-switch must be blocked during Mode.WIFI");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.WIFI, false, false),
                "USB auto-switch must be blocked during Mode.WIFI even with suppressAutoUsb=false");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.WIFI_MIC),
                "USB auto-switch must be blocked during Mode.WIFI_MIC");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.BLUETOOTH),
                "USB auto-switch must be blocked during Mode.BLUETOOTH");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.USB),
                "USB auto-switch must not re-enter when already in Mode.USB");
        System.out.println("PASS testUsbAutoSwitchOnlyWhenIdle");
    }

    private static void testWifiPairingPromptPolicy() {
        assertTrue(WatchPolicy.shouldPromptWifiPairing(Mode.WIFI, false),
                "Unpaired Mode.WIFI must prompt pairing keypad");
        assertTrue(WatchPolicy.shouldPromptWifiPairing(Mode.WIFI_MIC, false),
                "Unpaired Mode.WIFI_MIC must prompt pairing keypad");
        assertTrue(!WatchPolicy.shouldPromptWifiPairing(Mode.WIFI, true),
                "Paired Mode.WIFI must not prompt pairing keypad");
        assertTrue(!WatchPolicy.shouldPromptWifiPairing(Mode.WIFI_MIC, true),
                "Paired Mode.WIFI_MIC must not prompt pairing keypad");
        assertTrue(!WatchPolicy.shouldPromptWifiPairing(Mode.USB, false),
                "Mode.USB must not prompt Wi-Fi pairing keypad");
        assertTrue(!WatchPolicy.shouldPromptWifiPairing(Mode.BLUETOOTH, false),
                "Mode.BLUETOOTH must not prompt Wi-Fi pairing keypad");
        assertTrue(!WatchPolicy.shouldPromptWifiPairing(Mode.NONE, false),
                "Mode.NONE must not prompt Wi-Fi pairing keypad");
        System.out.println("PASS testWifiPairingPromptPolicy");
    }

    private static void testResumeFaceAnimationPolicy() {
        assertTrue(!WatchPolicy.shouldResumeFaceAnimation(null, false),
                "Face animation must not resume when activeMode is null");
        assertTrue(!WatchPolicy.shouldResumeFaceAnimation(Mode.NONE, false),
                "Face animation must not resume when activeMode is Mode.NONE");
        assertTrue(!WatchPolicy.shouldResumeFaceAnimation(Mode.WIFI, true),
                "Face animation must not resume while RecoveryOverlayView is visible");
        assertTrue(!WatchPolicy.shouldResumeFaceAnimation(Mode.USB, true),
                "Face animation must not resume in USB mode while RecoveryOverlayView is visible");
        assertTrue(WatchPolicy.shouldResumeFaceAnimation(Mode.USB, false),
                "Face animation must resume in USB mode when recovery overlay is hidden");
        assertTrue(WatchPolicy.shouldResumeFaceAnimation(Mode.WIFI, false),
                "Face animation must resume in WIFI mode when recovery overlay is hidden");
        assertTrue(WatchPolicy.shouldResumeFaceAnimation(Mode.WIFI_MIC, false),
                "Face animation must resume in WIFI_MIC mode when recovery overlay is hidden");
        assertTrue(WatchPolicy.shouldResumeFaceAnimation(Mode.BLUETOOTH, false),
                "Face animation must resume in BLUETOOTH mode when recovery overlay is hidden");
        System.out.println("PASS testResumeFaceAnimationPolicy");
    }

    private static void testKeepScreenOnOnCreatePolicy() {
        assertTrue(!WatchPolicy.shouldKeepScreenOnOnCreate(false, false),
                "Wireless startup with pref=false must NOT keep screen on");
        assertTrue(WatchPolicy.shouldKeepScreenOnOnCreate(true, false),
                "USB dock startup with pref=false MUST keep screen on");
        assertTrue(WatchPolicy.shouldKeepScreenOnOnCreate(false, true),
                "Wireless startup with pref=true MUST keep screen on");
        assertTrue(WatchPolicy.shouldKeepScreenOnOnCreate(true, true),
                "USB dock startup with pref=true MUST keep screen on");
        System.out.println("PASS testKeepScreenOnOnCreatePolicy");
    }

    private static void testSavedPreferencesAndMicGainClamping() {
        AudioBridgeService service = new AudioBridgeService();
        try {
            assertFloatEquals(AudioBridgeService.DEFAULT_MIC_GAIN, service.getMicGain(), "Default micGain");
            assertFloatEquals(AudioBridgeService.MIC_GAIN_MIN, service.setMicGain(0.0f), "Low gain clamps to MIN");
            assertFloatEquals(AudioBridgeService.MIC_GAIN_MAX, service.setMicGain(99.5f), "High gain clamps to MAX");
            assertFloatEquals(AudioBridgeService.DEFAULT_MIC_GAIN, service.setMicGain(Float.NaN), "NaN falls back to default");
            assertFloatEquals(AudioBridgeService.DEFAULT_MIC_GAIN, service.setMicGain(Float.POSITIVE_INFINITY),
                    "+Inf falls back to default");
            assertFloatEquals(AudioBridgeService.DEFAULT_MIC_GAIN, service.setMicGain(Float.NEGATIVE_INFINITY),
                    "-Inf falls back to default");
            assertFloatEquals(33.0f, service.setMicGain(33.0f), "Valid gain preserved");
            assertFloatEquals(36.0f, service.adjustMicGain(3.0f), "adjustMicGain steps cleanly");

            assertTrue(WatchPolicy.parseSavedMode(null, Mode.WIFI) == Mode.WIFI, "Null mode falls back");
            assertTrue(WatchPolicy.parseSavedMode("", Mode.WIFI) == Mode.WIFI, "Empty mode falls back");
            assertTrue(WatchPolicy.parseSavedMode("CORRUPT_MODE", Mode.WIFI) == Mode.WIFI, "Invalid mode falls back");
            assertTrue(WatchPolicy.parseSavedMode("NONE", Mode.WIFI) == Mode.WIFI, "NONE mode falls back");
            assertTrue(WatchPolicy.parseSavedMode("USB", Mode.WIFI) == Mode.USB, "USB mode parses");
            assertTrue(WatchPolicy.parseSavedMode("WIFI_MIC", Mode.WIFI) == Mode.WIFI_MIC, "WIFI_MIC mode parses");
            assertTrue(WatchPolicy.parseSavedMode("BLUETOOTH", Mode.WIFI) == Mode.BLUETOOTH, "BLUETOOTH mode parses");

            assertFloatEquals(AudioBridgeService.MIC_GAIN_MIN, WatchPolicy.parseSavedMicGain(-10.0f),
                    "Negative saved gain clamps to MIN");
            assertFloatEquals(AudioBridgeService.MIC_GAIN_MAX, WatchPolicy.parseSavedMicGain(120.0f),
                    "Oversized saved gain clamps to MAX");
            assertFloatEquals(AudioBridgeService.DEFAULT_MIC_GAIN, WatchPolicy.parseSavedMicGain(Float.NaN),
                    "NaN saved gain falls back to default");
            assertFloatEquals(18.5f, WatchPolicy.parseSavedMicGain(18.5f), "Valid saved gain preserved");
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testSavedPreferencesAndMicGainClamping");
    }

    private static void testDiscoveryBackoffProgression() {
        assertEquals("backoff from 0", 1000L, AudioBridgeService.nextDiscoveryBackoffMs(0L));
        assertEquals("backoff from 1s", 2000L, AudioBridgeService.nextDiscoveryBackoffMs(1000L));
        assertEquals("backoff from 2s", 4000L, AudioBridgeService.nextDiscoveryBackoffMs(2000L));
        assertEquals("backoff from 4s", 8000L, AudioBridgeService.nextDiscoveryBackoffMs(4000L));
        assertEquals("backoff from 8s caps at 15s", 15_000L, AudioBridgeService.nextDiscoveryBackoffMs(8000L));
        assertEquals("backoff at 15s stays capped", 15_000L, AudioBridgeService.nextDiscoveryBackoffMs(15_000L));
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
            waitUntil(() -> service.getCurrentMode() == Mode.WIFI, 2000, "Mode.WIFI should start");
            assertTrue(!service.isMuted(), "Starting fresh from Mode.NONE must reset muted to false");

            // 2. Mute during active session, then switch to Mode.WIFI_MIC -> muted must be preserved
            service.setMuted(true);
            assertTrue(service.isMuted(), "Service should be muted before mode switch");
            service.startMode(Mode.WIFI_MIC);
            waitUntil(() -> service.getCurrentMode() == Mode.WIFI_MIC, 2000, "Mode.WIFI_MIC should start");
            assertTrue(service.isMuted(), "Switching from active Mode.WIFI to Mode.WIFI_MIC must preserve muted=true");
            assertTrue(muteEvents.get(muteEvents.size() - 1), "Callback must be synced with muted=true");

            // 3. Stop session (returns to Mode.NONE), then start fresh -> muted must reset to false
            service.stopBridge();
            waitUntil(() -> service.getCurrentMode() == Mode.NONE, 2000, "stopBridge should return to Mode.NONE");
            service.startMode(Mode.WIFI);
            waitUntil(() -> service.getCurrentMode() == Mode.WIFI, 2000, "Fresh Mode.WIFI should start");
            assertTrue(!service.isMuted(), "Fresh start after Mode.NONE must reset muted to false");
            assertTrue(!muteEvents.get(muteEvents.size() - 1), "Callback must be synced with muted=false");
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
            assertTrue(stoppedLatch.await(3, TimeUnit.SECONDS),
                    "onSessionStopped must fire after BT idle timeout");
            assertTrue(stoppedModeRef.get() == Mode.BLUETOOTH,
                    "onSessionStopped must report Mode.BLUETOOTH, got " + stoppedModeRef.get());
            assertEquals("unbounded accept() must never be called",
                    0L, serverSocket.acceptWithoutTimeoutCalls.get());
            assertTrue(serverSocket.acceptWithTimeoutCalls.get() >= 4,
                    "bounded accept(1000) should iterate until idle timeout, got "
                            + serverSocket.acceptWithTimeoutCalls.get());
            assertEquals("BT accept timeout ms",
                    AudioBridgeService.BT_ACCEPT_TIMEOUT_MS, serverSocket.lastAcceptTimeoutMs.get());
            assertTrue(service.testWakeLock.acquireCalls.get() >= 2,
                    "WakeLock must be renewed inside BT accept loop (acquires="
                            + service.testWakeLock.acquireCalls.get() + ")");
            assertEquals("renewed BT WakeLock must remain bounded",
                    AudioBridgeService.WAKE_LOCK_TIMEOUT_MS, service.testWakeLock.lastAcquireTimeoutMs);
            assertTrue(!service.testWakeLock.isHeld(), "wakeLock must be released on BT idle timeout");
            assertTrue(service.stopForegroundCalls.get() >= 1,
                    "stopForeground must be called on BT idle timeout");
            assertTrue(service.getCurrentMode() == Mode.NONE,
                    "currentMode must reset to Mode.NONE on BT idle timeout");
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
            assertTrue(errorLatch.await(3, TimeUnit.SECONDS),
                    "onBridgeError must fire when runWifiLoop throws bind error");
            assertTrue(receivedError.get() == BridgeError.NETWORK_BIND_FAILED,
                    "Expected NETWORK_BIND_FAILED, got " + receivedError.get());
            assertTrue(service.getLastFailedMode() == Mode.WIFI,
                    "lastFailedMode must record Mode.WIFI for retry");
            assertEquals("onSessionStopped must not fire after failSession", 0L, stoppedCount.get());
            assertEquals("wakeLock acquire count", 1L, service.testWakeLock.acquireCalls.get());
            assertEquals("wakeLock bounded timeout",
                    AudioBridgeService.WAKE_LOCK_TIMEOUT_MS, service.testWakeLock.lastAcquireTimeoutMs);
            assertTrue(!service.testWakeLock.isHeld(), "wakeLock must be released on Wi-Fi init error");
            assertTrue(service.testWakeLock.releaseCalls.get() >= 1, "wakeLock.release() must be called");
            assertEquals("wifiLock must never be acquired without peer", 0L, service.testWifiLock.acquireCalls.get());
            assertTrue(!service.testWifiLock.isHeld(), "wifiLock must not be held on Wi-Fi init error");
            assertTrue(service.stopForegroundCalls.get() >= 1,
                    "stopForeground must be called on Wi-Fi init error");
            assertTrue(service.getCurrentMode() == Mode.NONE,
                    "currentMode must reset to Mode.NONE on Wi-Fi init error");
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
            waitUntil(() -> service.broadcastTimestamps.size() >= 1, 2000,
                    "Initial discovery broadcast should be sent immediately");

            // Advance synthetic clock step-by-step and verify backoff intervals: 1s, 2s, 4s, 8s, 15s
            long[] expectedTimes = new long[]{1000L, 3000L, 7000L, 15_000L, 30_000L};
            for (int i = 0; i < expectedTimes.length; i++) {
                long target = expectedTimes[i];
                // Just before target: no new broadcast should be sent
                service.fakeClockMs.set(target - 100L);
                Thread.sleep(35);
                assertEquals("no premature broadcast before " + target + "ms",
                        i + 1, service.broadcastTimestamps.size());

                // At target: next broadcast should be sent
                service.fakeClockMs.set(target);
                final int expectedCount = i + 2;
                waitUntil(() -> service.broadcastTimestamps.size() >= expectedCount, 2000,
                        "Broadcast #" + expectedCount + " should fire at " + target + "ms");
            }

            // Verify no audio capture, no DSP, and no WifiLock while disconnected
            assertEquals("AudioRecord must not be created while disconnected",
                    0L, service.audioRecordCreateCalls.get());
            assertEquals("processShortsToLeBytes must not be called while disconnected",
                    0L, service.dspCalls.get());
            assertEquals("wifiLock must not be acquired while disconnected",
                    0L, service.testWifiLock.acquireCalls.get());
            assertTrue(!service.testWifiLock.isHeld(), "wifiLock must remain released while disconnected");
            assertTrue(service.testWakeLock.isHeld(), "wakeLock should remain held while session is active");

            // Advance past WAKE_LOCK_RENEW_INTERVAL_MS (2 min) and verify bounded renewal
            service.fakeClockMs.set(AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS + 100L);
            waitUntil(() -> service.testWakeLock.acquireCalls.get() >= 2, 2000,
                    "wakeLock should be renewed while session remains active");
            assertEquals("renewed wakeLock must remain bounded",
                    AudioBridgeService.WAKE_LOCK_TIMEOUT_MS, service.testWakeLock.lastAcquireTimeoutMs);

            // Advance past idle timeout -> session must stop cleanly
            service.fakeClockMs.set(130_500L);
            assertTrue(stoppedLatch.await(3, TimeUnit.SECONDS),
                    "onSessionStopped must fire after disconnected idle timeout");
            assertTrue(stoppedModeRef.get() == Mode.WIFI,
                    "onSessionStopped must report Mode.WIFI, got " + stoppedModeRef.get());
            assertTrue(service.getCurrentMode() == Mode.NONE,
                    "currentMode must reset to Mode.NONE after idle timeout");
            assertTrue(!service.testWakeLock.isHeld(), "wakeLock must be released after idle timeout");
            assertTrue(!service.testWifiLock.isHeld(), "wifiLock must not be held after idle timeout");
            assertTrue(service.stopForegroundCalls.get() >= 1,
                    "stopForeground must be called after idle timeout");
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testWifiDisconnectedGatesAudioAndWifiLockAndBacksOffAndTimesOut");
    }

    private static void testWifiPeerSnapshotLockFreeFastPathAndLifecycle() throws Exception {
        TestableAudioBridgeService service = new TestableAudioBridgeService();
        try {
            ((AtomicBoolean) getField(service, "running")).set(true);
            ((AtomicInteger) getField(service, "sessionGen")).set(1);
            setField(service, "currentMode", Mode.WIFI);

            InetAddress peer1 = InetAddress.getByAddress(new byte[]{10, 0, 0, 11});
            InetAddress peer1Copy = InetAddress.getByAddress(new byte[]{10, 0, 0, 11});
            InetAddress peer2 = InetAddress.getByAddress(new byte[]{10, 0, 0, 22});

            assertTrue(getField(service, "wifiPeerSnapshot") == null,
                    "wifiPeerSnapshot must start null");
            assertEquals("wifiLock must not be acquired before peer connect",
                    0L, service.testWifiLock.acquireCalls.get());

            // Initial connect enters slow path once, publishes snapshot, and acquires wifiLock once
            service.fakeClockMs.set(100L);
            service.onWifiPeerSeen(peer1, 20001, 1);

            AudioBridgeService.WifiPeerSnapshot snap =
                    (AudioBridgeService.WifiPeerSnapshot) getField(service, "wifiPeerSnapshot");
            assertTrue(snap != null && peer1.equals(snap.address) && snap.uplinkPort == 20001,
                    "Initial connect must publish immutable WifiPeerSnapshot");
            assertEquals("wifiLock must be acquired once on initial connect",
                    1L, service.testWifiLock.acquireCalls.get());
            assertTrue(service.isConnected(), "Service must report connected after peer seen");
            assertTrue(((AtomicBoolean) getField(service, "wifiLockAcquired")).get(),
                    "wifiLockAcquired flag must be set after initial connect");

            int isHeldBeforeSteadyState = service.testWifiLock.isHeldCalls.get();

            // Hold BOTH wifiPeerMonitor and lockStateMonitor on another thread.
            // If onWifiPeerSeen attempts to enter either monitor on the steady-state path,
            // it will block and fail this concurrency check.
            Object wifiPeerMonitor = getField(service, "wifiPeerMonitor");
            Object lockStateMonitor = getField(service, "lockStateMonitor");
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
            assertTrue(monitorsHeld.await(2, TimeUnit.SECONDS),
                    "Monitor holder thread must acquire both monitors");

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
                assertTrue(downlinkDone.await(500, TimeUnit.MILLISECONDS),
                        "Steady-state onWifiPeerSeen(downlink) must not acquire wifiPeerMonitor or lockStateMonitor");
                assertEquals("lastWifiPeerSeenMs refreshed on lock-free downlink path",
                        500L, ((Long) getField(service, "lastWifiPeerSeenMs")).longValue());

                // Discovery steady-state packet with identical address and port
                service.fakeClockMs.set(520L);
                CountDownLatch discoveryDone = new CountDownLatch(1);
                Thread t2 = new Thread(() -> {
                    service.onWifiPeerSeen(peer1Copy, 20001, 1);
                    discoveryDone.countDown();
                }, "test-fast-discovery");
                t2.setDaemon(true);
                t2.start();
                assertTrue(discoveryDone.await(500, TimeUnit.MILLISECONDS),
                        "Steady-state onWifiPeerSeen(same port) must not acquire monitors");
                assertEquals("lastWifiPeerSeenMs refreshed on lock-free discovery path",
                        520L, ((Long) getField(service, "lastWifiPeerSeenMs")).longValue());

                assertEquals("Steady-state onWifiPeerSeen must make zero wifiLock.isHeld() calls",
                        isHeldBeforeSteadyState, service.testWifiLock.isHeldCalls.get());
                assertEquals("Steady-state onWifiPeerSeen must not re-acquire wifiLock",
                        1L, service.testWifiLock.acquireCalls.get());
            } finally {
                releaseMonitors.countDown();
                holder.join(2000);
            }

            // Port update enters slow path, updates snapshot, and does not touch wifiLock again
            service.fakeClockMs.set(600L);
            service.onWifiPeerSeen(peer1, 20002, 1);
            AudioBridgeService.WifiPeerSnapshot updatedPortSnap =
                    (AudioBridgeService.WifiPeerSnapshot) getField(service, "wifiPeerSnapshot");
            assertTrue(updatedPortSnap != null
                            && peer1.equals(updatedPortSnap.address)
                            && updatedPortSnap.uplinkPort == 20002,
                    "Port update must publish new WifiPeerSnapshot with updated port");
            assertEquals("Port update must not call wifiLock.isHeld() when already acquired",
                    isHeldBeforeSteadyState, service.testWifiLock.isHeldCalls.get());
            assertEquals("Port update must not re-acquire wifiLock",
                    1L, service.testWifiLock.acquireCalls.get());

            // Address change with -1 port preserves previous uplinkPort
            service.fakeClockMs.set(620L);
            service.onWifiPeerSeen(peer2, -1, 1);
            AudioBridgeService.WifiPeerSnapshot updatedAddrSnap =
                    (AudioBridgeService.WifiPeerSnapshot) getField(service, "wifiPeerSnapshot");
            assertTrue(updatedAddrSnap != null
                            && peer2.equals(updatedAddrSnap.address)
                            && updatedAddrSnap.uplinkPort == 20002,
                    "Address change with -1 port must preserve previous uplinkPort");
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
            waitUntil(() -> service.boundDownlinkPort.get() > 0 && service.testWakeLock.acquireCalls.get() == 1,
                    2000, "Wi-Fi mode must bind downlink socket and acquire initial wakeLock");

            int gen = ((AtomicInteger) getField(service, "sessionGen")).get();
            InetAddress loopback = InetAddress.getLoopbackAddress();

            // Connect peer with an active encrypted Wi-Fi session so uplink targets pcPeerSocket
            byte[] psk = WifiCrypto.generatePsk();
            byte[] wn = WifiCrypto.generateHandshakeNonce();
            byte[] pn = WifiCrypto.generateHandshakeNonce();
            WifiCrypto.Session watchSession = new WifiCrypto.Session(psk, wn, pn);
            WifiCrypto.Session pcSession = new WifiCrypto.Session(psk, wn, pn);
            setField(service, "wifiCryptoSession", watchSession);
            service.fakeClockMs.set(1000L);
            service.onWifiPeerSeen(loopback, pcPeerSocket.getLocalPort(), gen);
            waitUntil(() -> service.isConnected() && service.testWifiLock.acquireCalls.get() == 1,
                    2000, "Peer connect must acquire wifiLock once");

            // Confirm uplink is actively streaming encrypted frames to pcPeerSocket
            byte[] rxBuf = new byte[1024];
            DatagramPacket rxPkt = new DatagramPacket(rxBuf, rxBuf.length);
            pcPeerSocket.receive(rxPkt);
            assertTrue(rxPkt.getLength() >= Protocol.WIFI_CRYPTO_MIN_PACKET_LEN,
                    "Initial encrypted uplink packet should be received");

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
                assertTrue(callElapsedMs < 50,
                        "maybeRenewWakeLock must return immediately without waiting for wakeLock.acquire, took "
                                + callElapsedMs + "ms");

                assertTrue(acquireEntered.await(2, TimeUnit.SECONDS),
                        "controlExecutor must enter blocked wakeLock.acquire(WAKE_LOCK_TIMEOUT_MS)");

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
                    assertTrue(downLen >= Protocol.WIFI_CRYPTO_MIN_PACKET_LEN,
                            "Encrypted downlink heartbeat should be built");
                    DatagramPacket downDp = new DatagramPacket(downWire, downLen, loopback, downPort);
                    pcPeerSocket.send(downDp);
                    final long expectedTs = pktTime;
                    waitUntil(() -> {
                        try {
                            return ((Long) getField(service, "lastWifiPeerSeenMs")).longValue() >= expectedTs;
                        } catch (Exception e) {
                            return false;
                        }
                    }, 1000, "runWifiDownlinkLoop must process packet #" + i + " while wakeLock.acquire is blocked");
                }

                // Uplink loop must continue streaming frames while wakeLock.acquire is blocked
                for (int i = 0; i < 3; i++) {
                    rxPkt.setLength(rxBuf.length);
                    pcPeerSocket.receive(rxPkt);
                    assertTrue(rxPkt.getLength() >= Protocol.WIFI_CRYPTO_MIN_PACKET_LEN,
                            "runWifiLoop must keep sending uplink frames while wakeLock.acquire is blocked");
                }

                assertEquals("Steady-state Wi-Fi audio loops must make zero wifiLock.isHeld() calls",
                        isHeldAfterConnect, service.testWifiLock.isHeldCalls.get());
                assertEquals("Blocked wakeLock.acquire must still be in flight",
                        1L, service.testWakeLock.acquireCalls.get());
            } finally {
                service.testWakeLock.onAcquireHook = null;
                releaseAcquire.countDown();
            }

            // Once unblocked, controlExecutor must finish the single bounded renewal
            waitUntil(() -> service.testWakeLock.acquireCalls.get() == 2, 2000,
                    "controlExecutor must complete bounded wakeLock.acquire");
            assertEquals("Offloaded wakeLock renewal must use bounded timeout",
                    AudioBridgeService.WAKE_LOCK_TIMEOUT_MS, service.testWakeLock.lastAcquireTimeoutMs);
            Thread.sleep(40);
            assertEquals("Duplicate maybeRenewWakeLock calls during in-flight renewal must be deduplicated",
                    2L, service.testWakeLock.acquireCalls.get());

            // Peer timeout must release wifiLock and clear wifiLockAcquired; reconnect must re-acquire once
            service.fakeClockMs.addAndGet(service.wifiPeerTimeoutMs + 200L);
            waitUntil(() -> !service.isConnected() && service.testWifiLock.releaseCalls.get() >= 1,
                    2000, "Peer timeout must disconnect and release wifiLock");
            assertTrue(!((AtomicBoolean) getField(service, "wifiLockAcquired")).get(),
                    "wifiLockAcquired must be cleared on peer timeout");

            service.onWifiPeerSeen(loopback, pcPeerSocket.getLocalPort(), gen);
            waitUntil(() -> service.testWifiLock.acquireCalls.get() == 2, 2000,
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
            waitUntil(() -> service.getCurrentMode() == Mode.WIFI && service.testWakeLock.acquireCalls.get() == 1,
                    2000, "Wi-Fi session should start with initial wakeLock");
            int gen = ((AtomicInteger) getField(service, "sessionGen")).get();

            // Hold controlExecutor so queued renewal executes after the session is invalidated
            ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
            CountDownLatch blockerEntered = new CountDownLatch(1);
            CountDownLatch releaseBlocker = new CountDownLatch(1);
            exec.execute(() -> {
                blockerEntered.countDown();
                try {
                    releaseBlocker.await(3, TimeUnit.SECONDS);
                } catch (InterruptedException ignored) {}
            });
            assertTrue(blockerEntered.await(2, TimeUnit.SECONDS), "Blocker task should start");

            AtomicBoolean wakeLockRenewPending = (AtomicBoolean) getField(service, "wakeLockRenewPending");
            service.fakeClockMs.set(AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS + 100L);
            service.maybeRenewWakeLock(gen);
            assertTrue(wakeLockRenewPending.get(),
                    "wakeLockRenewPending must be true while renewal is queued");

            // Invalidate session and release wakeLock before queued renewal task runs
            service.failSession(gen, BridgeError.AUDIO_INIT_FAILED);
            assertTrue(!service.testWakeLock.isHeld(), "wakeLock must be released on failSession");

            releaseBlocker.countDown();
            waitUntil(() -> !wakeLockRenewPending.get(),
                    2000, "Queued stale renewal task must clear wakeLockRenewPending");

            assertEquals("Stale offloaded renewal must never call wakeLock.acquire",
                    1L, service.testWakeLock.acquireCalls.get());
            assertTrue(!service.testWakeLock.isHeld(),
                    "Stale offloaded renewal must never re-acquire a released wakeLock");

            // After onDestroy(), maybeRenewWakeLock must be a safe no-op (no RejectedExecutionException)
            service.onDestroy();
            service.maybeRenewWakeLock(gen);
            assertTrue(!wakeLockRenewPending.get(),
                    "Post-destroy maybeRenewWakeLock must leave wakeLockRenewPending=false");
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
            setField(this, "wakeLock", testWakeLock);
            setField(this, "wifiLock", testWifiLock);
            setField(this, "audioManager", testAudioManager);
        }

        @Override
        long clockElapsedMs() {
            return fakeClockMs.get();
        }

        @Override
        Notification buildNotification(String text) {
            return new Notification();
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

    private interface Condition {
        boolean check();
    }

    private static void waitUntil(Condition cond, long timeoutMs, String message) throws InterruptedException {
        long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(timeoutMs);
        while (!cond.check()) {
            if (System.nanoTime() >= deadline) {
                throw new AssertionError("Timed out waiting: " + message);
            }
            Thread.sleep(10);
        }
    }

    private static void setField(Object target, String name, Object value) throws Exception {
        Class<?> cls = target.getClass();
        while (cls != null) {
            try {
                Field f = cls.getDeclaredField(name);
                f.setAccessible(true);
                f.set(target, value);
                return;
            } catch (NoSuchFieldException ignored) {
                cls = cls.getSuperclass();
            }
        }
        throw new NoSuchFieldException(name);
    }

    private static Object getField(Object target, String name) throws Exception {
        Class<?> cls = target.getClass();
        while (cls != null) {
            try {
                Field f = cls.getDeclaredField(name);
                f.setAccessible(true);
                return f.get(target);
            } catch (NoSuchFieldException ignored) {
                cls = cls.getSuperclass();
            }
        }
        throw new NoSuchFieldException(name);
    }

    private static void assertTrue(boolean cond, String message) {
        if (!cond) {
            throw new AssertionError("Assertion failed: " + message);
        }
    }

    private static void assertEquals(String name, long expected, long actual) {
        if (expected != actual) {
            throw new AssertionError(name + ": expected " + expected + ", got " + actual);
        }
    }

    private static void assertFloatEquals(float expected, float actual, String message) {
        if (Math.abs(expected - actual) > 0.0001f) {
            throw new AssertionError(message + ": expected " + expected + ", got " + actual);
        }
    }
}
