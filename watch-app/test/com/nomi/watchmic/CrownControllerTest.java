package com.nomi.watchmic;

import android.media.AudioManager;
import android.os.SystemClock;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.TimeUnit;

/**
 * JVM unit tests verifying:
 * 1. Debounced PREF_MIC_GAIN writes across a 20-tick unclamped crown spin (0 during burst, 1 after delay).
 * 2. Clamped mic-gain spins at MIC_GAIN_MIN / MIC_GAIN_MAX skip preference writes while keeping HUD values.
 * 3. Immediate flush on onPause (idempotent on onStop) and cancel on onDestroy.
 * 4. 20-tick Wi-Fi duplex speaker volume spin with 0 main-thread AudioManager IPCs and coalesced background writes.
 * 5. Fresh boundary speaker volume ticks return 1.0f / 0.0f for HUD display while skipping setStreamVolume,
 *    and cancelling +1/-1 ticks skip setStreamVolume.
 * 6. Stale (>5s idle) refresh reconciles real system volume via BridgeCallback.onSpeakerVolumeChanged
 *    (including when cached volume was at max boundary while real volume dropped, or when real volume is at boundary),
 *    while background cache warm-up does not spuriously show the HUD.
 * 7. Non-blocking onDestroy and post-destroy guards against RejectedExecutionException.
 */
public class CrownControllerTest {

    private static final class FakeScheduler implements MicGainDebouncer.Scheduler {
        Runnable pendingTask = null;
        long pendingDelayMs = -1L;
        int postCount = 0;

        @Override
        public void cancel(Runnable task) {
            if (pendingTask == task) {
                pendingTask = null;
                pendingDelayMs = -1L;
            }
        }

        @Override
        public void postDelayed(Runnable task, long delayMs) {
            postCount++;
            pendingTask = task;
            pendingDelayMs = delayMs;
        }

        void firePending() {
            Runnable task = pendingTask;
            pendingTask = null;
            pendingDelayMs = -1L;
            if (task != null) {
                task.run();
            }
        }
    }

    private static final class VolumeRecordingCallback implements AudioBridgeService.BridgeCallback {
        final List<Float> hudVolumes = Collections.synchronizedList(new ArrayList<>());

        @Override
        public void onConnectionChanged(boolean connected) {}

        @Override
        public void onAudioLevel(float level) {}

        @Override
        public void onMuteChanged(boolean muted) {}

        @Override
        public void onSpeakerVolumeChanged(float volume01) {
            hudVolumes.add(volume01);
        }
    }

    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        try {
            testTwentyTickUnclampedMicGainSpinDebouncesToSingleWrite();
            testClampedMicGainSpinsSkipWritesWhileKeepingHudValues();
            testOnPauseFlushesDirtyMicGainImmediatelyAndClearsTimer();
            testTwentyTickWifiDuplexSpeakerVolumeSpinCoalescesOffMainThread();
            testFreshBoundaryAndCancellingSpeakerVolumeTicksKeepHudAndSkipWrites();
            testStaleRefreshSyncsHudToRealSystemVolume();
            testStaleBoundaryRefreshNeverSilentlyChangesVolumeAndShowsBoundaryHud();
            testSpeakerVolumeDispatchPostDestroyIsNonBlockingAndSafe();
            testCrownRoutingPolicyCoversModalOverlaysAndActiveModes();
            System.out.println("CrownControllerTest: all " + TestSupport.passedCount() + " assertions passed.");
        } finally {
            SystemClock.resetToSystemClock();
        }
    }

    private static void testTwentyTickUnclampedMicGainSpinDebouncesToSingleWrite() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        try {
            service.setMicGain(AudioBridgeService.MIC_GAIN_MIN); // 6.0f
            FakeScheduler scheduler = new FakeScheduler();
            List<Float> writtenGains = new ArrayList<>();
            MicGainDebouncer debouncer = new MicGainDebouncer(scheduler, writtenGains::add);

            // 20 unclamped ticks: 12 up (6 -> 42) then 8 down (42 -> 18)
            float lastGain = 0f;
            for (int i = 0; i < 20; i++) {
                int step = (i < 12) ? 1 : -1;
                float before = service.getMicGain();
                float after = service.adjustMicGain(step * 3.0f);
                TestSupport.assertTrue("Tick " + i + " must be unclamped", Float.compare(before, after) != 0);
                debouncer.schedule(after);
                lastGain = after;
            }

            TestSupport.assertEquals("0 preference writes during 20-tick burst", 0, writtenGains.size());
            TestSupport.assertFloatNear("Final in-memory gain must be 18.0f", 18.0f, lastGain, 0.001f);
            TestSupport.assertTrue("Debounce runnable must be pending", scheduler.pendingTask != null);
            TestSupport.assertEquals("Debounce delay must match SAVE_DELAY_MS",
                    MicGainDebouncer.SAVE_DELAY_MS, scheduler.pendingDelayMs);
            TestSupport.assertTrue("Debouncer must be dirty before timer fires", debouncer.isDirty());

            scheduler.firePending();

            TestSupport.assertEquals("Exactly 1 debounced write after delay", 1, writtenGains.size());
            TestSupport.assertFloatNear("Persisted gain must match final gain (18.0f)",
                    18.0f, writtenGains.get(0), 0.001f);
            TestSupport.assertTrue("Dirty flag must clear after flush", !debouncer.isDirty());
            System.out.println("PASS testTwentyTickUnclampedMicGainSpinDebouncesToSingleWrite");
        } finally {
            service.onDestroy();
        }
    }

    private static void testClampedMicGainSpinsSkipWritesWhileKeepingHudValues() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        try {
            FakeScheduler scheduler = new FakeScheduler();
            List<Float> writtenGains = new ArrayList<>();
            MicGainDebouncer debouncer = new MicGainDebouncer(scheduler, writtenGains::add);

            // Spin down at MIC_GAIN_MIN: skip debouncer.schedule, still returns MIC_GAIN_MIN for HUD
            service.setMicGain(AudioBridgeService.MIC_GAIN_MIN);
            for (int i = 0; i < 10; i++) {
                float before = service.getMicGain();
                float after = service.adjustMicGain(-3.0f);
                TestSupport.assertFloatNear("Clamped min gain for HUD", AudioBridgeService.MIC_GAIN_MIN, after, 0.001f);
                if (Float.compare(before, after) != 0) {
                    debouncer.schedule(after);
                }
            }

            // Spin up at MIC_GAIN_MAX: skip debouncer.schedule, still returns MIC_GAIN_MAX for HUD
            service.setMicGain(AudioBridgeService.MIC_GAIN_MAX);
            for (int i = 0; i < 10; i++) {
                float before = service.getMicGain();
                float after = service.adjustMicGain(3.0f);
                TestSupport.assertFloatNear("Clamped max gain for HUD", AudioBridgeService.MIC_GAIN_MAX, after, 0.001f);
                if (Float.compare(before, after) != 0) {
                    debouncer.schedule(after);
                }
            }

            TestSupport.assertEquals("Clamped ticks must queue 0 preference writes", 0, writtenGains.size());
            TestSupport.assertEquals("Clamped ticks must schedule 0 debounce timers", 0, scheduler.postCount);
            TestSupport.assertTrue("Dirty flag must remain false", !debouncer.isDirty());
            System.out.println("PASS testClampedMicGainSpinsSkipWritesWhileKeepingHudValues");
        } finally {
            service.onDestroy();
        }
    }

    private static void testOnPauseFlushesDirtyMicGainImmediatelyAndClearsTimer() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        try {
            service.setMicGain(24.0f);
            FakeScheduler scheduler = new FakeScheduler();
            List<Float> writtenGains = new ArrayList<>();
            MicGainDebouncer debouncer = new MicGainDebouncer(scheduler, writtenGains::add);

            for (int i = 0; i < 5; i++) {
                float after = service.adjustMicGain(3.0f);
                debouncer.schedule(after);
            }

            TestSupport.assertEquals("0 writes before onPause", 0, writtenGains.size());
            TestSupport.assertTrue("Timer pending before onPause", scheduler.pendingTask != null);

            boolean flushedOnPause = debouncer.flush();
            TestSupport.assertTrue("onPause flush must write dirty gain", flushedOnPause);
            TestSupport.assertEquals("Exactly 1 write on onPause flush", 1, writtenGains.size());
            TestSupport.assertFloatNear("Flushed gain must equal 39.0f", 39.0f, writtenGains.get(0), 0.001f);
            TestSupport.assertTrue("Pending timer cleared after flush", scheduler.pendingTask == null);
            TestSupport.assertTrue("Dirty flag cleared after flush", !debouncer.isDirty());

            boolean flushedOnStop = debouncer.flush();
            TestSupport.assertTrue("onStop flush must be idempotent no-op", !flushedOnStop);
            TestSupport.assertEquals("Total writes remain 1 after onStop", 1, writtenGains.size());

            debouncer.schedule(42.0f);
            TestSupport.assertTrue("Timer pending after schedule", scheduler.pendingTask != null);
            debouncer.cancel();
            TestSupport.assertTrue("Timer cleared after cancel", scheduler.pendingTask == null);
            System.out.println("PASS testOnPauseFlushesDirtyMicGainImmediatelyAndClearsTimer");
        } finally {
            service.onDestroy();
        }
    }

    private static void testTwentyTickWifiDuplexSpeakerVolumeSpinCoalescesOffMainThread() throws Exception {
        SystemClock.setElapsedRealtimeForTest(10_000L);
        AudioBridgeService service = new AudioBridgeService();
        try {
            AudioManager audioManager = ServiceTestSupport.wireAudioManager(service);
            audioManager.streamMaxVolume = 20;
            audioManager.streamVolume = 0;
            audioManager.trackedMainThread = Thread.currentThread();
            VolumeRecordingCallback cb = new VolumeRecordingCallback();
            service.setCallback(cb);

            // Background cache warm-up must NOT spuriously emit a HUD callback
            service.scheduleSpeakerVolumeCacheRefresh();
            TestSupport.waitUntil(
                    () -> audioManager.getStreamMaxVolumeCalls.get() == 1
                            && audioManager.getStreamVolumeCalls.get() == 1,
                    2000L,
                    "initial speaker volume cache refresh");
            TestSupport.assertEquals("Initial warm-up must not run on main thread",
                    0, audioManager.mainThreadAudioCalls.get());
            TestSupport.assertEquals("Initial warm-up must not spuriously trigger HUD callback",
                    0, cb.hudVolumes.size());

            // Hold controlExecutor so all 20 rapid crown ticks enqueue before background drain runs
            ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
            CountDownLatch blockerEntered = new CountDownLatch(1);
            CountDownLatch releaseBlocker = new CountDownLatch(1);
            exec.execute(() -> {
                blockerEntered.countDown();
                try {
                    releaseBlocker.await(2, TimeUnit.SECONDS);
                } catch (InterruptedException ignored) {}
            });
            TestSupport.assertTrue("Blocker task should start on controlExecutor",
                    blockerEntered.await(2, TimeUnit.SECONDS));

            float lastHudVol = -1f;
            for (int i = 1; i <= 20; i++) {
                float vol = service.adjustSpeakerVolume(1);
                TestSupport.assertTrue("Fresh tick " + i + " must return immediate HUD volume", !Float.isNaN(vol));
                TestSupport.assertFloatNear("Immediate HUD volume for tick " + i,
                        i / 20.0f, vol, 0.0001f);
                lastHudVol = vol;
            }

            TestSupport.assertFloatNear("Final immediate HUD volume must be 1.0f", 1.0f, lastHudVol, 0.0001f);
            TestSupport.assertEquals("0 main-thread AudioManager calls during 20-tick spin",
                    0, audioManager.mainThreadAudioCalls.get());

            releaseBlocker.countDown();
            TestSupport.waitUntil(
                    () -> audioManager.streamVolume == 20 && audioManager.setStreamVolumeCalls.get() >= 1,
                    2000L,
                    "coalesced setStreamVolume to reach target 20");

            TestSupport.assertEquals("20 rapid ticks must coalesce into 1 background setStreamVolume call",
                    1, audioManager.setStreamVolumeCalls.get());
            TestSupport.assertEquals("Final applied speaker volume must be 20", 20, audioManager.streamVolume);
            TestSupport.assertTrue("setStreamVolume must run off main thread",
                    audioManager.lastSetStreamVolumeThread != null
                            && audioManager.lastSetStreamVolumeThread != Thread.currentThread());
            TestSupport.assertEquals("Main-thread AudioManager calls must remain 0",
                    0, audioManager.mainThreadAudioCalls.get());
            System.out.println("PASS testTwentyTickWifiDuplexSpeakerVolumeSpinCoalescesOffMainThread");
        } finally {
            service.onDestroy();
        }
    }

    private static void testFreshBoundaryAndCancellingSpeakerVolumeTicksKeepHudAndSkipWrites() throws Exception {
        SystemClock.setElapsedRealtimeForTest(20_000L);
        AudioBridgeService service = new AudioBridgeService();
        try {
            AudioManager audioManager = ServiceTestSupport.wireAudioManager(service);
            audioManager.streamMaxVolume = 15;
            audioManager.streamVolume = 15;
            audioManager.trackedMainThread = Thread.currentThread();

            service.scheduleSpeakerVolumeCacheRefresh();
            TestSupport.waitUntil(() -> audioManager.getStreamVolumeCalls.get() == 1, 2000L, "cache warm at max");

            // 10 boundary ticks above max (15): must still return 1.0f for HUD, but 0 setStreamVolume calls
            for (int i = 0; i < 10; i++) {
                float vol = service.adjustSpeakerVolume(1);
                TestSupport.assertFloatNear("Boundary tick at max must still return 1.0f for HUD", 1.0f, vol, 0.0001f);
            }
            TestSupport.assertEquals("Boundary ticks above max must trigger 0 setStreamVolume calls",
                    0, audioManager.setStreamVolumeCalls.get());

            // 10 boundary ticks below min (0): must still return 0.0f for HUD, but 0 setStreamVolume calls
            audioManager.streamVolume = 0;
            service.scheduleSpeakerVolumeCacheRefresh();
            TestSupport.waitUntil(() -> audioManager.getStreamVolumeCalls.get() == 2, 2000L, "cache warm at min");
            for (int i = 0; i < 10; i++) {
                float vol = service.adjustSpeakerVolume(-1);
                TestSupport.assertFloatNear("Boundary tick at min must still return 0.0f for HUD", 0.0f, vol, 0.0001f);
            }
            TestSupport.assertEquals("Boundary ticks below min must trigger 0 setStreamVolume calls",
                    0, audioManager.setStreamVolumeCalls.get());

            // Cancelling +1 then -1 (7 -> 8 -> 7) before drain runs skips setStreamVolume
            audioManager.streamVolume = 7;
            service.scheduleSpeakerVolumeCacheRefresh();
            TestSupport.waitUntil(() -> audioManager.getStreamVolumeCalls.get() == 3, 2000L, "cache refresh at 7");

            ExecutorService exec = (ExecutorService) TestSupport.getField(service, "controlExecutor");
            CountDownLatch blockerEntered = new CountDownLatch(1);
            CountDownLatch releaseBlocker = new CountDownLatch(1);
            exec.execute(() -> {
                blockerEntered.countDown();
                try {
                    releaseBlocker.await(2, TimeUnit.SECONDS);
                } catch (InterruptedException ignored) {}
            });
            TestSupport.assertTrue("Blocker should start", blockerEntered.await(2, TimeUnit.SECONDS));

            float upVol = service.adjustSpeakerVolume(1);   // 7 -> 8
            float downVol = service.adjustSpeakerVolume(-1); // 8 -> 7
            TestSupport.assertFloatNear("Up tick should compute 8/15", 8f / 15f, upVol, 0.0001f);
            TestSupport.assertFloatNear("Down tick should compute 7/15", 7f / 15f, downVol, 0.0001f);

            releaseBlocker.countDown();
            CountDownLatch drained = new CountDownLatch(1);
            exec.execute(drained::countDown);
            TestSupport.assertTrue("Drain should complete", drained.await(2, TimeUnit.SECONDS));

            TestSupport.assertEquals("Cancelling +1/-1 ticks must skip setStreamVolume",
                    0, audioManager.setStreamVolumeCalls.get());
            TestSupport.assertEquals("Main-thread AudioManager calls must remain 0",
                    0, audioManager.mainThreadAudioCalls.get());
            System.out.println("PASS testFreshBoundaryAndCancellingSpeakerVolumeTicksKeepHudAndSkipWrites");
        } finally {
            service.onDestroy();
        }
    }

    private static void testStaleRefreshSyncsHudToRealSystemVolume() throws Exception {
        SystemClock.setElapsedRealtimeForTest(30_000L);
        AudioBridgeService service = new AudioBridgeService();
        try {
            AudioManager audioManager = ServiceTestSupport.wireAudioManager(service);
            audioManager.streamMaxVolume = 15;
            audioManager.streamVolume = 5;
            audioManager.trackedMainThread = Thread.currentThread();
            VolumeRecordingCallback cb = new VolumeRecordingCallback();
            service.setCallback(cb);

            service.scheduleSpeakerVolumeCacheRefresh();
            TestSupport.waitUntil(() -> audioManager.getStreamVolumeCalls.get() == 1, 2000L, "initial warm at 5");

            // External system volume changes from 5 to 10 while watch is idle past 5s window
            audioManager.streamVolume = 10;
            SystemClock.advanceBy(AudioBridgeService.SPEAKER_VOLUME_CACHE_IDLE_REFRESH_MS + 100L);

            // Stale crown tick +1 must NOT return stale 6/15; must defer and push real 11/15 via callback
            float immediate = service.adjustSpeakerVolume(1);
            TestSupport.assertTrue("Stale tick must return NaN instead of stale 6/15", Float.isNaN(immediate));
            TestSupport.assertEquals("0 main-thread AudioManager calls on stale tick",
                    0, audioManager.mainThreadAudioCalls.get());

            TestSupport.waitUntil(
                    () -> audioManager.streamVolume == 11 && cb.hudVolumes.size() == 1,
                    2000L,
                    "stale refresh to apply 11 and notify HUD");

            TestSupport.assertFloatNear("Callback HUD volume must match real 11/15",
                    11f / 15f, cb.hudVolumes.get(0), 0.0001f);
            TestSupport.assertFloatNear("Cached normalized volume must match real 11/15",
                    11f / 15f, service.getCachedSpeakerVolumeNormalized(), 0.0001f);
            TestSupport.assertEquals("Exact 1 setStreamVolume call for real volume 11",
                    1, audioManager.setStreamVolumeCalls.get());
            System.out.println("PASS testStaleRefreshSyncsHudToRealSystemVolume");
        } finally {
            service.onDestroy();
        }
    }

    private static void testStaleBoundaryRefreshNeverSilentlyChangesVolumeAndShowsBoundaryHud() throws Exception {
        SystemClock.setElapsedRealtimeForTest(40_000L);
        AudioBridgeService service = new AudioBridgeService();
        try {
            AudioManager audioManager = ServiceTestSupport.wireAudioManager(service);
            audioManager.streamMaxVolume = 15;
            audioManager.streamVolume = 15;
            audioManager.trackedMainThread = Thread.currentThread();
            VolumeRecordingCallback cb = new VolumeRecordingCallback();
            service.setCallback(cb);

            // Warm cache at max boundary (15/15)
            service.scheduleSpeakerVolumeCacheRefresh();
            TestSupport.waitUntil(() -> audioManager.getStreamVolumeCalls.get() == 1, 2000L, "warm at 15");

            // Case A: real system volume externally dropped to 5 while cache was at boundary 15
            audioManager.streamVolume = 5;
            SystemClock.advanceBy(AudioBridgeService.SPEAKER_VOLUME_CACHE_IDLE_REFRESH_MS + 100L);

            float immediateA = service.adjustSpeakerVolume(1);
            TestSupport.assertTrue("Stale boundary tick must defer to refresh", Float.isNaN(immediateA));
            TestSupport.waitUntil(
                    () -> audioManager.streamVolume == 6 && cb.hudVolumes.size() == 1,
                    2000L,
                    "stale boundary refresh to apply 6 and notify HUD");
            TestSupport.assertFloatNear("HUD callback must reflect real 6/15 (never silent)",
                    6f / 15f, cb.hudVolumes.get(0), 0.0001f);
            TestSupport.assertEquals("1 setStreamVolume call for 5 -> 6",
                    1, audioManager.setStreamVolumeCalls.get());

            // Case B: real system volume is actually at max (15/15) after another idle window
            audioManager.streamVolume = 15;
            SystemClock.advanceBy(AudioBridgeService.SPEAKER_VOLUME_CACHE_IDLE_REFRESH_MS + 100L);

            float immediateB = service.adjustSpeakerVolume(1);
            TestSupport.assertTrue("Stale tick at real max must defer to refresh", Float.isNaN(immediateB));
            TestSupport.waitUntil(() -> cb.hudVolumes.size() == 2, 2000L, "boundary HUD callback at 15/15");
            TestSupport.assertFloatNear("HUD callback must still show 100% at real boundary",
                    1.0f, cb.hudVolumes.get(1), 0.0001f);
            TestSupport.assertEquals("No extra setStreamVolume when real volume is already at max",
                    1, audioManager.setStreamVolumeCalls.get());
            TestSupport.assertEquals("Main-thread AudioManager calls must remain 0",
                    0, audioManager.mainThreadAudioCalls.get());
            System.out.println("PASS testStaleBoundaryRefreshNeverSilentlyChangesVolumeAndShowsBoundaryHud");
        } finally {
            service.onDestroy();
        }
    }

    private static void testSpeakerVolumeDispatchPostDestroyIsNonBlockingAndSafe() throws Exception {
        SystemClock.setElapsedRealtimeForTest(50_000L);
        AudioBridgeService service = new AudioBridgeService();
        AudioManager audioManager = ServiceTestSupport.wireAudioManager(service);
        audioManager.streamMaxVolume = 15;
        audioManager.streamVolume = 7;

        long startMs = System.nanoTime();
        service.onDestroy();
        long elapsedMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startMs);
        TestSupport.assertTrue("onDestroy must remain non-blocking (<500ms, got " + elapsedMs + "ms)", elapsedMs < 500L);

        // Calling adjustSpeakerVolume or scheduleSpeakerVolumeCacheRefresh after destroy must not throw
        float vol = service.adjustSpeakerVolume(1);
        TestSupport.assertTrue("Post-destroy adjustSpeakerVolume must return NaN safely", Float.isNaN(vol));
        service.scheduleSpeakerVolumeCacheRefresh();
        TestSupport.assertEquals("Post-destroy calls must not invoke setStreamVolume",
                0, audioManager.setStreamVolumeCalls.get());
        System.out.println("PASS testSpeakerVolumeDispatchPostDestroyIsNonBlockingAndSafe");
    }

    private static void testCrownRoutingPolicyCoversModalOverlaysAndActiveModes() {
        // 1. Recovery overlay has highest priority (even if calibration or pairing overlay is also visible)
        TestSupport.assertEquals("Recovery overlay takes priority over active USB mode",
                WatchPolicy.CrownAction.RECOVERY_FOCUS,
                WatchPolicy.resolveCrownAction(true, false, false, Mode.USB, false));
        TestSupport.assertEquals("Recovery overlay takes priority over calibration overlay",
                WatchPolicy.CrownAction.RECOVERY_FOCUS,
                WatchPolicy.resolveCrownAction(true, true, false, Mode.USB, false));
        TestSupport.assertEquals("Recovery overlay takes priority over Wi-Fi pairing overlay",
                WatchPolicy.CrownAction.RECOVERY_FOCUS,
                WatchPolicy.resolveCrownAction(true, false, true, Mode.NONE, false));

        // 2. Calibration overlay suppresses crown input (no gain/volume mutation or vibration)
        TestSupport.assertEquals("Calibration overlay blocks crown during active USB mode",
                WatchPolicy.CrownAction.IGNORE,
                WatchPolicy.resolveCrownAction(false, true, false, Mode.USB, false));
        TestSupport.assertEquals("Calibration overlay blocks crown during Wi-Fi duplex mode",
                WatchPolicy.CrownAction.IGNORE,
                WatchPolicy.resolveCrownAction(false, true, false, Mode.WIFI, true));
        TestSupport.assertEquals("Calibration overlay blocks crown during Wi-Fi mic mode",
                WatchPolicy.CrownAction.IGNORE,
                WatchPolicy.resolveCrownAction(false, true, false, Mode.WIFI_MIC, false));
        TestSupport.assertEquals("Calibration overlay blocks crown during Mode.NONE",
                WatchPolicy.CrownAction.IGNORE,
                WatchPolicy.resolveCrownAction(false, true, false, Mode.NONE, false));
        TestSupport.assertEquals("Calibration overlay takes priority over Wi-Fi pairing",
                WatchPolicy.CrownAction.IGNORE,
                WatchPolicy.resolveCrownAction(false, true, true, Mode.USB, false));

        // 3. Wi-Fi pairing overlay receives crown focus movement
        TestSupport.assertEquals("Wi-Fi pairing overlay routes crown to pairing focus",
                WatchPolicy.CrownAction.WIFI_PAIRING_FOCUS,
                WatchPolicy.resolveCrownAction(false, false, true, Mode.NONE, false));
        TestSupport.assertEquals("Wi-Fi pairing overlay takes priority over active mode",
                WatchPolicy.CrownAction.WIFI_PAIRING_FOCUS,
                WatchPolicy.resolveCrownAction(false, false, true, Mode.WIFI, true));

        // 4. Mode picker receives crown focus movement when Mode.NONE (or null)
        TestSupport.assertEquals("Mode.NONE routes crown to mode picker focus",
                WatchPolicy.CrownAction.MODE_PICKER_FOCUS,
                WatchPolicy.resolveCrownAction(false, false, false, Mode.NONE, false));
        TestSupport.assertEquals("null mode routes crown to mode picker focus",
                WatchPolicy.CrownAction.MODE_PICKER_FOCUS,
                WatchPolicy.resolveCrownAction(false, false, false, null, false));

        // 5. Normal active streaming routes to speaker volume (Wi-Fi duplex) or mic gain
        TestSupport.assertEquals("Wi-Fi duplex active routes crown to speaker volume",
                WatchPolicy.CrownAction.SPEAKER_VOLUME,
                WatchPolicy.resolveCrownAction(false, false, false, Mode.WIFI, true));
        TestSupport.assertEquals("Wi-Fi without duplex routes crown to mic gain",
                WatchPolicy.CrownAction.MIC_GAIN,
                WatchPolicy.resolveCrownAction(false, false, false, Mode.WIFI, false));
        TestSupport.assertEquals("USB mode routes crown to mic gain",
                WatchPolicy.CrownAction.MIC_GAIN,
                WatchPolicy.resolveCrownAction(false, false, false, Mode.USB, false));
        TestSupport.assertEquals("Bluetooth mode routes crown to mic gain",
                WatchPolicy.CrownAction.MIC_GAIN,
                WatchPolicy.resolveCrownAction(false, false, false, Mode.BLUETOOTH, false));
        TestSupport.assertEquals("Wi-Fi mic-only mode routes crown to mic gain",
                WatchPolicy.CrownAction.MIC_GAIN,
                WatchPolicy.resolveCrownAction(false, false, false, Mode.WIFI_MIC, false));
        System.out.println("PASS testCrownRoutingPolicyCoversModalOverlaysAndActiveModes");
    }
}
