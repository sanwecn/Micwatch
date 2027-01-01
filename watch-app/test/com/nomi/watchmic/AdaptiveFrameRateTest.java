package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Canvas;
import android.view.Surface;
import android.view.SurfaceHolder;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Unit and regression tests for:
 * 1. Adaptive frame-rate tiers in NomiFaceView.computeTargetFrameIntervalMs(...)
 *    (45 FPS active/transition, 15-20 FPS steady disconnected, 24/30 FPS calm awake idle, 2-4 FPS deep rest).
 * 2. Before-and-after FPS reduction guarantees (>=55% disconnected, >=66% deep rest).
 * 3. Pre-cached Mode.waitingLabel zero-allocation rendering in NomiFaceView.renderFrame(...).
 * 4. NomiFaceView startAnimation() / stopAnimation() / restart lifecycle on NomiSurfaceRender.
 */
public class AdaptiveFrameRateTest {
    public static void main(String[] args) throws Exception {
        TestSupport.resetPassed();
        testActiveMotionAndTransitionsReturn22Ms();
        testSteadyDisconnectedTierAndRegressionGuard();
        testCalmAwakeIdleTiers();
        testCloudFramePacing();
        testDeepRestTierAndRegressionGuard();
        testFpsReductionPercentages();
        testCachedWaitingLabelsZeroAllocation();
        testDeskAlertLifetime();
        testEchoSuppressedPriorityAndRender();
        testRenderThreadPauseAndResumeLifecycle();
        System.out.println("AdaptiveFrameRateTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testCloudFramePacing() {
        Skin cloud = Skin.BLOUB_CLOUD;
        TestSupport.assertEquals("fast frames sleep until the deadline", 17L,
                NomiFaceView.computeFrameSleepMs(cloud, 22L, 5L));
        TestSupport.assertEquals("no jump in delay at a 10ms draw", 12L,
                NomiFaceView.computeFrameSleepMs(cloud, 22L, 10L));
        TestSupport.assertEquals("idle animation stays within its target", 13L,
                NomiFaceView.computeFrameSleepMs(cloud, 33L, 20L));
        TestSupport.assertEquals("leave CPU time for audio near the deadline", 10L,
                NomiFaceView.computeFrameSleepMs(cloud, 22L, 19L));
        TestSupport.assertEquals("a missed deadline still yields", 15L,
                NomiFaceView.computeFrameSleepMs(cloud, 22L, 30L));
        TestSupport.assertEquals("extra backoff on a throttled device", 38L,
                NomiFaceView.computeFrameSleepMs(cloud, 22L, 60L));
        TestSupport.assertEquals("a stall cannot add more than 80ms of backoff", 80L,
                NomiFaceView.computeFrameSleepMs(cloud, 22L, 200L));
        TestSupport.assertEquals("disconnected guard unchanged", 60L,
                NomiFaceView.computeFrameSleepMs(cloud, 60L, 30L));
        TestSupport.assertEquals("deep rest remains low power", 313L,
                NomiFaceView.computeFrameSleepMs(cloud, 333L, 20L));
        TestSupport.assertEquals("NOMI duty cycle unchanged", 40L,
                NomiFaceView.computeFrameSleepMs(Skin.NOMI, 22L, 20L));
    }

    private static void testActiveMotionAndTransitionsReturn22Ms() {
        long now = 10_000L;

        // Connect and disconnect blend transitions must stay at 45 FPS (22ms)
        TestSupport.assertEquals("connectBlend rising transition (0.02f)", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 0.02f, 0f, 0f, 0f,
                        false, false, false, false, now, 0L, 0L));
        TestSupport.assertEquals("connectBlend mid transition (0.50f)", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 0.50f, 0f, 0f, 0f,
                        false, false, false, false, now, 0L, 0L));
        TestSupport.assertEquals("connectBlend finishing transition (0.98f)", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 0.98f, 0f, 0f, 0f,
                        false, false, false, false, now, 0L, 0L));

        // Other blend transitions
        TestSupport.assertEquals("muteBlend transition", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 1.0f, 0f, 0.5f, 0f,
                        false, false, false, false, now, 0L, 0L));
        TestSupport.assertEquals("sleepBlend transition", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 1.0f, 0f, 0f, 0.5f,
                        false, false, false, false, now, 0L, 0L));
        TestSupport.assertEquals("waveBlend transition", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0.5f, 1.0f, 0f, 0f, 0f,
                        false, false, false, false, now, 0L, 0L));
        TestSupport.assertEquals("exprBlend transition", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 1.0f, 0.5f, 0f, 0f,
                        false, false, false, false, now, 0L, 0L));
        TestSupport.assertEquals("audioBlend transition", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0.5f, 0f, 1.0f, 0f, 0f, 0f,
                        false, false, false, false, now, 0L, 0L));

        // Active motion triggers
        TestSupport.assertEquals("audio active", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 1.0f, 0f, 1.0f, 0f, 0f, 0f,
                        false, false, false, false, now, 0L, 0L));
        TestSupport.assertEquals("wave-hello active", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 1.0f, 1.0f, 0f, 0f, 0f,
                        false, false, false, false, now, 0L, 0L));
        TestSupport.assertEquals("micro-expression active", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 1.0f, 1.0f, 0f, 0f,
                        false, false, false, false, now, 0L, 0L));
        TestSupport.assertEquals("blinking while disconnected ramps to 45 FPS", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 0.0f, 0f, 0f, 0f,
                        true, false, false, false, now, 0L, 0L));
        TestSupport.assertEquals("gaze spring moving", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 0.0f, 0f, 0f, 0f,
                        false, true, false, false, now, 0L, 0L));
        TestSupport.assertEquals("pointer down wakes deep rest to 45 FPS", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 1.0f, 0f, 0f, 1.0f,
                        false, false, true, false, now, 0L, 0L));
        TestSupport.assertEquals("singleTapPending", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 1.0f, 0f, 0f, 1.0f,
                        false, false, false, true, now, 0L, 0L));
        TestSupport.assertEquals("crown HUD visible", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 1.0f, 0f, 0f, 1.0f,
                        false, false, false, false, now, now + 500L, 0L));
        TestSupport.assertEquals("gesture hint visible", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 1.0f, 0f, 0f, 1.0f,
                        false, false, false, false, now, 0L, now + 500L));
    }

    private static void testSteadyDisconnectedTierAndRegressionGuard() {
        long now = 10_000L;
        long nomiDisconnected = NomiFaceView.computeTargetFrameIntervalMs(
                Skin.NOMI, 0f, 0f, 0.0f, 0f, 0f, 0f,
                false, false, false, false, now, 0L, 0L);
        long bloubDisconnected = NomiFaceView.computeTargetFrameIntervalMs(
                Skin.BLOUB_CLOUD, 0f, 0f, 0.01f, 0f, 0f, 0f,
                false, false, false, false, now, 0L, 0L);

        TestSupport.assertTrue("steady disconnected NOMI must be in 50-66ms (15-20 FPS), got " + nomiDisconnected,
                nomiDisconnected >= 50L && nomiDisconnected <= 66L);
        TestSupport.assertTrue("steady disconnected Bloub Cloud must be in 50-66ms (15-20 FPS), got " + bloubDisconnected,
                bloubDisconnected >= 50L && bloubDisconnected <= 66L);
        TestSupport.assertTrue("regression guard: connectBlend <= 0.01f must NOT revert to 45 FPS (22ms)",
                nomiDisconnected != 22L && bloubDisconnected != 22L);
        TestSupport.assertEquals("exact steady disconnected interval", NomiFaceView.FRAME_INTERVAL_DISCONNECTED_MS, nomiDisconnected);
        TestSupport.assertEquals("exact steady disconnected interval at boundary 0.01f",
                NomiFaceView.FRAME_INTERVAL_DISCONNECTED_MS, bloubDisconnected);
    }

    private static void testCalmAwakeIdleTiers() {
        long now = 10_000L;
        TestSupport.assertEquals("calm awake idle NOMI -> 42ms (24 FPS)", 42L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 1.0f, 0f, 0f, 0f,
                        false, false, false, false, now, 0L, 0L));
        TestSupport.assertEquals("calm awake idle Bloub Cloud -> 33ms (30 FPS)", 33L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.BLOUB_CLOUD, 0f, 0f, 0.99f, 0f, 0f, 0f,
                        false, false, false, false, now, 0L, 0L));
    }

    private static void testDeepRestTierAndRegressionGuard() {
        long now = 10_000L;
        long sleepRest = NomiFaceView.computeTargetFrameIntervalMs(
                Skin.NOMI, 0f, 0f, 1.0f, 0f, 0f, 1.0f,
                false, false, false, false, now, 0L, 0L);
        long muteRest = NomiFaceView.computeTargetFrameIntervalMs(
                Skin.BLOUB_CLOUD, 0f, 0f, 1.0f, 0f, 0.99f, 0f,
                false, false, false, false, now, 0L, 0L);
        long mutedWhileDisconnected = NomiFaceView.computeTargetFrameIntervalMs(
                Skin.NOMI, 0f, 0f, 0.0f, 0f, 1.0f, 0f,
                false, false, false, false, now, 0L, 0L);

        TestSupport.assertTrue("sleep deep rest must be in 250-500ms (2-4 FPS), got " + sleepRest,
                sleepRest >= 250L && sleepRest <= 500L);
        TestSupport.assertTrue("mute deep rest must be in 250-500ms (2-4 FPS), got " + muteRest,
                muteRest >= 250L && muteRest <= 500L);
        TestSupport.assertTrue("regression guard: isDeepRest must NOT revert to 12 FPS (83ms)",
                sleepRest != 83L && muteRest != 83L);
        TestSupport.assertEquals("exact sleep deep rest interval", NomiFaceView.FRAME_INTERVAL_DEEP_REST_MS, sleepRest);
        TestSupport.assertEquals("exact mute deep rest interval", NomiFaceView.FRAME_INTERVAL_DEEP_REST_MS, muteRest);
        TestSupport.assertEquals("muted while disconnected uses deep rest interval",
                NomiFaceView.FRAME_INTERVAL_DEEP_REST_MS, mutedWhileDisconnected);
    }

    private static void testFpsReductionPercentages() {
        double beforeDisconnectedFps = 1000.0 / 22.0;
        double afterDisconnectedFps = 1000.0 / NomiFaceView.FRAME_INTERVAL_DISCONNECTED_MS;
        double disconnectedReduction = (beforeDisconnectedFps - afterDisconnectedFps) / beforeDisconnectedFps;
        TestSupport.assertTrue("disconnected FPS reduction must be >= 55% (got " + (disconnectedReduction * 100.0) + "%)",
                disconnectedReduction >= 0.55);

        double beforeDeepRestFps = 1000.0 / 83.0;
        double afterDeepRestFps = 1000.0 / NomiFaceView.FRAME_INTERVAL_DEEP_REST_MS;
        double deepRestReduction = (beforeDeepRestFps - afterDeepRestFps) / beforeDeepRestFps;
        TestSupport.assertTrue("deep-rest FPS reduction must be >= 66% (got " + (deepRestReduction * 100.0) + "%)",
                deepRestReduction >= 0.66);
    }

    private static void testCachedWaitingLabelsZeroAllocation() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        try {
            for (Mode m : Mode.values()) {
                TestSupport.assertEquals("Mode." + m.name() + ".waitingLabel", m.label + " · 等待连接", m.waitingLabel);
                TestSupport.assertEquals("Mode." + m.name() + ".waitingLabelEn", m.labelEn + " · Waiting", m.waitingLabelEn);
            }

            NomiFaceView view = new NomiFaceView(new Context());
            view.setConnected(false);

            // Case 1: USB disconnected (single-line waiting status text)
            view.setMode(Mode.USB);
            view.setLocalIp("");
            Canvas canvas1 = new Canvas();
            view.renderFrame(canvas1, 368, 448);
            List<String> usbTexts = collectDrawnTexts(canvas1);
            TestSupport.assertEquals("USB disconnected draws 1 waiting text", 1L, usbTexts.size());
            TestSupport.assertSame("USB disconnected uses exact cached Mode.USB.waitingLabel reference (zero alloc)",
                    Mode.USB.waitingLabel, usbTexts.get(0));

            // Case 2: Wi-Fi disconnected with local IP (two-line waiting status + IP)
            view.setMode(Mode.WIFI);
            String ip = "192.168.1.42";
            view.setLocalIp(ip);
            Canvas canvas2 = new Canvas();
            view.renderFrame(canvas2, 368, 448);
            List<String> wifiTexts = collectDrawnTexts(canvas2);
            TestSupport.assertEquals("Wi-Fi disconnected with IP draws 2 texts", 2L, wifiTexts.size());
            TestSupport.assertSame("Wi-Fi disconnected uses exact cached Mode.WIFI.waitingLabel reference (zero alloc)",
                    Mode.WIFI.waitingLabel, wifiTexts.get(0));
            TestSupport.assertSame("Wi-Fi disconnected draws localIp reference", ip, wifiTexts.get(1));

            // Case 3: Second consecutive frame reuses identical reference
            Canvas canvas3 = new Canvas();
            view.renderFrame(canvas3, 368, 448);
            List<String> wifiTexts2 = collectDrawnTexts(canvas3);
            TestSupport.assertSame("Consecutive disconnected frame reuses identical cached String reference",
                    wifiTexts.get(0), wifiTexts2.get(0));

            // Case 4: English active language reuses exact cached waitingLabelEn reference (zero alloc)
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
            Canvas canvas4 = new Canvas();
            view.renderFrame(canvas4, 368, 448);
            List<String> wifiTextsEn = collectDrawnTexts(canvas4);
            TestSupport.assertSame("English Wi-Fi disconnected uses exact cached Mode.WIFI.waitingLabelEn reference",
                    Mode.WIFI.waitingLabelEn, wifiTextsEn.get(0));
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }

    private static List<String> collectDrawnTexts(Canvas canvas) {
        List<String> out = new ArrayList<>();
        for (Canvas.DrawOp op : canvas.ops) {
            if ("text".equals(op.kind)) {
                out.add(op.text);
            }
        }
        return out;
    }

    private static void testRenderThreadPauseAndResumeLifecycle() throws Exception {
        NomiFaceView view = new NomiFaceView(new Context());
        final Surface validSurface = new Surface(true);
        final AtomicInteger frameCount = new AtomicInteger(0);
        final CountDownLatch firstFrames = new CountDownLatch(2);
        final CountDownLatch resumedFrames = new CountDownLatch(2);
        final boolean[] resumePhase = new boolean[]{false};

        SurfaceHolder fakeHolder = new SurfaceHolder() {
            @Override public void addCallback(Callback callback) {}
            @Override public void setFormat(int format) {}
            @Override public Surface getSurface() { return validSurface; }
            @Override public Canvas lockCanvas() { return new Canvas(); }
            @Override public void unlockCanvasAndPost(Canvas canvas) {
                frameCount.incrementAndGet();
                firstFrames.countDown();
                if (resumePhase[0]) {
                    resumedFrames.countDown();
                }
            }
        };
        view.setHolderForTest(fakeHolder);
        view.setMode(Mode.USB);
        view.setConnected(false);

        // Settle gaze/tilt so disconnected waiting runs at steady disconnected tier
        TestSupport.setField(view, "gazeX", 0.25f);
        TestSupport.setField(view, "targetGazeX", 0.25f);
        TestSupport.setField(view, "gazeY", -0.18f);
        TestSupport.setField(view, "targetGazeY", -0.18f);
        TestSupport.setField(view, "headTilt", -3.8f);
        TestSupport.setField(view, "targetHeadTilt", -3.8f);

        view.surfaceCreated(fakeHolder);
        view.startAnimation();
        TestSupport.assertTrue("render thread draws frames after startAnimation()",
                firstFrames.await(1500, TimeUnit.MILLISECONDS));

        // Simulate MainActivity.onPause() followed by MainActivity.onStop()
        view.stopAnimation();
        int countAfterPause = frameCount.get();
        view.stopAnimation(); // idempotent onStop()
        Thread.sleep(150);
        TestSupport.assertEquals("zero frames drawn while paused/stopped", countAfterPause, frameCount.get());

        // Simulate MainActivity.onResume() restarting rendering
        resumePhase[0] = true;
        view.wakeUp();
        view.startAnimation();
        TestSupport.assertTrue("render thread resumes drawing cleanly after onResume()",
                resumedFrames.await(1500, TimeUnit.MILLISECONDS));

        // Clean teardown
        view.stopAnimation();
        view.surfaceDestroyed(fakeHolder);
    }

    private static void testDeskAlertLifetime() {
        int[] kinds = {Protocol.DESK_ALERT_SUCCESS, Protocol.DESK_ALERT_ERROR,
                Protocol.DESK_ALERT_DOOR, Protocol.DESK_ALERT_INFO};
        int[] expressions = {NomiFaceView.EXPR_HAPPY, NomiFaceView.EXPR_CURIOUS,
                NomiFaceView.EXPR_CURIOUS, NomiFaceView.EXPR_WINK};
        for (int i = 0; i < kinds.length; i++) {
            NomiFaceView view = new NomiFaceView(new Context());
            view.setConnected(true);
            view.triggerDeskAlert(kinds[i], "Test");
            long start = (Long) TestSupport.getField(view, "hudStartTime");
            for (long elapsed : new long[]{1, 3599}) {
                view.stepAnimationAt(start + elapsed);
                TestSupport.assertTrue("Alert expression must last until banner expiry",
                        (Integer) TestSupport.getField(view, "activeExpr") == expressions[i]);
            }
            view.stepAnimationAt(start + 3600);
            TestSupport.assertTrue("Alert expression must expire",
                    (Integer) TestSupport.getField(view, "activeExpr") == NomiFaceView.EXPR_NONE);
        }
    }

    private static void testEchoSuppressedPriorityAndRender() {
        // Priority: Disconnected > Manual Mute > Echo-Guard Auto-Mute > Normal Pickup
        TestSupport.assertTrue("disconnected overrides echoSuppressed",
                !NomiFaceView.isEffectiveEchoSuppressed(false, false, true));
        TestSupport.assertTrue("manual mute overrides echoSuppressed",
                !NomiFaceView.isEffectiveEchoSuppressed(true, true, true));
        TestSupport.assertTrue("connected + unmuted + echoSuppressed is effective",
                NomiFaceView.isEffectiveEchoSuppressed(true, false, true));
        TestSupport.assertTrue("echoSuppressed=false is not effective",
                !NomiFaceView.isEffectiveEchoSuppressed(true, false, false));

        // echoBlend transition runs at active 45 FPS (22ms)
        long now = 10_000L;
        TestSupport.assertEquals("echoBlend transition runs at 22ms", 22L,
                NomiFaceView.computeTargetFrameIntervalMs(
                        Skin.NOMI, 0f, 0f, 1.0f, 0f, 0f, 0.5f, 0f,
                        false, false, false, false, now, 0L, 0L));

        // NomiFaceView state transitions and zero-crash render in both NOMI and BLOUB_CLOUD skins
        NomiFaceView view = new NomiFaceView(new Context());
        view.setMode(Mode.WIFI);
        view.setConnected(true);
        view.setWifiDuplexActive(true);
        view.setEchoSuppressed(true);
        TestSupport.assertTrue("isEchoSuppressed reflects setter", view.isEchoSuppressed());
        view.updateAudioLevel(0.65f);

        long t = System.nanoTime() / 1_000_000L;
        TestSupport.setField(view, "lastFrameMs", t);
        for (int i = 1; i <= 20; i++) {
            view.stepAnimationAt(t + i * 25L);
        }
        float echoBlendOn = (Float) TestSupport.getField(view, "echoBlend");
        float audioBlendOn = (Float) TestSupport.getField(view, "audioBlend");
        TestSupport.assertTrue("echoBlend rises when echoSuppressed is active", echoBlendOn > 0.7f);
        TestSupport.assertTrue("normal pickup audioBlend suppressed during echo guard", audioBlendOn < 0.25f);

        Canvas canvas = new Canvas();
        view.setSkin(Skin.NOMI);
        view.renderFrame(canvas, 368, 448);
        view.setSkin(Skin.BLOUB_CLOUD);
        view.renderFrame(canvas, 368, 448);

        // Manual mute during echo suppression dominates and drops echoBlend toward 0
        view.setMuted(true);
        for (int i = 21; i <= 60; i++) {
            view.stepAnimationAt(t + i * 25L);
        }
        float echoBlendMuted = (Float) TestSupport.getField(view, "echoBlend");
        float muteBlendMuted = (Float) TestSupport.getField(view, "muteBlend");
        TestSupport.assertTrue("muteBlend rises on manual mute", muteBlendMuted > 0.8f);
        TestSupport.assertTrue("echoBlend clears under manual mute", echoBlendMuted < 0.1f);
    }
}
