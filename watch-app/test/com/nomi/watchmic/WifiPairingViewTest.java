package com.nomi.watchmic;

import android.content.Context;
import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

/**
 * Unit tests for WifiPairingView numeric keypad entry, validation, rotary crown navigation,
 * stem activation, buffer zeroing, USB fallback, and cancel actions.
 */
public class WifiPairingViewTest {
    public static void main(String[] args) {
        TestSupport.resetPassed();
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        testDigitEntryValidationAndSubmit();
        testDeleteAndBufferZeroing();
        testCrownNavigationUsbFallbackAndCancel();
        testTouchTargetHeights();
        testResponsiveLayoutAllocatedBoundsAndReachability();
        testDynamicInsetTransitionAndCrownSync();
        testEnglishPairingLabelsAndRefresh();
        testDrawableReuseZeroAllocationsAndBoundaryScrolls();
        System.out.println("WifiPairingViewTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testEnglishPairingLabelsAndRefresh() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
        try {
            Context ctx = new Context();
            WifiPairingView view = new WifiPairingView(ctx);
            TestSupport.assertEquals("EN default hint", "Enter 6-digit PC code", view.getHintText().toString());
            focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
            view.activateFocusedItem();
            TestSupport.assertTrue("EN validation error shown", view.isShowingError());
            TestSupport.assertEquals("EN validation message", "Enter 6-digit code", view.getHintText().toString());
            view.reset();
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
            view.refreshLanguage();
            TestSupport.assertEquals("ZH refreshed hint", "输入电脑端 6 位配对码", view.getHintText().toString());
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }

    private static void focusIndex(WifiPairingView view, int target) {
        while (view.getFocusedIndex() < target) {
            view.moveFocus(1);
        }
        while (view.getFocusedIndex() > target) {
            view.moveFocus(-1);
        }
        TestSupport.assertEquals("focused index reaches " + target, target, view.getFocusedIndex());
    }

    private static void testDigitEntryValidationAndSubmit() {
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);

        final List<String> submitted = new ArrayList<>();
        final char[][] capturedRef = new char[1][];
        view.setListener(new WifiPairingView.Listener() {
            @Override
            public void onPairingCodeSubmitted(char[] codeDigits) {
                submitted.add(new String(codeDigits));
                capturedRef[0] = codeDigits;
            }

            @Override
            public void onSwitchToUsb() {}

            @Override
            public void onCancel() {}
        });

        TestSupport.assertEquals("initial displayed code", "_ _ _  _ _ _", view.getDisplayedCodeText().toString());
        TestSupport.assertEquals("initial digit count is 0", 0, view.getDigitCount());

        // Enter 4, 8, 2 (indices 3, 7, 1) and try confirming early (< 6 digits)
        focusIndex(view, 3); // '4'
        view.activateFocusedItem();
        focusIndex(view, 7); // '8'
        view.activateFocusedItem();
        focusIndex(view, 1); // '2'
        view.activateFocusedItem();
        TestSupport.assertEquals("3 digits entered", 3, view.getDigitCount());
        TestSupport.assertEquals("partial displayed code", "4 8 2  _ _ _", view.getDisplayedCodeText().toString());

        focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
        view.activateFocusedItem();
        TestSupport.assertEquals("submitting < 6 digits does not invoke callback", 0, submitted.size());
        TestSupport.assertTrue("inline validation error shown", view.isShowingError());
        TestSupport.assertEquals("validation message prompts 6 digits", "请输入 6 位配对码", view.getHintText().toString());

        // Enter remaining 9, 1, 5 (indices 8, 0, 4) -> error clears on digit entry
        focusIndex(view, 8); // '9'
        view.activateFocusedItem();
        TestSupport.assertTrue("error clears after typing next digit", !view.isShowingError());
        focusIndex(view, 0); // '1'
        view.activateFocusedItem();
        focusIndex(view, 4); // '5'
        view.activateFocusedItem();
        TestSupport.assertEquals("6 digits entered", 6, view.getDigitCount());
        TestSupport.assertEquals("full displayed code", "4 8 2  9 1 5", view.getDisplayedCodeText().toString());

        // Confirm submits "482915", zeroes internal digits and zeroes passed char[] after callback
        focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
        view.activateFocusedItem();
        TestSupport.assertEquals("submitting 6 digits invokes callback once", 1, submitted.size());
        TestSupport.assertEquals("submitted code matches", "482915", submitted.get(0));
        TestSupport.assertEquals("digit buffer cleared after submit", 0, view.getDigitCount());
        TestSupport.assertEquals("display reset after submit", "_ _ _  _ _ _", view.getDisplayedCodeText().toString());
        TestSupport.assertTrue("captured char[] buffer is zeroed after callback", capturedRef[0] != null);
        for (char c : capturedRef[0]) {
            TestSupport.assertEquals("zeroed char", '\0', c);
        }
    }

    private static void testDeleteAndBufferZeroing() {
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);

        focusIndex(view, 0); // '1'
        view.activateFocusedItem();
        focusIndex(view, WifiPairingView.FOCUS_KEY_0); // '0'
        view.activateFocusedItem();
        TestSupport.assertEquals("2 digits entered", 2, view.getDigitCount());
        TestSupport.assertEquals("displayed 1 0", "1 0 _  _ _ _", view.getDisplayedCodeText().toString());

        focusIndex(view, WifiPairingView.FOCUS_KEY_DELETE);
        view.activateFocusedItem();
        TestSupport.assertEquals("1 digit left after delete", 1, view.getDigitCount());
        TestSupport.assertEquals("displayed 1", "1 _ _  _ _ _", view.getDisplayedCodeText().toString());

        view.reset();
        TestSupport.assertEquals("reset clears digits", 0, view.getDigitCount());
        TestSupport.assertEquals("reset restores focus to key 1", WifiPairingView.FOCUS_KEY_1, view.getFocusedIndex());
    }

    private static void testCrownNavigationUsbFallbackAndCancel() {
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);

        final int[] usbCalls = new int[]{0};
        final int[] cancelCalls = new int[]{0};
        view.setListener(new WifiPairingView.Listener() {
            @Override
            public void onPairingCodeSubmitted(char[] codeDigits) {}

            @Override
            public void onSwitchToUsb() {
                usbCalls[0]++;
            }

            @Override
            public void onCancel() {
                cancelCalls[0]++;
            }
        });

        // Clamp at lower bound
        view.moveFocus(-1);
        TestSupport.assertEquals("clamps at 0", 0, view.getFocusedIndex());

        // Move to USB fallback button and activate
        focusIndex(view, WifiPairingView.FOCUS_BTN_USB);
        view.activateFocusedItem();
        TestSupport.assertEquals("USB fallback callback invoked", 1, usbCalls[0]);

        // Move to Back button, clamp at upper bound, and activate
        focusIndex(view, WifiPairingView.FOCUS_BTN_BACK);
        view.moveFocus(1);
        TestSupport.assertEquals("clamps at FOCUS_BTN_BACK", WifiPairingView.FOCUS_BTN_BACK, view.getFocusedIndex());
        view.activateFocusedItem();
        TestSupport.assertEquals("cancel callback invoked", 1, cancelCalls[0]);
    }

    private static void testTouchTargetHeights() {
        Context ctx = new Context(); // density = 2.0f -> 48dp = 96px
        ctx.getResources().getDisplayMetrics().widthPixels = 384;
        ctx.getResources().getDisplayMetrics().heightPixels = 384;
        ctx.getResources().getConfiguration().screenRound = true;

        WifiPairingView view = new WifiPairingView(ctx);
        ScrollView scroll = (ScrollView) view.getChildAt(0);
        LinearLayout container = (LinearLayout) scroll.getChildAt(0);
        TextView titleView = (TextView) container.getChildAt(0);
        TextView hintView = (TextView) container.getChildAt(2);

        TestSupport.assertEquals("round 384 safe padding left", 57, scroll.getPaddingLeft());
        TestSupport.assertEquals("round 384 safe padding bottom", 57, scroll.getPaddingBottom());
        TestSupport.assertEquals("titleView enables END ellipsize", TextUtils.TruncateAt.END, titleView.getEllipsize());
        TestSupport.assertEquals("hintView enables END ellipsize", TextUtils.TruncateAt.END, hintView.getEllipsize());

        TextView[] targets = view.getFocusTargetsForTest();
        TestSupport.assertEquals("all 14 focus targets present", WifiPairingView.FOCUS_COUNT, targets.length);
        for (int i = 0; i < targets.length; i++) {
            TestSupport.assertTrue("target " + i + " non-null", targets[i] != null);
            TestSupport.assertTrue("target " + i + " minHeight >= 48dp (96px at 2.0x)", targets[i].getMinHeight() >= 96);
            TestSupport.assertTrue("target " + i + " minimumHeight >= 48dp (96px at 2.0x)", targets[i].getMinimumHeight() >= 96);
            TestSupport.assertEquals("target " + i + " enables END ellipsize",
                    TextUtils.TruncateAt.END, targets[i].getEllipsize());
        }
    }

    /**
     * Faithful Android LinearLayout + ScrollView layout pass computing actual allocated
     * bounding boxes (ignoring child minWidth when width==0 && weight>0, matching Android's
     * MeasureSpec.EXACTLY weighted distribution). Returns total content height in px.
     */
    private static int simulateAndroidLayout(WifiPairingView view, int screenW, int screenH) {
        view.layout(0, 0, screenW, screenH);
        ScrollView scroll = (ScrollView) view.getChildAt(0);
        scroll.layout(0, 0, screenW, screenH);
        LinearLayout container = (LinearLayout) scroll.getChildAt(0);

        int padL = scroll.getPaddingLeft();
        int padR = scroll.getPaddingRight();
        int innerW = Math.max(0, screenW - padL - padR);

        int y = 0;
        for (int i = 0; i < container.getChildCount(); i++) {
            View child = container.getChildAt(i);
            int topMargin = 0;
            int bottomMargin = 0;
            int leftMargin = 0;
            int rightMargin = 0;
            ViewGroup.LayoutParams rawLp = child.getLayoutParams();
            if (rawLp instanceof ViewGroup.MarginLayoutParams) {
                ViewGroup.MarginLayoutParams mlp = (ViewGroup.MarginLayoutParams) rawLp;
                topMargin = mlp.topMargin;
                bottomMargin = mlp.bottomMargin;
                leftMargin = mlp.leftMargin;
                rightMargin = mlp.rightMargin;
            }
            y += topMargin;
            int rowW = Math.max(0, innerW - leftMargin - rightMargin);

            if (child instanceof LinearLayout && ((LinearLayout) child).getOrientation() == LinearLayout.HORIZONTAL) {
                LinearLayout row = (LinearLayout) child;
                int childCount = row.getChildCount();
                int totalMargins = 0;
                float totalWeight = 0f;
                for (int c = 0; c < childCount; c++) {
                    View item = row.getChildAt(c);
                    ViewGroup.LayoutParams ilp = item.getLayoutParams();
                    if (ilp instanceof ViewGroup.MarginLayoutParams) {
                        ViewGroup.MarginLayoutParams imlp = (ViewGroup.MarginLayoutParams) ilp;
                        totalMargins += imlp.leftMargin + imlp.rightMargin;
                    }
                    if (ilp instanceof LinearLayout.LayoutParams) {
                        LinearLayout.LayoutParams llp = (LinearLayout.LayoutParams) ilp;
                        if (llp.width == 0 && llp.weight > 0f) {
                            totalWeight += llp.weight;
                        }
                    }
                }
                int excess = Math.max(0, rowW - totalMargins);
                int rowHeight = 0;
                int x = padL + leftMargin;
                for (int c = 0; c < childCount; c++) {
                    View item = row.getChildAt(c);
                    ViewGroup.LayoutParams ilp = item.getLayoutParams();
                    int itemL = 0;
                    int itemR = 0;
                    int itemT = 0;
                    int itemB = 0;
                    if (ilp instanceof ViewGroup.MarginLayoutParams) {
                        ViewGroup.MarginLayoutParams imlp = (ViewGroup.MarginLayoutParams) ilp;
                        itemL = imlp.leftMargin;
                        itemR = imlp.rightMargin;
                        itemT = imlp.topMargin;
                        itemB = imlp.bottomMargin;
                    }
                    int itemW;
                    if (ilp instanceof LinearLayout.LayoutParams
                            && ilp.width == 0
                            && ((LinearLayout.LayoutParams) ilp).weight > 0f
                            && totalWeight > 0f) {
                        float w = ((LinearLayout.LayoutParams) ilp).weight;
                        itemW = (int) (excess * (w / totalWeight));
                    } else if (ilp != null && ilp.width == ViewGroup.LayoutParams.MATCH_PARENT) {
                        itemW = Math.max(0, rowW - itemL - itemR);
                    } else {
                        itemW = Math.max(item.getMinimumWidth(), 0);
                    }
                    int itemH = computeViewHeightPx(item);
                    x += itemL;
                    // Store screen-X horizontal bounds and content-Y vertical bounds for overlap checks
                    item.layout(x, y + itemT, x + itemW, y + itemT + itemH);
                    x += itemW + itemR;
                    rowHeight = Math.max(rowHeight, itemT + itemH + itemB);
                }
                row.layout(leftMargin, y, leftMargin + rowW, y + rowHeight);
                y += rowHeight + bottomMargin;
            } else {
                int childH = computeViewHeightPx(child);
                child.layout(leftMargin, y, leftMargin + rowW, y + childH);
                y += childH + bottomMargin;
            }
        }
        container.layout(0, 0, innerW, y);
        return y;
    }

    private static int computeViewHeightPx(View v) {
        int h = v.getMinimumHeight();
        if (v instanceof TextView) {
            TextView tv = (TextView) v;
            h = Math.max(h, tv.getMinHeight());
            int contentH = tv.getPaddingTop() + tv.getPaddingBottom() + 24;
            h = Math.max(h, contentH);
        }
        return Math.max(h, 24);
    }

    private static void verifyLayoutGeometryAndReachability(
            String label,
            int screenW,
            int screenH,
            float density,
            boolean isRound,
            int bottomChinPx,
            int expectedKeypadCols,
            int expectedActionCols) {
        Context ctx = new Context();
        ctx.getResources().getDisplayMetrics().density = density;
        ctx.getResources().getDisplayMetrics().scaledDensity = density;
        ctx.getResources().getDisplayMetrics().widthPixels = screenW;
        ctx.getResources().getDisplayMetrics().heightPixels = screenH;
        ctx.getResources().getConfiguration().screenRound = isRound;

        WifiPairingView view = new WifiPairingView(ctx);
        if (bottomChinPx > 0) {
            WindowInsets insets = new WindowInsets();
            insets.round = isRound;
            insets.bottomInset = bottomChinPx;
            view.onApplyWindowInsets(insets);
        }

        int minTargetPx = Math.round(WatchOverlayView.MIN_TOUCH_TARGET_DP * density);
        TestSupport.assertEquals(label + " keypad columns", expectedKeypadCols, view.getKeypadColumns());
        TestSupport.assertEquals(label + " action columns", expectedActionCols, view.getActionColumns());

        ScrollView scroll = (ScrollView) view.getChildAt(0);
        int expectedRoundInset = isRound ? (int) Math.ceil(Math.min(screenW, screenH) * WatchOverlayView.ROUND_INSET_FACTOR) : 0;
        int expectedLeft = Math.max(Math.round(8f * density), expectedRoundInset);
        int expectedBottom = Math.max(Math.round(6f * density), expectedRoundInset) + bottomChinPx;
        TestSupport.assertEquals(label + " safe padding left", expectedLeft, scroll.getPaddingLeft());
        TestSupport.assertEquals(label + " safe padding right", expectedLeft, scroll.getPaddingRight());
        TestSupport.assertEquals(label + " safe padding bottom (incl. chin)", expectedBottom, scroll.getPaddingBottom());

        int contentHeight = simulateAndroidLayout(view, screenW, screenH);
        TextView[] targets = view.getFocusTargetsForTest();
        View[] focusRows = view.getFocusRowsForTest();

        // 1. Verify actual allocated width & height >= 48dp and horizontal safe-area containment
        int safeLeft = scroll.getPaddingLeft();
        int safeRight = screenW - scroll.getPaddingRight();
        for (int i = 0; i < targets.length; i++) {
            TextView btn = targets[i];
            TestSupport.assertTrue(label + " target " + i + " actual width >= 48dp (" + btn.getWidth() + " >= " + minTargetPx + ")",
                    btn.getWidth() >= minTargetPx);
            TestSupport.assertTrue(label + " target " + i + " actual height >= 48dp (" + btn.getHeight() + " >= " + minTargetPx + ")",
                    btn.getHeight() >= minTargetPx);
            TestSupport.assertTrue(label + " target " + i + " left >= safeLeft", btn.getLeft() >= safeLeft);
            TestSupport.assertTrue(label + " target " + i + " right <= safeRight", btn.getRight() <= safeRight);

            // Verify focusRows[i] is the exact row containing targets[i]
            LinearLayout row = (LinearLayout) focusRows[i];
            boolean foundInRow = false;
            for (int c = 0; c < row.getChildCount(); c++) {
                if (row.getChildAt(c) == btn) {
                    foundInRow = true;
                    break;
                }
            }
            TestSupport.assertTrue(label + " focusRows[" + i + "] contains target " + i, foundInRow);
        }

        // 2. Verify all 14 touch regions are pairwise non-overlapping
        for (int i = 0; i < targets.length; i++) {
            for (int j = i + 1; j < targets.length; j++) {
                TextView a = targets[i];
                TextView b = targets[j];
                boolean separated = a.getRight() <= b.getLeft()
                        || b.getRight() <= a.getLeft()
                        || a.getBottom() <= b.getTop()
                        || b.getBottom() <= a.getTop();
                TestSupport.assertTrue(label + " targets " + i + " and " + j + " do not overlap", separated);
            }
        }

        // 3. Verify crown traversal reaches all 14 targets and scrolls each inside the safe viewport
        int safeTop = scroll.getPaddingTop();
        int safeBottom = screenH - scroll.getPaddingBottom();
        int viewportHeight = safeBottom - safeTop;
        int maxScrollY = Math.max(0, contentHeight - viewportHeight);
        TestSupport.assertTrue(label + " safe viewport fits at least one row", viewportHeight >= minTargetPx);

        for (int targetIdx = 0; targetIdx < WifiPairingView.FOCUS_COUNT; targetIdx++) {
            focusIndex(view, targetIdx);
            int clampedScrollY = Math.max(0, Math.min(scroll.lastSmoothScrollY, maxScrollY));
            View row = focusRows[targetIdx];
            int screenRowTop = safeTop + row.getTop() - clampedScrollY;
            int screenRowBottom = safeTop + row.getBottom() - clampedScrollY;
            TestSupport.assertTrue(
                    label + " target " + targetIdx + " row top visible inside safe area (" + screenRowTop + " >= " + safeTop + ")",
                    screenRowTop >= safeTop);
            TestSupport.assertTrue(
                    label + " target " + targetIdx + " row bottom visible above safe bottom/chin (" + screenRowBottom + " <= " + safeBottom + ")",
                    screenRowBottom <= safeBottom);
        }

        // 4. Verify reverse crown traversal back to index 0 also stays inside safe viewport
        for (int targetIdx = WifiPairingView.FOCUS_COUNT - 1; targetIdx >= 0; targetIdx--) {
            focusIndex(view, targetIdx);
            int clampedScrollY = Math.max(0, Math.min(scroll.lastSmoothScrollY, maxScrollY));
            View row = focusRows[targetIdx];
            int screenRowTop = safeTop + row.getTop() - clampedScrollY;
            int screenRowBottom = safeTop + row.getBottom() - clampedScrollY;
            TestSupport.assertTrue(label + " reverse target " + targetIdx + " top visible", screenRowTop >= safeTop);
            TestSupport.assertTrue(label + " reverse target " + targetIdx + " bottom visible", screenRowBottom <= safeBottom);
        }
    }

    private static void testResponsiveLayoutAllocatedBoundsAndReachability() {
        // 384x384 round (density=2.0): 270px available width -> 2 keypad columns (132px/key = 66dp)
        verifyLayoutGeometryAndReachability("round 384x384", 384, 384, 2.0f, true, 0, 2, 2);

        // 384x384 round with 30px flat-tire bottom chin
        verifyLayoutGeometryAndReachability("round 384x384 chin=30", 384, 384, 2.0f, true, 30, 2, 2);

        // 450x450 round (density=2.0): 318px available width -> 3 keypad columns (102px/key = 51dp)
        verifyLayoutGeometryAndReachability("round 450x450", 450, 450, 2.0f, true, 0, 3, 2);

        // 450x450 round with 32px bottom chin
        verifyLayoutGeometryAndReachability("round 450x450 chin=32", 450, 450, 2.0f, true, 32, 3, 2);

        // 368x448 square (density=2.0): 336px available width -> 3 keypad columns (108px/key = 54dp)
        verifyLayoutGeometryAndReachability("square 368x448", 368, 448, 2.0f, false, 0, 3, 2);

        // Extreme narrow/high-density (384x384 round, density=3.0 -> 48dp = 144px):
        // 270px available width -> 1 keypad column + stacked 1-column action rows
        verifyLayoutGeometryAndReachability("round 384x384 xxhdpi", 384, 384, 3.0f, true, 0, 1, 1);
    }

    private static void testDynamicInsetTransitionAndCrownSync() {
        // Start with 384x384 where Configuration.isScreenRound() is false initially (3 cols),
        // then receive WindowInsets(round=true, bottomInset=30) at runtime.
        Context ctx = new Context();
        ctx.getResources().getDisplayMetrics().density = 2.0f;
        ctx.getResources().getDisplayMetrics().widthPixels = 384;
        ctx.getResources().getDisplayMetrics().heightPixels = 384;
        ctx.getResources().getConfiguration().screenRound = false;

        WifiPairingView view = new WifiPairingView(ctx);
        TestSupport.assertEquals("initial non-round 384 uses 3 columns", 3, view.getKeypadColumns());

        focusIndex(view, WifiPairingView.FOCUS_KEY_0);
        TextView[] targets = view.getFocusTargetsForTest();
        GradientDrawable key0DrawableBefore = (GradientDrawable) targets[WifiPairingView.FOCUS_KEY_0].getBackground();
        int key0BgCountBefore = targets[WifiPairingView.FOCUS_KEY_0].setBackgroundCount;

        WindowInsets roundChinInsets = new WindowInsets();
        roundChinInsets.round = true;
        roundChinInsets.bottomInset = 30;
        view.onApplyWindowInsets(roundChinInsets);

        TestSupport.assertEquals("switches to 2 columns after round WindowInsets", 2, view.getKeypadColumns());
        TestSupport.assertEquals("preserves focusedIndex across re-layout",
                WifiPairingView.FOCUS_KEY_0, view.getFocusedIndex());
        TestSupport.assertTrue("preserves GradientDrawable instance across re-layout",
                targets[WifiPairingView.FOCUS_KEY_0].getBackground() == key0DrawableBefore);
        TestSupport.assertEquals("zero extra setBackground calls during re-layout",
                key0BgCountBefore, targets[WifiPairingView.FOCUS_KEY_0].setBackgroundCount);

        ScrollView scroll = (ScrollView) view.getChildAt(0);
        TestSupport.assertEquals("bottom chin inset applied additively", 57 + 30, scroll.getPaddingBottom());

        // Layout and verify activation still works on focused key after dynamic switch
        simulateAndroidLayout(view, 384, 384);
        TestSupport.assertTrue("key 0 allocated width >= 96px after dynamic switch",
                targets[WifiPairingView.FOCUS_KEY_0].getWidth() >= 96);
        view.activateFocusedItem();
        TestSupport.assertEquals("activating focused key 0 after re-layout enters '0'",
                "0 _ _  _ _ _", view.getDisplayedCodeText().toString());
    }

    private static void testDrawableReuseZeroAllocationsAndBoundaryScrolls() {
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);
        ScrollView scroll = (ScrollView) view.getChildAt(0);
        TextView[] targets = view.getFocusTargetsForTest();

        GradientDrawable[] initialDrawables = new GradientDrawable[targets.length];
        int[] initialBgCounts = new int[targets.length];
        for (int i = 0; i < targets.length; i++) {
            initialDrawables[i] = (GradientDrawable) targets[i].getBackground();
            TestSupport.assertTrue("target " + i + " has GradientDrawable after construction",
                    initialDrawables[i] != null);
            initialBgCounts[i] = targets[i].setBackgroundCount;
        }

        int dmCountBefore = ctx.getResources().getDisplayMetricsCount;

        // Boundary tick at FOCUS_KEY_1 (index 0) must not post scroll runnable
        int postsBeforeBoundary = scroll.postCount;
        view.moveFocus(-1);
        TestSupport.assertEquals("lower boundary tick does not post scroll runnable",
                postsBeforeBoundary, scroll.postCount);

        // Simulate 100 crown ticks across all 14 targets (including boundary bounces)
        Runnable firstScrollRunnable = null;
        int dir = 1;
        for (int tick = 0; tick < 100; tick++) {
            int beforeIdx = view.getFocusedIndex();
            int postsBefore = scroll.postCount;
            int removesBefore = scroll.removeCallbacksCount;
            view.moveFocus(dir);
            int afterIdx = view.getFocusedIndex();
            if (afterIdx != beforeIdx) {
                TestSupport.assertEquals("real focus move posts scroll once", postsBefore + 1, scroll.postCount);
                TestSupport.assertEquals("real focus move removes pending scroll callback first",
                        removesBefore + 1, scroll.removeCallbacksCount);
                if (firstScrollRunnable == null) {
                    firstScrollRunnable = scroll.lastPostedRunnable;
                } else {
                    TestSupport.assertTrue("scrollTargetIntoView reuses single Runnable instance",
                            scroll.lastPostedRunnable == firstScrollRunnable);
                }
                // Check previous unfocused and new focused styles updated accurately in place
                TestSupport.assertEquals("previous target unfocused strokeColor is CARD_STROKE",
                        WatchOverlayView.CARD_STROKE, initialDrawables[beforeIdx].strokeColor);
                TestSupport.assertEquals("new target focused strokeColor is CARD_SEL_STROKE",
                        WatchOverlayView.CARD_SEL_STROKE, initialDrawables[afterIdx].strokeColor);
                TestSupport.assertEquals("new target focused strokeWidth is 3px",
                        3, initialDrawables[afterIdx].strokeWidth);
                TestSupport.assertEquals("new target fillColor is CARD_BG",
                        WatchOverlayView.CARD_BG, initialDrawables[afterIdx].fillColor);
                if (afterIdx == WifiPairingView.FOCUS_BTN_USB || afterIdx == WifiPairingView.FOCUS_BTN_BACK) {
                    TestSupport.assertEquals("focused secondary button uses FG_PRIMARY text color",
                            WatchOverlayView.FG_PRIMARY, targets[afterIdx].getTextColor());
                }
                if (beforeIdx == WifiPairingView.FOCUS_BTN_USB || beforeIdx == WifiPairingView.FOCUS_BTN_BACK) {
                    TestSupport.assertEquals("unfocused secondary button uses FG_SUB text color",
                            WatchOverlayView.FG_SUB, targets[beforeIdx].getTextColor());
                }
            } else {
                TestSupport.assertEquals("boundary tick does not post scroll runnable",
                        postsBefore, scroll.postCount);
                dir = -dir;
            }
        }

        // Verify zero per-tick GradientDrawable replacements and zero DisplayMetrics lookups
        for (int i = 0; i < targets.length; i++) {
            TestSupport.assertTrue("target " + i + " preserves exact GradientDrawable identity across 100 ticks",
                    targets[i].getBackground() == initialDrawables[i]);
            TestSupport.assertEquals("target " + i + " has zero setBackground calls across 100 ticks",
                    initialBgCounts[i], targets[i].setBackgroundCount);
        }
        TestSupport.assertEquals("zero DisplayMetrics lookups across 100 crown ticks",
                dmCountBefore, ctx.getResources().getDisplayMetricsCount);

        // Clicking an already-focused key executes action without replacing background
        int curIdx = view.getFocusedIndex();
        int bgBeforeClick = targets[curIdx].setBackgroundCount;
        TestSupport.assertTrue("already-focused target click handled", targets[curIdx].performClick());
        TestSupport.assertEquals("clicking already-focused target does not call setBackground",
                bgBeforeClick, targets[curIdx].setBackgroundCount);
    }
}
