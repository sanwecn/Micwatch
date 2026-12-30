package com.nomi.watchmic;

import android.content.Context;
import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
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
        testBusyAllowsCancelAndUsbWhileBlockingDigits();
        testHintMultiLineConfiguration();
        testTouchTargetHeights();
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

        // Confirm submits "482915", retains internal digits for single-digit retry on error,
        // and zeroes the passed char[] copy immediately after callback
        focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
        view.activateFocusedItem();
        TestSupport.assertEquals("submitting 6 digits invokes callback once", 1, submitted.size());
        TestSupport.assertEquals("submitted code matches", "482915", submitted.get(0));
        TestSupport.assertEquals("digit buffer retained after submit", 6, view.getDigitCount());
        TestSupport.assertEquals("display retains entered digits after submit", "4 8 2  9 1 5", view.getDisplayedCodeText().toString());
        TestSupport.assertTrue("captured char[] buffer is zeroed after callback", capturedRef[0] != null);
        for (char c : capturedRef[0]) {
            TestSupport.assertEquals("zeroed char", '\0', c);
        }

        // Validation error keeps digits editable: one backspace + new digit retries cleanly
        view.showValidationError(WatchStrings.pairingErrInvalidCode());
        TestSupport.assertTrue("validation error shown after failed submit", view.isShowingError());
        TestSupport.assertEquals("all 6 digits remain visible after validation error", 6, view.getDigitCount());
        focusIndex(view, WifiPairingView.FOCUS_KEY_DELETE);
        view.activateFocusedItem();
        TestSupport.assertEquals("single backspace removes only last digit", 5, view.getDigitCount());
        TestSupport.assertEquals("display after single backspace", "4 8 2  9 1 _", view.getDisplayedCodeText().toString());
        focusIndex(view, 6); // '7'
        view.activateFocusedItem();
        TestSupport.assertEquals("re-entered 6th digit displayed", "4 8 2  9 1 7", view.getDisplayedCodeText().toString());
        focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
        view.activateFocusedItem();
        TestSupport.assertEquals("retry invokes callback second time", 2, submitted.size());
        TestSupport.assertEquals("retried code matches corrected digit", "482917", submitted.get(1));

        // Explicit reset clears digits
        view.reset();
        TestSupport.assertEquals("reset clears retained digits", 0, view.getDigitCount());
        TestSupport.assertEquals("display reset after reset()", "_ _ _  _ _ _", view.getDisplayedCodeText().toString());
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

    private static void testBusyAllowsCancelAndUsbWhileBlockingDigits() {
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);

        final int[] submitCalls = new int[]{0};
        final int[] usbCalls = new int[]{0};
        final int[] cancelCalls = new int[]{0};
        view.setListener(new WifiPairingView.Listener() {
            @Override
            public void onPairingCodeSubmitted(char[] codeDigits) {
                submitCalls[0]++;
            }

            @Override
            public void onSwitchToUsb() {
                usbCalls[0]++;
            }

            @Override
            public void onCancel() {
                cancelCalls[0]++;
            }
        });

        // Enter 123456 and set busy
        for (int i = 0; i < 6; i++) {
            focusIndex(view, i);
            view.activateFocusedItem();
        }
        view.setBusy(true);
        TestSupport.assertTrue("view reports busy", view.isBusy());

        // Digit, delete, and confirm are blocked while busy
        focusIndex(view, WifiPairingView.FOCUS_KEY_DELETE);
        view.activateFocusedItem();
        TestSupport.assertEquals("delete blocked while busy", 6, view.getDigitCount());
        focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
        view.activateFocusedItem();
        TestSupport.assertEquals("confirm blocked while busy", 0, submitCalls[0]);

        // Back works immediately while busy, clears busy and digits, and invokes onCancel
        focusIndex(view, WifiPairingView.FOCUS_BTN_BACK);
        view.activateFocusedItem();
        TestSupport.assertEquals("Back invokes onCancel while busy", 1, cancelCalls[0]);
        TestSupport.assertTrue("Back clears busy flag", !view.isBusy());
        TestSupport.assertEquals("Back clears digits", 0, view.getDigitCount());

        // Enter digits, set busy again, and verify USB button works while busy
        focusIndex(view, 0);
        view.activateFocusedItem();
        view.setBusy(true);
        focusIndex(view, WifiPairingView.FOCUS_BTN_USB);
        view.activateFocusedItem();
        TestSupport.assertEquals("USB invokes onSwitchToUsb while busy", 1, usbCalls[0]);
        TestSupport.assertTrue("USB clears busy flag", !view.isBusy());
        TestSupport.assertEquals("USB clears digits", 0, view.getDigitCount());
    }

    private static void testHintMultiLineConfiguration() {
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);
        TextView hintView = view.getHintViewForTest();
        TestSupport.assertTrue("hintView allows multi-line wrapping", !hintView.isSingleLine());
        TestSupport.assertEquals("hintView maxLines is 2", 2, hintView.getMaxLines());
        TestSupport.assertEquals("hintView uses END ellipsize", TextUtils.TruncateAt.END, hintView.getEllipsize());
    }

    private static void testTouchTargetHeights() {
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);
        TextView[] targets = view.getFocusTargetsForTest();
        TestSupport.assertEquals("all 14 focus targets present", WifiPairingView.FOCUS_COUNT, targets.length);
        for (int i = 0; i < targets.length; i++) {
            TestSupport.assertTrue("target " + i + " non-null", targets[i] != null);
            TestSupport.assertTrue("target " + i + " minHeight >= 36dp", targets[i].getMinHeight() >= 36);
            TestSupport.assertTrue("target " + i + " minimumHeight >= 36dp", targets[i].getMinimumHeight() >= 36);
        }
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
