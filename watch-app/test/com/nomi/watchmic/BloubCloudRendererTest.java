package com.nomi.watchmic;

import android.graphics.Path;
import android.graphics.Canvas;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffXfermode;

import java.util.ArrayList;
import java.util.EnumSet;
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

    private static List<Canvas.DrawOp> eyeArcs(Canvas canvas) {
        List<Canvas.DrawOp> arcs = new ArrayList<>();
        for (Canvas.DrawOp op : filterOps(canvas, "path")) {
            if (op.path.quadCount > 0) arcs.add(op);
        }
        return arcs;
    }

    private static Path bodyOutline(Canvas canvas) {
        List<Canvas.DrawOp> paths = filterOps(canvas, "path");
        Path outline = paths.get(0).path;
        TestSupport.assertTrue("cloud uses a cubic contour", outline.cubicCount > 0);
        return outline;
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
        testInvalidDimensionsPreserveCachedOutlines();
        testGazeAngleCacheReuseAndInvalidation();
        testActiveBlendStatesComputeMotionAndAuras();
        testStrongAlert();
        testCloudEffects();
        System.out.println("BloubCloudRendererTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testStrongAlert() {
        StrongAlertRenderer renderer = new StrongAlertRenderer();
        Canvas first = new Canvas();
        Canvas second = new Canvas();
        Canvas repeated = new Canvas();
        StrongAlertRenderer.Effect bounce = StrongAlertRenderer.Effect.BOUNCE;
        renderer.draw(first, 320, 206, Skin.BLOUB_CLOUD, bounce, 250L, 500L);
        renderer.draw(second, 320, 206, Skin.BLOUB_CLOUD, bounce, 750L, 500L);
        renderer.draw(repeated, 320, 206, Skin.BLOUB_CLOUD, bounce, 3250L, 500L);
        TestSupport.assertTrue("both flash phases reuse the same cloud contour",
                bodyOutline(first) == bodyOutline(second) && bodyOutline(first) == bodyOutline(repeated));
        TestSupport.assertEquals("alert keeps the blue body", 0xFF1F87FC, filterOps(first, "path").get(0).color);
        TestSupport.assertEquals("alert draws the two projected eyes", 2, first.concats.size());
        TestSupport.assertTrue("the cloud turns the other way on the second flash",
                first.rotations.get(0) > 0 && second.rotations.get(0) < 0);
        TestSupport.assertFloatNear("skipped frames do not shift the phase",
                first.rotations.get(0), repeated.rotations.get(0), 0.001f);
        TestSupport.assertEquals("airborne emphasis mark with outline", 2, filterOps(first, "line").size());
        Canvas landing = new Canvas();
        renderer.draw(landing, 320, 206, Skin.BLOUB_CLOUD, bounce, 395L, 500L);
        TestSupport.assertEquals("landing rays", 4, filterOps(landing, "line").size());
        Canvas nomi = new Canvas();
        renderer.draw(nomi, 320, 206, Skin.NOMI, bounce, 250L, 500L);
        TestSupport.assertEquals("NOMI draws its own capsule eyes", 2, filterOps(nomi, "roundRect").size());
        TestSupport.assertEquals("NOMI shares the emphasis mark", 2, filterOps(nomi, "line").size());
        TestSupport.assertEquals("NOMI does not render cloud eyes", 0, nomi.concats.size());
        Canvas small = new Canvas();
        renderer.draw(small, 226, 54, Skin.BLOUB_CLOUD, bounce, 0L, 500L);
        TestSupport.assertEquals("short round-screen slot still renders both eyes", 2, small.concats.size());
        Canvas empty = new Canvas();
        renderer.draw(empty, 226, 0, Skin.BLOUB_CLOUD, bounce, 0L, 500L);
        TestSupport.assertEquals("no overlap when text consumes the remaining height", 0, empty.ops.size());
    }

    private static void testCloudEffects() {
        StrongAlertRenderer.Shuffle shuffle = new StrongAlertRenderer.Shuffle();
        StrongAlertRenderer.Effect previous = null;
        for (int group = 0; group < 100; group++) {
            EnumSet<StrongAlertRenderer.Effect> seen = EnumSet.noneOf(StrongAlertRenderer.Effect.class);
            for (int i = 0; i < 3; i++) {
                StrongAlertRenderer.Effect next = shuffle.next();
                TestSupport.assertTrue("no consecutive repeat even between groups", previous != next);
                seen.add(next);
                previous = next;
            }
            TestSupport.assertEquals("all three reactions in each group", 3, seen.size());
        }

        StrongAlertRenderer renderer = new StrongAlertRenderer();
        for (StrongAlertRenderer.Effect effect : StrongAlertRenderer.Effect.values()) {
            for (long ms = 0; ms <= 4000; ms += 16) {
                Canvas frame = new Canvas();
                renderer.draw(frame, 368, 402, Skin.BLOUB_CLOUD, effect, ms, 500L);
                TestSupport.assertTrue("cloud visible throughout " + effect, filterOps(frame, "path").stream()
                        .anyMatch(op -> op.color == 0xFF1F87FC && op.path.cubicCount > 0));
                for (float angle : frame.rotations) {
                    TestSupport.assertTrue("upright throughout " + effect, Math.abs(angle) <= 20f);
                }
            }
        }
        Canvas chase = new Canvas();
        renderer.draw(chase, 368, 402, Skin.BLOUB_CLOUD, StrongAlertRenderer.Effect.CHASE, 500L, 500L);
        TestSupport.assertEquals("chase speed lines", 3, filterOps(chase, "line").size());
        TestSupport.assertTrue("chase dust puffs", filterOps(chase, "circle").size() >= 8);
        Canvas comic = new Canvas();
        renderer.draw(comic, 368, 402, Skin.BLOUB_CLOUD, StrongAlertRenderer.Effect.COMIC, 400L, 500L);
        TestSupport.assertTrue("comic halftone dots", filterOps(comic, "circle").size() >= 30);
        TestSupport.assertEquals("comic ink burst", 0xffff4935, filterOps(comic, "path").get(0).color);
    }

    private static void testActiveStateNoMuteGlyph(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 1.0f, 0.0f, 0.0f);
        List<Canvas.DrawOp> passes = filterOps(c, "path");
        TestSupport.assertEquals("active draws single body contour", 1, passes.size());
        TestSupport.assertTrue("active body uses SRC_OVER (null xfermode)", passes.get(0).xfermode == null);
        TestSupport.assertEquals("active body blue", 0xFF1F87FC, passes.get(0).color);
        TestSupport.assertEquals("no transformed bitmaps", 0, filterOps(c, "bitmap").size());
        TestSupport.assertEquals("active body alpha is 255", 255, passes.get(0).alpha);
        TestSupport.assertEquals("active draws no mute arc", 0, filterOps(c, "arc").size());
        TestSupport.assertEquals("active draws no mute lines", 0, filterOps(c, "line").size());
    }

    private static void testMidpointAdditiveBlend(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 1.0f, 0.50f, 0.0f);
        List<Canvas.DrawOp> passes = filterOps(c, "path");
        TestSupport.assertEquals("midpoint transition draws two passes", 2, passes.size());
        TestSupport.assertTrue("both passes share the outline", passes.get(0).path == passes.get(1).path);
        TestSupport.assertEquals("muted body color", 0xFF405674, passes.get(1).color);
        TestSupport.assertTrue("first pass uses SRC_OVER", passes.get(0).xfermode == null);
        TestSupport.assertTrue("second pass uses PorterDuffXfermode",
                passes.get(1).xfermode instanceof PorterDuffXfermode);
        TestSupport.assertTrue("second pass uses PorterDuff.Mode.ADD",
                ((PorterDuffXfermode) passes.get(1).xfermode).mode == PorterDuff.Mode.ADD);
        int sumAlpha = passes.get(0).alpha + passes.get(1).alpha;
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
        TestSupport.assertTrue("full mute resets additive blending", filterOps(c, "path").get(0).xfermode == null);
        // Flat horizontal mute eyes (targetBend = 0f) -> 2 roundRects for eyes + 1 roundRect for mic capsule
        TestSupport.assertEquals("muted draws no curved eye paths", 0, eyeArcs(c).size());
        TestSupport.assertEquals("muted draws 2 flat capsule eyes + 1 mic capsule", 3, filterOps(c, "roundRect").size());
        TestSupport.assertEquals("muted draws 1 mic cradle arc", 1, filterOps(c, "arc").size());
        TestSupport.assertEquals("muted draws 3 mic lines (stem + cutout + slash)", 3, filterOps(c, "line").size());
        TestSupport.assertEquals("muted glyph reaches full opacity at muteBlend=1.0", 255, filterOps(c, "arc").get(0).alpha);
    }

    private static void testSleepCurvedEyesAndNoGlyph(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 0.50f, 0.0f, 1.0f);
        TestSupport.assertEquals("sleep dims the body", 128, filterOps(c, "path").get(0).alpha);
        List<Canvas.DrawOp> paths = eyeArcs(c);
        TestSupport.assertEquals("sleep draws 2 curved downward eyelid paths", 2, paths.size());
        TestSupport.assertTrue("sleep eyelids curve downward (quadCtrlY > moveY)",
                paths.get(0).quadCtrlY > paths.get(0).moveY && paths.get(1).quadCtrlY > paths.get(1).moveY);
        TestSupport.assertEquals("sleep draws no flat roundRect eyes", 0, filterOps(c, "roundRect").size());
        TestSupport.assertEquals("sleep draws no mute glyph arc", 0, filterOps(c, "arc").size());
        TestSupport.assertEquals("sleep draws no mute glyph lines", 0, filterOps(c, "line").size());
    }

    private static void testMutedDuringSleepPrioritizesMute(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 0.50f, 1.0f, 1.0f);
        TestSupport.assertEquals("muted during sleep keeps flat eyes (0 curved paths)", 0, eyeArcs(c).size());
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

        // Repeated frames with identical display inputs reuse the exact same outline
        Canvas c1 = renderFull(renderer, 368, 448, false, 1.0, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Canvas c2 = renderFull(renderer, 368, 448, false, 1.5, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Path outline1 = bodyOutline(c1);
        Path outline2 = bodyOutline(c2);
        TestSupport.assertTrue("same display inputs reuse cached body outline", outline1 == outline2);
        TestSupport.assertTrue("cached outline retains its geometry", outline1.lastMoveY < 0f);

        // Changing dimensions invalidates display cache and recreates outlines
        Canvas c3 = renderFull(renderer, 384, 384, true, 2.0, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Path outline3 = bodyOutline(c3);
        TestSupport.assertTrue("dimension change creates new body outline", outline3 != outline1);
        TestSupport.assertTrue("resize rescales cloud geometry", outline1.lastMoveY != outline3.lastMoveY);

        // Toggling isRound at identical (384, 384) invalidates display cache (round baseR < square baseR)
        Canvas c4 = renderFull(renderer, 384, 384, false, 2.5, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Path outline4 = bodyOutline(c4);
        TestSupport.assertTrue("isRound toggle invalidates display cache", outline4 != outline3);
        TestSupport.assertEquals("same cubic segments on both screens", outline3.cubicCount, outline4.cubicCount);
        TestSupport.assertTrue("square 384 outline is larger than round 384 outline",
                Math.abs(outline4.lastMoveY) > Math.abs(outline3.lastMoveY));
    }

    private static void testInvalidDimensionsPreserveCachedOutlines() {
        // Fresh renderer receiving invalid initial dimensions (including sentinel -1, -1)
        BloubCloudRenderer fresh = new BloubCloudRenderer();
        Canvas negInit = renderFull(fresh, -1, -1, false, 0.5, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Canvas zeroInit = renderFull(fresh, 0, 0, true, 0.6, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Canvas tinyInit = renderFull(fresh, 10, 10, true, 0.7, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        TestSupport.assertEquals("negative sentinel dims draw nothing", 0, negInit.ops.size());
        TestSupport.assertEquals("zero dims draw nothing", 0, zeroInit.ops.size());
        TestSupport.assertEquals("tiny dims draw nothing", 0, tinyInit.ops.size());

        // Valid render afterwards initializes outlines cleanly
        Canvas valid1 = renderFull(fresh, 400, 400, true, 1.0, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Path validOutline = bodyOutline(valid1);
        TestSupport.assertTrue("valid render after invalid dims creates outline", validOutline.lastMoveY < 0f);

        // Transient invalid dimensions must not corrupt cached outlines
        Canvas transientZero = renderFull(fresh, 0, 400, true, 1.1, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Canvas transientTiny = renderFull(fresh, 10, 10, true, 1.2, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        TestSupport.assertEquals("transient zero width draws nothing", 0, transientZero.ops.size());
        TestSupport.assertEquals("transient tiny dims draw nothing", 0, transientTiny.ops.size());

        Canvas valid2 = renderFull(fresh, 400, 400, true, 1.3, 0f, 0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 0f);
        Path validOutline2 = bodyOutline(valid2);
        TestSupport.assertTrue("cached outline preserved after transient invalid dims", validOutline2 == validOutline);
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

    private static void assertAuraAndBody(Canvas canvas) {
        List<Canvas.DrawOp> paths = filterOps(canvas, "path");
        TestSupport.assertEquals("glow, inner ring and body", 3, paths.size());
        TestSupport.assertTrue("aura reuses the body contour",
                paths.get(0).path == paths.get(2).path && paths.get(1).path == paths.get(2).path);
        TestSupport.assertFloatNear("outer glow width", 6.5f, paths.get(0).strokeWidth, 0.01f);
        TestSupport.assertFloatNear("inner ring width", 2.6f, paths.get(1).strokeWidth, 0.01f);
        TestSupport.assertTrue("faint outer glow and brighter inner ring",
                paths.get(0).alpha > 0 && paths.get(0).alpha < paths.get(1).alpha);
        TestSupport.assertEquals("opaque body on top", 255, paths.get(2).alpha);
    }

    private static void testActiveBlendStatesComputeMotionAndAuras() {
        BloubCloudRenderer renderer = new BloubCloudRenderer();

        // Active waveBlend computes sin(tSec * 7.5) for bodyTurnDeg (non-zero rotation at tSec=0.2)
        double waveT = 0.2;
        Canvas waveCanvas = renderFull(renderer, 400, 400, true, waveT, 0f, 0f, 0f, 0f, 1.0f, 1.0f, 0f, 0f, 0f, 0f);
        TestSupport.assertEquals("wave state applies body rotation", 1, waveCanvas.rotations.size());
        float expectedWaveDeg = (float) Math.sin(waveT * 7.5) * 6.5f;
        TestSupport.assertFloatNear("wave bodyTurnDeg matches sin(t*7.5)*6.5", expectedWaveDeg, waveCanvas.rotations.get(0), 1e-4f);

        // Active audioBlend draws speaking aura + body outline and applies attentive rotation
        Canvas audioCanvas = renderFull(renderer, 400, 400, true, 1.0, 0.8f, 1.0f, 0f, 0f, 1.0f, 0f, 0f, 0f, 0f, 1.2f);
        assertAuraAndBody(audioCanvas);
        TestSupport.assertEquals("active audio rotates body", 1, audioCanvas.rotations.size());
        TestSupport.assertFloatNear("active audio bodyTurnDeg", -3.5f - 3.0f * 0.8f, audioCanvas.rotations.get(0), 1e-4f);

        // Disconnected waiting state (thinkFactor = 1.0) draws waiting aura and applies thinkSway turn
        double thinkT = 1.0;
        Canvas thinkCanvas = renderFull(renderer, 400, 400, true, thinkT, 0f, 0f, 0f, 0f, 0.0f, 0f, 0f, 0f, 0f, 0f);
        assertAuraAndBody(thinkCanvas);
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
