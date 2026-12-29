package com.nomi.watchmic;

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
    private static int passed = 0;

    private static void assertTrue(String name, boolean cond) {
        if (!cond) {
            throw new AssertionError("FAILED: " + name);
        }
        passed++;
    }

    private static void assertEquals(String name, int expected, int actual) {
        if (expected != actual) {
            throw new AssertionError(name + ": expected " + expected + ", got " + actual);
        }
        passed++;
    }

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
        BloubCloudRenderer renderer = new BloubCloudRenderer();
        testActiveStateNoMuteGlyph(renderer);
        testMidpointAdditiveBlend(renderer);
        testMuteGlyphThreshold(renderer);
        testMutedFlatEyesAndGlyph(renderer);
        testSleepCurvedEyesAndNoGlyph(renderer);
        testMutedDuringSleepPrioritizesMute(renderer);
        System.out.println("BloubCloudRendererTest: all " + passed + " assertions passed.");
    }

    private static void testActiveStateNoMuteGlyph(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 1.0f, 0.0f, 0.0f);
        List<Canvas.DrawOp> bitmaps = filterOps(c, "bitmap");
        assertEquals("active draws single body sprite", 1, bitmaps.size());
        assertTrue("active body sprite uses SRC_OVER (null xfermode)", bitmaps.get(0).xfermode == null);
        assertEquals("active body alpha is 255", 255, bitmaps.get(0).alpha);
        assertEquals("active draws no mute arc", 0, filterOps(c, "arc").size());
        assertEquals("active draws no mute lines", 0, filterOps(c, "line").size());
    }

    private static void testMidpointAdditiveBlend(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 1.0f, 0.50f, 0.0f);
        List<Canvas.DrawOp> bitmaps = filterOps(c, "bitmap");
        assertEquals("midpoint transition draws two sprites", 2, bitmaps.size());
        assertTrue("first sprite pass uses SRC_OVER", bitmaps.get(0).xfermode == null);
        assertTrue("second sprite pass uses PorterDuffXfermode",
                bitmaps.get(1).xfermode instanceof PorterDuffXfermode);
        assertTrue("second sprite pass uses PorterDuff.Mode.ADD",
                ((PorterDuffXfermode) bitmaps.get(1).xfermode).mode == PorterDuff.Mode.ADD);
        int sumAlpha = bitmaps.get(0).alpha + bitmaps.get(1).alpha;
        assertTrue("additive alpha sum preserves full luminance (got " + sumAlpha + ")",
                sumAlpha >= 254 && sumAlpha <= 256);
    }

    private static void testMuteGlyphThreshold(BloubCloudRenderer renderer) {
        Canvas atThreshold = renderState(renderer, 1.0f, 0.15f, 0.0f);
        assertEquals("no mute glyph at exact 0.15 threshold (arc)", 0, filterOps(atThreshold, "arc").size());
        assertEquals("no mute glyph at exact 0.15 threshold (line)", 0, filterOps(atThreshold, "line").size());

        Canvas aboveThreshold = renderState(renderer, 1.0f, 0.20f, 0.0f);
        assertEquals("mute glyph arc drawn above 0.15 threshold", 1, filterOps(aboveThreshold, "arc").size());
        assertEquals("mute glyph stem+cutout+slash drawn above 0.15 threshold",
                3, filterOps(aboveThreshold, "line").size());
        assertTrue("mute glyph fades in smoothly near threshold",
                filterOps(aboveThreshold, "arc").get(0).alpha < 40);
    }

    private static void testMutedFlatEyesAndGlyph(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 1.0f, 1.0f, 0.0f);
        // Flat horizontal mute eyes (targetBend = 0f) -> 2 roundRects for eyes + 1 roundRect for mic capsule
        assertEquals("muted draws no curved eye paths", 0, filterOps(c, "path").size());
        assertEquals("muted draws 2 flat capsule eyes + 1 mic capsule", 3, filterOps(c, "roundRect").size());
        assertEquals("muted draws 1 mic cradle arc", 1, filterOps(c, "arc").size());
        assertEquals("muted draws 3 mic lines (stem + cutout + slash)", 3, filterOps(c, "line").size());
        assertEquals("muted glyph reaches full opacity at muteBlend=1.0", 255, filterOps(c, "arc").get(0).alpha);
    }

    private static void testSleepCurvedEyesAndNoGlyph(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 0.50f, 0.0f, 1.0f);
        List<Canvas.DrawOp> paths = filterOps(c, "path");
        assertEquals("sleep draws 2 curved downward eyelid paths", 2, paths.size());
        assertTrue("sleep eyelids curve downward (quadCtrlY > moveY)",
                paths.get(0).quadCtrlY > paths.get(0).moveY && paths.get(1).quadCtrlY > paths.get(1).moveY);
        assertEquals("sleep draws no flat roundRect eyes", 0, filterOps(c, "roundRect").size());
        assertEquals("sleep draws no mute glyph arc", 0, filterOps(c, "arc").size());
        assertEquals("sleep draws no mute glyph lines", 0, filterOps(c, "line").size());
    }

    private static void testMutedDuringSleepPrioritizesMute(BloubCloudRenderer renderer) {
        Canvas c = renderState(renderer, 0.50f, 1.0f, 1.0f);
        assertEquals("muted during sleep keeps flat eyes (0 curved paths)", 0, filterOps(c, "path").size());
        assertEquals("muted during sleep keeps mic glyph", 1, filterOps(c, "arc").size());
    }
}
