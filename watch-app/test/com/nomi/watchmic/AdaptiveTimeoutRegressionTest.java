package com.nomi.watchmic;

import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothServerSocket;
import android.media.AudioTrack;
import android.net.LocalServerSocket;
import android.system.ErrnoException;
import android.system.OsConstants;
import android.system.StructPollfd;

import java.io.FileDescriptor;
import java.io.IOException;
import java.lang.reflect.Method;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.SocketException;
import java.net.SocketTimeoutException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM regression and benchmark tests for adaptive deadline timeouts in AudioBridgeService:
 * 1. udpDownlinkSocket binds with SO_TIMEOUT = 0 and throws zero SocketTimeoutExceptions during 1,200 ms heartbeats.
 * 2. lastSpkVis clears lazily once > 380 ms pass after the last speaker audio packet without 500 ms socket polling.
 * 3. runWifiDiscoveryLoop computes dynamic SO_TIMEOUT for backoff/mismatch/connected states, skips wifiMismatchLock
 *    when empty, and wakes promptly on peer disconnect via loopback datagram.
 * 4. runWifiLoop disconnected wait uses adaptive deadlines and never re-acquires lockStateMonitor on idle wakeups.
 * 5. runBluetoothLoop passes bounded adaptive timeout to server.accept(timeoutMs) with <= 20 exceptions per 10 min.
 * 6. runUsbLoop bounds Os.poll timeout by computeRemainingWakeLockRenewMs (capped at 30,000 ms), aligns with
 *    WAKE_LOCK_RENEW_INTERVAL_MS, and wakes immediately on stopBridgeInternal teardown.
 * 7. Simulated 60-second before-and-after benchmark asserts >95% wakeup reduction and fails if sub-second/1s polling returns.
 */
public class AdaptiveTimeoutRegressionTest {

    public static void main(String[] args) throws Exception {
        testDownlinkBindsZeroTimeoutAndZeroExceptionsDuring1200msHeartbeats();
        testLastSpkVisStalenessLazyCheckWithoutDownlinkPolling();
        testDiscoveryDynamicTimeoutBackoffMismatchLockSkipAndDisconnectWakeup();
        testWifiDisconnectedIdleWaitDeadlinesAndNoLockStateMonitorContention();
        testBluetoothAdaptiveBoundedAcceptTenMinuteWindow();
        testUsbPollTimeoutClampingAndEdgeCases();
        testUsbPollWakeLockRenewalAlignmentAndImmediateTeardown();
        testSimulated60SecondWindowWakeupAndExceptionBenchmark();
        System.out.println("AdaptiveTimeoutRegressionTest: ALL TESTS PASSED");
    }

    private static void testDownlinkBindsZeroTimeoutAndZeroExceptionsDuring1200msHeartbeats() throws Exception {
        AdaptiveTestService service = new AdaptiveTestService();
        service.allowWifiAudioRecord = true;
        service.wifiPeerTimeoutMs = 60_000L;

        DatagramSocket pcSocket = new DatagramSocket(0, InetAddress.getLoopbackAddress());
        try {
            service.startMode(Mode.WIFI_MIC);
            TestSupport.waitUntil(() -> service.downlinkSocket != null && service.discoverySocket != null,
                    2000, "Mode.WIFI_MIC should bind downlink and discovery sockets");

            TestSupport.assertEquals("udpDownlinkSocket must be requested with SO_TIMEOUT = 0",
                    0L, service.downlinkRequestedTimeoutMs.get());
            TestSupport.assertEquals("udpDownlinkSocket actual SO_TIMEOUT must be 0",
                    0L, service.downlinkSocket.getSoTimeout());

            int gen = ((AtomicInteger) TestSupport.getField(service, "sessionGen")).get();
            InetAddress loopback = InetAddress.getLoopbackAddress();
            byte[] psk = WifiCrypto.generatePsk();
            byte[] wn = WifiCrypto.generateHandshakeNonce();
            byte[] pn = WifiCrypto.generateHandshakeNonce();
            WifiCrypto.Session watchSession = new WifiCrypto.Session(psk, wn, pn);
            WifiCrypto.Session pcSession = new WifiCrypto.Session(psk, wn, pn);
            TestSupport.setField(service, "wifiCryptoSession", watchSession);

            service.fakeClockMs.set(1_000L);
            service.onWifiPeerSeen(loopback, pcSocket.getLocalPort(), gen);
            TestSupport.waitUntil(service::isConnected, 2000, "Mode.WIFI_MIC peer should connect");

            byte[] wire = new byte[128];
            int downPort = service.downlinkSocket.getLocalPort();

            // Send heartbeat #1, wait 1,200 ms (which caused 2 SocketTimeoutExceptions under 500 ms SO_TIMEOUT),
            // then send heartbeat #2 and assert ZERO SocketTimeoutExceptions.
            int len1 = pcSession.encryptDownlinkForTest(
                    Protocol.TYPE_HEARTBEAT, (byte) 0, (byte) 0, (byte) 16, 1, null, 0, 0, wire);
            service.fakeClockMs.set(2_000L);
            pcSocket.send(new DatagramPacket(wire, len1, loopback, downPort));
            TestSupport.waitUntil(() -> getLastWifiPeerSeenMs(service) >= 2_000L, 1000,
                    "Heartbeat #1 should refresh lastWifiPeerSeenMs");

            Thread.sleep(1_200L);

            int len2 = pcSession.encryptDownlinkForTest(
                    Protocol.TYPE_HEARTBEAT, (byte) 0, (byte) 0, (byte) 16, 2, null, 0, 0, wire);
            service.fakeClockMs.set(3_200L);
            pcSocket.send(new DatagramPacket(wire, len2, loopback, downPort));
            TestSupport.waitUntil(() -> getLastWifiPeerSeenMs(service) >= 3_200L, 1000,
                    "Heartbeat #2 should refresh lastWifiPeerSeenMs");

            TestSupport.assertEquals("runWifiDownlinkLoop must throw zero SocketTimeoutExceptions during 1,200 ms heartbeat cycle",
                    0L, service.downlinkSocket.timeoutExceptions.get());
            TestSupport.assertTrue("Downlink socket should have received both heartbeats",
                    service.downlinkSocket.receivedPackets.get() >= 2);
            pcSession.close();
        } finally {
            pcSocket.close();
            service.onDestroy();
        }
        System.out.println("PASS testDownlinkBindsZeroTimeoutAndZeroExceptionsDuring1200msHeartbeats");
    }

    private static void testLastSpkVisStalenessLazyCheckWithoutDownlinkPolling() throws Exception {
        AdaptiveTestService service = new AdaptiveTestService();
        service.allowWifiAudioRecord = true;
        service.wifiPeerTimeoutMs = 60_000L;

        DatagramSocket pcSocket = new DatagramSocket(0, InetAddress.getLoopbackAddress());
        try {
            service.startMode(Mode.WIFI);
            TestSupport.waitUntil(() -> service.downlinkSocket != null, 2000, "Mode.WIFI should bind downlink socket");
            TestSupport.assertEquals("Mode.WIFI downlink SO_TIMEOUT must be 0",
                    0L, service.downlinkSocket.getSoTimeout());

            int gen = ((AtomicInteger) TestSupport.getField(service, "sessionGen")).get();
            InetAddress loopback = InetAddress.getLoopbackAddress();
            byte[] psk = WifiCrypto.generatePsk();
            byte[] wn = WifiCrypto.generateHandshakeNonce();
            byte[] pn = WifiCrypto.generateHandshakeNonce();
            WifiCrypto.Session watchSession = new WifiCrypto.Session(psk, wn, pn);
            WifiCrypto.Session pcSession = new WifiCrypto.Session(psk, wn, pn);
            TestSupport.setField(service, "wifiCryptoSession", watchSession);

            // Provide a non-null AudioTrack so TYPE_SPK_AUDIO updates lastSpkVis and lastSpkAudioMs
            TestSupport.setField(service, "wifiPlayer", new AudioTrack());
            service.fakeClockMs.set(5_000L);
            service.onWifiPeerSeen(loopback, pcSocket.getLocalPort(), gen);
            TestSupport.waitUntil(service::isConnected, 2000, "Mode.WIFI peer should connect");

            // Build loud 16-bit PCM speaker frame (160 samples = 320 bytes)
            byte[] pcm = new byte[320];
            for (int i = 0; i < 160; i++) {
                short sample = (short) ((i % 2 == 0) ? 14000 : -14000);
                pcm[i * 2] = (byte) (sample & 0xFF);
                pcm[i * 2 + 1] = (byte) ((sample >> 8) & 0xFF);
            }
            byte[] wire = new byte[512];
            int pktLen = pcSession.encryptDownlinkForTest(
                    Protocol.TYPE_SPK_AUDIO, Protocol.FLAG_DUPLEX, (byte) 0, (byte) 16, 1, pcm, 0, pcm.length, wire);
            pcSocket.send(new DatagramPacket(wire, pktLen, loopback, service.downlinkSocket.getLocalPort()));

            TestSupport.waitUntil(() -> {
                try {
                    return ((Float) TestSupport.getField(service, "lastSpkVis")) > 0f;
                } catch (Exception e) {
                    return false;
                }
            }, 2000, "TYPE_SPK_AUDIO should populate non-zero lastSpkVis");

            float withinWindow = service.readCurrentSpkVis(5_380L);
            TestSupport.assertTrue("lastSpkVis must remain non-zero at exactly 380 ms, got " + withinWindow,
                    withinWindow > 0f);

            float afterStale = service.readCurrentSpkVis(5_381L);
            TestSupport.assertFloatNear("lastSpkVis must report 0f once > 380 ms pass", 0f, afterStale, 0.0001f);
            TestSupport.assertFloatNear("lastSpkVis field must be lazily cleared to 0f",
                    0f, (Float) TestSupport.getField(service, "lastSpkVis"), 0.0001f);
            TestSupport.assertEquals("Zero downlink SocketTimeoutExceptions during staleness check",
                    0L, service.downlinkSocket.timeoutExceptions.get());
            pcSession.close();
        } finally {
            pcSocket.close();
            service.onDestroy();
        }
        System.out.println("PASS testLastSpkVisStalenessLazyCheckWithoutDownlinkPolling");
    }

    private static void testDiscoveryDynamicTimeoutBackoffMismatchLockSkipAndDisconnectWakeup() throws Exception {
        AdaptiveTestService service = new AdaptiveTestService();
        service.allowWifiAudioRecord = true;
        service.wifiPeerTimeoutMs = 200L;

        try {
            // Part A: Pure deadline computation for backoff, mismatch expiry, and connected bound
            TestSupport.assertEquals("Disconnected 1s backoff timeout",
                    1_000L, service.computeWifiDiscoveryTimeoutMs(true, 1_000L, 1_000L, 1_000L, true));
            TestSupport.assertEquals("Disconnected 2s backoff timeout",
                    2_000L, service.computeWifiDiscoveryTimeoutMs(true, 2_000L, 2_000L, 2_000L, true));
            TestSupport.assertEquals("Disconnected 15s backoff timeout",
                    15_000L, service.computeWifiDiscoveryTimeoutMs(true, 15_000L, 15_000L, 15_000L, true));
            TestSupport.assertEquals("Connected timeout with no mismatch uses coarse ceiling",
                    AudioBridgeService.WIFI_DISCOVERY_MAX_TIMEOUT_MS,
                    service.computeWifiDiscoveryTimeoutMs(false, 20_000L, 15_000L, 15_000L, false));

            // Active HMAC mismatch expiring sooner than next 15s broadcast shortens timeout
            service.wifiKeyMismatchExpireMs = 5_000L;
            service.recordWifiHmacMismatch("192.168.1.50", 10_000L);
            TestSupport.assertTrue("2nd mismatch activates hint",
                    service.recordWifiHmacMismatch("192.168.1.50", 11_000L));
            TestSupport.assertEquals("Active mismatch expiry (5000ms) overrides 15000ms broadcast backoff",
                    5_000L, service.computeWifiDiscoveryTimeoutMs(true, 11_000L, 11_000L, 15_000L, true));
            service.resetWifiHmacMismatch();

            // Part B: Hold wifiMismatchLock on another thread and prove expireWifiHmacMismatchIfNeeded skips it when empty
            Object mismatchLock = TestSupport.getField(service, "wifiMismatchLock");
            CountDownLatch lockHeld = new CountDownLatch(1);
            CountDownLatch releaseLock = new CountDownLatch(1);
            Thread holder = new Thread(() -> {
                synchronized (mismatchLock) {
                    lockHeld.countDown();
                    try {
                        releaseLock.await(5, TimeUnit.SECONDS);
                    } catch (InterruptedException ignored) {}
                }
            }, "test-mismatch-lock-holder");
            holder.setDaemon(true);
            holder.start();
            TestSupport.assertTrue("Mismatch lock holder should acquire lock", lockHeld.await(2, TimeUnit.SECONDS));
            try {
                CountDownLatch expireDone = new CountDownLatch(1);
                Thread caller = new Thread(() -> {
                    service.expireWifiHmacMismatchIfNeeded(50_000L);
                    expireDone.countDown();
                }, "test-mismatch-fastpath");
                caller.setDaemon(true);
                caller.start();
                TestSupport.assertTrue("expireWifiHmacMismatchIfNeeded must skip wifiMismatchLock when empty",
                        expireDone.await(500, TimeUnit.MILLISECONDS));
            } finally {
                releaseLock.countDown();
                holder.join(2000);
            }

            // Part C: Live Mode.WIFI_MIC verifies dynamic SO_TIMEOUT transition & prompt loopback wakeup on disconnect
            service.fakeClockMs.set(1_000L);
            service.startMode(Mode.WIFI_MIC);
            TestSupport.waitUntil(() -> service.discoverySocket != null
                    && service.discoverySocket.appliedTimeouts.contains(1_000),
                    2000, "Disconnected discovery should apply 1000 ms SO_TIMEOUT");
            int broadcastsBeforeConnect = service.broadcastTimestamps.size();

            int gen = ((AtomicInteger) TestSupport.getField(service, "sessionGen")).get();
            byte[] psk = WifiCrypto.generatePsk();
            byte[] wn = WifiCrypto.generateHandshakeNonce();
            byte[] pn = WifiCrypto.generateHandshakeNonce();
            WifiCrypto.Session watchSession = new WifiCrypto.Session(psk, wn, pn);
            TestSupport.setField(service, "wifiCryptoSession", watchSession);
            service.onWifiPeerSeen(InetAddress.getLoopbackAddress(), 19679, gen);
            TestSupport.waitUntil(service::isConnected, 2000, "Peer should connect");

            // Send a harmless 1-byte loopback packet so discovery immediately re-evaluates connected timeout
            try (DatagramSocket nudge = new DatagramSocket()) {
                byte[] b = new byte[]{0};
                nudge.send(new DatagramPacket(b, b.length, InetAddress.getLoopbackAddress(),
                        service.discoverySocket.getLocalPort()));
            }
            TestSupport.waitUntil(() -> service.discoverySocket.lastAppliedTimeoutMs.get()
                            == AudioBridgeService.WIFI_DISCOVERY_MAX_TIMEOUT_MS,
                    2000, "Connected discovery should switch SO_TIMEOUT to coarse ceiling (30000 ms)");

            // Now simulate sudden PC disconnect (peer timeout > 200 ms): runWifiLoop must wake discovery promptly
            // via loopback datagram without waiting 30,000 ms!
            long disconnectWallStartNs = System.nanoTime();
            service.fakeClockMs.addAndGet(service.wifiPeerTimeoutMs + 100L);
            TestSupport.waitUntil(() -> !service.isConnected()
                            && service.broadcastTimestamps.size() > broadcastsBeforeConnect
                            && service.discoverySocket.lastAppliedTimeoutMs.get() == 1_000,
                    2000, "Peer disconnect must wake discovery promptly and resume 1000 ms broadcasts");
            long wakeupWallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - disconnectWallStartNs);
            TestSupport.assertTrue("Discovery must wake far faster than 30 s coarse timeout, took " + wakeupWallMs + " ms",
                    wakeupWallMs < 1_500L);
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testDiscoveryDynamicTimeoutBackoffMismatchLockSkipAndDisconnectWakeup");
    }

    private static void testWifiDisconnectedIdleWaitDeadlinesAndNoLockStateMonitorContention() throws Exception {
        AdaptiveTestService service = new AdaptiveTestService();
        try {
            // Production default wifiIdlePollMs must not be sub-second
            TestSupport.assertTrue("Default wifiIdlePollMs must not impose sub-second polling",
                    service.wifiIdlePollMs >= AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS);

            TestSupport.setField(service, "lastWakeLockRenewMs", 0L);
            TestSupport.assertEquals("Initial disconnected wait should target WAKE_LOCK_RENEW_INTERVAL_MS (120s)",
                    AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS,
                    service.computeWifiIdleWaitMs(0L, 0L));
            TestSupport.setField(service, "lastWakeLockRenewMs", AudioBridgeService.WIFI_IDLE_TIMEOUT_MS - 100_000L);
            TestSupport.assertEquals("Near idle timeout, wait should clamp to remaining idle time",
                    45_000L,
                    service.computeWifiIdleWaitMs(AudioBridgeService.WIFI_IDLE_TIMEOUT_MS - 45_000L, 0L));

            // While renewal is pending on controlExecutor, wait must not spin at 1 ms
            ((AtomicBoolean) TestSupport.getField(service, "wakeLockRenewPending")).set(true);
            TestSupport.assertEquals("In-flight async WakeLock renewal must not cause 1 ms spin",
                    AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS,
                    service.computeWifiIdleWaitMs(AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS, 0L));
            ((AtomicBoolean) TestSupport.getField(service, "wakeLockRenewPending")).set(false);

            // Start disconnected Mode.WIFI and verify releaseWifiLock skips lockStateMonitor when !wifiLockAcquired
            service.startMode(Mode.WIFI);
            TestSupport.waitUntil(() -> service.getCurrentMode() == Mode.WIFI && service.discoverySocket != null,
                    2000, "Mode.WIFI should start");

            Object lockStateMonitor = TestSupport.getField(service, "lockStateMonitor");
            CountDownLatch monitorHeld = new CountDownLatch(1);
            CountDownLatch releaseMonitor = new CountDownLatch(1);
            Thread holder = new Thread(() -> {
                synchronized (lockStateMonitor) {
                    monitorHeld.countDown();
                    try {
                        releaseMonitor.await(5, TimeUnit.SECONDS);
                    } catch (InterruptedException ignored) {}
                }
            }, "test-lockstate-holder");
            holder.setDaemon(true);
            holder.start();
            TestSupport.assertTrue("Lock state holder should acquire lockStateMonitor",
                    monitorHeld.await(2, TimeUnit.SECONDS));

            try {
                Method releaseWifiLock = AudioBridgeService.class.getDeclaredMethod("releaseWifiLock");
                releaseWifiLock.setAccessible(true);
                CountDownLatch releaseDone = new CountDownLatch(1);
                Thread caller = new Thread(() -> {
                    try {
                        releaseWifiLock.invoke(service);
                        releaseDone.countDown();
                    } catch (Exception ignored) {}
                }, "test-release-wifilock-fastpath");
                caller.setDaemon(true);
                caller.start();
                TestSupport.assertTrue("releaseWifiLock must skip lockStateMonitor when wifiLockAcquired is false",
                        releaseDone.await(500, TimeUnit.MILLISECONDS));
            } finally {
                releaseMonitor.countDown();
                holder.join(2000);
            }

            // Verify immediate teardown while blocked in long deadline wait
            long stopStartNs = System.nanoTime();
            service.onDestroy();
            long stopWallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - stopStartNs);
            TestSupport.assertTrue("onDestroy() must return non-blocking (< 50 ms) during long deadline wait, was "
                            + stopWallMs + " ms",
                    stopWallMs < 50L);
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testWifiDisconnectedIdleWaitDeadlinesAndNoLockStateMonitorContention");
    }

    private static void testBluetoothAdaptiveBoundedAcceptTenMinuteWindow() throws Exception {
        AdaptiveTestService service = new AdaptiveTestService();
        service.btIdleTimeoutMs = AudioBridgeService.BT_IDLE_TIMEOUT_MS; // full 10 minutes (600,000 ms)

        BluetoothAdapter adapter = new BluetoothAdapter();
        BluetoothServerSocket serverSocket = new BluetoothServerSocket();
        serverSocket.onAcceptTimeoutHook = () -> {
            int usedTimeout = serverSocket.lastAcceptTimeoutMs.get();
            // Wait briefly when crossing WakeLock renewal boundary so async controlExecutor completes renewal
            if (service.fakeClockMs.get() >= AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS
                    && ((AtomicBoolean) TestSupport.getField(service, "wakeLockRenewPending")).get()) {
                long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(500);
                while (((AtomicBoolean) TestSupport.getField(service, "wakeLockRenewPending")).get()
                        && System.nanoTime() < deadline) {
                    try {
                        Thread.sleep(2);
                    } catch (InterruptedException ignored) {
                        break;
                    }
                }
            }
            service.fakeClockMs.addAndGet(usedTimeout);
        };
        adapter.setEnabledForTest(true);
        adapter.setNextServerSocketForTest(serverSocket);
        service.bluetoothAdapter = adapter;

        CountDownLatch stoppedLatch = new CountDownLatch(1);
        AtomicReference<Mode> stoppedModeRef = new AtomicReference<>();
        service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
            @Override
            public void onSessionStopped(Mode stoppedMode) {
                stoppedModeRef.set(stoppedMode);
                stoppedLatch.countDown();
            }
        });

        try {
            service.startMode(Mode.BLUETOOTH);
            TestSupport.assertTrue("Bluetooth session must stop cleanly at 10-minute idle timeout",
                    stoppedLatch.await(3, TimeUnit.SECONDS));
            TestSupport.assertTrue("onSessionStopped must report Mode.BLUETOOTH",
                    stoppedModeRef.get() == Mode.BLUETOOTH);
            TestSupport.assertEquals("Unbounded accept() must never be called",
                    0L, serverSocket.acceptWithoutTimeoutCalls.get());
            int acceptCalls = serverSocket.acceptWithTimeoutCalls.get();
            TestSupport.assertTrue("10-minute BT idle accept exceptions must be <= 20 (was 600), got " + acceptCalls,
                    acceptCalls > 0 && acceptCalls <= 20);
            TestSupport.assertTrue("WakeLock must be renewed across 10-minute window (acquires="
                            + service.testWakeLock.acquireCalls.get() + ")",
                    service.testWakeLock.acquireCalls.get() >= 5);
            TestSupport.assertEquals("Renewed WakeLock must remain bounded",
                    AudioBridgeService.WAKE_LOCK_TIMEOUT_MS, service.testWakeLock.lastAcquireTimeoutMs);
            TestSupport.assertTrue("WakeLock must be released on BT idle timeout", !service.testWakeLock.isHeld());
            System.out.println("PASS testBluetoothAdaptiveBoundedAcceptTenMinuteWindow (acceptExceptions="
                    + acceptCalls + "/10min, wakeLockAcquires=" + service.testWakeLock.acquireCalls.get() + ")");
        } finally {
            service.onDestroy();
        }
    }

    private static void testUsbPollTimeoutClampingAndEdgeCases() throws Exception {
        AdaptiveTestService service = new AdaptiveTestService();
        try {
            TestSupport.assertEquals("Default usbPollMaxTimeoutMs must match USB_POLL_MAX_TIMEOUT_MS (30,000 ms)",
                    AudioBridgeService.USB_POLL_MAX_TIMEOUT_MS, service.usbPollMaxTimeoutMs);

            // Cap at 30,000 ms when wake-lock renewal is 120,000 ms away
            TestSupport.setField(service, "lastWakeLockRenewMs", 0L);
            TestSupport.assertEquals("Initial USB poll timeout must cap at 30,000 ms",
                    AudioBridgeService.USB_POLL_MAX_TIMEOUT_MS, service.computeUsbPollTimeoutMs(0L));

            // Bound to exact remaining wake-lock renewal time when < 30,000 ms
            TestSupport.assertEquals("USB poll timeout must align to remaining 5,000 ms before wake-lock renewal",
                    5_000L, service.computeUsbPollTimeoutMs(AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS - 5_000L));

            // Floor at 1 ms when renewal deadline is reached or exceeded
            TestSupport.assertEquals("USB poll timeout must floor at 1 ms at renewal deadline",
                    1L, service.computeUsbPollTimeoutMs(AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS));
            TestSupport.assertEquals("USB poll timeout must floor at 1 ms past renewal deadline",
                    1L, service.computeUsbPollTimeoutMs(AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS + 10_000L));

            // In-flight async wake-lock renewal must not cause 1 ms spin
            ((AtomicBoolean) TestSupport.getField(service, "wakeLockRenewPending")).set(true);
            TestSupport.assertEquals("In-flight async wake-lock renewal must cap at 30,000 ms instead of spinning",
                    AudioBridgeService.USB_POLL_MAX_TIMEOUT_MS,
                    service.computeUsbPollTimeoutMs(AudioBridgeService.WAKE_LOCK_RENEW_INTERVAL_MS));
            ((AtomicBoolean) TestSupport.getField(service, "wakeLockRenewPending")).set(false);

            // Null wakeLock returns Long.MAX_VALUE from computeRemainingWakeLockRenewMs -> must clamp to 30,000 ms without overflow
            Object savedWakeLock = TestSupport.getField(service, "wakeLock");
            TestSupport.setField(service, "wakeLock", null);
            TestSupport.assertEquals("Null wakeLock must clamp to 30,000 ms without integer overflow",
                    AudioBridgeService.USB_POLL_MAX_TIMEOUT_MS, service.computeUsbPollTimeoutMs(0L));
            TestSupport.setField(service, "wakeLock", savedWakeLock);

            // Destroying state returns Long.MAX_VALUE from computeRemainingWakeLockRenewMs -> must clamp to 30,000 ms
            AtomicBoolean destroying = (AtomicBoolean) TestSupport.getField(service, "destroying");
            destroying.set(true);
            TestSupport.assertEquals("Destroying state must clamp to 30,000 ms without integer overflow",
                    AudioBridgeService.USB_POLL_MAX_TIMEOUT_MS, service.computeUsbPollTimeoutMs(0L));
            destroying.set(false);

            // Non-positive tunable cap must still clamp to 1 ms floor
            service.usbPollMaxTimeoutMs = 0;
            TestSupport.assertEquals("Zero usbPollMaxTimeoutMs must clamp to 1 ms floor",
                    1L, service.computeUsbPollTimeoutMs(0L));
            service.usbPollMaxTimeoutMs = -100;
            TestSupport.assertEquals("Negative usbPollMaxTimeoutMs must clamp to 1 ms floor",
                    1L, service.computeUsbPollTimeoutMs(0L));
        } finally {
            service.onDestroy();
        }
        System.out.println("PASS testUsbPollTimeoutClampingAndEdgeCases");
    }

    private static void testUsbPollWakeLockRenewalAlignmentAndImmediateTeardown() throws Exception {
        final List<Integer> observedTimeouts = Collections.synchronizedList(new ArrayList<>());
        final CountDownLatch blockedInLongPollLatch = new CountDownLatch(1);
        final AtomicReference<String> teardownWakeReason = new AtomicReference<>("none");
        final AtomicReference<PollableLocalServerSocket> serverRef = new AtomicReference<>();

        UsbPollTestService service = new UsbPollTestService() {
            private int pollStep = 0;

            @Override
            LocalServerSocket createUsbServerSocket(String name) throws IOException {
                PollableLocalServerSocket ss = new PollableLocalServerSocket(name);
                serverRef.set(ss);
                return ss;
            }

            @Override
            int pollUsbServerFd(StructPollfd[] pollFds, int timeoutMs) throws ErrnoException {
                observedTimeouts.add(timeoutMs);
                pollStep++;

                // Window 1 (0 -> 120,000 ms): 4 x 30,000 ms timeouts, then async wake-lock renewal at 120,000 ms
                if (pollStep <= 4) {
                    fakeClockMs.addAndGet(timeoutMs);
                    return 0;
                }

                // Wait for async wake-lock renewal triggered at 120,000 ms before entering Window 2
                if (pollStep == 5) {
                    waitForWakeLockRenewal(this);
                    // Simulate a 10,000 ms mid-interval wakeup to verify alignment onto the 240,000 ms deadline
                    fakeClockMs.addAndGet(10_000L);
                    return 0;
                }

                // Window 2 (130,000 -> 240,000 ms): 30,000 + 30,000 + 30,000 + 20,000 = 110,000 ms
                if (pollStep <= 9) {
                    fakeClockMs.addAndGet(timeoutMs);
                    return 0;
                }

                // Wait for async wake-lock renewal triggered at 240,000 ms, then block in a 30,000 ms poll for teardown test
                if (pollStep == 10) {
                    waitForWakeLockRenewal(this);
                }

                blockedInLongPollLatch.countDown();
                PollableLocalServerSocket ss = serverRef.get();
                try {
                    if (ss != null && ss.closedLatch.await(timeoutMs, TimeUnit.MILLISECONDS)) {
                        teardownWakeReason.set("POLLHUP");
                        pollFds[0].revents = (short) OsConstants.POLLHUP;
                        return 1;
                    }
                    teardownWakeReason.set("TIMEOUT");
                    return 0;
                } catch (InterruptedException e) {
                    teardownWakeReason.set("EINTR");
                    throw new ErrnoException("poll", OsConstants.EINTR);
                }
            }
        };

        try {
            service.startMode(Mode.USB);
            TestSupport.assertTrue("runUsbLoop must reach blocking 30,000 ms poll after two renewal windows",
                    blockedInLongPollLatch.await(3, TimeUnit.SECONDS));

            // Verify Window 1 timeouts (4 x 30,000 ms -> <= 2 wakeups/min)
            TestSupport.assertTrue("Expected at least 10 poll calls, got " + observedTimeouts.size(),
                    observedTimeouts.size() >= 10);
            for (int i = 0; i < 4; i++) {
                TestSupport.assertEquals("Window 1 poll #" + (i + 1) + " must be 30,000 ms",
                        AudioBridgeService.USB_POLL_MAX_TIMEOUT_MS, observedTimeouts.get(i).intValue());
            }
            // Verify Window 2 alignment: after 10s offset at step 5, steps 6..8 are 30,000 ms and step 9 aligns to 20,000 ms
            TestSupport.assertEquals("Window 2 poll after 10s offset must be 30,000 ms",
                    30_000L, observedTimeouts.get(5).intValue());
            TestSupport.assertEquals("Window 2 poll #2 must be 30,000 ms",
                    30_000L, observedTimeouts.get(6).intValue());
            TestSupport.assertEquals("Window 2 poll #3 must be 30,000 ms",
                    30_000L, observedTimeouts.get(7).intValue());
            TestSupport.assertEquals("Window 2 final poll must align exactly to 20,000 ms renewal deadline",
                    20_000L, observedTimeouts.get(8).intValue());
            // Step 10 (after 240s renewal) must return to 30,000 ms
            TestSupport.assertEquals("Post-renewal blocking poll must use 30,000 ms timeout",
                    AudioBridgeService.USB_POLL_MAX_TIMEOUT_MS, observedTimeouts.get(9).intValue());

            // Verify wake lock was renewed across both 120s intervals (initial + 120s + 240s = 3 acquires)
            TestSupport.assertTrue("WakeLock must be renewed across 240s USB window (acquires="
                            + service.testWakeLock.acquireCalls.get() + ")",
                    service.testWakeLock.acquireCalls.get() >= 3);
            TestSupport.assertEquals("Renewed WakeLock must remain bounded",
                    AudioBridgeService.WAKE_LOCK_TIMEOUT_MS, service.testWakeLock.lastAcquireTimeoutMs);

            // Verify stopBridgeInternal() immediately wakes Os.poll during 30,000 ms wait and joins workerThread
            Method stopBridgeInternal = AudioBridgeService.class.getDeclaredMethod("stopBridgeInternal");
            stopBridgeInternal.setAccessible(true);
            long stopStartNs = System.nanoTime();
            stopBridgeInternal.invoke(service);
            long stopWallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - stopStartNs);

            TestSupport.assertTrue("stopBridgeInternal() must wake 30,000 ms USB poll immediately (< 500 ms), took "
                            + stopWallMs + " ms",
                    stopWallMs < 500L);
            TestSupport.assertTrue("USB server socket must be closed on stopBridgeInternal()",
                    serverRef.get() != null && serverRef.get().closed.get());
            String reason = teardownWakeReason.get();
            TestSupport.assertTrue("USB poll must wake via POLLHUP or EINTR on stopBridgeInternal(), got " + reason,
                    "POLLHUP".equals(reason) || "EINTR".equals(reason));
            TestSupport.assertTrue("WakeLock must be released on stopBridgeInternal()", !service.testWakeLock.isHeld());

            System.out.println("PASS testUsbPollWakeLockRenewalAlignmentAndImmediateTeardown (stopWallMs="
                    + stopWallMs + " ms, wakeReason=" + reason + ", wakeLockAcquires="
                    + service.testWakeLock.acquireCalls.get() + ")");
        } finally {
            service.onDestroy();
        }
    }

    private static void waitForWakeLockRenewal(AudioBridgeService service) {
        try {
            AtomicBoolean pending = (AtomicBoolean) TestSupport.getField(service, "wakeLockRenewPending");
            long deadline = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(500);
            while (pending.get() && System.nanoTime() < deadline) {
                Thread.sleep(2);
            }
        } catch (Exception ignored) {}
    }

    private static void testSimulated60SecondWindowWakeupAndExceptionBenchmark() throws Exception {
        AdaptiveTestService service = new AdaptiveTestService();
        try {
            final long windowMs = 60_000L;

            // --- Legacy fixed sub-second baseline over 60 seconds ---
            final int baselineDownlinkDisconnectedExceptions = (int) (windowMs / 500L);        // 120 (2.00 Hz)
            final int baselineDiscoveryExceptions = (int) (windowMs / 800L);                   // 75  (1.25 Hz)
            final int baselineWifiIdleMonitorWakeups = (int) (windowMs / 250L);                // 240 (4.00 Hz)
            final int baselineDisconnectedWifiWakeups =
                    baselineDownlinkDisconnectedExceptions + baselineDiscoveryExceptions + baselineWifiIdleMonitorWakeups; // 435 (7.25 Hz)
            final int baselineWifiMicDownlinkExceptions = (int) ((windowMs / 1_200L) * 2L);    // 100 (1.67 Hz)
            final int baselineWifiMicTotalExceptions =
                    baselineWifiMicDownlinkExceptions + baselineDiscoveryExceptions;           // 175 (2.92 Hz)
            final int baselineBtAcceptExceptions = (int) (windowMs / 1_000L);                  // 60  (1.00 Hz)
            final int baselineUsbPollWakeups = (int) (windowMs / 1_000L);                      // 60  (1.00 Hz)

            // --- Adaptive deadline simulation using AudioBridgeService's actual production defaults ---
            // 1. Disconnected Wi-Fi (60 s steady-state after discovery backoff reaches WIFI_DISCOVERY_MAX_INTERVAL_MS)
            int adaptiveDownlinkExceptions = 0; // SO_TIMEOUT = 0 -> zero timeout exceptions

            int adaptiveDiscoveryDisconnectedWakeups = 0;
            long discNow = 30_000L;
            long discEnd = discNow + windowMs;
            long lastHello = discNow;
            long interval = AudioBridgeService.WIFI_DISCOVERY_MAX_INTERVAL_MS;
            while (discNow < discEnd) {
                int timeout = service.computeWifiDiscoveryTimeoutMs(true, discNow, lastHello, interval, true);
                TestSupport.assertTrue("Discovery backoff timeout must not revert to sub-second polling, got " + timeout,
                        timeout >= 1_000);
                discNow += timeout;
                if (discNow <= discEnd) {
                    adaptiveDiscoveryDisconnectedWakeups++;
                    lastHello = discNow;
                }
            }

            int adaptiveWifiIdleWakeups = 0;
            long idleNow = 30_000L;
            long idleEnd = idleNow + windowMs;
            TestSupport.setField(service, "lastWakeLockRenewMs", 0L);
            while (idleNow < idleEnd) {
                long waitMs = service.computeWifiIdleWaitMs(idleNow, 0L);
                TestSupport.assertTrue("Wi-Fi idle monitor wait must not revert to 250 ms polling, got " + waitMs,
                        waitMs >= 10_000L);
                idleNow += waitMs;
                if (idleNow <= idleEnd) {
                    adaptiveWifiIdleWakeups++;
                    TestSupport.setField(service, "lastWakeLockRenewMs", idleNow);
                }
            }
            int adaptiveDisconnectedWifiWakeups =
                    adaptiveDownlinkExceptions + adaptiveDiscoveryDisconnectedWakeups + adaptiveWifiIdleWakeups;

            // 2. Connected Mode.WIFI_MIC (60 s with 1,200 ms heartbeats)
            int adaptiveWifiMicDownlinkExceptions = 0; // SO_TIMEOUT = 0 -> zero timeout exceptions
            int adaptiveDiscoveryConnectedExceptions = 0;
            long connNow = 0L;
            while (connNow < windowMs) {
                int timeout = service.computeWifiDiscoveryTimeoutMs(false, connNow, 0L, 1_000L, false);
                TestSupport.assertTrue("Connected discovery timeout must not revert to 800 ms polling, got " + timeout,
                        timeout >= 15_000);
                connNow += timeout;
                if (connNow <= windowMs) {
                    adaptiveDiscoveryConnectedExceptions++;
                }
            }
            int adaptiveWifiMicTotalExceptions =
                    adaptiveWifiMicDownlinkExceptions + adaptiveDiscoveryConnectedExceptions;

            // 3. Disconnected Bluetooth (60 s)
            int adaptiveBtAcceptExceptions = 0;
            long btNow = 0L;
            TestSupport.setField(service, "lastWakeLockRenewMs", 0L);
            while (btNow < windowMs) {
                int timeout = service.computeBtAcceptTimeoutMs(btNow, 0L);
                TestSupport.assertTrue("BT accept timeout must not revert to 1000 ms polling, got " + timeout,
                        timeout >= 15_000);
                btNow += timeout;
                if (btNow <= windowMs) {
                    adaptiveBtAcceptExceptions++;
                }
            }

            // 4. USB listener polling (60 s idle listening or active USB streaming)
            int adaptiveUsbPollWakeups = 0;
            long usbNow = 0L;
            TestSupport.setField(service, "lastWakeLockRenewMs", 0L);
            while (usbNow < windowMs) {
                int timeout = service.computeUsbPollTimeoutMs(usbNow);
                TestSupport.assertTrue("USB poll timeout must not revert to 1000 ms polling, got " + timeout,
                        timeout >= 15_000);
                usbNow += timeout;
                if (usbNow <= windowMs) {
                    adaptiveUsbPollWakeups++;
                }
            }

            double disconnectedHz = adaptiveDisconnectedWifiWakeups / 60.0;
            double wakeupReductionPct = 100.0 * (1.0 - (adaptiveDisconnectedWifiWakeups / (double) baselineDisconnectedWifiWakeups));

            TestSupport.assertEquals("Downlink timeout exceptions must be 0", 0L, adaptiveDownlinkExceptions);
            TestSupport.assertEquals("Connected WIFI_MIC downlink timeout exceptions must be 0",
                    0L, adaptiveWifiMicDownlinkExceptions);
            TestSupport.assertTrue("Disconnected Wi-Fi wakeups must drop below 0.1 Hz (< 6/60s), got "
                            + adaptiveDisconnectedWifiWakeups + " (" + disconnectedHz + " Hz)",
                    adaptiveDisconnectedWifiWakeups < 6);
            TestSupport.assertTrue("Disconnected Wi-Fi wakeups must drop by > 95%, got " + wakeupReductionPct + "%",
                    wakeupReductionPct > 95.0);
            TestSupport.assertTrue("Connected WIFI_MIC discovery timeouts must be <= 2 per 60s, got "
                            + adaptiveDiscoveryConnectedExceptions,
                    adaptiveDiscoveryConnectedExceptions <= 2);
            TestSupport.assertTrue("Bluetooth idle accept exceptions must be <= 2 per 60s, got "
                            + adaptiveBtAcceptExceptions,
                    adaptiveBtAcceptExceptions <= 2);
            TestSupport.assertTrue("USB poll wakeups must be <= 2 per 60s, got " + adaptiveUsbPollWakeups,
                    adaptiveUsbPollWakeups <= 2);

            System.out.println("PASS testSimulated60SecondWindowWakeupAndExceptionBenchmark "
                    + "(disconnectedWifiWakeups: " + baselineDisconnectedWifiWakeups + " -> " + adaptiveDisconnectedWifiWakeups
                    + " [-" + String.format(java.util.Locale.US, "%.1f", wakeupReductionPct) + "%], "
                    + "wifiMicExceptions: " + baselineWifiMicTotalExceptions + " -> " + adaptiveWifiMicTotalExceptions
                    + ", btAcceptExceptions: " + baselineBtAcceptExceptions + " -> " + adaptiveBtAcceptExceptions
                    + ", usbPollWakeups: " + baselineUsbPollWakeups + " -> " + adaptiveUsbPollWakeups + ")");
        } finally {
            service.onDestroy();
        }
    }

    private static long getLastWifiPeerSeenMs(AudioBridgeService service) {
        try {
            return ((Long) TestSupport.getField(service, "lastWifiPeerSeenMs")).longValue();
        } catch (Exception e) {
            return 0L;
        }
    }

    private static final class CountingDatagramSocket extends DatagramSocket {
        final AtomicInteger timeoutExceptions = new AtomicInteger(0);
        final AtomicInteger receivedPackets = new AtomicInteger(0);
        final AtomicInteger lastAppliedTimeoutMs = new AtomicInteger(-1);
        final List<Integer> appliedTimeouts = Collections.synchronizedList(new ArrayList<>());

        CountingDatagramSocket() throws SocketException {
            super(0, InetAddress.getLoopbackAddress());
        }

        @Override
        public synchronized void setSoTimeout(int timeout) throws SocketException {
            super.setSoTimeout(timeout);
            lastAppliedTimeoutMs.set(timeout);
            appliedTimeouts.add(timeout);
        }

        @Override
        public synchronized void receive(DatagramPacket p) throws IOException {
            try {
                super.receive(p);
                receivedPackets.incrementAndGet();
            } catch (SocketTimeoutException e) {
                timeoutExceptions.incrementAndGet();
                throw e;
            }
        }
    }

    private static final class AdaptiveTestService extends ServiceTestSupport.BaseTestableAudioBridgeService {
        final AtomicInteger downlinkRequestedTimeoutMs = new AtomicInteger(-1);
        volatile CountingDatagramSocket downlinkSocket;
        volatile CountingDatagramSocket discoverySocket;

        AdaptiveTestService() {
            super(5L);
        }

        @Override
        DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen) throws IOException {
            CountingDatagramSocket sock = new CountingDatagramSocket();
            if (broadcast) {
                sock.setBroadcast(true);
            }
            sock.setSoTimeout(timeoutMs);
            if (port == Protocol.UDP_DOWNLINK_PORT) {
                downlinkRequestedTimeoutMs.set(timeoutMs);
                downlinkSocket = sock;
            } else if (port == Protocol.UDP_DISCOVERY_PORT) {
                discoverySocket = sock;
            }
            return sock;
        }
    }

    private static final class PollableLocalServerSocket extends LocalServerSocket {
        final FileDescriptor fakeFd = new FileDescriptor();
        final CountDownLatch closedLatch = new CountDownLatch(1);

        PollableLocalServerSocket(String name) throws IOException {
            super(name);
        }

        @Override
        public FileDescriptor getFileDescriptor() {
            return fakeFd;
        }

        @Override
        public void close() throws IOException {
            super.close();
            closedLatch.countDown();
        }
    }

    private static class UsbPollTestService extends ServiceTestSupport.BaseTestableAudioBridgeService {
        UsbPollTestService() {
            super(5L);
        }
    }
}
