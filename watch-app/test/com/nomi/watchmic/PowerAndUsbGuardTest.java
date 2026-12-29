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
import java.net.DatagramSocket;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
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
        testResumeFaceAnimationPolicy();
        testKeepScreenOnOnCreatePolicy();
        testSavedPreferencesAndMicGainClamping();
        testDiscoveryBackoffProgression();
        testMutePreservedAcrossActiveModeSwitchAndResetFromNone();
        testBluetoothBoundedAcceptRenewsWakeLockAndTimesOut();
        testWifiInitErrorReleasesLocksAndDispatchesError();
        testWifiDisconnectedGatesAudioAndWifiLockAndBacksOffAndTimesOut();
        System.out.println("PowerAndUsbGuardTest: ALL TESTS PASSED");
    }

    private static void testUsbAutoSwitchOnlyWhenIdle() {
        assertTrue(WatchPolicy.shouldAutoEnterUsb(Mode.NONE),
                "USB auto-switch must be allowed when idle (Mode.NONE)");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.NONE, true),
                "USB auto-switch must be blocked while RecoveryOverlayView is visible");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.WIFI),
                "USB auto-switch must be blocked during Mode.WIFI");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.WIFI_MIC),
                "USB auto-switch must be blocked during Mode.WIFI_MIC");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.BLUETOOTH),
                "USB auto-switch must be blocked during Mode.BLUETOOTH");
        assertTrue(!WatchPolicy.shouldAutoEnterUsb(Mode.USB),
                "USB auto-switch must not re-enter when already in Mode.USB");
        System.out.println("PASS testUsbAutoSwitchOnlyWhenIdle");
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
        serverSocket.onAcceptTimeoutHook = () -> service.fakeClockMs.addAndGet(30_000L);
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

    private static class TestableAudioBridgeService extends AudioBridgeService {
        final PowerManager.WakeLock testWakeLock = new PowerManager().createTestWakeLock();
        final WifiManager.WifiLock testWifiLock = new WifiManager().createTestWifiLock();
        final AudioManager testAudioManager = new AudioManager();
        final AtomicLong fakeClockMs = new AtomicLong(0L);
        final AtomicInteger audioRecordCreateCalls = new AtomicInteger(0);
        final AtomicInteger dspCalls = new AtomicInteger(0);
        final List<Long> broadcastTimestamps = Collections.synchronizedList(new ArrayList<>());
        volatile BluetoothAdapter bluetoothAdapter = null;
        volatile boolean failWifiSocketBind = false;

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
            return sock;
        }

        @Override
        AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
            audioRecordCreateCalls.incrementAndGet();
            throw new AssertionError("AudioRecord should not be created while disconnected");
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
