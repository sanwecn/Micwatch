package com.nomi.watchmic;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;

import java.util.ArrayList;
import java.util.List;

/**
 * Unit tests for BloubCloudRenderer additive mute blend, mute vs sleep eyes,
 * and crossed-out microphone glyph threshold.
 */
public class BloubCloudRendererTest {
    private static Canvas renderState(BloubCloudRenderer renderer, float lum, float muteBlend, float sleepBlend) {
        Canvas canvas = new Canvas();
        renderer.render(
                canvas, 368, 448, false, 1.0,
                0f, 0f, lum,
                0f, 0f, muteBlend, sleepBlend, 1.0f, 0f,
                NomiFaceView.EXPR_NONE, 0f, 1f,
                0f, 0f, 0f, 0f, 0f, 0f);
        return canvas;
    }

    private static List<Canvas.DrawOp> filterOps(Canvas canvas, String kind) {
        List<Canvas.DrawOp> out = new ArrayList<>();
        for (Canvas.DrawOp op : canvas.ops) {
            if (kind.equals(op.kind)) out.add(op);
        }
        return out;
    }

    public static void main(String[] args) {
        TestSupport.resetPassed();
        BloubCloudRenderer renderer = new BloubCloudRenderer();
        testActiveStateNoMuteGlyph(renderer);
        testMidpointAdditiveBlend(renderer);
        testMuteGlyphThreshold(renderer);
        testMutedFlatEyesAndGlyph(renderer);
        testSleepCurvedEyesAndNoGlyph(renderer);
        testMutedDuringSleepPrioritizesMute(renderer);
        testDisplayCacheReuseAndInvalidation();
        testInvalidDimensionsPreserveCachedSprites();
        testGazeAngleCacheReuseAndInvalidation();
        testActiveBlendStatesComputeMotionAndAuras();
        System.out.println("BloubCloudRendererTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testActiveStateNoMuteGlyph(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 1.0f, 0.0f, 0.0f);
        List<Canvas.DrawOp> bitmaps = filterOps(c, "bitmap");
        TestSupport.assertEquals("active draws single body sprite", 1, bitmaps.size());
        TestSupport.assertTrue("active body sprite uses SRC_OVER (null xfermode)", bitmaps.get(0).xfermode == null);
        TestSupport.assertEquals("active body alpha is 255", 255, bitmaps.get(0).alpha);
        TestSupport.assertEquals("active draws no mute arc", 0, filterOps(c, "arc").size());
        TestSupport.assertEquals("active draws no mute lines", 0, filterOps(c, "line").size());
    }

    private static void testMidpointAdditiveBlend(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 1.0f, 0.50f, 0.0f);
        List<Canvas.DrawOp> bitmaps = filterOps(c, "bitmap");
        TestSupport.assertEquals("midpoint transition draws two sprites", 2, bitmaps.size());
        TestSupport.assertTrue("first sprite pass uses SRC_OVER", bitmaps.get(0).xfermode == null);
        TestSupport.assertTrue("second sprite pass uses PorterDuffXfermode",
                bitmaps.get(1).xfermode instanceof PorterDuffXfermode);
        TestSupport.assertTrue("second sprite pass uses PorterDuff.Mode.ADD",
                ((PorterDuffXfermode) bitmaps.get(1).xfermode).mode == PorterDuff.Mode.ADD);
        int sumAlpha = bitmaps.get(0).alpha + bitmaps.get(1).alpha;
        TestSupport.assertTrue("additive alpha sum preserves full luminance (got " + sumAlpha + ")",
                sumAlpha >= 254 && sumAlpha <= 256);
    }

    private static void testMuteGlyphThreshold(BloubCloudRenderer renderer) {
        Canvas atThreshold = renderState(renderer, 1.0f, 0.15f, 0.0f);
        TestSupport.assertEquals("no mute glyph at exact 0.15 threshold (arc)", 0, filterOps(atThreshold, "arc").size());
        TestSupport.assertEquals("no mute glyph at exact 0.15 threshold (line)", 0, filterOps(atThreshold, "line").size());

        Canvas aboveThreshold = renderState(renderer, 1.0f, 0.20f, 0.0f);
        TestSupport.assertEquals("mute glyph arc drawn above 0.15 threshold", 1, filterOps(aboveThreshold, "arc").size());
        TestSupport.assertEquals("mute glyph stem+cutout+slash drawn above 0.15 threshold",
                3, filterOps(aboveThreshold, "line").size());
        TestSupport.assertTrue("mute glyph fades in smoothly near threshold",
                filterOps(aboveThreshold, "arc").get(0).alpha < 40);
    }

    private static void testMutedFlatEyesAndGlyph(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 1.0f, 1.0f, 0.0f);
        // Flat horizontal mute eyes (targetBend = 0f) -> 2 roundRects for eyes + 1 roundRect for mic capsule
        TestSupport.assertEquals("muted draws no curved eye paths", 0, filterOps(c, "path").size());
        TestSupport.assertEquals("muted draws 2 flat capsule eyes + 1 mic capsule", 3, filterOps(c, "roundRect").size());
        TestSupport.assertEquals("muted draws 1 mic cradle arc", 1, filterOps(c, "arc").size());
        TestSupport.assertEquals("muted draws 3 mic lines (stem + cutout + slash)", 3, filterOps(c, "line").size());
        TestSupport.assertEquals("muted glyph reaches full opacity at muteBlend=1.0", 255, filterOps(c, "arc").get(0).alpha);
    }

    private static void testSleepCurvedEyesAndNoGlyph(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 0.50f, 0.0f, 1.0f);
        List<Canvas.DrawOp> paths = filterOps(c, "path");
        TestSupport.assertEquals("sleep draws 2 curved downward eyelid paths", 2, paths.size());
        TestSupport.assertTrue("sleep eyelids curve downward (quadCtrlY > moveY)",
                paths.get(0).quadCtrlY > paths.get(0).moveY && paths.get(1).quadCtrlY > paths.get(1).moveY);
        TestSupport.assertEquals("sleep draws no flat roundRect eyes", 0, filterOps(c, "roundRect").size());
        TestSupport.assertEquals("sleep draws no mute glyph arc", 0, filterOps(c, "arc").size());
        TestSupport.assertEquals("sleep draws no mute glyph lines", 0, filterOps(c, "line").size());
    }

    private static void testMutedDuringSleepPrioritizesMute(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 0.50f, 1.0f, 1.0f);
        TestSupport.assertEquals("muted during sleep keeps flat eyes (0 curved paths)", 0, filterOps(c, "path").size());
        TestSupport.assertEquals("muted during sleep keeps mic glyph", 1, filterOps(c, "arc").size());
    }

    private static Canvas renderFull(
            BloubCloudRenderer renderer,
            int w, int h, boolean isRound, double tSec,
            float smoothLevel, float audioBlend, float muteBlend,
            float sleepBlend, float connectBlend, float waveBlend,
            float gazeX, float gazeY, float headTilt, float haloPhase) {
        Canvas canvas = new Canvas();
        renderer.render(
                canvas, w, h, isRound, tSec,
                0f, 0f, 1.0f,
                smoothLevel, audioBlend, muteBlend, sleepBlend, connectBlend, waveBlend,
                NomiFaceView.EXPR_NONE, 0f, 1f,
                gazeX, gazeY, headTilt, 0f, 0f, haloPhase);
        return canvas;
    }

    private static void assertMatricesEqual(String label, float[] a, float[] b) {
        for (int i = 0; i < 9; i++) {
            TestSupport.assertFloatNear(label + "[" + i + "]", a[i], b[i], 1e-5f);
        }
    }

    private static boolean matricesDiffer(float[] a, float[] b) {
        for (int i = 0; i < 9; i++) {
            if (Math.abs(a[i] - b[i]) > 1e-4f) return true;
        }
        return false;
    }

    private static void testDisplayCacheReuseAndInvalidation() {
        BloubCloudRenderer renderer = new BloubCloudRenderer();

        // Repeated frames with identical display inputs reuse the exact same sprite Bitmap
        Canvas c1 = renderFull(renderer, 368, 448, false, 1.0, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Canvas c2 = renderFull(renderer, 368, 448, false, 1.5, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Bitmap bmp1 = filterOps(c1, "bitmap").get(0).bitmap;
        Bitmap bmp2 = filterOps(c2, "bitmap").get(0).bitmap;
        TestSupport.assertTrue("same display inputs reuse cached body sprite", bmp1 == bmp2);
        TestSupport.assertTrue("reused sprite is not recycled", !bmp1.recycled);

        // Changing dimensions invalidates display cache and recreates sprites
        Canvas c3 = renderFull(renderer, 384, 384, true, 2.0, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Bitmap bmp3 = filterOps(c3, "bitmap").get(0).bitmap;
        TestSupport.assertTrue("dimension change creates new body sprite", bmp3 != bmp1);
        TestSupport.assertTrue("previous body sprite recycled on resize", bmp1.recycled);

        // Toggling isRound at identical (384, 384) invalidates display cache (round baseR < square baseR)
        Canvas c4 = renderFull(renderer, 384, 384, false, 2.5, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Bitmap bmp4 = filterOps(c4, "bitmap").get(0).bitmap;
        TestSupport.assertTrue("isRound toggle invalidates display cache", bmp4 != bmp3);
        TestSupport.assertTrue("previous round sprite recycled on isRound toggle", bmp3.recycled);
        TestSupport.assertTrue("square 384 sprite is wider than round 384 sprite", bmp4.width > bmp3.width);
    }

    private static void testInvalidDimensionsPreserveCachedSprites() {
        // Fresh renderer receiving invalid initial dimensions (including sentinel -1, -1)
        BloubCloudRenderer fresh = new BloubCloudRenderer();
        Canvas negInit = renderFull(fresh, -1, -1, false, 0.5, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Canvas zeroInit = renderFull(fresh, 0, 0, true, 0.6, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Canvas tinyInit = renderFull(fresh, 10, 10, true, 0.7, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        TestSupport.assertEquals("negative sentinel dims draw nothing", 0, negInit.ops.size());
        TestSupport.assertEquals("zero dims draw nothing", 0, zeroInit.ops.size());
        TestSupport.assertEquals("tiny dims draw nothing", 0, tinyInit.ops.size());

        // Valid render afterwards initializes sprites cleanly
        Canvas valid1 = renderFull(fresh, 400, 400, true, 1.0, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Bitmap validBmp = filterOps(valid1, "bitmap").get(0).bitmap;
        TestSupport.assertTrue("valid render after invalid dims creates sprite", validBmp != null && !validBmp.recycled);

        // Transient invalid dimensions must not corrupt cached sprites
        Canvas transientZero = renderFull(fresh, 0, 400, true, 1.1, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Canvas transientTiny = renderFull(fresh, 10, 10, true, 1.2, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        TestSupport.assertEquals("transient zero width draws nothing", 0, transientZero.ops.size());
        TestSupport.assertEquals("transient tiny dims draw nothing", 0, transientTiny.ops.size());

        Canvas valid2 = renderFull(fresh, 400, 400, true, 1.3, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Bitmap validBmp2 = filterOps(valid2, "bitmap").get(0).bitmap;
        TestSupport.assertTrue("cached sprite preserved after transient invalid dims", validBmp2 == validBmp && !validBmp2.recycled);
    }

    private static void testGazeAngleCacheReuseAndInvalidation() {
        BloubCloudRenderer renderer = new BloubCloudRenderer();

        // Two consecutive frames with fixed gaze angles produce identical eye transform matrices
        Canvas f1 = renderFull(renderer, 400, 400, true, 1.0, 0f, 0f, 0f, 0f, 1.0f, 0f, 0.25f, -0.10f, 3.0f, 0f);
        Canvas f2 = renderFull(renderer, 400, 400, true, 2.0, 0f, 0f, 0f, 0f, 1.0f, 0f, 0.25f, -0.10f, 3.0f, 0f);
        TestSupport.assertEquals("two eye matrices on frame 1", 2, f1.concats.size());
        TestSupport.assertEquals("two eye matrices on frame 2", 2, f2.concats.size());
        assertMatricesEqual("left eye matrix stable across cached gaze frames", f1.concats.get(0), f2.concats.get(0));
        assertMatricesEqual("right eye matrix stable across cached gaze frames", f1.concats.get(1), f2.concats.get(1));

        // Changing yaw (gazeX) invalidates gaze basis cache
        Canvas fYaw = renderFull(renderer, 400, 400, true, 2.1, 0f, 0f, 0f, 0f, 1.0f, 0f, -0.30f, -0.10f, 3.0f, 0f);
        TestSupport.assertTrue("yaw change updates left eye matrix", matricesDiffer(f1.concats.get(0), fYaw.concats.get(0)));

        // Changing pitch (gazeY) invalidates gaze basis cache
        Canvas fPitch = renderFull(renderer, 400, 400, true, 2.2, 0f, 0f, 0f, 0f, 1.0f, 0f, -0.30f, 0.25f, 3.0f, 0f);
        TestSupport.assertTrue("pitch change updates left eye matrix", matricesDiffer(fYaw.concats.get(0), fPitch.concats.get(0)));

        // Changing roll (headTilt) invalidates gaze basis cache
        Canvas fRoll = renderFull(renderer, 400, 400, true, 2.3, 0f, 0f, 0f, 0f, 1.0f, 0f, -0.30f, 0.25f, -6.0f, 0f);
        TestSupport.assertTrue("roll change updates left eye matrix", matricesDiffer(fPitch.concats.get(0), fRoll.concats.get(0)));
    }

    private static void testActiveBlendStatesComputeMotionAndAuras() {
        BloubCloudRenderer renderer = new BloubCloudRenderer();

        // Active waveBlend computes sin(tSec * 7.5) for bodyTurnDeg (non-zero rotation at tSec=0.2)
        double waveT = 0.2;
        Canvas waveCanvas = renderFull(renderer, 400, 400, true, waveT, 0f, 0f, 0f, 0f, 1.0f, 1.0f, 0f, 0f, 0f, 0f);
        TestSupport.assertEquals("wave state applies body rotation", 1, waveCanvas.rotations.size());
        float expectedWaveDeg = (float) Math.sin(waveT * 7.5) * 6.5f;
        TestSupport.assertFloatNear("wave bodyTurnDeg matches sin(t*7.5)*6.5", expectedWaveDeg, waveCanvas.rotations.get(0), 1e-4f);

        // Active audioBlend draws speaking aura + body sprite and applies attentive rotation
        Canvas audioCanvas = renderFull(renderer, 400, 400, true, 1.0, 0.8f, 1.0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 1.2f);
        TestSupport.assertEquals("active audio draws aura + body sprites", 2, filterOps(audioCanvas, "bitmap").size());
        TestSupport.assertEquals("active audio rotates body", 1, audioCanvas.rotations.size());
        TestSupport.assertFloatNear("active audio bodyTurnDeg", -3.5f - 3.0f * 0.8f, audioCanvas.rotations.get(0), 1e-4f);

        // Disconnected waiting state (thinkFactor = 1.0) draws waiting aura and applies thinkSway turn
        double thinkT = 1.0;
        Canvas thinkCanvas = renderFull(renderer, 400, 400, true, thinkT, 0f, 0f, 0f, 0f, 0.0f, 0f, 0f, 0f, 0f, 0f);
        TestSupport.assertEquals("disconnected think state draws waiting aura + body sprites", 2, filterOps(thinkCanvas, "bitmap").size());
        TestSupport.assertEquals("disconnected think state rotates body", 1, thinkCanvas.rotations.size());
        float expectedThinkDeg = (float) Math.sin(thinkT * 1.15) * 5.2f;
        TestSupport.assertFloatNear("think bodyTurnDeg matches sin(t*1.15)*5.2", expectedThinkDeg, thinkCanvas.rotations.get(0), 1e-4f);

        // Sleep state computes slowSway turn and sleepBreath eyelid pitch
        double sleepT = 1.0;
        Canvas sleepCanvas = renderFull(renderer, 400, 400, true, sleepT, 0f, 0f, 0f, 1.0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        TestSupport.assertEquals("sleep state rotates body", 1, sleepCanvas.rotations.size());
        float expectedSleepDeg = -8.2f + 1.5f * (float) Math.sin(sleepT * 0.95);
        TestSupport.assertFloatNear("sleep bodyTurnDeg matches -8.2 + 1.5*sin(t*0.95)", expectedSleepDeg, sleepCanvas.rotations.get(0), 1e-4f);
    }
}
