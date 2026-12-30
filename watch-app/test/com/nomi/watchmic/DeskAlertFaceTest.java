package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.SystemClock;
import android.view.MotionEvent;

import java.nio.charset.StandardCharsets;

/**
 * JVM unit tests verifying:
 * 1. Desk-alert facial expression persistence for full alert window on NOMI & BloubCloud skins
 *    (and continued suppression of random idle expressions during crown HUD).
 * 2. Round-screen chord pill max width, text downscaling, and clean ellipsizing for 64-byte labels.
 * 3. Distinct semantic fill/accent/dot styling across all 4 alert kinds.
 * 4. Bounded FIFO alert queue (cap 8), +N queue badge, and tap-to-dismiss immediate advancement.
 * 5. Localized empty-label fallbacks in English and Simplified Chinese via WatchStrings.
 */
public class DeskAlertFaceTest {

    public static void main(String[] args) {
        TestSupport.resetPassed();
        testDeskAlertExpressionsPersistOnBothSkins();
        testCrownHudStillSuppressesIdleExpressions();
        testRoundScreenChordAnd64ByteLabelEllipsizing();
        testSemanticColorsAndDotRendering();
        testFifoQueueBadgeAndTapToDismiss();
        testLocalizedEmptyAlertFallbacks();
        System.out.println("DeskAlertFaceTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static NomiFaceView createRoundFaceView() {
        Context ctx = new Context();
        ctx.getResources().getConfiguration().screenRound = true;
        ctx.getResources().getDisplayMetrics().density = 2.0f;
        ctx.getResources().getDisplayMetrics().scaledDensity = 2.0f;
        NomiFaceView view = new NomiFaceView(ctx);
        view.setConnected(true);
        return view;
    }

    private static void testDeskAlertExpressionsPersistOnBothSkins() {
        int[] kinds = {
            Protocol.DESK_ALERT_SUCCESS,
            Protocol.DESK_ALERT_ERROR,
            Protocol.DESK_ALERT_DOOR,
            Protocol.DESK_ALERT_INFO
        };
        int[] expectedExprs = {
            NomiFaceView.EXPR_HAPPY,
            NomiFaceView.EXPR_CURIOUS,
            NomiFaceView.EXPR_CURIOUS,
            NomiFaceView.EXPR_WINK
        };

        for (Skin skin : new Skin[]{Skin.NOMI, Skin.BLOUB_CLOUD}) {
            for (int i = 0; i < kinds.length; i++) {
                NomiFaceView view = createRoundFaceView();
                view.setSkin(skin);
                long t0 = SystemClock.uptimeMillis() + 50_000L;
                view.triggerDeskAlertAt(kinds[i], "Alert " + i, t0);

                // Step frame 1 (+22ms), mid-alert (+1800ms), and near end (+3500ms)
                view.stepAnimationAt(t0 + 22L);
                TestSupport.assertEquals(skin + " kind=" + kinds[i] + " expr on frame 1",
                        expectedExprs[i], view.getActiveExprForTest());

                view.stepAnimationAt(t0 + 1800L);
                TestSupport.assertEquals(skin + " kind=" + kinds[i] + " expr at midpoint",
                        expectedExprs[i], view.getActiveExprForTest());

                view.stepAnimationAt(t0 + 3500L);
                TestSupport.assertEquals(skin + " kind=" + kinds[i] + " expr near end",
                        expectedExprs[i], view.getActiveExprForTest());

                // Render frame on both skins to verify no exceptions and active expression path runs
                Canvas canvas = new Canvas();
                canvas.width = 384;
                canvas.height = 384;
                view.renderFrameAt(canvas, 384, 384, t0 + 1800L);
                TestSupport.assertTrue(skin + " rendered draw ops", !canvas.ops.isEmpty());

                // After full alert window expires, expression and alert clear
                view.stepAnimationAt(t0 + NomiFaceView.DESK_ALERT_DURATION_MS + 50L);
                TestSupport.assertTrue(skin + " alert inactive after expiry", !view.isDeskAlertActiveForTest());
                TestSupport.assertEquals(skin + " expr cleared after expiry",
                        NomiFaceView.EXPR_NONE, view.getActiveExprForTest());
            }
        }
    }

    private static void testCrownHudStillSuppressesIdleExpressions() {
        NomiFaceView view = createRoundFaceView();
        long t0 = SystemClock.uptimeMillis() + 60_000L;
        view.triggerDeskAlertAt(Protocol.DESK_ALERT_INFO, "Ping", t0);
        view.stepAnimationAt(t0 + 50L);
        TestSupport.assertEquals("Desk alert expression active before crown HUD",
                NomiFaceView.EXPR_WINK, view.getActiveExprForTest());

        // Crown HUD must clear activeExpr and suppress random idle micro-expressions
        view.showCrownHudAt("Vol 65%", 0.65f, t0 + 100L);
        view.stepAnimationAt(t0 + 150L);
        TestSupport.assertEquals("Crown HUD clears activeExpr",
                NomiFaceView.EXPR_NONE, view.getActiveExprForTest());
        TestSupport.assertTrue("Crown HUD clears deskAlertActive", !view.isDeskAlertActiveForTest());
    }

    private static void testRoundScreenChordAnd64ByteLabelEllipsizing() {
        // 1. Verify round-screen capsule chord geometry stays strictly inside circle bezel
        for (int size : new int[]{384, 450}) {
            float pillH = 44f;
            float pillCy = size * 0.77f;
            float margin = 20f;
            float maxW = NomiFaceView.computeAlertPillMaxWidth(size, size, true, pillCy, pillH, margin);
            float capR = pillH * 0.5f;
            float halfSpan = Math.max(0f, maxW * 0.5f - capR);
            float dy = Math.abs(pillCy - size * 0.5f);
            double furthestCornerDist = Math.hypot(halfSpan, dy) + capR;
            TestSupport.assertTrue("round " + size + " pill fits inside bezel",
                    furthestCornerDist <= (size * 0.5f - margin + 0.5f));
        }

        // 2. Render a 64-byte ASCII label on 384x384 round screen and verify ellipsizing + zero overflow
        String label64 = "Unit tests failed in audio_bridge_service_transport_pipeline_v2!";
        TestSupport.assertEquals("64-byte UTF-8 test label", 64, label64.getBytes(StandardCharsets.UTF_8).length);

        NomiFaceView view = createRoundFaceView();
        long t0 = SystemClock.uptimeMillis() + 70_000L;
        view.triggerDeskAlertAt(Protocol.DESK_ALERT_ERROR, label64, t0);
        view.triggerDeskAlertAt(Protocol.DESK_ALERT_INFO, "Second", t0 + 10L);
        view.triggerDeskAlertAt(Protocol.DESK_ALERT_SUCCESS, "Third", t0 + 20L);

        Canvas canvas = new Canvas();
        canvas.width = 384;
        canvas.height = 384;
        view.renderFrameAt(canvas, 384, 384, t0 + 500L);

        String drawnLabel = null;
        String drawnBadge = null;
        for (Canvas.DrawOp op : canvas.ops) {
            if ("text".equals(op.kind) && op.text != null) {
                if (op.text.startsWith("+")) {
                    drawnBadge = op.text;
                } else {
                    drawnLabel = op.text;
                }
            }
        }
        TestSupport.assertTrue("Alert label text should be drawn", drawnLabel != null);
        TestSupport.assertTrue("64-byte label should be ellipsized", drawnLabel.endsWith("\u2026"));
        TestSupport.assertTrue("Ellipsized label shorter than original", drawnLabel.length() < label64.length());
        TestSupport.assertEquals("Queue badge should show +2", "+2", drawnBadge);

        // Verify Paint.ellipsizeToWidth never exceeds maxWidth
        Paint p = new Paint();
        p.setTextSize(16f);
        String fitted = NomiFaceView.ellipsizeToWidth(p, label64, 150f);
        TestSupport.assertTrue("ellipsized text ends with ellipsis", fitted.endsWith("\u2026"));
        TestSupport.assertTrue("ellipsized text width <= maxWidth", p.measureText(fitted) <= 150f + 0.01f);
    }

    private static void testSemanticColorsAndDotRendering() {
        int cSuccess = NomiFaceView.alertAccentColor(Protocol.DESK_ALERT_SUCCESS);
        int cError = NomiFaceView.alertAccentColor(Protocol.DESK_ALERT_ERROR);
        int cInfo = NomiFaceView.alertAccentColor(Protocol.DESK_ALERT_INFO);
        int cDoor = NomiFaceView.alertAccentColor(Protocol.DESK_ALERT_DOOR);

        TestSupport.assertTrue("Success != Error accent", cSuccess != cError);
        TestSupport.assertTrue("Error != Info accent", cError != cInfo);
        TestSupport.assertTrue("Info != Door accent", cInfo != cDoor);
        TestSupport.assertTrue("Success != Door accent", cSuccess != cDoor);

        // Render error alert and verify crimson accent circle dot is drawn
        NomiFaceView view = createRoundFaceView();
        long t0 = SystemClock.uptimeMillis() + 80_000L;
        view.triggerDeskAlertAt(Protocol.DESK_ALERT_ERROR, "Build failed", t0);
        Canvas canvas = new Canvas();
        canvas.width = 384;
        canvas.height = 384;
        view.renderFrameAt(canvas, 384, 384, t0 + 300L);

        boolean foundErrorDot = false;
        for (Canvas.DrawOp op : canvas.ops) {
            if ("circle".equals(op.kind) && op.color == NomiFaceView.ALERT_ACCENT_ERROR) {
                foundErrorDot = true;
            }
        }
        TestSupport.assertTrue("Error alert draws crimson status dot", foundErrorDot);

        // Regular status banner should NOT draw a desk-alert dot
        view.showStatusBanner("Muted");
        Canvas bannerCanvas = new Canvas();
        bannerCanvas.width = 384;
        bannerCanvas.height = 384;
        view.renderFrame(bannerCanvas, 384, 384);
        boolean foundAnyDot = false;
        for (Canvas.DrawOp op : bannerCanvas.ops) {
            if ("circle".equals(op.kind)) {
                foundAnyDot = true;
            }
        }
        TestSupport.assertTrue("Non-alert status banner draws no dot", !foundAnyDot);
    }

    private static void testFifoQueueBadgeAndTapToDismiss() {
        NomiFaceView view = createRoundFaceView();
        long t0 = SystemClock.uptimeMillis();
        view.triggerDeskAlertAt(Protocol.DESK_ALERT_SUCCESS, "Alert 1", t0);
        view.triggerDeskAlertAt(Protocol.DESK_ALERT_ERROR, "Alert 2", t0 + 10L);
        view.triggerDeskAlertAt(Protocol.DESK_ALERT_INFO, "Alert 3", t0 + 20L);

        TestSupport.assertEquals("Active alert is first (FIFO)", "Alert 1", view.getHudLabelForTest());
        TestSupport.assertEquals("2 alerts queued behind active", 2, view.getQueuedDeskAlertCountForTest());

        // Render once so hit-box is populated at bottom chord center
        Canvas canvas = new Canvas();
        canvas.width = 384;
        canvas.height = 384;
        view.renderFrameAt(canvas, 384, 384, t0 + 300L);

        // Tap inside pill bounds -> immediately advances to Alert 2 (+1)
        MotionEvent down = new MotionEvent();
        down.action = MotionEvent.ACTION_DOWN;
        down.x = 192f;
        down.y = 305f;
        TestSupport.assertTrue("Tap point is inside rendered pill bounds", view.isPointInAlertPill(down.x, down.y));
        view.onTouchEvent(down);

        MotionEvent up = new MotionEvent();
        up.action = MotionEvent.ACTION_UP;
        up.x = 192f;
        up.y = 305f;
        view.onTouchEvent(up);

        TestSupport.assertEquals("Tap advanced to Alert 2", "Alert 2", view.getHudLabelForTest());
        TestSupport.assertEquals("1 alert queued behind Alert 2", 1, view.getQueuedDeskAlertCountForTest());
        TestSupport.assertEquals("Alert 2 expression updated to CURIOUS",
                NomiFaceView.EXPR_CURIOUS, view.getActiveExprForTest());

        // Dismiss again -> Alert 3 (0 queued)
        TestSupport.assertTrue("Dismiss advances to Alert 3", view.dismissActiveDeskAlertAt(t0 + 400L));
        TestSupport.assertEquals("Active alert is Alert 3", "Alert 3", view.getHudLabelForTest());
        TestSupport.assertEquals("0 alerts queued", 0, view.getQueuedDeskAlertCountForTest());

        // Dismiss last -> cleared
        TestSupport.assertTrue("Dismiss clears last alert", view.dismissActiveDeskAlertAt(t0 + 500L));
        TestSupport.assertTrue("No desk alert active after last dismiss", !view.isDeskAlertActiveForTest());

        // Bounded queue cap (MAX_DESK_ALERT_QUEUE = 8 pending)
        view.triggerDeskAlertAt(Protocol.DESK_ALERT_INFO, "Active", t0 + 600L);
        for (int i = 1; i <= 12; i++) {
            view.triggerDeskAlertAt(Protocol.DESK_ALERT_INFO, "Queued " + i, t0 + 600L + i);
        }
        TestSupport.assertEquals("Queue bounded at MAX_DESK_ALERT_QUEUE",
                NomiFaceView.MAX_DESK_ALERT_QUEUE, view.getQueuedDeskAlertCountForTest());
    }

    private static void testLocalizedEmptyAlertFallbacks() {
        try {
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
            NomiFaceView view = createRoundFaceView();
            long t = SystemClock.uptimeMillis() + 90_000L;

            view.triggerDeskAlertAt(Protocol.DESK_ALERT_SUCCESS, "", t);
            TestSupport.assertEquals("ZH empty SUCCESS fallback", "成功", view.getHudLabelForTest());
            view.dismissActiveDeskAlertAt(t + 10L);

            view.triggerDeskAlertAt(Protocol.DESK_ALERT_ERROR, "   ", t + 20L);
            TestSupport.assertEquals("ZH empty ERROR fallback", "错误", view.getHudLabelForTest());
            view.dismissActiveDeskAlertAt(t + 30L);

            view.triggerDeskAlertAt(Protocol.DESK_ALERT_DOOR, null, t + 40L);
            TestSupport.assertEquals("ZH empty DOOR fallback", "门磁", view.getHudLabelForTest());
            view.dismissActiveDeskAlertAt(t + 50L);

            view.triggerDeskAlertAt(Protocol.DESK_ALERT_INFO, "", t + 60L);
            TestSupport.assertEquals("ZH empty INFO fallback", "提醒", view.getHudLabelForTest());
            view.dismissActiveDeskAlertAt(t + 70L);

            WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
            view.triggerDeskAlertAt(Protocol.DESK_ALERT_SUCCESS, "", t + 80L);
            TestSupport.assertEquals("EN empty SUCCESS fallback", "Success", view.getHudLabelForTest());
            view.dismissActiveDeskAlertAt(t + 90L);

            view.triggerDeskAlertAt(Protocol.DESK_ALERT_ERROR, "", t + 100L);
            TestSupport.assertEquals("EN empty ERROR fallback", "Error", view.getHudLabelForTest());
            view.dismissActiveDeskAlertAt(t + 110L);

            view.triggerDeskAlertAt(Protocol.DESK_ALERT_DOOR, "", t + 120L);
            TestSupport.assertEquals("EN empty DOOR fallback", "Door", view.getHudLabelForTest());
            view.dismissActiveDeskAlertAt(t + 130L);

            view.triggerDeskAlertAt(Protocol.DESK_ALERT_INFO, "", t + 140L);
            TestSupport.assertEquals("EN empty INFO fallback", "Alert", view.getHudLabelForTest());
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }
}
