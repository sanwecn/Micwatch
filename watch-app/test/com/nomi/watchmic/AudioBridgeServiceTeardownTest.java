package com.nomi.watchmic;

import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.AudioTrack;
import android.net.LocalServerSocket;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

import java.lang.reflect.Method;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit test harness verifying non-blocking AudioBridgeService teardown,
 * background cleanup on controlExecutor, stopBridge deduplication, and post-destroy guards.
 */
public class AudioBridgeServiceTeardownTest {

    public static void main(String[] args) throws Exception {
        boolean benchmarkOnly = args.length > 0 && "--benchmark-only".equals(args[0]);
        if (benchmarkOnly) {
            long wallMs = runBlockedThreadsTeardown(false);
            System.out.println("BASELINE_ONDESTROY_MS=" + wallMs);
            return;
        }

        testOnDestroyNonBlockingWithBlockedThreads();
        testOnDestroyInterruptsAndJoinsCleanly();
        testPostDestroyGuardsAndStopDeduplication();
        testConcurrentStartModeAndOnDestroy();
        testOnDestroyDoesNotContendWithInFlightStopBridgeInternal();
        testAdjustMicGainClampsToBounds();
        testCleanupOnWorkerExitOrderingAndDestroyingGuard();
        testWifiPeerAndDuplexTeardownHelpers();
        System.out.println("ALL TESTS PASSED");
    }

    private static void testOnDestroyNonBlockingWithBlockedThreads() throws Exception {
        long wallMs = runBlockedThreadsTeardown(true);
        System.out.println("PASS testOnDestroyNonBlockingWithBlockedThreads (onDestroy=" + wallMs + " ms)");
    }

    private static long runBlockedThreadsTeardown(boolean enforceAssertions) throws Exception {
        AudioBridgeService service = new AudioBridgeService();

        AudioManager audioManager = new AudioManager();
        audioManager.setMode(0);
        audioManager.setSpeakerphoneOn(false);
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        wakeLock.acquire();
        WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
        wifiLock.acquire();

        TestSupport.setField(service, "audioManager", audioManager);
        TestSupport.setField(service, "savedAudioMode", 3);
        TestSupport.setField(service, "savedSpeakerphone", true);
        TestSupport.setField(service, "wakeLock", wakeLock);
        TestSupport.setField(service, "wifiLock", wifiLock);
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        TestSupport.setField(service, "currentMode", Mode.WIFI);

        LocalServerSocket usbServer = new LocalServerSocket(Protocol.USB_SOCKET_NAME);
        DatagramSocket udpUplink = new DatagramSocket(0);
        TestSupport.setField(service, "usbServerSocket", usbServer);
        TestSupport.setField(service, "udpUplinkSocket", udpUplink);

        CountDownLatch allStarted = new CountDownLatch(4);
        CountDownLatch releaseBlock = new CountDownLatch(1);
        AtomicInteger interruptCount = new AtomicInteger(0);

        Thread usbSession = spawnUninterruptibleBlockedThread("test-usb-session", allStarted, releaseBlock, interruptCount);
        Thread worker = spawnUninterruptibleBlockedThread("test-worker", allStarted, releaseBlock, interruptCount);
        Thread downlink = spawnUninterruptibleBlockedThread("test-downlink", allStarted, releaseBlock, interruptCount);
        Thread discovery = spawnUninterruptibleBlockedThread("test-discovery", allStarted, releaseBlock, interruptCount);

        TestSupport.setField(service, "usbSessionThread", usbSession);
        TestSupport.setField(service, "workerThread", worker);
        TestSupport.setField(service, "downlinkThread", downlink);
        TestSupport.setField(service, "discoveryThread", discovery);

        TestSupport.assertTrue("All 4 simulated worker threads should start", allStarted.await(2, TimeUnit.SECONDS));

        // Release blocked threads after 1.7s so each join() hits its full timeout (1500/1500/1200/1200ms = 5400ms total)
        // when executed sequentially, while ensuring threads eventually exit cleanly.
        Thread releaser = new Thread(() -> {
            try {
                Thread.sleep(6000);
            } catch (InterruptedException ignored) {
            }
            releaseBlock.countDown();
        }, "test-releaser");
        releaser.setDaemon(true);
        releaser.start();

        long startNs = System.nanoTime();
        service.onDestroy();
        long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);

        if (!enforceAssertions) {
            releaseBlock.countDown();
            ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
            exec.awaitTermination(10, TimeUnit.SECONDS);
            usbSession.join(2000);
            worker.join(2000);
            downlink.join(2000);
            discovery.join(2000);
            return wallMs;
        }

        TestSupport.assertTrue("onDestroy() must return in < 50 ms on main thread, was " + wallMs + " ms", wallMs < 50);
        TestSupport.assertTrue("onDestroy() must call stopForeground(STOP_FOREGROUND_REMOVE) immediately", service.stopForegroundCalls.get() >= 1);
        TestSupport.assertTrue("super.onDestroy() must be called once", service.onDestroyCalls.get() == 1);
        TestSupport.assertTrue("currentMode must be reset to NONE immediately", service.getCurrentMode() == Mode.NONE);
        TestSupport.assertTrue("running must be false immediately", !((AtomicBoolean) TestSupport.getField(service, "running")).get());
        TestSupport.assertTrue("usbServerSocket must be closed immediately", usbServer.closed.get());
        TestSupport.assertTrue("udpUplinkSocket must be closed immediately", udpUplink.isClosed());

        // Now allow the simulated blocked threads to finish so controlExecutor completes cleanup quickly
        releaseBlock.countDown();

        ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
        TestSupport.assertTrue("controlExecutor must be shut down by onDestroy()", exec.isShutdown());
        TestSupport.assertTrue("controlExecutor must terminate cleanly", exec.awaitTermination(5, TimeUnit.SECONDS));

        TestSupport.assertTrue("All 4 threads must have been interrupted, got " + interruptCount.get(), interruptCount.get() >= 4);
        TestSupport.assertTrue("All 4 worker threads must be joined and dead",
                !usbSession.isAlive() && !worker.isAlive() && !downlink.isAlive() && !discovery.isAlive());
        TestSupport.assertTrue("All 4 thread references must be cleared",
                TestSupport.getField(service, "usbSessionThread") == null
                && TestSupport.getField(service, "workerThread") == null
                && TestSupport.getField(service, "downlinkThread") == null
                && TestSupport.getField(service, "discoveryThread") == null);
        TestSupport.assertTrue("restoreAudioRouting() must restore savedAudioMode and savedSpeakerphone",
                audioManager.mode == 3 && audioManager.speakerphoneOn);
        TestSupport.assertTrue("wakeLock must be released once", !wakeLock.isHeld() && wakeLock.releaseCalls.get() == 1);
        TestSupport.assertTrue("wifiLock must be released once", !wifiLock.isHeld() && wifiLock.releaseCalls.get() == 1);

        return wallMs;
    }

    private static void testOnDestroyInterruptsAndJoinsCleanly() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        AudioManager audioManager = new AudioManager();
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        wakeLock.acquire();
        WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
        wifiLock.acquire();

        TestSupport.setField(service, "audioManager", audioManager);
        TestSupport.setField(service, "savedAudioMode", 2);
        TestSupport.setField(service, "savedSpeakerphone", true);
        TestSupport.setField(service, "wakeLock", wakeLock);
        TestSupport.setField(service, "wifiLock", wifiLock);
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        TestSupport.setField(service, "currentMode", Mode.USB);

        CountDownLatch started = new CountDownLatch(4);
        Thread t1 = spawnInterruptibleThread("t-usb", started);
        Thread t2 = spawnInterruptibleThread("t-worker", started);
        Thread t3 = spawnInterruptibleThread("t-down", started);
        Thread t4 = spawnInterruptibleThread("t-disc", started);

        TestSupport.setField(service, "usbSessionThread", t1);
        TestSupport.setField(service, "workerThread", t2);
        TestSupport.setField(service, "downlinkThread", t3);
        TestSupport.setField(service, "discoveryThread", t4);

        TestSupport.assertTrue("Interruptible threads should start", started.await(2, TimeUnit.SECONDS));

        long startNs = System.nanoTime();
        service.onDestroy();
        long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);
        TestSupport.assertTrue("onDestroy() must return in < 50 ms, was " + wallMs + " ms", wallMs < 50);

        ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
        TestSupport.assertTrue("controlExecutor should finish quickly for interruptible threads", exec.awaitTermination(2, TimeUnit.SECONDS));
        TestSupport.assertTrue("All interruptible threads must terminate", !t1.isAlive() && !t2.isAlive() && !t3.isAlive() && !t4.isAlive());
        TestSupport.assertTrue("Audio routing must be restored", audioManager.mode == 2 && audioManager.speakerphoneOn);
        TestSupport.assertTrue("Locks must be released", !wakeLock.isHeld() && !wifiLock.isHeld());

        System.out.println("PASS testOnDestroyInterruptsAndJoinsCleanly (onDestroy=" + wallMs + " ms)");
    }

    private static void testPostDestroyGuardsAndStopDeduplication() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        AudioManager audioManager = new AudioManager();
        TestSupport.setField(service, "audioManager", audioManager);

        // Hold controlExecutor briefly so repeated stopBridge() calls queue up and deduplicate
        ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
        CountDownLatch blockerEntered = new CountDownLatch(1);
        CountDownLatch releaseBlocker = new CountDownLatch(1);
        exec.execute(() -> {
            blockerEntered.countDown();
            try {
                releaseBlocker.await(2, TimeUnit.SECONDS);
            } catch (InterruptedException ignored) {
            }
        });
        TestSupport.assertTrue("Blocker task should start", blockerEntered.await(2, TimeUnit.SECONDS));

        service.stopBridge();
        service.stopBridge();
        service.stopBridge();

        long startNs = System.nanoTime();
        service.onDestroy();
        long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);
        TestSupport.assertTrue("onDestroy() with busy controlExecutor must return in < 50 ms, was " + wallMs + " ms", wallMs < 50);

        // Post-destroy calls must be safe no-ops (no RejectedExecutionException)
        service.startMode(Mode.USB);
        service.stopBridge();
        service.resetUsbClient();

        releaseBlocker.countDown();
        TestSupport.assertTrue("controlExecutor must terminate cleanly", exec.awaitTermination(3, TimeUnit.SECONDS));
        // All 3 stopBridge() calls + onDestroy() should have deduplicated into a single stopBridgeInternal() call
        TestSupport.assertTrue("Expected 1 deduplicated restoreAudioRouting() call, got " + audioManager.setModeCalls.get(),
                audioManager.setModeCalls.get() == 1);

        System.out.println("PASS testPostDestroyGuardsAndStopDeduplication (onDestroy=" + wallMs + " ms)");
    }

    private static void testConcurrentStartModeAndOnDestroy() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
        TestSupport.setField(service, "wakeLock", wakeLock);
        TestSupport.setField(service, "wifiLock", wifiLock);

        ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
        CountDownLatch blockerEntered = new CountDownLatch(1);
        CountDownLatch releaseBlocker = new CountDownLatch(1);
        exec.execute(() -> {
            blockerEntered.countDown();
            try {
                releaseBlocker.await(2, TimeUnit.SECONDS);
            } catch (InterruptedException ignored) {
            }
        });
        TestSupport.assertTrue("Blocker task should start", blockerEntered.await(2, TimeUnit.SECONDS));

        // Queue startMode while controlExecutor is busy, then immediately destroy
        service.startMode(Mode.WIFI);

        long startNs = System.nanoTime();
        service.onDestroy();
        long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);
        TestSupport.assertTrue("onDestroy() must return in < 50 ms, was " + wallMs + " ms", wallMs < 50);

        releaseBlocker.countDown();
        TestSupport.assertTrue("controlExecutor must terminate cleanly", exec.awaitTermination(3, TimeUnit.SECONDS));
        TestSupport.assertTrue("startModeInternal must not start after destroying=true", service.getCurrentMode() == Mode.NONE);
        TestSupport.assertTrue("No locks may remain held after teardown", !wakeLock.isHeld() && !wifiLock.isHeld());
        TestSupport.assertTrue("No workerThread may be left running", TestSupport.getField(service, "workerThread") == null);

        System.out.println("PASS testConcurrentStartModeAndOnDestroy (onDestroy=" + wallMs + " ms)");
    }

    private static void testOnDestroyDoesNotContendWithInFlightStopBridgeInternal() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        AudioManager audioManager = new AudioManager();
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        wakeLock.acquire();
        TestSupport.setField(service, "audioManager", audioManager);
        TestSupport.setField(service, "savedAudioMode", 1);
        TestSupport.setField(service, "savedSpeakerphone", true);
        TestSupport.setField(service, "wakeLock", wakeLock);
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        TestSupport.setField(service, "currentMode", Mode.USB);

        CountDownLatch started = new CountDownLatch(1);
        CountDownLatch releaseBlock = new CountDownLatch(1);
        AtomicInteger interruptCount = new AtomicInteger(0);
        Thread worker = spawnUninterruptibleBlockedThread("test-contended-worker", started, releaseBlock, interruptCount);
        TestSupport.setField(service, "workerThread", worker);
        TestSupport.assertTrue("Worker thread should start", started.await(2, TimeUnit.SECONDS));

        // Trigger stopBridge() so controlExecutor enters synchronized stopBridgeInternal() and holds the monitor lock
        service.stopBridge();
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(2);
        while (interruptCount.get() == 0 && System.nanoTime() < deadline) {
            Thread.sleep(10);
        }
        TestSupport.assertTrue("controlExecutor should be inside stopBridgeInternal() joining worker", interruptCount.get() >= 1);

        // Calling onDestroy() now must NOT block on the AudioBridgeService monitor lock
        long startNs = System.nanoTime();
        service.onDestroy();
        long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);
        TestSupport.assertTrue("onDestroy() must not contend on monitor lock, was " + wallMs + " ms", wallMs < 50);

        releaseBlock.countDown();
        ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
        TestSupport.assertTrue("controlExecutor must terminate cleanly", exec.awaitTermination(5, TimeUnit.SECONDS));
        TestSupport.assertTrue("Worker thread must be joined and dead", !worker.isAlive());
        TestSupport.assertTrue("wakeLock must be released", !wakeLock.isHeld());
        TestSupport.assertTrue("Audio routing must be restored", audioManager.mode == 1 && audioManager.speakerphoneOn);

        System.out.println("PASS testOnDestroyDoesNotContendWithInFlightStopBridgeInternal (onDestroy=" + wallMs + " ms)");
    }

    private static void testAdjustMicGainClampsToBounds() {
        AudioBridgeService service = new AudioBridgeService();

        float low = service.adjustMicGain(-1000.0f);
        TestSupport.assertTrue("adjustMicGain must clamp to MIC_GAIN_MIN (" + AudioBridgeService.MIC_GAIN_MIN + "), got " + low,
                low == AudioBridgeService.MIC_GAIN_MIN);

        float high = service.adjustMicGain(1000.0f);
        TestSupport.assertTrue("adjustMicGain must clamp to MIC_GAIN_MAX (" + AudioBridgeService.MIC_GAIN_MAX + "), got " + high,
                high == AudioBridgeService.MIC_GAIN_MAX);

        float mid = service.adjustMicGain(-10.0f);
        TestSupport.assertTrue("adjustMicGain within bounds should step accurately, got " + mid,
                mid == AudioBridgeService.MIC_GAIN_MAX - 10.0f);

        System.out.println("PASS testAdjustMicGainClampsToBounds (min=" + low + ", max=" + high + ")");
    }

    private static void testCleanupOnWorkerExitOrderingAndDestroyingGuard() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        DatagramSocket udpUplink = new DatagramSocket(0);
        try {
            AudioManager audioManager = new AudioManager();
            audioManager.setMode(0);
            audioManager.setSpeakerphoneOn(false);
            PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
            wakeLock.acquire();
            WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
            wifiLock.acquire();

            TestSupport.setField(service, "audioManager", audioManager);
            TestSupport.setField(service, "savedAudioMode", 3);
            TestSupport.setField(service, "savedSpeakerphone", true);
            TestSupport.setField(service, "wakeLock", wakeLock);
            TestSupport.setField(service, "wifiLock", wifiLock);
            ((AtomicBoolean) TestSupport.getField(service, "wifiLockAcquired")).set(true);
            TestSupport.setField(service, "udpUplinkSocket", udpUplink);
            TestSupport.setField(service, "wifiPeerSnapshot",
                    new AudioBridgeService.WifiPeerSnapshot(InetAddress.getLoopbackAddress(), 12345));
            ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
            ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(5);
            TestSupport.setField(service, "currentMode", Mode.WIFI);
            TestSupport.setField(service, "wifiDuplexActive", true);
            TestSupport.setField(service, "lastSpkVis", 0.7f);
            TestSupport.setField(service, "lastSpkActiveMs", 1234L);

            List<String> localIps = new ArrayList<>();
            AtomicBoolean socketOpenWhenLocalIpCleared = new AtomicBoolean(false);
            AtomicReference<Mode> stoppedModeRef = new AtomicReference<>();
            AtomicInteger sessionStoppedCalls = new AtomicInteger(0);

            service.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override
                public void onConnectionChanged(boolean connected) {}

                @Override
                public void onAudioLevel(float level) {}

                @Override
                public void onMuteChanged(boolean muted) {}

                @Override
                public void onLocalIpChanged(String ip) {
                    localIps.add(ip);
                    if (localIps.size() == 1) {
                        socketOpenWhenLocalIpCleared.set(!udpUplink.isClosed());
                    }
                }

                @Override
                public void onSessionStopped(Mode stoppedMode) {
                    stoppedModeRef.set(stoppedMode);
                    sessionStoppedCalls.incrementAndGet();
                }
            });

            Method cleanup = AudioBridgeService.class.getDeclaredMethod("cleanupOnWorkerExit", int.class);
            cleanup.setAccessible(true);
            cleanup.invoke(service, 5);

            TestSupport.assertTrue("cleanupOnWorkerExit must emit notifyLocalIp(\"\") exactly once, got " + localIps,
                    localIps.size() == 1 && "".equals(localIps.get(0)));
            TestSupport.assertTrue("notifyLocalIp(\"\") in cleanupOnWorkerExit must fire before sockets are closed",
                    socketOpenWhenLocalIpCleared.get());
            TestSupport.assertTrue("cleanupOnWorkerExit must close active sockets", udpUplink.isClosed());
            TestSupport.assertTrue("cleanupOnWorkerExit must clear wifiPeerSnapshot",
                    TestSupport.getField(service, "wifiPeerSnapshot") == null);
            TestSupport.assertTrue("cleanupOnWorkerExit must restore audio routing",
                    audioManager.mode == 3 && audioManager.speakerphoneOn);
            TestSupport.assertTrue("cleanupOnWorkerExit must release wakeLock once",
                    !wakeLock.isHeld() && wakeLock.releaseCalls.get() == 1);
            TestSupport.assertTrue("cleanupOnWorkerExit must release wifiLock once",
                    !wifiLock.isHeld() && wifiLock.releaseCalls.get() == 1);
            TestSupport.assertTrue("cleanupOnWorkerExit must stop foreground service when not destroying",
                    service.stopForegroundCalls.get() == 1);
            TestSupport.assertTrue("cleanupOnWorkerExit must invoke onSessionStopped(Mode.WIFI)",
                    sessionStoppedCalls.get() == 1 && stoppedModeRef.get() == Mode.WIFI);

            // Verify destroying=true prevents double stopForeground
            ((AtomicBoolean) TestSupport.getField(service, "destroying")).set(true);
            ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
            ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(8);
            TestSupport.setField(service, "currentMode", Mode.USB);
            cleanup.invoke(service, 8);
            TestSupport.assertTrue("cleanupOnWorkerExit must not call stopForeground when destroying=true",
                    service.stopForegroundCalls.get() == 1);
        } finally {
            udpUplink.close();
            ((ExecutorService) TestSupport.getField(service, "controlExecutor")).shutdownNow();
        }
        System.out.println("PASS testCleanupOnWorkerExitOrderingAndDestroyingGuard");
    }

    private static void testWifiPeerAndDuplexTeardownHelpers() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        try {
            AudioManager audioManager = new AudioManager();
            audioManager.setMode(0);
            audioManager.setSpeakerphoneOn(false);
            WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
            wifiLock.acquire();

            TestSupport.setField(service, "audioManager", audioManager);
            TestSupport.setField(service, "savedAudioMode", 2);
            TestSupport.setField(service, "savedSpeakerphone", true);
            TestSupport.setField(service, "wifiLock", wifiLock);
            ((AtomicBoolean) TestSupport.getField(service, "wifiLockAcquired")).set(true);

            AtomicInteger playerStopCalls = new AtomicInteger(0);
            AtomicInteger playerReleaseCalls = new AtomicInteger(0);
            AudioTrack trackingPlayer1 = new AudioTrack() {
                @Override
                public void stop() {
                    playerStopCalls.incrementAndGet();
                }

                @Override
                public void release() {
                    playerReleaseCalls.incrementAndGet();
                }
            };
            TestSupport.setField(service, "wifiPlayer", trackingPlayer1);
            TestSupport.setField(service, "lastSpkVis", 0.8f);
            TestSupport.setField(service, "lastSpkActiveMs", 999L);

            Method teardownDuplex = AudioBridgeService.class.getDeclaredMethod(
                    "teardownWifiDuplexPlayback", boolean.class);
            teardownDuplex.setAccessible(true);
            boolean routingActive = (Boolean) teardownDuplex.invoke(service, true);

            TestSupport.assertTrue("teardownWifiDuplexPlayback must return false", !routingActive);
            TestSupport.assertTrue("teardownWifiDuplexPlayback must clear wifiPlayer",
                    TestSupport.getField(service, "wifiPlayer") == null);
            TestSupport.assertTrue("teardownWifiDuplexPlayback must stop and release wifiPlayer",
                    playerStopCalls.get() == 1 && playerReleaseCalls.get() == 1);
            TestSupport.assertTrue("teardownWifiDuplexPlayback must restore audio routing when active",
                    audioManager.mode == 2 && audioManager.speakerphoneOn);
            TestSupport.assertTrue("teardownWifiDuplexPlayback must zero speaker visual state",
                    ((Float) TestSupport.getField(service, "lastSpkVis")) == 0f
                    && ((Long) TestSupport.getField(service, "lastSpkActiveMs")) == 0L);

            // Now test cleanupWifiPeerAudio with active recorder, player, routing, disabled duplex, and wifiLock
            audioManager.setMode(0);
            audioManager.setSpeakerphoneOn(false);
            AudioRecord recorder = new AudioRecord(0, AudioRecord.STATE_INITIALIZED);
            AudioTrack trackingPlayer2 = new AudioTrack() {
                @Override
                public void stop() {
                    playerStopCalls.incrementAndGet();
                }

                @Override
                public void release() {
                    playerReleaseCalls.incrementAndGet();
                }
            };
            TestSupport.setField(service, "wifiPlayer", trackingPlayer2);
            TestSupport.setField(service, "lastSpkVis", 0.5f);
            TestSupport.setField(service, "lastSpkActiveMs", 555L);
            TestSupport.setField(service, "wifiDuplexActive", false);

            List<Boolean> duplexEvents = new ArrayList<>();
            service.setCallback(new AudioBridgeService.BridgeCallback() {
                @Override
                public void onConnectionChanged(boolean connected) {}

                @Override
                public void onAudioLevel(float level) {}

                @Override
                public void onMuteChanged(boolean muted) {}

                @Override
                public void onWifiDuplexChanged(boolean duplexActive) {
                    duplexEvents.add(duplexActive);
                }
            });

            Method cleanupPeer = AudioBridgeService.class.getDeclaredMethod(
                    "cleanupWifiPeerAudio", AudioRecord.class, boolean.class, boolean.class);
            cleanupPeer.setAccessible(true);
            cleanupPeer.invoke(service, recorder, true, true);

            TestSupport.assertTrue("cleanupWifiPeerAudio must release AudioRecord", recorder.released.get());
            TestSupport.assertTrue("cleanupWifiPeerAudio must clear wifiPlayer",
                    TestSupport.getField(service, "wifiPlayer") == null);
            TestSupport.assertTrue("cleanupWifiPeerAudio must stop and release wifiPlayer",
                    playerStopCalls.get() == 2 && playerReleaseCalls.get() == 2);
            TestSupport.assertTrue("cleanupWifiPeerAudio must restore duplex audio routing",
                    audioManager.mode == 2 && audioManager.speakerphoneOn);
            TestSupport.assertTrue("cleanupWifiPeerAudio must zero speaker visual state",
                    ((Float) TestSupport.getField(service, "lastSpkVis")) == 0f
                    && ((Long) TestSupport.getField(service, "lastSpkActiveMs")) == 0L);
            TestSupport.assertTrue("cleanupWifiPeerAudio must re-enable wifiDuplexActive when allowDuplex=true",
                    (Boolean) TestSupport.getField(service, "wifiDuplexActive"));
            TestSupport.assertTrue("cleanupWifiPeerAudio must notify onWifiDuplexChanged(true)",
                    duplexEvents.size() == 1 && duplexEvents.get(0));
            TestSupport.assertTrue("cleanupWifiPeerAudio must release wifiLock",
                    !wifiLock.isHeld() && wifiLock.releaseCalls.get() == 1);
        } finally {
            ((ExecutorService) TestSupport.getField(service, "controlExecutor")).shutdownNow();
        }
        System.out.println("PASS testWifiPeerAndDuplexTeardownHelpers");
    }

    private static Thread spawnUninterruptibleBlockedThread(
            String name, CountDownLatch started, CountDownLatch release, AtomicInteger interruptCount) {
        Thread t = new Thread(() -> {
            started.countDown();
            boolean sawInterrupt = false;
            while (release.getCount() > 0) {
                try {
                    release.await();
                } catch (InterruptedException e) {
                    if (!sawInterrupt) {
                        sawInterrupt = true;
                        interruptCount.incrementAndGet();
                    }
                    // Simulate uninterruptible native I/O (e.g., AudioRecord.read / BT accept) ignoring interrupt
                }
            }
        }, name);
        t.setDaemon(true);
        t.start();
        return t;
    }

    private static Thread spawnInterruptibleThread(String name, CountDownLatch started) {
        Thread t = new Thread(() -> {
            started.countDown();
            try {
                Thread.sleep(10_000);
            } catch (InterruptedException ignored) {
            }
        }, name);
        t.setDaemon(true);
        t.start();
        return t;
    }

}
