package com.nomi.watchmic;

import android.media.AudioManager;
import android.net.LocalServerSocket;
import android.net.wifi.WifiManager;
import android.os.PowerManager;

import java.net.DatagramSocket;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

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
