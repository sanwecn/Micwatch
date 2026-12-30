package com.nomi.watchmic;

import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.AudioTrack;
import android.net.LocalServerSocket;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

import java.lang.reflect.Field;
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

        setField(service, "audioManager", audioManager);
        setField(service, "savedAudioMode", 3);
        setField(service, "savedSpeakerphone", true);
        setField(service, "wakeLock", wakeLock);
        setField(service, "wifiLock", wifiLock);
        ((AtomicBoolean) getField(service, "running")).set(true);
        setField(service, "currentMode", Mode.WIFI);

        LocalServerSocket usbServer = new LocalServerSocket(Protocol.USB_SOCKET_NAME);
        DatagramSocket udpUplink = new DatagramSocket(0);
        setField(service, "usbServerSocket", usbServer);
        setField(service, "udpUplinkSocket", udpUplink);

        CountDownLatch allStarted = new CountDownLatch(4);
        CountDownLatch releaseBlock = new CountDownLatch(1);
        AtomicInteger interruptCount = new AtomicInteger(0);

        Thread usbSession = spawnUninterruptibleBlockedThread("test-usb-session", allStarted, releaseBlock, interruptCount);
        Thread worker = spawnUninterruptibleBlockedThread("test-worker", allStarted, releaseBlock, interruptCount);
        Thread downlink = spawnUninterruptibleBlockedThread("test-downlink", allStarted, releaseBlock, interruptCount);
        Thread discovery = spawnUninterruptibleBlockedThread("test-discovery", allStarted, releaseBlock, interruptCount);

        setField(service, "usbSessionThread", usbSession);
        setField(service, "workerThread", worker);
        setField(service, "downlinkThread", downlink);
        setField(service, "discoveryThread", discovery);

        assertTrue(allStarted.await(2, TimeUnit.SECONDS), "All 4 simulated worker threads should start");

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
            ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
            exec.awaitTermination(10, TimeUnit.SECONDS);
            usbSession.join(2000);
            worker.join(2000);
            downlink.join(2000);
            discovery.join(2000);
            return wallMs;
        }

        assertTrue(wallMs < 50, "onDestroy() must return in < 50 ms on main thread, was " + wallMs + " ms");
        assertTrue(service.stopForegroundCalls.get() >= 1, "onDestroy() must call stopForeground(STOP_FOREGROUND_REMOVE) immediately");
        assertTrue(service.onDestroyCalls.get() == 1, "super.onDestroy() must be called once");
        assertTrue(service.getCurrentMode() == Mode.NONE, "currentMode must be reset to NONE immediately");
        assertTrue(!((AtomicBoolean) getField(service, "running")).get(), "running must be false immediately");
        assertTrue(usbServer.closed.get(), "usbServerSocket must be closed immediately");
        assertTrue(udpUplink.isClosed(), "udpUplinkSocket must be closed immediately");

        // Now allow the simulated blocked threads to finish so controlExecutor completes cleanup quickly
        releaseBlock.countDown();

        ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
        assertTrue(exec.isShutdown(), "controlExecutor must be shut down by onDestroy()");
        assertTrue(exec.awaitTermination(5, TimeUnit.SECONDS), "controlExecutor must terminate cleanly");

        assertTrue(interruptCount.get() >= 4, "All 4 threads must have been interrupted, got " + interruptCount.get());
        assertTrue(!usbSession.isAlive() && !worker.isAlive() && !downlink.isAlive() && !discovery.isAlive(),
                "All 4 worker threads must be joined and dead");
        assertTrue(getField(service, "usbSessionThread") == null
                && getField(service, "workerThread") == null
                && getField(service, "downlinkThread") == null
                && getField(service, "discoveryThread") == null,
                "All 4 thread references must be cleared");
        assertTrue(audioManager.mode == 3 && audioManager.speakerphoneOn,
                "restoreAudioRouting() must restore savedAudioMode and savedSpeakerphone");
        assertTrue(!wakeLock.isHeld() && wakeLock.releaseCalls.get() == 1,
                "wakeLock must be released once");
        assertTrue(!wifiLock.isHeld() && wifiLock.releaseCalls.get() == 1,
                "wifiLock must be released once");

        return wallMs;
    }

    private static void testOnDestroyInterruptsAndJoinsCleanly() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        AudioManager audioManager = new AudioManager();
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        wakeLock.acquire();
        WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
        wifiLock.acquire();

        setField(service, "audioManager", audioManager);
        setField(service, "savedAudioMode", 2);
        setField(service, "savedSpeakerphone", true);
        setField(service, "wakeLock", wakeLock);
        setField(service, "wifiLock", wifiLock);
        ((AtomicBoolean) getField(service, "running")).set(true);
        setField(service, "currentMode", Mode.USB);

        CountDownLatch started = new CountDownLatch(4);
        Thread t1 = spawnInterruptibleThread("t-usb", started);
        Thread t2 = spawnInterruptibleThread("t-worker", started);
        Thread t3 = spawnInterruptibleThread("t-down", started);
        Thread t4 = spawnInterruptibleThread("t-disc", started);

        setField(service, "usbSessionThread", t1);
        setField(service, "workerThread", t2);
        setField(service, "downlinkThread", t3);
        setField(service, "discoveryThread", t4);

        assertTrue(started.await(2, TimeUnit.SECONDS), "Interruptible threads should start");

        long startNs = System.nanoTime();
        service.onDestroy();
        long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);
        assertTrue(wallMs < 50, "onDestroy() must return in < 50 ms, was " + wallMs + " ms");

        ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
        assertTrue(exec.awaitTermination(2, TimeUnit.SECONDS), "controlExecutor should finish quickly for interruptible threads");
        assertTrue(!t1.isAlive() && !t2.isAlive() && !t3.isAlive() && !t4.isAlive(), "All interruptible threads must terminate");
        assertTrue(audioManager.mode == 2 && audioManager.speakerphoneOn, "Audio routing must be restored");
        assertTrue(!wakeLock.isHeld() && !wifiLock.isHeld(), "Locks must be released");

        System.out.println("PASS testOnDestroyInterruptsAndJoinsCleanly (onDestroy=" + wallMs + " ms)");
    }

    private static void testPostDestroyGuardsAndStopDeduplication() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        AudioManager audioManager = new AudioManager();
        setField(service, "audioManager", audioManager);

        // Hold controlExecutor briefly so repeated stopBridge() calls queue up and deduplicate
        ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
        CountDownLatch blockerEntered = new CountDownLatch(1);
        CountDownLatch releaseBlocker = new CountDownLatch(1);
        exec.execute(() -> {
            blockerEntered.countDown();
            try {
                releaseBlocker.await(2, TimeUnit.SECONDS);
            } catch (InterruptedException ignored) {
            }
        });
        assertTrue(blockerEntered.await(2, TimeUnit.SECONDS), "Blocker task should start");

        service.stopBridge();
        service.stopBridge();
        service.stopBridge();

        long startNs = System.nanoTime();
        service.onDestroy();
        long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);
        assertTrue(wallMs < 50, "onDestroy() with busy controlExecutor must return in < 50 ms, was " + wallMs + " ms");

        // Post-destroy calls must be safe no-ops (no RejectedExecutionException)
        service.startMode(Mode.USB);
        service.stopBridge();
        service.resetUsbClient();

        releaseBlocker.countDown();
        assertTrue(exec.awaitTermination(3, TimeUnit.SECONDS), "controlExecutor must terminate cleanly");
        // All 3 stopBridge() calls + onDestroy() should have deduplicated into a single stopBridgeInternal() call
        assertTrue(audioManager.setModeCalls.get() == 1,
                "Expected 1 deduplicated restoreAudioRouting() call, got " + audioManager.setModeCalls.get());

        System.out.println("PASS testPostDestroyGuardsAndStopDeduplication (onDestroy=" + wallMs + " ms)");
    }

    private static void testConcurrentStartModeAndOnDestroy() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        WifiManager.WifiLock wifiLock = new WifiManager().createTestWifiLock();
        setField(service, "wakeLock", wakeLock);
        setField(service, "wifiLock", wifiLock);

        ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
        CountDownLatch blockerEntered = new CountDownLatch(1);
        CountDownLatch releaseBlocker = new CountDownLatch(1);
        exec.execute(() -> {
            blockerEntered.countDown();
            try {
                releaseBlocker.await(2, TimeUnit.SECONDS);
            } catch (InterruptedException ignored) {
            }
        });
        assertTrue(blockerEntered.await(2, TimeUnit.SECONDS), "Blocker task should start");

        // Queue startMode while controlExecutor is busy, then immediately destroy
        service.startMode(Mode.WIFI);

        long startNs = System.nanoTime();
        service.onDestroy();
        long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);
        assertTrue(wallMs < 50, "onDestroy() must return in < 50 ms, was " + wallMs + " ms");

        releaseBlocker.countDown();
        assertTrue(exec.awaitTermination(3, TimeUnit.SECONDS), "controlExecutor must terminate cleanly");
        assertTrue(service.getCurrentMode() == Mode.NONE, "startModeInternal must not start after destroying=true");
        assertTrue(!wakeLock.isHeld() && !wifiLock.isHeld(), "No locks may remain held after teardown");
        assertTrue(getField(service, "workerThread") == null, "No workerThread may be left running");

        System.out.println("PASS testConcurrentStartModeAndOnDestroy (onDestroy=" + wallMs + " ms)");
    }

    private static void testOnDestroyDoesNotContendWithInFlightStopBridgeInternal() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        AudioManager audioManager = new AudioManager();
        PowerManager.WakeLock wakeLock = new PowerManager().createTestWakeLock();
        wakeLock.acquire();
        setField(service, "audioManager", audioManager);
        setField(service, "savedAudioMode", 1);
        setField(service, "savedSpeakerphone", true);
        setField(service, "wakeLock", wakeLock);
        ((AtomicBoolean) getField(service, "running")).set(true);
        setField(service, "currentMode", Mode.USB);

        CountDownLatch started = new CountDownLatch(1);
        CountDownLatch releaseBlock = new CountDownLatch(1);
        AtomicInteger interruptCount = new AtomicInteger(0);
        Thread worker = spawnUninterruptibleBlockedThread("test-contended-worker", started, releaseBlock, interruptCount);
        setField(service, "workerThread", worker);
        assertTrue(started.await(2, TimeUnit.SECONDS), "Worker thread should start");

        // Trigger stopBridge() so controlExecutor enters synchronized stopBridgeInternal() and holds the monitor lock
        service.stopBridge();
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(2);
        while (interruptCount.get() == 0 && System.nanoTime() < deadline) {
            Thread.sleep(10);
        }
        assertTrue(interruptCount.get() >= 1, "controlExecutor should be inside stopBridgeInternal() joining worker");

        // Calling onDestroy() now must NOT block on the AudioBridgeService monitor lock
        long startNs = System.nanoTime();
        service.onDestroy();
        long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);
        assertTrue(wallMs < 50, "onDestroy() must not contend on monitor lock, was " + wallMs + " ms");

        releaseBlock.countDown();
        ExecutorService exec = (ExecutorService) getField(service, "controlExecutor");
        assertTrue(exec.awaitTermination(5, TimeUnit.SECONDS), "controlExecutor must terminate cleanly");
        assertTrue(!worker.isAlive(), "Worker thread must be joined and dead");
        assertTrue(!wakeLock.isHeld(), "wakeLock must be released");
        assertTrue(audioManager.mode == 1 && audioManager.speakerphoneOn, "Audio routing must be restored");

        System.out.println("PASS testOnDestroyDoesNotContendWithInFlightStopBridgeInternal (onDestroy=" + wallMs + " ms)");
    }

    private static void testAdjustMicGainClampsToBounds() {
        AudioBridgeService service = new AudioBridgeService();

        float low = service.adjustMicGain(-1000.0f);
        assertTrue(low == AudioBridgeService.MIC_GAIN_MIN,
                "adjustMicGain must clamp to MIC_GAIN_MIN (" + AudioBridgeService.MIC_GAIN_MIN + "), got " + low);

        float high = service.adjustMicGain(1000.0f);
        assertTrue(high == AudioBridgeService.MIC_GAIN_MAX,
                "adjustMicGain must clamp to MIC_GAIN_MAX (" + AudioBridgeService.MIC_GAIN_MAX + "), got " + high);

        float mid = service.adjustMicGain(-10.0f);
        assertTrue(mid == AudioBridgeService.MIC_GAIN_MAX - 10.0f,
                "adjustMicGain within bounds should step accurately, got " + mid);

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

            setField(service, "audioManager", audioManager);
            setField(service, "savedAudioMode", 3);
            setField(service, "savedSpeakerphone", true);
            setField(service, "wakeLock", wakeLock);
            setField(service, "wifiLock", wifiLock);
            ((AtomicBoolean) getField(service, "wifiLockAcquired")).set(true);
            setField(service, "udpUplinkSocket", udpUplink);
            setField(service, "wifiPeerSnapshot",
                    new AudioBridgeService.WifiPeerSnapshot(InetAddress.getLoopbackAddress(), 12345));
            ((AtomicBoolean) getField(service, "running")).set(true);
            ((AtomicInteger) getField(service, "sessionGen")).set(5);
            setField(service, "currentMode", Mode.WIFI);
            setField(service, "wifiDuplexActive", true);
            setField(service, "lastSpkVis", 0.7f);
            setField(service, "lastSpkActiveMs", 1234L);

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

            assertTrue(localIps.size() == 1 && "".equals(localIps.get(0)),
                    "cleanupOnWorkerExit must emit notifyLocalIp(\"\") exactly once, got " + localIps);
            assertTrue(socketOpenWhenLocalIpCleared.get(),
                    "notifyLocalIp(\"\") in cleanupOnWorkerExit must fire before sockets are closed");
            assertTrue(udpUplink.isClosed(), "cleanupOnWorkerExit must close active sockets");
            assertTrue(getField(service, "wifiPeerSnapshot") == null,
                    "cleanupOnWorkerExit must clear wifiPeerSnapshot");
            assertTrue(audioManager.mode == 3 && audioManager.speakerphoneOn,
                    "cleanupOnWorkerExit must restore audio routing");
            assertTrue(!wakeLock.isHeld() && wakeLock.releaseCalls.get() == 1,
                    "cleanupOnWorkerExit must release wakeLock once");
            assertTrue(!wifiLock.isHeld() && wifiLock.releaseCalls.get() == 1,
                    "cleanupOnWorkerExit must release wifiLock once");
            assertTrue(service.stopForegroundCalls.get() == 1,
                    "cleanupOnWorkerExit must stop foreground service when not destroying");
            assertTrue(sessionStoppedCalls.get() == 1 && stoppedModeRef.get() == Mode.WIFI,
                    "cleanupOnWorkerExit must invoke onSessionStopped(Mode.WIFI)");

            // Verify destroying=true prevents double stopForeground
            ((AtomicBoolean) getField(service, "destroying")).set(true);
            ((AtomicBoolean) getField(service, "running")).set(true);
            ((AtomicInteger) getField(service, "sessionGen")).set(8);
            setField(service, "currentMode", Mode.USB);
            cleanup.invoke(service, 8);
            assertTrue(service.stopForegroundCalls.get() == 1,
                    "cleanupOnWorkerExit must not call stopForeground when destroying=true");
        } finally {
            udpUplink.close();
            ((ExecutorService) getField(service, "controlExecutor")).shutdownNow();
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

            setField(service, "audioManager", audioManager);
            setField(service, "savedAudioMode", 2);
            setField(service, "savedSpeakerphone", true);
            setField(service, "wifiLock", wifiLock);
            ((AtomicBoolean) getField(service, "wifiLockAcquired")).set(true);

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
            setField(service, "wifiPlayer", trackingPlayer1);
            setField(service, "lastSpkVis", 0.8f);
            setField(service, "lastSpkActiveMs", 999L);

            Method teardownDuplex = AudioBridgeService.class.getDeclaredMethod(
                    "teardownWifiDuplexPlayback", boolean.class);
            teardownDuplex.setAccessible(true);
            boolean routingActive = (Boolean) teardownDuplex.invoke(service, true);

            assertTrue(!routingActive, "teardownWifiDuplexPlayback must return false");
            assertTrue(getField(service, "wifiPlayer") == null,
                    "teardownWifiDuplexPlayback must clear wifiPlayer");
            assertTrue(playerStopCalls.get() == 1 && playerReleaseCalls.get() == 1,
                    "teardownWifiDuplexPlayback must stop and release wifiPlayer");
            assertTrue(audioManager.mode == 2 && audioManager.speakerphoneOn,
                    "teardownWifiDuplexPlayback must restore audio routing when active");
            assertTrue(((Float) getField(service, "lastSpkVis")) == 0f
                    && ((Long) getField(service, "lastSpkActiveMs")) == 0L,
                    "teardownWifiDuplexPlayback must zero speaker visual state");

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
            setField(service, "wifiPlayer", trackingPlayer2);
            setField(service, "lastSpkVis", 0.5f);
            setField(service, "lastSpkActiveMs", 555L);
            setField(service, "wifiDuplexActive", false);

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

            assertTrue(recorder.released.get(), "cleanupWifiPeerAudio must release AudioRecord");
            assertTrue(getField(service, "wifiPlayer") == null,
                    "cleanupWifiPeerAudio must clear wifiPlayer");
            assertTrue(playerStopCalls.get() == 2 && playerReleaseCalls.get() == 2,
                    "cleanupWifiPeerAudio must stop and release wifiPlayer");
            assertTrue(audioManager.mode == 2 && audioManager.speakerphoneOn,
                    "cleanupWifiPeerAudio must restore duplex audio routing");
            assertTrue(((Float) getField(service, "lastSpkVis")) == 0f
                    && ((Long) getField(service, "lastSpkActiveMs")) == 0L,
                    "cleanupWifiPeerAudio must zero speaker visual state");
            assertTrue((Boolean) getField(service, "wifiDuplexActive"),
                    "cleanupWifiPeerAudio must re-enable wifiDuplexActive when allowDuplex=true");
            assertTrue(duplexEvents.size() == 1 && duplexEvents.get(0),
                    "cleanupWifiPeerAudio must notify onWifiDuplexChanged(true)");
            assertTrue(!wifiLock.isHeld() && wifiLock.releaseCalls.get() == 1,
                    "cleanupWifiPeerAudio must release wifiLock");
        } finally {
            ((ExecutorService) getField(service, "controlExecutor")).shutdownNow();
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
}
