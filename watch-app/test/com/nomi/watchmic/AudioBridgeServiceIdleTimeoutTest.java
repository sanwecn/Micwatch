package com.nomi.watchmic;

import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothServerSocket;
import android.media.AudioManager;
import android.net.wifi.WifiManager;
import android.os.PowerManager;
import android.os.SystemClock;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.net.DatagramSocket;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * JVM unit tests verifying wireless idle auto-stop, lock release, timer reset on reconnect,
 * USB mode exemption, null-callback safety, micGain clamping, and saved preference fallbacks.
 */
public class AudioBridgeServiceIdleTimeoutTest {

    public static void main(String[] args) throws Exception {
        try {
            testWifiIdleTimeoutStopsAndReleasesLocks(Mode.WIFI);
            testWifiIdleTimeoutStopsAndReleasesLocks(Mode.WIFI_MIC);
            testBluetoothIdleTimeoutUsesBoundedAcceptAndReleasesLocks();
            testReconnectResetsIdleTimer();
            testUsbModeExemptFromIdleTimeout();
            testNullCallbackDoesNotCrashOnIdleTimeout();
            testMicGainClampingAndInvalidSavedPreferences();
            System.out.println("AudioBridgeServiceIdleTimeoutTest: ALL TESTS PASSED");
        } finally {
            SystemClock.resetToSystemClock();
            BluetoothAdapter.setTestAdapter(null);
        }
    }

    private static void testWifiIdleTimeoutStopsAndReleasesLocks(Mode mode) throws Exception {
        SystemClock.setElapsedRealtimeForTest(10_000L);
        AudioBridgeService service = new AudioBridgeService();
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
        wakeLock.acquire();
        wifiLock.acquire();

        setField(service, "audioManager", new AudioManager());
        setField(service, "wakeLock", wakeLock);
        setField(service, "wifiLock", wifiLock);
        service.setWirelessIdleTimeoutMs(5_000L);

        int gen = ((AtomicInteger) getField(service, "sessionGen")).incrementAndGet();
        ((AtomicBoolean) getField(service, "running")).set(true);
        setField(service, "currentMode", mode);
        setField(service, "disconnectedSinceMs", SystemClock.elapsedRealtime());

        DatagramSocket discoverySocket = new DatagramSocket(0);
        discoverySocket.setSoTimeout(40);
        setField(service, "udpDiscoverySocket", discoverySocket);

        AtomicInteger idleCallbacks = new AtomicInteger(0);
        CountDownLatch idleLatch = new CountDownLatch(1);
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {}

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {}

            @Override
            public void onIdleTimeout() {
                idleCallbacks.incrementAndGet();
                idleLatch.countDown();
            }
        });

        Method runWifiDiscoveryLoop = AudioBridgeService.class
                .getDeclaredMethod("runWifiDiscoveryLoop", int.class);
        runWifiDiscoveryLoop.setAccessible(true);

        Thread discThread = new Thread(() -> {
            try {
                runWifiDiscoveryLoop.invoke(service, gen);
            } catch (Exception e) {
                throw new RuntimeException(e);
            }
        }, "test-wifi-disc-" + mode.name());
        setField(service, "discoveryThread", discThread);
        discThread.start();

        // Advance clock just shy of timeout -> must still be running
        SystemClock.advanceBy(4_000L);
        Thread.sleep(80);
        assertTrue(idleCallbacks.get() == 0, mode + " must not time out before threshold");
        assertTrue(service.getCurrentMode() == mode, mode + " must still be active before threshold");
        assertTrue(wakeLock.isHeld() && wifiLock.isHeld(), mode + " locks must stay held before threshold");

        // Cross timeout threshold -> must auto-stop, release locks, stop foreground, notify callback
        SystemClock.advanceBy(1_500L);
        assertTrue(idleLatch.await(2, TimeUnit.SECONDS), mode + " should trigger onIdleTimeout()");
        discThread.join(2000);
        assertTrue(!discThread.isAlive(), mode + " discovery thread must exit");

        waitForControlExecutorIdle(service);
        assertTrue(idleCallbacks.get() == 1, mode + " onIdleTimeout() must fire exactly once");
        assertTrue(service.getCurrentMode() == Mode.NONE, mode + " currentMode must reset to NONE");
        assertTrue(!wakeLock.isHeld() && wakeLock.releaseCalls.get() == 1, mode + " wakeLock must be released");
        assertTrue(!wifiLock.isHeld() && wifiLock.releaseCalls.get() == 1, mode + " wifiLock must be released");
        assertTrue(service.stopForegroundCalls.get() >= 1, mode + " stopForeground must be called");
        assertTrue(discoverySocket.isClosed(), mode + " discovery socket must be closed");

        shutdownControlExecutor(service);
        System.out.println("PASS testWifiIdleTimeoutStopsAndReleasesLocks(" + mode + ")");
    }

    private static void testBluetoothIdleTimeoutUsesBoundedAcceptAndReleasesLocks() throws Exception {
        SystemClock.setElapsedRealtimeForTest(50_000L);
        BluetoothAdapter adapter = new BluetoothAdapter();
        BluetoothServerSocket serverSocket = new BluetoothServerSocket();
        adapter.setEnabledForTest(true);
        adapter.setNextServerSocketForTest(serverSocket);
        BluetoothAdapter.setTestAdapter(adapter);

        AudioBridgeService service = new AudioBridgeService();
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        wakeLock.acquire();

        setField(service, "audioManager", new AudioManager());
        setField(service, "wakeLock", wakeLock);
        service.setWirelessIdleTimeoutMs(3_000L);

        int gen = ((AtomicInteger) getField(service, "sessionGen")).incrementAndGet();
        ((AtomicBoolean) getField(service, "running")).set(true);
        setField(service, "currentMode", Mode.BLUETOOTH);
        setField(service, "disconnectedSinceMs", SystemClock.elapsedRealtime());

        AtomicInteger idleCallbacks = new AtomicInteger(0);
        CountDownLatch idleLatch = new CountDownLatch(1);
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {}

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {}

            @Override
            public void onIdleTimeout() {
                idleCallbacks.incrementAndGet();
                idleLatch.countDown();
            }
        });

        Method runBluetoothLoop = AudioBridgeService.class
                .getDeclaredMethod("runBluetoothLoop", int.class);
        runBluetoothLoop.setAccessible(true);

        Thread btThread = new Thread(() -> {
            try {
                runBluetoothLoop.invoke(service, gen);
            } catch (Exception e) {
                throw new RuntimeException(e);
            }
        }, "test-bt-loop");
        setField(service, "workerThread", btThread);
        btThread.start();

        assertTrue(idleLatch.await(2, TimeUnit.SECONDS), "BLUETOOTH should trigger onIdleTimeout()");
        btThread.join(2000);
        assertTrue(!btThread.isAlive(), "BT worker thread must exit");

        waitForControlExecutorIdle(service);
        assertTrue(serverSocket.acceptWithoutTimeoutCalls.get() == 0,
                "BT loop must not call unbounded accept()");
        assertTrue(serverSocket.acceptWithTimeoutCalls.get() >= 3,
                "BT loop should call bounded accept(1000) until timeout, got "
                        + serverSocket.acceptWithTimeoutCalls.get());
        assertTrue(serverSocket.lastAcceptTimeoutMs.get() == 1000,
                "BT accept timeout must be 1000ms, got " + serverSocket.lastAcceptTimeoutMs.get());
        assertTrue(serverSocket.closed.get(), "BT server socket must be closed");
        assertTrue(idleCallbacks.get() == 1, "BLUETOOTH onIdleTimeout() must fire once");
        assertTrue(service.getCurrentMode() == Mode.NONE, "BLUETOOTH currentMode must reset to NONE");
        assertTrue(!wakeLock.isHeld() && wakeLock.releaseCalls.get() == 1, "BT wakeLock must be released");
        assertTrue(service.stopForegroundCalls.get() >= 1, "BT stopForeground must be called");

        shutdownControlExecutor(service);
        System.out.println("PASS testBluetoothIdleTimeoutUsesBoundedAcceptAndReleasesLocks");
    }

    private static void testReconnectResetsIdleTimer() throws Exception {
        SystemClock.setElapsedRealtimeForTest(1_000L);
        AudioBridgeService service = new AudioBridgeService();
        service.setWirelessIdleTimeoutMs(5_000L);
        setField(service, "currentMode", Mode.WIFI);
        setField(service, "disconnectedSinceMs", 1_000L);

        assertTrue(!service.isWirelessIdleExpired(5_999L), "Should not expire before 5000ms");
        assertTrue(service.isWirelessIdleExpired(6_000L), "Should expire at 5000ms");

        Method notifyConnected = AudioBridgeService.class
                .getDeclaredMethod("notifyConnected", boolean.class);
        notifyConnected.setAccessible(true);

        // Reconnect resets timer
        notifyConnected.invoke(service, true);
        assertTrue(service.isConnected(), "Service should report connected");
        assertTrue(!service.isWirelessIdleExpired(100_000L), "Connected session must never expire");

        // Subsequent disconnect starts a fresh timer from current elapsedRealtime()
        SystemClock.setElapsedRealtimeForTest(20_000L);
        notifyConnected.invoke(service, false);
        assertTrue(!service.isConnected(), "Service should report disconnected");
        assertTrue(!service.isWirelessIdleExpired(24_999L), "Fresh timer should not expire before 5000ms");
        assertTrue(service.isWirelessIdleExpired(25_000L), "Fresh timer should expire at 25000ms");

        // Repeated notifyConnected(false) while already disconnected must NOT extend the timer
        SystemClock.setElapsedRealtimeForTest(24_000L);
        notifyConnected.invoke(service, false);
        assertTrue(service.isWirelessIdleExpired(25_000L),
                "Repeated disconnect notification must not reset disconnectedSinceMs");

        shutdownControlExecutor(service);
        System.out.println("PASS testReconnectResetsIdleTimer");
    }

    private static void testUsbModeExemptFromIdleTimeout() throws Exception {
        SystemClock.setElapsedRealtimeForTest(1_000L);
        AudioBridgeService service = new AudioBridgeService();
        service.setWirelessIdleTimeoutMs(100L);
        setField(service, "currentMode", Mode.USB);
        setField(service, "disconnectedSinceMs", 1_000L);

        assertTrue(!AudioBridgeService.isWirelessMode(Mode.USB), "Mode.USB must not be a wireless mode");
        assertTrue(!AudioBridgeService.isWirelessMode(Mode.NONE), "Mode.NONE must not be a wireless mode");
        assertTrue(AudioBridgeService.isWirelessMode(Mode.WIFI), "Mode.WIFI must be a wireless mode");
        assertTrue(AudioBridgeService.isWirelessMode(Mode.WIFI_MIC), "Mode.WIFI_MIC must be a wireless mode");
        assertTrue(AudioBridgeService.isWirelessMode(Mode.BLUETOOTH), "Mode.BLUETOOTH must be a wireless mode");
        assertTrue(!service.isWirelessIdleExpired(10_000_000L), "Mode.USB must stay exempt from idle timeout");

        shutdownControlExecutor(service);
        System.out.println("PASS testUsbModeExemptFromIdleTimeout");
    }

    private static void testNullCallbackDoesNotCrashOnIdleTimeout() throws Exception {
        SystemClock.setElapsedRealtimeForTest(100_000L);
        AudioBridgeService service = new AudioBridgeService();
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
        wakeLock.acquire();
        wifiLock.acquire();

        setField(service, "audioManager", new AudioManager());
        setField(service, "wakeLock", wakeLock);
        setField(service, "wifiLock", wifiLock);
        service.setWirelessIdleTimeoutMs(1_000L);
        service.setCallback(null);

        int gen = ((AtomicInteger) getField(service, "sessionGen")).incrementAndGet();
        ((AtomicBoolean) getField(service, "running")).set(true);
        setField(service, "currentMode", Mode.WIFI_MIC);
        setField(service, "disconnectedSinceMs", 100_000L);

        DatagramSocket discoverySocket = new DatagramSocket(0);
        discoverySocket.setSoTimeout(40);
        setField(service, "udpDiscoverySocket", discoverySocket);

        SystemClock.advanceBy(2_000L);
        Method runWifiDiscoveryLoop = AudioBridgeService.class
                .getDeclaredMethod("runWifiDiscoveryLoop", int.class);
        runWifiDiscoveryLoop.setAccessible(true);
        runWifiDiscoveryLoop.invoke(service, gen);

        waitForControlExecutorIdle(service);
        assertTrue(service.getCurrentMode() == Mode.NONE, "Service must stop even with null callback");
        assertTrue(!wakeLock.isHeld() && !wifiLock.isHeld(), "Locks must be released with null callback");
        assertTrue(service.stopForegroundCalls.get() >= 1, "stopForeground must run with null callback");

        shutdownControlExecutor(service);
        System.out.println("PASS testNullCallbackDoesNotCrashOnIdleTimeout");
    }

    private static void testMicGainClampingAndInvalidSavedPreferences() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        assertFloatEquals(AudioBridgeService.DEFAULT_MIC_GAIN, service.getMicGain(), "Default micGain");

        assertFloatEquals(6.0f, service.setMicGain(0.0f), "Low gain clamps to 6.0f");
        assertFloatEquals(6.0f, service.getMicGain(), "getMicGain reflects clamped low value");

        assertFloatEquals(50.0f, service.setMicGain(99.5f), "High gain clamps to 50.0f");
        assertFloatEquals(50.0f, service.getMicGain(), "getMicGain reflects clamped high value");

        assertFloatEquals(24.0f, service.setMicGain(Float.NaN), "NaN gain falls back to default");
        assertFloatEquals(24.0f, service.setMicGain(Float.POSITIVE_INFINITY), "Infinite gain falls back to default");

        assertFloatEquals(33.0f, service.setMicGain(33.0f), "Valid gain preserved");
        assertFloatEquals(36.0f, service.adjustMicGain(3.0f), "adjustMicGain steps from restored gain");

        // Invalid idle timeout falls back to default 3 minutes
        service.setWirelessIdleTimeoutMs(0L);
        assertTrue(service.getWirelessIdleTimeoutMs() == AudioBridgeService.DEFAULT_WIRELESS_IDLE_TIMEOUT_MS,
                "Zero timeout must fall back to default");
        service.setWirelessIdleTimeoutMs(-500L);
        assertTrue(service.getWirelessIdleTimeoutMs() == AudioBridgeService.DEFAULT_WIRELESS_IDLE_TIMEOUT_MS,
                "Negative timeout must fall back to default");

        // Saved preference parsing fallbacks in MainActivity
        assertTrue(MainActivity.parseSavedMode(null, Mode.WIFI) == Mode.WIFI, "Null mode falls back");
        assertTrue(MainActivity.parseSavedMode("", Mode.WIFI) == Mode.WIFI, "Empty mode falls back");
        assertTrue(MainActivity.parseSavedMode("CORRUPT_MODE", Mode.WIFI) == Mode.WIFI, "Invalid mode falls back");
        assertTrue(MainActivity.parseSavedMode("NONE", Mode.WIFI) == Mode.WIFI, "NONE mode falls back");
        assertTrue(MainActivity.parseSavedMode("USB", Mode.WIFI) == Mode.USB, "USB mode parses");
        assertTrue(MainActivity.parseSavedMode("WIFI_MIC", Mode.WIFI) == Mode.WIFI_MIC, "WIFI_MIC mode parses");
        assertTrue(MainActivity.parseSavedMode("BLUETOOTH", Mode.WIFI) == Mode.BLUETOOTH, "BLUETOOTH mode parses");

        assertFloatEquals(6.0f, MainActivity.parseSavedMicGain(-10.0f), "Negative saved gain clamps to 6.0f");
        assertFloatEquals(50.0f, MainActivity.parseSavedMicGain(120.0f), "Oversized saved gain clamps to 50.0f");
        assertFloatEquals(24.0f, MainActivity.parseSavedMicGain(Float.NaN), "NaN saved gain falls back to 24.0f");
        assertFloatEquals(18.5f, MainActivity.parseSavedMicGain(18.5f), "Valid saved gain preserved");

        shutdownControlExecutor(service);
        System.out.println("PASS testMicGainClampingAndInvalidSavedPreferences");
    }

    private static void waitForControlExecutorIdle(AudioBridgeService service) throws Exception {
        ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
        CountDownLatch drained = new CountDownLatch(1);
        exec.execute(drained::countDown);
        assertTrue(drained.await(3, TimeUnit.SECONDS), "controlExecutor should drain queued stop tasks");
    }

    private static void shutdownControlExecutor(AudioBridgeService service) throws Exception {
        ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
        exec.shutdownNow();
        exec.awaitTermination(2, TimeUnit.SECONDS);
    }

    private static void setField(Object target, String name, Object value) throws Exception {
        Field f = target.getClass().getDeclaredField(name);
        f.setAccessible(true);
        f.set(target, value);
    }

    private static Object getField(Object target, String name) throws Exception {
        Field f = target.getClass().getDeclaredField(name);
        f.setAccessible(true);
        return f.get(target);
    }

    private static void assertTrue(boolean cond, String message) {
        if (!cond) {
            throw new AssertionError("Assertion failed: " + message);
        }
    }

    private static void assertFloatEquals(float expected, float actual, String message) {
        if (Math.abs(expected - actual) > 0.0001f) {
            throw new AssertionError(message + ": expected " + expected + ", got " + actual);
        }
    }
}
