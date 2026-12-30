package com.nomi.watchmic;

import android.media.AudioManager;
import android.os.SystemClock;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;

/**
 * JVM unit tests verifying:
 * 1. Debounced PREF_MIC_GAIN writes across a 20-tick unclamped crown spin (0 during burst, 1 after delay).
 * 2. Clamped mic-gain spins at MIC_GAIN_MIN and MIC_GAIN_MAX (0 pref writes, 0 haptics, 0 HUD updates).
 * 3. Immediate flush on onPause (and idempotency on onStop) clearing the pending debounce timer.
 * 4. 20-tick Wi-Fi duplex speaker volume spin with 0 main-thread AudioManager IPCs and coalesced background writes.
 * 5. Clamped speaker volume ticks and cancelling +1/-1 ticks skipping AudioManager.setStreamVolume.
 * 6. Speaker volume cache refresh on Wi-Fi duplex start and after idle window.
 * 7. Non-blocking onDestroy and post-destroy guards against RejectedExecutionException.
 * 8. Before-and-after benchmark counts documenting the IPC and preference write reduction.
 */
public class CrownControllerTest {

    private static final class FakeScheduler implements CrownController.Scheduler {
        Runnable pendingTask = null;
        long pendingDelayMs = -1L;
        int postCount = 0;
        int cancelCount = 0;

        @Override
        public void cancel(Runnable task) {
            cancelCount++;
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

    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        try {
            testTwentyTickUnclampedMicGainSpinDebouncesToSingleWrite();
            testClampedMicGainSpinsSkipWritesHapticsAndHud();
            testOnPauseFlushesDirtyMicGainImmediatelyAndClearsTimer();
            testTwentyTickWifiDuplexSpeakerVolumeSpinCoalescesOffMainThread();
            testClampedAndCancellingSpeakerVolumeTicksSkipAudioManagerWrites();
            testSpeakerVolumeCacheRefreshesAfterIdleWindow();
            testSpeakerVolumeDispatchPostDestroyIsNonBlockingAndSafe();
            testBeforeAfterBenchmarkCounts();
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
            AtomicLong fakeUptimeMs = new AtomicLong(1000L);
            AtomicInteger hapticCount = new AtomicInteger(0);
            AtomicInteger hudCount = new AtomicInteger(0);
            List<Float> hudGains = new ArrayList<>();

            CrownController controller = new CrownController(
                    scheduler,
                    writtenGains::add,
                    fakeUptimeMs::get,
                    (ms, amp) -> hapticCount.incrementAndGet());

            // 20 unclamped ticks: 12 ticks up (6 -> 42) then 8 ticks down (42 -> 18) at 10ms intervals
            for (int i = 0; i < 20; i++) {
                int step = (i < 12) ? 1 : -1;
                float before = service.getMicGain();
                float after = service.adjustMicGain(step * 3.0f);
                boolean changed = controller.handleMicGainTick(before, after, (gain, norm) -> {
                    hudCount.incrementAndGet();
                    hudGains.add(gain);
                });
                TestSupport.assertTrue("Tick " + i + " must be unclamped", changed);
                fakeUptimeMs.addAndGet(10L);
            }

            TestSupport.assertEquals("0 preference writes must occur during the 20-tick burst",
                    0, writtenGains.size());
            TestSupport.assertEquals("Immediate HUD update must run for all 20 changed ticks",
                    20, hudCount.get());
            TestSupport.assertFloatNear("Final HUD gain must equal 18.0f",
                    18.0f, hudGains.get(hudGains.size() - 1), 0.001f);
            TestSupport.assertTrue("Rapid crown haptics must be rate-limited during 10ms burst (got " + hapticCount.get() + ")",
                    hapticCount.get() > 0 && hapticCount.get() < 20);
            TestSupport.assertTrue("Debounce runnable must be pending after burst",
                    scheduler.pendingTask != null);
            TestSupport.assertEquals("Debounce delay must match MIC_GAIN_SAVE_DELAY_MS",
                    CrownController.MIC_GAIN_SAVE_DELAY_MS, scheduler.pendingDelayMs);
            TestSupport.assertTrue("Mic gain must be marked dirty before debounce fires",
                    controller.isMicGainDirty());

            // Simulate debounce timer firing after idle delay
            scheduler.firePending();

            TestSupport.assertEquals("Exactly 1 debounced preference write must occur after delay",
                    1, writtenGains.size());
            TestSupport.assertFloatNear("Persisted gain must match final gain (18.0f)",
                    18.0f, writtenGains.get(0), 0.001f);
            TestSupport.assertTrue("Dirty flag must clear after debounced write",
                    !controller.isMicGainDirty());
            System.out.println("PASS testTwentyTickUnclampedMicGainSpinDebouncesToSingleWrite");
        } finally {
            service.onDestroy();
        }
    }

    private static void testClampedMicGainSpinsSkipWritesHapticsAndHud() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        try {
            FakeScheduler scheduler = new FakeScheduler();
            List<Float> writtenGains = new ArrayList<>();
            AtomicLong fakeUptimeMs = new AtomicLong(5000L);
            AtomicInteger hapticCount = new AtomicInteger(0);
            AtomicInteger hudCount = new AtomicInteger(0);

            CrownController controller = new CrownController(
                    scheduler,
                    writtenGains::add,
                    fakeUptimeMs::get,
                    (ms, amp) -> hapticCount.incrementAndGet());

            // Spin downward while already at MIC_GAIN_MIN
            service.setMicGain(AudioBridgeService.MIC_GAIN_MIN);
            for (int i = 0; i < 10; i++) {
                float before = service.getMicGain();
                float after = service.adjustMicGain(-3.0f);
                boolean changed = controller.handleMicGainTick(before, after, (g, n) -> hudCount.incrementAndGet());
                TestSupport.assertTrue("Tick below MIC_GAIN_MIN must be gated as unchanged", !changed);
                fakeUptimeMs.addAndGet(100L);
            }

            // Spin upward while already at MIC_GAIN_MAX
            service.setMicGain(AudioBridgeService.MIC_GAIN_MAX);
            for (int i = 0; i < 10; i++) {
                float before = service.getMicGain();
                float after = service.adjustMicGain(3.0f);
                boolean changed = controller.handleMicGainTick(before, after, (g, n) -> hudCount.incrementAndGet());
                TestSupport.assertTrue("Tick above MIC_GAIN_MAX must be gated as unchanged", !changed);
                fakeUptimeMs.addAndGet(100L);
            }

            TestSupport.assertEquals("Clamped ticks must queue 0 preference writes", 0, writtenGains.size());
            TestSupport.assertEquals("Clamped ticks must schedule 0 debounce timers", 0, scheduler.postCount);
            TestSupport.assertEquals("Clamped ticks must trigger 0 haptics", 0, hapticCount.get());
            TestSupport.assertEquals("Clamped ticks must trigger 0 HUD refreshes", 0, hudCount.get());
            TestSupport.assertTrue("Dirty flag must remain false after clamped spins", !controller.isMicGainDirty());
            System.out.println("PASS testClampedMicGainSpinsSkipWritesHapticsAndHud");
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
            AtomicLong fakeUptimeMs = new AtomicLong(2000L);

            CrownController controller = new CrownController(
                    scheduler,
                    writtenGains::add,
                    fakeUptimeMs::get,
                    (ms, amp) -> {});

            for (int i = 0; i < 5; i++) {
                float before = service.getMicGain();
                float after = service.adjustMicGain(3.0f);
                controller.handleMicGainTick(before, after, null);
                fakeUptimeMs.addAndGet(15L);
            }

            TestSupport.assertEquals("0 writes before onPause", 0, writtenGains.size());
            TestSupport.assertTrue("Timer must be pending before onPause", scheduler.pendingTask != null);

            // Simulate MainActivity.onPause() flushing before super.onPause()
            boolean flushedOnPause = controller.flushPendingMicGain();
            TestSupport.assertTrue("onPause flush must write dirty gain", flushedOnPause);
            TestSupport.assertEquals("Exactly 1 write must occur on onPause flush", 1, writtenGains.size());
            TestSupport.assertFloatNear("Flushed gain must equal 39.0f", 39.0f, writtenGains.get(0), 0.001f);
            TestSupport.assertTrue("Pending timer must be cleared after onPause flush", scheduler.pendingTask == null);
            TestSupport.assertTrue("Dirty flag must be cleared after onPause flush", !controller.isMicGainDirty());

            // Simulate MainActivity.onStop() calling flushPendingMicGain() again
            boolean flushedOnStop = controller.flushPendingMicGain();
            TestSupport.assertTrue("onStop flush must be a no-op when already flushed", !flushedOnStop);
            TestSupport.assertEquals("Total writes must remain 1 after onStop", 1, writtenGains.size());

            // Also verify cancelPending() clears scheduled runnable on onDestroy()
            controller.scheduleMicGainSave(42.0f);
            TestSupport.assertTrue("Timer must be pending after scheduleMicGainSave", scheduler.pendingTask != null);
            controller.cancelPending();
            TestSupport.assertTrue("Timer must be cleared after cancelPending", scheduler.pendingTask == null);
            System.out.println("PASS testOnPauseFlushesDirtyMicGainImmediatelyAndClearsTimer");
        } finally {
            service.onDestroy();
        }
    }

    private static void testTwentyTickWifiDuplexSpeakerVolumeSpinCoalescesOffMainThread() throws Exception {
        SystemClock.setElapsedRealtimeForTest(10_000L);
        AudioBridgeService service = new AudioBridgeService();
        try {
            AudioManager audioManager = new AudioManager();
            audioManager.streamMaxVolume = 20;
            audioManager.streamVolume = 0;
            audioManager.trackedMainThread = Thread.currentThread();
            TestSupport.setField(service, "audioManager", audioManager);

            // Warm cache asynchronously (as happens when Wi-Fi duplex starts)
            service.scheduleSpeakerVolumeCacheRefresh();
            TestSupport.waitUntil(
                    () -> audioManager.getStreamMaxVolumeCalls.get() == 1
                            && audioManager.getStreamVolumeCalls.get() == 1,
                    2000L,
                    "initial speaker volume cache refresh");
            TestSupport.assertEquals("Initial cache refresh must not run on main thread",
                    0, audioManager.mainThreadAudioCalls.get());

            // Hold controlExecutor briefly so all 20 rapid crown ticks enqueue before background drain runs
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

            // Simulate 20-tick Wi-Fi duplex speaker volume spin (0 -> 20)
            float lastHudVol = -1f;
            for (int i = 1; i <= 20; i++) {
                float vol = service.adjustSpeakerVolumeIfChanged(1);
                TestSupport.assertTrue("Tick " + i + " must report changed volume", !Float.isNaN(vol));
                TestSupport.assertFloatNear("Immediate in-memory HUD volume for tick " + i,
                        i / 20.0f, vol, 0.0001f);
                lastHudVol = vol;
            }

            TestSupport.assertFloatNear("Final immediate HUD volume must be 1.0f", 1.0f, lastHudVol, 0.0001f);
            TestSupport.assertEquals("0 main-thread AudioManager calls during 20-tick spin",
                    0, audioManager.mainThreadAudioCalls.get());
            TestSupport.assertEquals("No extra getStreamMaxVolume calls during burst",
                    1, audioManager.getStreamMaxVolumeCalls.get());
            TestSupport.assertEquals("No extra getStreamVolume calls during burst",
                    1, audioManager.getStreamVolumeCalls.get());

            // Release controlExecutor so coalesced write executes off the main thread
            releaseBlocker.countDown();
            TestSupport.waitUntil(
                    () -> audioManager.streamVolume == 20 && audioManager.setStreamVolumeCalls.get() >= 1,
                    2000L,
                    "coalesced setStreamVolume to reach target 20");

            TestSupport.assertEquals("20 rapid ticks must coalesce into 1 background setStreamVolume call",
                    1, audioManager.setStreamVolumeCalls.get());
            TestSupport.assertEquals("Final applied speaker volume must be 20", 20, audioManager.streamVolume);
            TestSupport.assertTrue("setStreamVolume must run off the main thread",
                    audioManager.lastSetStreamVolumeThread != null
                            && audioManager.lastSetStreamVolumeThread != Thread.currentThread());
            TestSupport.assertEquals("Main-thread AudioManager calls must remain 0",
                    0, audioManager.mainThreadAudioCalls.get());
            System.out.println("PASS testTwentyTickWifiDuplexSpeakerVolumeSpinCoalescesOffMainThread");
        } finally {
            service.onDestroy();
        }
    }

    private static void testClampedAndCancellingSpeakerVolumeTicksSkipAudioManagerWrites() throws Exception {
        SystemClock.setElapsedRealtimeForTest(20_000L);
        AudioBridgeService service = new AudioBridgeService();
        try {
            AudioManager audioManager = new AudioManager();
            audioManager.streamMaxVolume = 15;
            audioManager.streamVolume = 15;
            audioManager.trackedMainThread = Thread.currentThread();
            TestSupport.setField(service, "audioManager", audioManager);

            service.scheduleSpeakerVolumeCacheRefresh();
            TestSupport.waitUntil(() -> audioManager.getStreamVolumeCalls.get() == 1, 2000L, "cache warm at max");

            FakeScheduler scheduler = new FakeScheduler();
            AtomicLong fakeUptimeMs = new AtomicLong(1000L);
            AtomicInteger hapticCount = new AtomicInteger(0);
            AtomicInteger hudCount = new AtomicInteger(0);
            CrownController controller = new CrownController(
                    scheduler,
                    g -> {},
                    fakeUptimeMs::get,
                    (ms, amp) -> hapticCount.incrementAndGet());

            // 10 clamped ticks above max (15)
            for (int i = 0; i < 10; i++) {
                float vol = service.adjustSpeakerVolumeIfChanged(1);
                boolean changed = controller.handleSpeakerVolumeTick(vol, v -> hudCount.incrementAndGet());
                TestSupport.assertTrue("Clamped volume tick above max must return unchanged", !changed);
                fakeUptimeMs.addAndGet(100L);
            }
            TestSupport.assertEquals("Clamped ticks above max must trigger 0 setStreamVolume calls",
                    0, audioManager.setStreamVolumeCalls.get());
            TestSupport.assertEquals("Clamped ticks above max must trigger 0 haptics",
                    0, hapticCount.get());
            TestSupport.assertEquals("Clamped ticks above max must trigger 0 HUD updates",
                    0, hudCount.get());

            // Now test cancelling +1 then -1 (from 7 -> 8 -> 7) before background drain runs
            audioManager.streamVolume = 7;
            service.scheduleSpeakerVolumeCacheRefresh();
            TestSupport.waitUntil(() -> audioManager.getStreamVolumeCalls.get() == 2, 2000L, "cache refresh at 7");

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

            float upVol = service.adjustSpeakerVolumeIfChanged(1);   // 7 -> 8
            float downVol = service.adjustSpeakerVolumeIfChanged(-1); // 8 -> 7 (equals lastAppliedSpeakerVolume)
            TestSupport.assertFloatNear("Up tick should compute 8/15", 8f / 15f, upVol, 0.0001f);
            TestSupport.assertFloatNear("Down tick should compute 7/15", 7f / 15f, downVol, 0.0001f);

            releaseBlocker.countDown();
            // Wait for controlExecutor to drain via a barrier task
            CountDownLatch drained = new CountDownLatch(1);
            exec.execute(drained::countDown);
            TestSupport.assertTrue("Drain should complete", drained.await(2, TimeUnit.SECONDS));

            TestSupport.assertEquals("Cancelling +1/-1 must skip setStreamVolume when target == lastApplied",
                    0, audioManager.setStreamVolumeCalls.get());
            TestSupport.assertEquals("Main-thread AudioManager calls must be 0",
                    0, audioManager.mainThreadAudioCalls.get());
            System.out.println("PASS testClampedAndCancellingSpeakerVolumeTicksSkipAudioManagerWrites");
        } finally {
            service.onDestroy();
        }
    }

    private static void testSpeakerVolumeCacheRefreshesAfterIdleWindow() throws Exception {
        SystemClock.setElapsedRealtimeForTest(30_000L);
        AudioBridgeService service = new AudioBridgeService();
        try {
            AudioManager audioManager = new AudioManager();
            audioManager.streamMaxVolume = 15;
            audioManager.streamVolume = 5;
            audioManager.trackedMainThread = Thread.currentThread();
            TestSupport.setField(service, "audioManager", audioManager);
            service.speakerVolumeIdleRefreshMs = 5000L;

            service.scheduleSpeakerVolumeCacheRefresh();
            TestSupport.waitUntil(() -> audioManager.getStreamVolumeCalls.get() == 1, 2000L, "initial cache refresh");

            // External volume change while idle for 6 seconds (> 5000ms)
            audioManager.streamVolume = 10;
            SystemClock.advanceBy(6000L);

            service.adjustSpeakerVolumeIfChanged(1);
            TestSupport.assertEquals("Idle refresh tick must still make 0 main-thread AudioManager calls",
                    0, audioManager.mainThreadAudioCalls.get());

            TestSupport.waitUntil(
                    () -> audioManager.getStreamVolumeCalls.get() == 2 && audioManager.streamVolume == 11,
                    2000L,
                    "idle refresh + apply delta onto refreshed level");

            TestSupport.assertEquals("Volume after idle refresh +1 from external 10 must be 11",
                    11, audioManager.streamVolume);
            TestSupport.assertEquals("Main-thread AudioManager calls must remain 0",
                    0, audioManager.mainThreadAudioCalls.get());
            System.out.println("PASS testSpeakerVolumeCacheRefreshesAfterIdleWindow");
        } finally {
            service.onDestroy();
        }
    }

    private static void testSpeakerVolumeDispatchPostDestroyIsNonBlockingAndSafe() throws Exception {
        AudioBridgeService service = new AudioBridgeService();
        AudioManager audioManager = new AudioManager();
        audioManager.trackedMainThread = Thread.currentThread();
        TestSupport.setField(service, "audioManager", audioManager);

        long startNs = System.nanoTime();
        service.onDestroy();
        long elapsedMs = TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - startNs);
        TestSupport.assertTrue("onDestroy() must remain non-blocking (<50ms), was " + elapsedMs + " ms",
                elapsedMs < 50L);

        // Post-destroy calls must not throw RejectedExecutionException or touch AudioManager on main thread
        service.scheduleSpeakerVolumeCacheRefresh();
        service.adjustSpeakerVolume(1);
        service.adjustSpeakerVolumeIfChanged(-1);
        TestSupport.assertEquals("Post-destroy calls must make 0 main-thread AudioManager calls",
                0, audioManager.mainThreadAudioCalls.get());
        System.out.println("PASS testSpeakerVolumeDispatchPostDestroyIsNonBlockingAndSafe");
    }

    private static void testBeforeAfterBenchmarkCounts() throws Exception {
        // Legacy baseline for a 20-tick burst:
        // - Mic-gain spin: 20 SharedPreferences.Editor.apply() writes + 20 vibrator.hasVibrator() + 20 vibrator.vibrate()
        // - Wi-Fi duplex volume spin: 20 * (getStreamMaxVolume + getStreamVolume + setStreamVolume + vibrate) = 80 UI-thread Binder IPCs
        final int legacyMicGainPrefWrites = 20;
        final int legacyDuplexUiThreadBinderIpcs = 80;

        // Measure new mic-gain 20-tick burst
        AudioBridgeService service = new AudioBridgeService();
        try {
            service.setMicGain(AudioBridgeService.MIC_GAIN_MIN);
            FakeScheduler scheduler = new FakeScheduler();
            AtomicInteger newPrefWrites = new AtomicInteger(0);
            AtomicLong fakeUptimeMs = new AtomicLong(1000L);
            CrownController controller = new CrownController(
                    scheduler,
                    g -> newPrefWrites.incrementAndGet(),
                    fakeUptimeMs::get,
                    (ms, amp) -> {});

            for (int i = 0; i < 20; i++) {
                int step = (i < 12) ? 1 : -1;
                float before = service.getMicGain();
                float after = service.adjustMicGain(step * 3.0f);
                controller.handleMicGainTick(before, after, null);
                fakeUptimeMs.addAndGet(10L);
            }
            scheduler.firePending();

            // Measure new Wi-Fi duplex 20-tick burst
            SystemClock.setElapsedRealtimeForTest(50_000L);
            AudioManager audioManager = new AudioManager();
            audioManager.streamMaxVolume = 20;
            audioManager.streamVolume = 0;
            audioManager.trackedMainThread = Thread.currentThread();
            TestSupport.setField(service, "audioManager", audioManager);
            service.scheduleSpeakerVolumeCacheRefresh();
            TestSupport.waitUntil(() -> audioManager.getStreamVolumeCalls.get() == 1, 2000L, "benchmark cache warm");

            for (int i = 0; i < 20; i++) {
                service.adjustSpeakerVolumeIfChanged(1);
            }
            int newUiThreadAudioIpcs = audioManager.mainThreadAudioCalls.get();

            TestSupport.assertTrue("New pref writes must drop from 20 to <= 1",
                    newPrefWrites.get() <= 1 && newPrefWrites.get() < legacyMicGainPrefWrites);
            TestSupport.assertEquals("New UI-thread AudioManager IPCs must drop from 80 to 0",
                    0, newUiThreadAudioIpcs);

            System.out.println("BENCHMARK 20-tick crown burst: prefWrites "
                    + legacyMicGainPrefWrites + " -> " + newPrefWrites.get()
                    + ", uiThreadAudioIpcs " + legacyDuplexUiThreadBinderIpcs + " -> " + newUiThreadAudioIpcs);
            System.out.println("PASS testBeforeAfterBenchmarkCounts");
        } finally {
            service.onDestroy();
        }
    }
}
