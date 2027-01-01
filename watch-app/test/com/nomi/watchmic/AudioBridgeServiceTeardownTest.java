package com.nomi.watchmic;

import android.content.Context;
import android.content.Intent;
import android.hardware.Sensor;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.AudioTrack;
import android.media.MediaRecorder;
import android.net.Credentials;
import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.net.wifi.WifiManager;
import android.os.HandlerThread;
import android.os.PowerManager;
import android.os.Process;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.PipedInputStream;
import java.io.PipedOutputStream;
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
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/**
 * JVM unit test harness verifying non-blocking AudioBridgeService teardown,
 * background cleanup on controlExecutor, stopBridge deduplication, and post-destroy guards.
 */
public class AudioBridgeServiceTeardownTest {

    private static void testDesktopCaptureRecovery() throws InterruptedException {
        AudioManager am = new AudioManager();
        AudioBridgeService.DesktopCapture guard = new AudioBridgeService.DesktopCapture(am);
        am.mode = AudioManager.MODE_RINGTONE;
        TestSupport.assertTrue("do not compete with ringing", guard.callOwnsRoute());
        am.mode = AudioManager.MODE_IN_CALL;
        TestSupport.assertTrue("wait for the phone", guard.callOwnsRoute());
        am.mode = AudioManager.MODE_IN_COMMUNICATION;
        TestSupport.assertTrue("wait for VoIP", guard.callOwnsRoute());
        am.mode = AudioManager.MODE_NORMAL;
        TestSupport.assertTrue("resume after the call", !guard.callOwnsRoute());
        TestSupport.assertTrue("system settings untouched", am.setModeCalls.get() == 0
                && am.setSpeakerphoneCalls.get() == 0 && am.setStreamVolumeCalls.get() == 0);
        short[] pcm = new short[480];
        for (int i = 0; i < 80; ++i) {
            guard.updateFocus(true);
            TestSupport.assertTrue("normal silence is valid", !guard.needsReopen(480, pcm, 10));
        }
        TestSupport.assertTrue("exclusive focus requested once", am.focusCalls == 1
                && am.activeRequest.gain == AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_EXCLUSIVE);
        am.activeRequest.listener.onAudioFocusChange(AudioManager.AUDIOFOCUS_LOSS_TRANSIENT);
        guard.updateFocus(true);
        TestSupport.assertTrue("do not compete with the call", am.focusCalls == 1);
        am.activeRequest.listener.onAudioFocusChange(AudioManager.AUDIOFOCUS_GAIN);
        for (int i = 0; i < 29; ++i) TestSupport.assertTrue("settling", !guard.needsReopen(480, pcm, 10));
        TestSupport.assertTrue("stuck input after focus return", guard.needsReopen(480, pcm, 10));
        TestSupport.assertTrue("only one restart per return", !guard.needsReopen(480, pcm, 10));
        am.activeRequest.listener.onAudioFocusChange(AudioManager.AUDIOFOCUS_GAIN);
        pcm[479] = 1;
        TestSupport.assertTrue("soft audio survives", !guard.needsReopen(480, pcm, 10));
        pcm[479] = 0;
        for (int i = 0; i < 40; ++i) TestSupport.assertTrue("silence after voice", !guard.needsReopen(480, pcm, 10));
        for (int i = 0; i < 3; ++i) TestSupport.assertTrue("recover dead input", guard.needsReopen(
                AudioRecord.ERROR_DEAD_OBJECT, pcm, 20));
        TestSupport.assertTrue("bounded recovery", !guard.needsReopen(-6, pcm, 20));
        TestSupport.assertTrue("healthy read resets limit", !guard.needsReopen(480, pcm, 10));
        TestSupport.assertTrue("no invalid argument retry", !guard.needsReopen(AudioRecord.ERROR_BAD_VALUE, pcm, 10));
        TestSupport.assertTrue("recover zero read", guard.needsReopen(0, pcm, 20));
        guard.updateFocus(false);
        TestSupport.assertTrue("focus released on mute or stop", am.activeRequest == null);
        am.focusResult = AudioManager.AUDIOFOCUS_REQUEST_FAILED;
        guard.updateFocus(true);
        guard.updateFocus(true);
        TestSupport.assertTrue("denial does not spin", am.focusCalls == 2 && am.activeRequest == null);
        guard.updateFocus(false);

        AudioBridgeService svc = new AudioBridgeService();
        AudioManager route = ServiceTestSupport.wireAudioManager(svc);
        route.mode = AudioManager.MODE_IN_CALL;
        route.speakerphoneOn = true;
        ((AtomicBoolean) TestSupport.getField(svc, "running")).set(true);
        ((AtomicInteger) TestSupport.getField(svc, "sessionGen")).set(7);
        AtomicBoolean alive = new AtomicBoolean(true);
        TestSupport.assertTrue("old generation cannot reopen",
                svc.reopenDesktopRecorder(48000, 960, 10, 6, alive) == null);
        AudioRecord next = svc.reopenDesktopRecorder(48000, 960, 10, 7, alive);
        TestSupport.assertTrue("replacement recorder tracked", next != null
                && TestSupport.getField(svc, "activeAudioRecord") == next);
        alive.set(false);
        TestSupport.assertTrue("closed socket cannot reopen",
                svc.reopenDesktopRecorder(48000, 960, 10, 7, alive) == null);
        next.release();
        svc.onDestroy();
        TestSupport.assertTrue("desktop teardown completed",
                ((ExecutorService) TestSupport.getField(svc, "controlExecutor")).awaitTermination(3, TimeUnit.SECONDS));
        TestSupport.assertTrue("desktop teardown never writes phone routing",
                route.setModeCalls.get() == 0 && route.setSpeakerphoneCalls.get() == 0);
    }

    public static void main(String[] args) throws Exception {
        boolean benchmarkOnly = args.length > 0 && "--benchmark-only".equals(args[0]);
        if (benchmarkOnly) {
            long wallMs = runBlockedThreadsTeardown(false);
            System.out.println("BASELINE_ONDESTROY_MS=" + wallMs);
            return;
        }

        testDesktopCaptureRecovery();
        testDesktopCallReopensOnSameSocket();
        testOnDestroyNonBlockingWithBlockedThreads();
        testOnDestroyInterruptsAndJoinsCleanly();
        testPostDestroyGuardsAndStopDeduplication();
        testConcurrentStartModeAndOnDestroy();
        testOnDestroyDoesNotContendWithInFlightStopBridgeInternal();
        testAdjustMicGainClampsToBounds();
        testCleanupOnWorkerExitOrderingAndDestroyingGuard();
        testWifiPeerAndDuplexTeardownHelpers();
        testStopBridgeInternalSharedDeadlineWithFiveBlockedThreads();
        testOnDestroyNonBlockingWithBlockedSweepAndRegisteredSensors();
        testStopBridgeInternalUnregistersSensorsOnceAfterSignalingStop();
        testTrackedAudioRecordStopUnblocksCaptureInStreamAndWifi();
        testMainThreadStopAndDestroyCloseImmediatelyWithoutCrossSessionRace();
        testUsbPeerPreemptionStopsRecorderAndBoundsJoin();
        testUsbPreemptionDelayedCtrlEofSkipsReopenAndPreservesNewSessionState();
        testUsbPreemptionInterruptsRetrySleepsAndBlocksStaleRecorderOverwrite();
        testOnDestroyUnregistersSensorsAndTerminatesSensorHandlerThread();
        testAcousticSweepStopThreadDetachmentAndFlags();
        System.out.println("ALL TESTS PASSED");
    }

    private static void testOnDestroyNonBlockingWithBlockedThreads() throws Exception {
        long wallMs = runBlockedThreadsTeardown(true);
        System.out.println("PASS testOnDestroyNonBlockingWithBlockedThreads (onDestroy=" + wallMs + " ms)");
    }

    private static long runBlockedThreadsTeardown(boolean enforceAssertions) throws Exception {
        AudioBridgeService service = new AudioBridgeService();

        ServiceTestSupport.ServiceHandles handles = ServiceTestSupport.wireServiceHandles(service);
        AudioManager audioManager = handles.audioManager;
        audioManager.setMode(0);
        audioManager.setSpeakerphoneOn(false);
        PowerManager.WakeLock wakeLock = handles.wakeLock;
        wakeLock.acquire();
        WifiManager.WifiLock wifiLock = handles.wifiLock;
        wifiLock.acquire();

        TestSupport.setField(service, "savedAudioMode", 3);
        TestSupport.setField(service, "savedSpeakerphone", true);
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
        ServiceTestSupport.ServiceHandles handles = ServiceTestSupport.wireServiceHandles(service);
        AudioManager audioManager = handles.audioManager;
        PowerManager.WakeLock wakeLock = handles.wakeLock;
        wakeLock.acquire();
        WifiManager.WifiLock wifiLock = handles.wifiLock;
        wifiLock.acquire();

        TestSupport.setField(service, "savedAudioMode", 2);
        TestSupport.setField(service, "savedSpeakerphone", true);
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
        AudioManager audioManager = ServiceTestSupport.wireAudioManager(service);
        // Model a duplex session with an outstanding route to restore.
        TestSupport.setField(service, "savedAudioMode", AudioManager.MODE_NORMAL);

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
        PowerManager.WakeLock wakeLock = ServiceTestSupport.wireWakeLock(service);
        WifiManager.WifiLock wifiLock = ServiceTestSupport.wireWifiLock(service);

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
        AudioManager audioManager = ServiceTestSupport.wireAudioManager(service);
        PowerManager.WakeLock wakeLock = ServiceTestSupport.wireWakeLock(service);
        wakeLock.acquire();
        TestSupport.setField(service, "savedAudioMode", 1);
        TestSupport.setField(service, "savedSpeakerphone", true);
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
            ServiceTestSupport.ServiceHandles handles = ServiceTestSupport.wireServiceHandles(service);
            AudioManager audioManager = handles.audioManager;
            audioManager.setMode(0);
            audioManager.setSpeakerphoneOn(false);
            PowerManager.WakeLock wakeLock = handles.wakeLock;
            wakeLock.acquire();
            WifiManager.WifiLock wifiLock = handles.wifiLock;
            wifiLock.acquire();

            TestSupport.setField(service, "savedAudioMode", 3);
            TestSupport.setField(service, "savedSpeakerphone", true);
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

            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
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
            AudioManager audioManager = ServiceTestSupport.wireAudioManager(service);
            audioManager.setMode(0);
            audioManager.setSpeakerphoneOn(false);
            WifiManager.WifiLock wifiLock = ServiceTestSupport.wireWifiLock(service);
            wifiLock.acquire();

            TestSupport.setField(service, "savedAudioMode", 2);
            TestSupport.setField(service, "savedSpeakerphone", true);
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
            TestSupport.setField(service, "savedAudioMode", 2);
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
            service.setCallback(new ServiceTestSupport.BridgeCallbackAdapter() {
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

    private static void testStopBridgeInternalSharedDeadlineWithFiveBlockedThreads() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        ServiceTestSupport.ServiceHandles handles = ServiceTestSupport.wireServiceHandles(service);
        AudioManager audioManager = handles.audioManager;
        audioManager.setMode(0);
        audioManager.setSpeakerphoneOn(false);
        PowerManager.WakeLock wakeLock = handles.wakeLock;
        wakeLock.acquire();
        WifiManager.WifiLock wifiLock = handles.wifiLock;
        wifiLock.acquire();

        TestSupport.setField(service, "savedAudioMode", 2);
        TestSupport.setField(service, "savedSpeakerphone", true);
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        TestSupport.setField(service, "currentMode", Mode.WIFI);

        AtomicInteger sweepTrackStops = new AtomicInteger(0);
        AudioTrack sweepTrack = new AudioTrack() {
            @Override
            public void stop() {
                sweepTrackStops.incrementAndGet();
            }
        };
        TestSupport.setField(service, "sweepTxTrack", sweepTrack);
        TestSupport.setField(service, "acousticSweepRunning", true);

        CountDownLatch allStarted = new CountDownLatch(5);
        CountDownLatch releaseBlock = new CountDownLatch(1);
        AtomicInteger interruptCount = new AtomicInteger(0);

        Thread usbSession = spawnUninterruptibleBlockedThread("sd-usb", allStarted, releaseBlock, interruptCount);
        Thread worker = spawnUninterruptibleBlockedThread("sd-worker", allStarted, releaseBlock, interruptCount);
        Thread downlink = spawnUninterruptibleBlockedThread("sd-down", allStarted, releaseBlock, interruptCount);
        Thread discovery = spawnUninterruptibleBlockedThread("sd-disc", allStarted, releaseBlock, interruptCount);
        Thread sweepTx = spawnUninterruptibleBlockedThread("sd-sweep", allStarted, releaseBlock, interruptCount);

        TestSupport.setField(service, "usbSessionThread", usbSession);
        TestSupport.setField(service, "workerThread", worker);
        TestSupport.setField(service, "downlinkThread", downlink);
        TestSupport.setField(service, "discoveryThread", discovery);
        TestSupport.setField(service, "sweepTxThread", sweepTx);

        TestSupport.assertTrue("All 5 blocked threads should start", allStarted.await(2, TimeUnit.SECONDS));

        try {
            Method stopInternal = AudioBridgeService.class.getDeclaredMethod("stopBridgeInternal");
            stopInternal.setAccessible(true);

            long startNs = System.nanoTime();
            stopInternal.invoke(service);
            long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);

            // Regression check: sequential joins or an extra 250 ms sweep join outside the shared deadline
            // must NEVER push teardown past the shared 1500 ms monotonic deadline (<= 1800 ms with jitter).
            TestSupport.assertTrue("stopBridgeInternal with 5 blocked threads must finish in <= 1800 ms, was " + wallMs + " ms",
                    wallMs <= 1800L);
            TestSupport.assertTrue("stopBridgeInternal must honor shared 1500 ms deadline (expected >= 1350 ms), was " + wallMs + " ms",
                    wallMs >= 1350L);
            TestSupport.assertTrue("All 5 threads must have been interrupted, got " + interruptCount.get(),
                    interruptCount.get() >= 5);
            TestSupport.assertTrue("sweepTxTrack.stop() must have been called", sweepTrackStops.get() == 1);
            TestSupport.assertTrue("All 5 thread references must be cleared",
                    TestSupport.getField(service, "usbSessionThread") == null
                            && TestSupport.getField(service, "workerThread") == null
                            && TestSupport.getField(service, "downlinkThread") == null
                            && TestSupport.getField(service, "discoveryThread") == null
                            && TestSupport.getField(service, "sweepTxThread") == null);
            TestSupport.assertTrue("sweepTxTrack and acousticSweepRunning must be cleared",
                    TestSupport.getField(service, "sweepTxTrack") == null
                            && !((Boolean) TestSupport.getField(service, "acousticSweepRunning")));
            TestSupport.assertTrue("Audio routing must be restored after shared-deadline teardown",
                    audioManager.mode == 2 && audioManager.speakerphoneOn);
            TestSupport.assertTrue("Locks must be released after shared-deadline teardown",
                    !wakeLock.isHeld() && !wifiLock.isHeld());

            System.out.println("PASS testStopBridgeInternalSharedDeadlineWithFiveBlockedThreads (stopBridgeInternal=" + wallMs + " ms)");
        } finally {
            releaseBlock.countDown();
            usbSession.join(2000);
            worker.join(2000);
            downlink.join(2000);
            discovery.join(2000);
            sweepTx.join(2000);
            service.onDestroy();
            ((ExecutorService) TestSupport.getField(service, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }
    }

    private static void testOnDestroyNonBlockingWithBlockedSweepAndRegisteredSensors() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        final Thread mainThread = Thread.currentThread();
        final AtomicBoolean unregisterCalledOnMainThread = new AtomicBoolean(false);
        final AtomicInteger slowUnregisterCalls = new AtomicInteger(0);

        SensorManager slowSensorManager = new SensorManager() {
            @Override
            public void unregisterListener(SensorEventListener listener) {
                if (Thread.currentThread() == mainThread) {
                    unregisterCalledOnMainThread.set(true);
                }
                try {
                    Thread.sleep(120L);
                } catch (InterruptedException ignored) {}
                slowUnregisterCalls.incrementAndGet();
                super.unregisterListener(listener);
            }
        };

        AtomicInteger sweepTrackStops = new AtomicInteger(0);
        AudioTrack sweepTrack = new AudioTrack() {
            @Override
            public void stop() {
                sweepTrackStops.incrementAndGet();
            }
        };

        TestSupport.setField(service, "sensorManager", slowSensorManager);
        TestSupport.setField(service, "presenceSensorRegistered", true);
        TestSupport.setField(service, "barometerRegistered", true);
        TestSupport.setField(service, "sweepTxTrack", sweepTrack);
        TestSupport.setField(service, "acousticSweepRunning", true);
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        TestSupport.setField(service, "currentMode", Mode.USB);

        CountDownLatch sweepStarted = new CountDownLatch(1);
        CountDownLatch releaseSweep = new CountDownLatch(1);
        AtomicInteger sweepInterrupts = new AtomicInteger(0);
        Thread sweepTx = spawnUninterruptibleBlockedThread("od-sweep", sweepStarted, releaseSweep, sweepInterrupts);
        TestSupport.setField(service, "sweepTxThread", sweepTx);
        TestSupport.assertTrue("Blocked sweepTxThread should start", sweepStarted.await(2, TimeUnit.SECONDS));

        try {
            long startNs = System.nanoTime();
            service.onDestroy();
            long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);

            TestSupport.assertTrue("onDestroy() with blocked sweepTxThread and registered sensors must return in < 50 ms, was " + wallMs + " ms",
                    wallMs < 50L);
            TestSupport.assertTrue("onDestroy() must stop sweepTxTrack immediately", sweepTrackStops.get() == 1);
            TestSupport.assertTrue("onDestroy() must not run SensorManager.unregisterListener on main thread",
                    !unregisterCalledOnMainThread.get());

            releaseSweep.countDown();
            ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
            TestSupport.assertTrue("controlExecutor must terminate cleanly", exec.awaitTermination(5, TimeUnit.SECONDS));

            TestSupport.assertTrue("sweepTxThread must have been interrupted and joined",
                    sweepInterrupts.get() >= 1 && !sweepTx.isAlive());
            TestSupport.assertTrue("sweepTxThread reference must be cleared",
                    TestSupport.getField(service, "sweepTxThread") == null);
            TestSupport.assertTrue("Both registered sensors must be unregistered once on controlExecutor, got " + slowUnregisterCalls.get(),
                    slowUnregisterCalls.get() == 2);
            TestSupport.assertTrue("Sensor registration flags must be cleared",
                    !((Boolean) TestSupport.getField(service, "presenceSensorRegistered"))
                            && !((Boolean) TestSupport.getField(service, "barometerRegistered")));

            System.out.println("PASS testOnDestroyNonBlockingWithBlockedSweepAndRegisteredSensors (onDestroy=" + wallMs + " ms)");
        } finally {
            releaseSweep.countDown();
            sweepTx.join(2000);
            ((ExecutorService) TestSupport.getField(service, "controlExecutor")).shutdownNow();
        }
    }

    private static void testStopBridgeInternalUnregistersSensorsOnceAfterSignalingStop() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        SensorEventListener lightListener = (SensorEventListener) TestSupport.getField(service, "presenceLightListener");
        SensorEventListener baroListener = (SensorEventListener) TestSupport.getField(service, "barometerListener");
        AtomicInteger lightUnregisters = new AtomicInteger(0);
        AtomicInteger baroUnregisters = new AtomicInteger(0);
        AtomicBoolean runningWasFalseOnUnregister = new AtomicBoolean(true);

        SensorManager trackingSensorManager = new SensorManager() {
            @Override
            public void unregisterListener(SensorEventListener listener) {
                if (((AtomicBoolean) TestSupport.getField(service, "running")).get()) {
                    runningWasFalseOnUnregister.set(false);
                }
                if (listener == lightListener) {
                    lightUnregisters.incrementAndGet();
                } else if (listener == baroListener) {
                    baroUnregisters.incrementAndGet();
                }
                super.unregisterListener(listener);
            }
        };

        TestSupport.setField(service, "sensorManager", trackingSensorManager);
        TestSupport.setField(service, "presenceSensorRegistered", true);
        TestSupport.setField(service, "barometerRegistered", true);
        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        TestSupport.setField(service, "currentMode", Mode.USB);

        try {
            Method stopInternal = AudioBridgeService.class.getDeclaredMethod("stopBridgeInternal");
            stopInternal.setAccessible(true);
            stopInternal.invoke(service);

            TestSupport.assertTrue("Presence light listener must be unregistered exactly once, got " + lightUnregisters.get(),
                    lightUnregisters.get() == 1);
            TestSupport.assertTrue("Barometer listener must be unregistered exactly once, got " + baroUnregisters.get(),
                    baroUnregisters.get() == 1);
            TestSupport.assertTrue("Total SensorManager.unregisterListener calls must be 2, got " + trackingSensorManager.unregisterCalls,
                    trackingSensorManager.unregisterCalls == 2);
            TestSupport.assertTrue("signalStopNonBlocking() must clear running before SensorManager.unregisterListener runs",
                    runningWasFalseOnUnregister.get());
            TestSupport.assertTrue("Sensor registration flags must be cleared",
                    !((Boolean) TestSupport.getField(service, "presenceSensorRegistered"))
                            && !((Boolean) TestSupport.getField(service, "barometerRegistered")));

            System.out.println("PASS testStopBridgeInternalUnregistersSensorsOnceAfterSignalingStop");
        } finally {
            service.onDestroy();
            ((ExecutorService) TestSupport.getField(service, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }
    }

    private static void testDesktopCallReopensOnSameSocket() throws Exception {
        LocalServerSocket server = new LocalServerSocket(Protocol.USB_SOCKET_NAME);
        AtomicInteger opens = new AtomicInteger();
        CountDownLatch waiting = new CountDownLatch(1);
        AudioManager am = new AudioManager() {
            @Override public int getMode() {
                int result = mode;
                if (result == MODE_IN_CALL) waiting.countDown();
                return result;
            }
        };
        AudioRecord broken = new AudioRecord(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED) {
            @Override public int read(short[] pcm, int offset, int count) {
                am.mode = AudioManager.MODE_IN_CALL;
                return AudioRecord.ERROR_DEAD_OBJECT;
            }
        };
        BlockingAudioRecord replacement = new BlockingAudioRecord();
        AudioBridgeService service = new AudioBridgeService() {
            @Override LocalServerSocket createUsbServerSocket(String name) { return server; }
            @Override AudioRecord createAudioRecordWithRetry(int rate, int bytes, int gen, AtomicBoolean alive) {
                return opens.getAndIncrement() == 0 ? broken : replacement;
            }
        };
        TestSupport.setField(service, "audioManager", am);
        ByteArrayOutputStream output = new ByteArrayOutputStream();
        try (PipedOutputStream control = new PipedOutputStream()) {
            LocalSocket client = new LocalSocket(new Credentials(101, Process.SHELL_UID, Process.SHELL_UID),
                    new PipedInputStream(control, 4096), output);
            service.startMode(Mode.USB);
            server.enqueueClientForTest(client);
            TestSupport.assertTrue("wait for telephony after failed read", waiting.await(2, TimeUnit.SECONDS));
            int before = output.size();
            long end = System.nanoTime() + TimeUnit.SECONDS.toNanos(2);
            while (output.size() == before && System.nanoTime() < end) Thread.sleep(10);
            TestSupport.assertTrue("heartbeat during call", output.size() > before);
            TestSupport.assertTrue("invalid input released with no reopen during call",
                    broken.released.get() && opens.get() == 1);
            am.mode = AudioManager.MODE_NORMAL;
            TestSupport.assertTrue("same USB socket recovers after call",
                    replacement.readEntered.await(2, TimeUnit.SECONDS) && opens.get() == 2);
        } finally {
            service.onDestroy();
            ((ExecutorService) TestSupport.getField(service, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }
        TestSupport.assertTrue("no focus left behind", am.activeRequest == null);
    }

    private static void testTrackedAudioRecordStopUnblocksCaptureInStreamAndWifi() throws Exception {
        // 1. Stream socket capture (USB / BT) path
        BlockingAudioRecord usbRecorder = new BlockingAudioRecord();
        LocalServerSocket usbServer = new LocalServerSocket(Protocol.USB_SOCKET_NAME);
        AudioBridgeService usbHarness = new AudioBridgeService() {
            @Override
            LocalServerSocket createUsbServerSocket(String name) {
                return usbServer;
            }

            @Override
            AudioRecord createAudioRecordWithRetry(int sampleRate, int frameBytes, int gen, AtomicBoolean sessionAlive) {
                return usbRecorder;
            }
        };

        PipedOutputStream peerToWatch = new PipedOutputStream();
        PipedInputStream watchIn = new PipedInputStream(peerToWatch, 4096);
        ByteArrayOutputStream watchOut = new ByteArrayOutputStream();
        LocalSocket usbClient = new LocalSocket(
                new Credentials(100, Process.SHELL_UID, Process.SHELL_UID), watchIn, watchOut);
        try {
            usbHarness.startMode(Mode.USB);
            usbServer.enqueueClientForTest(usbClient);
            TestSupport.assertTrue("USB AudioRecord.read should enter blocking capture",
                    usbRecorder.readEntered.await(2, TimeUnit.SECONDS));

            Method stopInternal = AudioBridgeService.class.getDeclaredMethod("stopBridgeInternal");
            stopInternal.setAccessible(true);
            long startNs = System.nanoTime();
            stopInternal.invoke(usbHarness);
            long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);

            TestSupport.assertTrue("USB teardown must stop tracked AudioRecord and exit well before 1500 ms deadline, was " + wallMs + " ms",
                    wallMs < 1000L);
            TestSupport.assertTrue("USB AudioRecord.stop() must have been called", usbRecorder.stopCalls.get() >= 1);
            TestSupport.assertTrue("USB AudioRecord.release() must have been called in worker finally", usbRecorder.released.get());
            TestSupport.assertTrue("USB AudioRecord.stop() must never be called after release()", !usbRecorder.stopAfterRelease.get());
            TestSupport.assertTrue("activeAudioRecord must be cleared after worker release",
                    TestSupport.getField(usbHarness, "activeAudioRecord") == null);
        } finally {
            try { peerToWatch.close(); } catch (IOException ignored) {}
            usbHarness.onDestroy();
            ((ExecutorService) TestSupport.getField(usbHarness, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }

        // 2. Wi-Fi capture path
        BlockingAudioRecord wifiRecorder = new BlockingAudioRecord();
        AudioBridgeService wifiHarness = new AudioBridgeService() {
            @Override
            DatagramSocket createUdpBoundSocket(int port, boolean broadcast, int timeoutMs, int gen) throws IOException {
                DatagramSocket s = new DatagramSocket(0);
                s.setSoTimeout(timeoutMs);
                return s;
            }

            @Override
            AudioRecord createWifiAudioRecord(int sampleRate, int frameBytes, int gen) {
                return wifiRecorder;
            }
        };
        wifiHarness.wifiIdleTimeoutMs = 60_000L;
        wifiHarness.wifiIdlePollMs = 15L;
        wifiHarness.wifiDiscoverySocketTimeoutMs = 20;
        wifiHarness.wifiPeerTimeoutMs = 60_000L;

        try {
            wifiHarness.startMode(Mode.WIFI_MIC);
            TestSupport.waitUntil(() -> wifiHarness.getCurrentMode() == Mode.WIFI_MIC, 2000, "WIFI_MIC should start");
            int gen = ((AtomicInteger) TestSupport.getField(wifiHarness, "sessionGen")).get();

            byte[] psk = WifiCrypto.randomBytes(Protocol.WIFI_CRYPTO_KEY_LEN);
            byte[] wn = WifiCrypto.generateHandshakeNonce();
            byte[] pn = WifiCrypto.generateHandshakeNonce();
            TestSupport.setField(wifiHarness, "wifiCryptoSession", new WifiCrypto.Session(psk, wn, pn));
            wifiHarness.onWifiPeerSeen(InetAddress.getLoopbackAddress(), 23456, gen);

            TestSupport.assertTrue("Wi-Fi AudioRecord.read should enter blocking capture",
                    wifiRecorder.readEntered.await(2, TimeUnit.SECONDS));

            Method stopInternal = AudioBridgeService.class.getDeclaredMethod("stopBridgeInternal");
            stopInternal.setAccessible(true);
            long startNs = System.nanoTime();
            stopInternal.invoke(wifiHarness);
            long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);

            TestSupport.assertTrue("Wi-Fi teardown must stop tracked AudioRecord and exit well before 1500 ms deadline, was " + wallMs + " ms",
                    wallMs < 1000L);
            TestSupport.assertTrue("Wi-Fi AudioRecord.stop() must have been called", wifiRecorder.stopCalls.get() >= 1);
            TestSupport.assertTrue("Wi-Fi AudioRecord.release() must have been called in worker finally", wifiRecorder.released.get());
            TestSupport.assertTrue("Wi-Fi AudioRecord.stop() must never be called after release()", !wifiRecorder.stopAfterRelease.get());
            TestSupport.assertTrue("activeAudioRecord must be cleared after Wi-Fi worker release",
                    TestSupport.getField(wifiHarness, "activeAudioRecord") == null);
        } finally {
            wifiHarness.onDestroy();
            ((ExecutorService) TestSupport.getField(wifiHarness, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }

        System.out.println("PASS testTrackedAudioRecordStopUnblocksCaptureInStreamAndWifi");
    }

    private static void testMainThreadStopAndDestroyCloseImmediatelyWithoutCrossSessionRace() throws Exception {
        verifyMainThreadImmediateSignal(false);
        verifyMainThreadImmediateSignal(true);
        verifyRapidStopThenRestartPreservesNewSessionSockets();
        System.out.println("PASS testMainThreadStopAndDestroyCloseImmediatelyWithoutCrossSessionRace");
    }

    private static void verifyMainThreadImmediateSignal(boolean testOnDestroy) throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        AtomicInteger recorderStops = new AtomicInteger(0);

        LocalServerSocket trackedServer = new LocalServerSocket(Protocol.USB_SOCKET_NAME);
        LocalSocket trackedClient = new LocalSocket();
        DatagramSocket trackedUdp = new DatagramSocket(0);
        AudioRecord trackedRecorder = new AudioRecord(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED) {
            @Override
            public void stop() {
                recorderStops.incrementAndGet();
            }
        };

        ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
        TestSupport.setField(service, "currentMode", Mode.USB);
        TestSupport.setField(service, "usbServerSocket", trackedServer);
        TestSupport.setField(service, "usbClientSocket", trackedClient);
        TestSupport.setField(service, "udpUplinkSocket", trackedUdp);
        TestSupport.setField(service, "activeAudioRecord", trackedRecorder);

        // Block controlExecutor while calling stop/destroy on the caller thread
        ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
        CountDownLatch controlBlocked = new CountDownLatch(1);
        CountDownLatch releaseControl = new CountDownLatch(1);
        exec.execute(() -> {
            controlBlocked.countDown();
            try {
                releaseControl.await(5, TimeUnit.SECONDS);
            } catch (InterruptedException ignored) {}
        });
        TestSupport.assertTrue("controlExecutor blocker should start", controlBlocked.await(2, TimeUnit.SECONDS));

        try {
            long startNs = System.nanoTime();
            if (testOnDestroy) {
                service.onDestroy();
            } else {
                Intent stopIntent = new Intent(service, AudioBridgeService.class)
                        .setAction(AudioBridgeService.ACTION_STOP_BRIDGE);
                service.onStartCommand(stopIntent, 0, 7);
            }
            long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);

            String label = testOnDestroy ? "onDestroy" : "onStartCommand(ACTION_STOP_BRIDGE)";
            TestSupport.assertTrue(label + " must return in < 50 ms even while controlExecutor is blocked, was " + wallMs + " ms",
                    wallMs < 50L);
            TestSupport.assertTrue(label + " must reset currentMode to NONE immediately",
                    service.getCurrentMode() == Mode.NONE);
            TestSupport.assertTrue(label + " must reset running to false immediately",
                    !((AtomicBoolean) TestSupport.getField(service, "running")).get());
            TestSupport.assertTrue(label + " must close usbServerSocket immediately", trackedServer.closed.get());
            TestSupport.assertTrue(label + " must close usbClientSocket immediately", trackedClient.closed.get());
            TestSupport.assertTrue(label + " must close udpUplinkSocket immediately", trackedUdp.isClosed());
            TestSupport.assertTrue(label + " must stop tracked AudioRecord immediately", recorderStops.get() >= 1);
            TestSupport.assertTrue(label + " must clear socket references immediately",
                    TestSupport.getField(service, "usbServerSocket") == null
                            && TestSupport.getField(service, "usbClientSocket") == null
                            && TestSupport.getField(service, "udpUplinkSocket") == null);
        } finally {
            releaseControl.countDown();
            if (!testOnDestroy) {
                service.onDestroy();
            }
            exec.awaitTermination(5, TimeUnit.SECONDS);
            trackedUdp.close();
        }
    }

    private static void verifyRapidStopThenRestartPreservesNewSessionSockets() throws Exception {
        LocalServerSocket firstServer = new LocalServerSocket(Protocol.USB_SOCKET_NAME);
        LocalServerSocket secondServer = new LocalServerSocket(Protocol.USB_SOCKET_NAME);
        AtomicInteger serverCreates = new AtomicInteger(0);
        AudioBridgeService service = new AudioBridgeService() {
            @Override
            LocalServerSocket createUsbServerSocket(String name) {
                return serverCreates.getAndIncrement() == 0 ? firstServer : secondServer;
            }
        };

        try {
            service.startMode(Mode.USB);
            TestSupport.waitUntil(() -> TestSupport.getField(service, "usbServerSocket") == firstServer,
                    2000, "First USB session should bind firstServer");

            Intent stopIntent = new Intent(service, AudioBridgeService.class)
                    .setAction(AudioBridgeService.ACTION_STOP_BRIDGE);
            service.onStartCommand(stopIntent, 0, 11);
            TestSupport.assertTrue("First session socket must be closed immediately on ACTION_STOP_BRIDGE",
                    firstServer.closed.get());

            // Immediately switch into a new USB session without waiting for any async closer
            service.startMode(Mode.USB);
            TestSupport.waitUntil(() -> TestSupport.getField(service, "usbServerSocket") == secondServer,
                    2000, "Second USB session should bind secondServer");

            TestSupport.assertTrue("New session socket must remain open after rapid stop-then-restart",
                    !secondServer.closed.get());
            TestSupport.assertTrue("New session mode must stay USB", service.getCurrentMode() == Mode.USB);
        } finally {
            service.onDestroy();
            ((ExecutorService) TestSupport.getField(service, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }
    }

    private static void testUsbPeerPreemptionStopsRecorderAndBoundsJoin() throws Exception {
        BlockingAudioRecord firstRecorder = new BlockingAudioRecord();
        BlockingAudioRecord secondRecorder = new BlockingAudioRecord();
        AtomicInteger recorderIdx = new AtomicInteger(0);
        LocalServerSocket usbServer = new LocalServerSocket(Protocol.USB_SOCKET_NAME);

        AudioBridgeService service = new AudioBridgeService() {
            @Override
            LocalServerSocket createUsbServerSocket(String name) {
                return usbServer;
            }

            @Override
            AudioRecord createAudioRecordWithRetry(int sampleRate, int frameBytes, int gen, AtomicBoolean sessionAlive) {
                return recorderIdx.getAndIncrement() == 0 ? firstRecorder : secondRecorder;
            }
        };

        PipedOutputStream peer1ToWatch = new PipedOutputStream();
        PipedInputStream watch1In = new PipedInputStream(peer1ToWatch, 4096);
        LocalSocket peer1Sock = new LocalSocket(
                new Credentials(101, Process.SHELL_UID, Process.SHELL_UID), watch1In, new ByteArrayOutputStream());

        PipedOutputStream peer2ToWatch = new PipedOutputStream();
        PipedInputStream watch2In = new PipedInputStream(peer2ToWatch, 4096);
        LocalSocket peer2Sock = new LocalSocket(
                new Credentials(102, Process.SHELL_UID, Process.SHELL_UID), watch2In, new ByteArrayOutputStream());

        try {
            service.startMode(Mode.USB);
            usbServer.enqueueClientForTest(peer1Sock);
            TestSupport.assertTrue("First USB peer should enter blocking AudioRecord.read",
                    firstRecorder.readEntered.await(2, TimeUnit.SECONDS));

            long preemptStartNs = System.nanoTime();
            usbServer.enqueueClientForTest(peer2Sock);
            TestSupport.assertTrue("Second USB peer should start streaming rapidly after preempting first peer",
                    secondRecorder.readEntered.await(1, TimeUnit.SECONDS));
            long preemptMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - preemptStartNs);

            TestSupport.assertTrue("USB peer preemption must complete rapidly (< 800 ms), was " + preemptMs + " ms",
                    preemptMs < 800L);
            TestSupport.assertTrue("Preempted USB peer socket must be closed", peer1Sock.closed.get());
            TestSupport.assertTrue("Preempted USB AudioRecord.stop() must be called", firstRecorder.stopCalls.get() >= 1);
            TestSupport.assertTrue("Preempted USB AudioRecord.release() must be called", firstRecorder.released.get());
            TestSupport.assertTrue("Preempted USB AudioRecord.stop() must not run after release()", !firstRecorder.stopAfterRelease.get());

            System.out.println("PASS testUsbPeerPreemptionStopsRecorderAndBoundsJoin (preempt=" + preemptMs + " ms)");
        } finally {
            try { peer1ToWatch.close(); } catch (IOException ignored) {}
            try { peer2ToWatch.close(); } catch (IOException ignored) {}
            service.onDestroy();
            ((ExecutorService) TestSupport.getField(service, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }
    }

    private static void testUsbPreemptionDelayedCtrlEofSkipsReopenAndPreservesNewSessionState() throws Exception {
        BlockingAudioRecord firstRecorder = new BlockingAudioRecord();
        CountDownLatch secondPositiveLevel = new CountDownLatch(1);
        AtomicBoolean secondSessionActive = new AtomicBoolean(false);
        AudioRecord secondRecorder = new AudioRecord(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED) {
            private volatile boolean stopped = false;

            @Override
            public void stop() {
                stopped = true;
            }

            @Override
            public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
                if (stopped) {
                    return 0;
                }
                for (int i = 0; i < sizeInShorts; i++) {
                    audioData[offsetInShorts + i] = (short) ((i & 1) == 0 ? 12000 : -12000);
                }
                secondSessionActive.set(true);
                try {
                    Thread.sleep(10);
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    return 0;
                }
                return sizeInShorts;
            }
        };

        AtomicInteger recorderIdx = new AtomicInteger(0);
        AtomicInteger reopenCalls = new AtomicInteger(0);
        AtomicInteger initFailures = new AtomicInteger(0);
        AtomicReference<Float> lastLevel = new AtomicReference<>(0f);
        AtomicInteger zeroLevelsAfterSecondSession = new AtomicInteger(0);
        LocalServerSocket usbServer = new LocalServerSocket(Protocol.USB_SOCKET_NAME);

        AudioBridgeService service = new AudioBridgeService() {
            @Override
            LocalServerSocket createUsbServerSocket(String name) {
                return usbServer;
            }

            @Override
            AudioRecord createAudioRecordWithRetry(int sampleRate, int frameBytes, int gen, AtomicBoolean sessionAlive) {
                int idx = recorderIdx.getAndIncrement();
                if (idx == 0) {
                    return firstRecorder;
                }
                if (idx == 1) {
                    return secondRecorder;
                }
                return null;
            }

            @Override
            AudioRecord reopenDesktopRecorder(
                    int sampleRate, int frameBytes, int frameMs, int gen,
                    AtomicBoolean sessionAlive, long sessionToken) {
                reopenCalls.incrementAndGet();
                return super.reopenDesktopRecorder(sampleRate, frameBytes, frameMs, gen, sessionAlive, sessionToken);
            }
        };

        AudioManager audioManager = ServiceTestSupport.wireAudioManager(service);
        service.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {}

            @Override
            public void onAudioLevel(float level) {
                lastLevel.set(level);
                if (secondSessionActive.get()) {
                    if (level > 0f) {
                        secondPositiveLevel.countDown();
                    } else if (secondPositiveLevel.getCount() == 0) {
                        zeroLevelsAfterSecondSession.incrementAndGet();
                    }
                }
            }

            @Override
            public void onMuteChanged(boolean muted) {}

            @Override
            public void onBridgeError(BridgeError error, boolean recoverable) {
                if (error == BridgeError.AUDIO_INIT_FAILED) {
                    initFailures.incrementAndGet();
                }
            }
        });

        CountDownLatch releasePeer1CtrlEof = new CountDownLatch(1);
        InputStream delayedPeer1In = new InputStream() {
            @Override
            public int read() {
                awaitRelease();
                return -1;
            }

            @Override
            public int read(byte[] b, int off, int len) {
                awaitRelease();
                return -1;
            }

            private void awaitRelease() {
                while (releasePeer1CtrlEof.getCount() > 0) {
                    try {
                        releasePeer1CtrlEof.await();
                    } catch (InterruptedException ignored) {
                        // Simulate delayed NomiCtrlRead EOF past stopActiveAudioRecord and join timeout
                    }
                }
            }
        };

        LocalSocket peer1Sock = new LocalSocket(
                new Credentials(201, Process.SHELL_UID, Process.SHELL_UID),
                delayedPeer1In,
                new ByteArrayOutputStream());

        PipedOutputStream peer2ToWatch = new PipedOutputStream();
        PipedInputStream watch2In = new PipedInputStream(peer2ToWatch, 4096);
        LocalSocket peer2Sock = new LocalSocket(
                new Credentials(202, Process.SHELL_UID, Process.SHELL_UID),
                watch2In,
                new ByteArrayOutputStream());

        try {
            service.startMode(Mode.USB);
            usbServer.enqueueClientForTest(peer1Sock);
            TestSupport.assertTrue("First USB peer should enter blocking AudioRecord.read",
                    firstRecorder.readEntered.await(2, TimeUnit.SECONDS));
            Thread firstSessionThread = (Thread) TestSupport.getField(service, "usbSessionThread");
            TestSupport.assertTrue("First USB session should hold audio focus", audioManager.activeRequest != null);

            // Preempt peer1 while NomiCtrlRead has NOT yet observed EOF
            usbServer.enqueueClientForTest(peer2Sock);
            TestSupport.assertTrue("Second USB peer should emit positive audio levels",
                    secondPositiveLevel.await(2, TimeUnit.SECONDS));

            TestSupport.assertEquals("Preempted USB session must skip reopenDesktopRecorder",
                    0, reopenCalls.get());
            TestSupport.assertEquals("Replacement USB session must not hit AUDIO_INIT_FAILED",
                    0, initFailures.get());
            TestSupport.assertTrue("activeAudioRecord must point to secondRecorder",
                    TestSupport.getField(service, "activeAudioRecord") == secondRecorder);
            TestSupport.assertTrue("Replacement USB session must retain audio focus",
                    audioManager.activeRequest != null);
            TestSupport.assertTrue("Replacement USB session must emit positive level",
                    lastLevel.get() > 0f);

            // Now let peer1's delayed NomiCtrlRead finish so peer1's finally block completes late
            releasePeer1CtrlEof.countDown();
            if (firstSessionThread != null) {
                firstSessionThread.join(2000L);
                TestSupport.assertTrue("Preempted USB session thread must exit cleanly", !firstSessionThread.isAlive());
            }

            TestSupport.assertEquals("Late exit of preempted session must not trigger reopenDesktopRecorder",
                    0, reopenCalls.get());
            TestSupport.assertEquals("Late exit of preempted session must not trigger AUDIO_INIT_FAILED",
                    0, initFailures.get());
            TestSupport.assertTrue("Preempted USB session must still release its own recorder",
                    firstRecorder.released.get());
            TestSupport.assertTrue("Late exit of preempted session must not overwrite activeAudioRecord",
                    TestSupport.getField(service, "activeAudioRecord") == secondRecorder);
            TestSupport.assertTrue("Late exit of preempted session must not abandon replacement audio focus",
                    audioManager.activeRequest != null);
            TestSupport.assertEquals("Late exit of preempted session must not zero replacement level meter",
                    0, zeroLevelsAfterSecondSession.get());

            System.out.println("PASS testUsbPreemptionDelayedCtrlEofSkipsReopenAndPreservesNewSessionState");
        } finally {
            releasePeer1CtrlEof.countDown();
            try { peer2ToWatch.close(); } catch (IOException ignored) {}
            service.onDestroy();
            ((ExecutorService) TestSupport.getField(service, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }
    }

    private static void testUsbPreemptionInterruptsRetrySleepsAndBlocksStaleRecorderOverwrite() throws Exception {
        CountDownLatch enteredAttempt1 = new CountDownLatch(1);
        AtomicInteger createAttempts = new AtomicInteger(0);
        AudioBridgeService service = new AudioBridgeService() {
            @Override
            AudioRecord instantiateAudioRecord(int audioSource, int sampleRate, int bufSize) {
                if (audioSource == MediaRecorder.AudioSource.MIC) {
                    createAttempts.incrementAndGet();
                    enteredAttempt1.countDown();
                }
                return new AudioRecord(audioSource, AudioRecord.STATE_UNINITIALIZED);
            }
        };

        try {
            ((AtomicBoolean) TestSupport.getField(service, "running")).set(true);
            ((AtomicInteger) TestSupport.getField(service, "sessionGen")).set(11);
            AtomicLong tokenCounter = (AtomicLong) TestSupport.getField(service, "usbSessionToken");
            tokenCounter.set(1L);

            AtomicBoolean alive = new AtomicBoolean(true);
            AtomicReference<AudioRecord> retryResult = new AtomicReference<>();
            AtomicBoolean sawInterrupted = new AtomicBoolean(false);
            long[] elapsedMs = new long[]{0L};

            Thread retryWorker = new Thread(() -> {
                long startNs = System.nanoTime();
                retryResult.set(service.createAudioRecordWithRetry(Protocol.SR_USB, 960, 11, alive));
                elapsedMs[0] = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);
                sawInterrupted.set(Thread.currentThread().isInterrupted());
            }, "test-retry-interrupt");
            retryWorker.start();

            TestSupport.assertTrue("createAudioRecordWithRetry should run attempt 1",
                    enteredAttempt1.await(2, TimeUnit.SECONDS));
            Thread.sleep(20L);
            retryWorker.interrupt();
            retryWorker.join(2000L);

            TestSupport.assertTrue("Interrupted createAudioRecordWithRetry must exit cleanly", !retryWorker.isAlive());
            TestSupport.assertTrue("Interrupted createAudioRecordWithRetry must return null", retryResult.get() == null);
            TestSupport.assertEquals("Interrupted createAudioRecordWithRetry must not continue retry loop",
                    1, createAttempts.get());
            TestSupport.assertTrue("Interrupted createAudioRecordWithRetry must preserve interrupt flag",
                    sawInterrupted.get());
            TestSupport.assertTrue("Interrupted retry sleep must abort rapidly (< 200 ms), was " + elapsedMs[0] + " ms",
                    elapsedMs[0] < 200L);

            // Advance USB token: stale token must be rejected by reopenDesktopRecorder and startAndTrackActiveRecorder
            tokenCounter.set(2L);
            int beforeStaleReopen = createAttempts.get();
            TestSupport.assertTrue("Stale USB token must be rejected immediately by reopenDesktopRecorder",
                    service.reopenDesktopRecorder(Protocol.SR_USB, 960, 10, 11, new AtomicBoolean(true), 1L) == null);
            TestSupport.assertEquals("Stale USB token reopen must not instantiate AudioRecord",
                    beforeStaleReopen, createAttempts.get());

            BlockingAudioRecord activeReplacement = new BlockingAudioRecord();
            AtomicInteger staleStartCalls = new AtomicInteger(0);
            AudioRecord staleCandidate = new AudioRecord(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED) {
                @Override
                public void startRecording() {
                    staleStartCalls.incrementAndGet();
                }
            };
            TestSupport.setField(service, "activeAudioRecord", activeReplacement);
            boolean started = service.startAndTrackActiveRecorder(
                    staleCandidate, 11, new AtomicBoolean(true), 1L);
            TestSupport.assertTrue("Stale USB token must be rejected by startAndTrackActiveRecorder", !started);
            TestSupport.assertEquals("Stale USB token must not call startRecording()", 0, staleStartCalls.get());
            TestSupport.assertTrue("Stale USB token must not overwrite activeAudioRecord",
                    TestSupport.getField(service, "activeAudioRecord") == activeReplacement);

            System.out.println("PASS testUsbPreemptionInterruptsRetrySleepsAndBlocksStaleRecorderOverwrite");
        } finally {
            service.onDestroy();
            ((ExecutorService) TestSupport.getField(service, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }
    }

    private static void testOnDestroyUnregistersSensorsAndTerminatesSensorHandlerThread() throws Exception {
        final SensorManager fakeSm = new SensorManager();
        fakeSm.lightWakeSensor = new Sensor(Sensor.TYPE_LIGHT, true);
        fakeSm.pressureSensor = new Sensor(Sensor.TYPE_PRESSURE, false);

        AudioBridgeService service = new AudioBridgeService() {
            @Override
            public Object getSystemService(String name) {
                if (Context.SENSOR_SERVICE.equals(name)) {
                    return fakeSm;
                }
                return super.getSystemService(name);
            }
        };

        try {
            service.onCreate();
            service.startPresenceLightMonitor();
            service.startBarometerMonitor();

            HandlerThread sensorThread = (HandlerThread) TestSupport.getField(service, "sensorHandlerThread");
            TestSupport.assertTrue("sensorHandlerThread must be created and alive",
                    sensorThread != null && sensorThread.isAlive());
            TestSupport.assertEquals("Both light and barometer listeners must be registered",
                    2, fakeSm.registeredListeners.size());

            long startNs = System.nanoTime();
            service.onDestroy();
            long wallMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);

            TestSupport.assertTrue("onDestroy() with active sensors must return in < 50 ms, was " + wallMs + " ms",
                    wallMs < 50L);

            ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
            TestSupport.assertTrue("controlExecutor must terminate cleanly", exec.awaitTermination(5, TimeUnit.SECONDS));

            TestSupport.assertTrue("onDestroy() must unregister both sensor listeners",
                    fakeSm.registeredListeners.isEmpty() && fakeSm.unregisterCalls == 2);
            TestSupport.assertTrue("onDestroy() must clear sensorHandlerThread and sensorHandler references",
                    TestSupport.getField(service, "sensorHandlerThread") == null
                            && TestSupport.getField(service, "sensorHandler") == null);

            sensorThread.join(2000L);
            TestSupport.assertTrue("sensorHandlerThread must terminate cleanly after quitSafely()",
                    !sensorThread.isAlive());
            System.out.println("PASS testOnDestroyUnregistersSensorsAndTerminatesSensorHandlerThread (onDestroy=" + wallMs + " ms)");
        } finally {
            ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
            if (!exec.isShutdown()) {
                service.onDestroy();
                exec.awaitTermination(5, TimeUnit.SECONDS);
            }
        }
    }

    private static void testAcousticSweepStopThreadDetachmentAndFlags() throws Exception {
        Method signalStop = AudioBridgeService.class.getDeclaredMethod("signalAcousticEmittersStopNonBlocking");
        signalStop.setAccessible(true);
        Method detachSweep = AudioBridgeService.class.getDeclaredMethod("detachSweepTxThread");
        detachSweep.setAccessible(true);

        // 1. signalAcousticEmittersStopNonBlocking must leave sweepTxThread attached for detachSweepTxThread()
        AudioBridgeService stopSvc = new AudioBridgeService();
        CountDownLatch stopStarted = new CountDownLatch(1);
        CountDownLatch stopRelease = new CountDownLatch(1);
        AtomicInteger stopInterrupts = new AtomicInteger(0);
        Thread stopSweepThread = spawnUninterruptibleBlockedThread(
                "sweep-stop-nonblocking", stopStarted, stopRelease, stopInterrupts);
        TestSupport.assertTrue("Blocked sweep thread should start for signalStop",
                stopStarted.await(2, TimeUnit.SECONDS));

        AtomicInteger stopTrackStops = new AtomicInteger(0);
        AudioTrack stopTrack = new AudioTrack() {
            @Override
            public void stop() {
                stopTrackStops.incrementAndGet();
            }
        };
        List<Boolean> stopCalibEvents = new ArrayList<>();
        stopSvc.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {}

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {}

            @Override
            public void onRoomCalibrationChanged(boolean active, float progress01) {
                stopCalibEvents.add(active);
            }
        });

        try {
            TestSupport.setField(stopSvc, "acousticSweepRunning", true);
            TestSupport.setField(stopSvc, "preferUnprocessedMic", true);
            ((AtomicBoolean) TestSupport.getField(stopSvc, "requestRecorderReopen")).set(true);
            ((AtomicInteger) TestSupport.getField(stopSvc, "pendingAcousticCancelReason"))
                    .set(Protocol.ACOUSTIC_CANCEL_REASON_USER);
            TestSupport.setField(stopSvc, "sweepTxTrack", stopTrack);
            TestSupport.setField(stopSvc, "sweepTxThread", stopSweepThread);

            signalStop.invoke(stopSvc);

            TestSupport.assertTrue("signalAcousticEmittersStopNonBlocking must clear acousticSweepRunning",
                    !((Boolean) TestSupport.getField(stopSvc, "acousticSweepRunning")));
            TestSupport.assertTrue("signalAcousticEmittersStopNonBlocking must clear preferUnprocessedMic",
                    !((Boolean) TestSupport.getField(stopSvc, "preferUnprocessedMic")));
            TestSupport.assertTrue("signalAcousticEmittersStopNonBlocking must clear requestRecorderReopen",
                    !((AtomicBoolean) TestSupport.getField(stopSvc, "requestRecorderReopen")).get());
            TestSupport.assertEquals("signalAcousticEmittersStopNonBlocking must reset pendingAcousticCancelReason",
                    -1, ((AtomicInteger) TestSupport.getField(stopSvc, "pendingAcousticCancelReason")).get());
            TestSupport.assertTrue("signalAcousticEmittersStopNonBlocking must stop and detach sweepTxTrack",
                    stopTrackStops.get() == 1 && TestSupport.getField(stopSvc, "sweepTxTrack") == null);
            TestSupport.assertTrue("signalAcousticEmittersStopNonBlocking must keep sweepTxThread attached",
                    TestSupport.getField(stopSvc, "sweepTxThread") == stopSweepThread);
            TestSupport.assertTrue("signalAcousticEmittersStopNonBlocking must notify calibration ended",
                    stopCalibEvents.size() == 1 && !stopCalibEvents.get(0));

            Thread detached = (Thread) detachSweep.invoke(stopSvc);
            TestSupport.assertTrue("detachSweepTxThread must return the attached sweepTxThread",
                    detached == stopSweepThread);
            TestSupport.assertTrue("detachSweepTxThread must clear sweepTxThread",
                    TestSupport.getField(stopSvc, "sweepTxThread") == null);
            // Keep the worker blocked until it has observed the interrupt. Releasing first
            // can make await() return normally before the worker records InterruptedException.
            TestSupport.waitUntil(() -> stopInterrupts.get() >= 1, 2000,
                    "sweep worker must observe the stop interrupt before release");
        } finally {
            stopRelease.countDown();
            stopSweepThread.join(2000);
            TestSupport.assertTrue("signalAcousticEmittersStopNonBlocking must interrupt sweepTxThread",
                    stopInterrupts.get() >= 1);
            stopSvc.onDestroy();
            ((ExecutorService) TestSupport.getField(stopSvc, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }

        // 2. cancelAcousticSweepCalibration must detach sweepTxThread immediately and set cancel reason before notify
        AudioBridgeService cancelSvc = new AudioBridgeService();
        CountDownLatch cancelStarted = new CountDownLatch(1);
        CountDownLatch cancelRelease = new CountDownLatch(1);
        AtomicInteger cancelInterrupts = new AtomicInteger(0);
        Thread cancelSweepThread = spawnUninterruptibleBlockedThread(
                "sweep-cancel", cancelStarted, cancelRelease, cancelInterrupts);
        TestSupport.assertTrue("Blocked sweep thread should start for cancel",
                cancelStarted.await(2, TimeUnit.SECONDS));

        AtomicInteger cancelTrackStops = new AtomicInteger(0);
        AudioTrack cancelTrack = new AudioTrack() {
            @Override
            public void stop() {
                cancelTrackStops.incrementAndGet();
            }
        };
        List<Boolean> cancelCalibEvents = new ArrayList<>();
        AtomicInteger reasonSeenInCallback = new AtomicInteger(-99);
        cancelSvc.setCallback(new AudioBridgeService.BridgeCallback() {
            @Override
            public void onConnectionChanged(boolean connected) {}

            @Override
            public void onAudioLevel(float level) {}

            @Override
            public void onMuteChanged(boolean muted) {}

            @Override
            public void onRoomCalibrationChanged(boolean active, float progress01) {
                try {
                    reasonSeenInCallback.set(
                            ((AtomicInteger) TestSupport.getField(cancelSvc, "pendingAcousticCancelReason")).get());
                } catch (Exception e) {
                    throw new RuntimeException(e);
                }
                cancelCalibEvents.add(active);
            }
        });

        try {
            TestSupport.setField(cancelSvc, "acousticSweepRunning", true);
            TestSupport.setField(cancelSvc, "preferUnprocessedMic", true);
            ((AtomicBoolean) TestSupport.getField(cancelSvc, "requestRecorderReopen")).set(false);
            ((AtomicInteger) TestSupport.getField(cancelSvc, "pendingAcousticCancelReason")).set(-1);
            TestSupport.setField(cancelSvc, "sweepTxTrack", cancelTrack);
            TestSupport.setField(cancelSvc, "sweepTxThread", cancelSweepThread);

            cancelSvc.cancelAcousticSweepCalibration(Protocol.ACOUSTIC_CANCEL_REASON_USER, true);

            TestSupport.assertTrue("cancelAcousticSweepCalibration must clear acousticSweepRunning",
                    !((Boolean) TestSupport.getField(cancelSvc, "acousticSweepRunning")));
            TestSupport.assertTrue("cancelAcousticSweepCalibration must clear preferUnprocessedMic",
                    !((Boolean) TestSupport.getField(cancelSvc, "preferUnprocessedMic")));
            TestSupport.assertTrue("cancelAcousticSweepCalibration must set requestRecorderReopen when unprocessed",
                    ((AtomicBoolean) TestSupport.getField(cancelSvc, "requestRecorderReopen")).get());
            TestSupport.assertEquals("cancelAcousticSweepCalibration must set pendingAcousticCancelReason",
                    Protocol.ACOUSTIC_CANCEL_REASON_USER,
                    ((AtomicInteger) TestSupport.getField(cancelSvc, "pendingAcousticCancelReason")).get());
            TestSupport.assertEquals("pendingAcousticCancelReason must be set before onRoomCalibrationChanged",
                    Protocol.ACOUSTIC_CANCEL_REASON_USER, reasonSeenInCallback.get());
            TestSupport.assertTrue("cancelAcousticSweepCalibration must stop and detach sweepTxTrack",
                    cancelTrackStops.get() == 1 && TestSupport.getField(cancelSvc, "sweepTxTrack") == null);
            TestSupport.assertTrue("cancelAcousticSweepCalibration must detach sweepTxThread immediately",
                    TestSupport.getField(cancelSvc, "sweepTxThread") == null);
            TestSupport.assertTrue("detachSweepTxThread after cancel must return null",
                    detachSweep.invoke(cancelSvc) == null);
            TestSupport.assertTrue("cancelAcousticSweepCalibration must notify calibration ended",
                    cancelCalibEvents.size() == 1 && !cancelCalibEvents.get(0));
            // Keep the worker blocked until it has observed the interrupt. Releasing first
            // can make await() return normally before the worker records InterruptedException.
            TestSupport.waitUntil(() -> cancelInterrupts.get() >= 1, 2000,
                    "sweep worker must observe the cancel interrupt before release");
        } finally {
            cancelRelease.countDown();
            cancelSweepThread.join(2000);
            TestSupport.assertTrue("cancelAcousticSweepCalibration must interrupt sweepTxThread",
                    cancelInterrupts.get() >= 1);
            cancelSvc.onDestroy();
            ((ExecutorService) TestSupport.getField(cancelSvc, "controlExecutor")).awaitTermination(5, TimeUnit.SECONDS);
        }

        System.out.println("PASS testAcousticSweepStopThreadDetachmentAndFlags");
    }

    private static final class BlockingAudioRecord extends AudioRecord {
        final CountDownLatch readEntered = new CountDownLatch(1);
        final CountDownLatch stopped = new CountDownLatch(1);
        final AtomicInteger stopCalls = new AtomicInteger(0);
        final AtomicBoolean stopAfterRelease = new AtomicBoolean(false);

        BlockingAudioRecord() {
            super(MediaRecorder.AudioSource.MIC, AudioRecord.STATE_INITIALIZED);
        }

        @Override
        public void stop() {
            if (released.get()) {
                stopAfterRelease.set(true);
            }
            stopCalls.incrementAndGet();
            stopped.countDown();
        }

        @Override
        public int read(short[] audioData, int offsetInShorts, int sizeInShorts) {
            readEntered.countDown();
            while (stopped.getCount() > 0) {
                try {
                    stopped.await();
                } catch (InterruptedException ignored) {
                    // Simulate native AudioRecord.read() ignoring Thread.interrupt() until stop() is called
                }
            }
            return 0;
        }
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
