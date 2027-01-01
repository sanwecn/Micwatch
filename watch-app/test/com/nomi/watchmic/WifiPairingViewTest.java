package com.nomi.watchmic;

import android.content.Context;
import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.view.View;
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
        testEnglishPairingLabelsAndRefresh();
        testDrawableReuseZeroAllocationsAndBoundaryScrolls();
        testVerifyingStateBilingualAndBusyCancelUsbActions();
        testSafeBufferZeroingBoundaries();
        testBusyKeypadLockFocusIsolationAndZeroAllocations();
        testErrorRecoverySmartFocusAndBilingualRefresh();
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

        // Confirm submits "482915", retains entered digits during verification, and zeroes passed char[] after callback
        focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
        view.activateFocusedItem();
        TestSupport.assertEquals("submitting 6 digits invokes callback once", 1, submitted.size());
        TestSupport.assertEquals("submitted code matches", "482915", submitted.get(0));
        TestSupport.assertEquals("digit count retained after submit", 6, view.getDigitCount());
        TestSupport.assertEquals("display retained after submit", "4 8 2  9 1 5", view.getDisplayedCodeText().toString());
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
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);
        ScrollView scroll = (ScrollView) view.getChildAt(0);
        LinearLayout container = (LinearLayout) scroll.getChildAt(0);
        TextView titleView = (TextView) container.getChildAt(0);
        TextView hintView = (TextView) container.getChildAt(2);
        TestSupport.assertEquals("titleView enables END ellipsize", TextUtils.TruncateAt.END, titleView.getEllipsize());
        TestSupport.assertEquals("hintView enables END ellipsize", TextUtils.TruncateAt.END, hintView.getEllipsize());

        TextView[] targets = view.getFocusTargetsForTest();
        TestSupport.assertEquals("all 14 focus targets present", WifiPairingView.FOCUS_COUNT, targets.length);
        for (int i = 0; i < targets.length; i++) {
            TestSupport.assertTrue("target " + i + " non-null", targets[i] != null);
            TestSupport.assertTrue("target " + i + " minHeight >= 36dp", targets[i].getMinHeight() >= 36);
            TestSupport.assertTrue("target " + i + " minimumHeight >= 36dp", targets[i].getMinimumHeight() >= 36);
            TestSupport.assertEquals("target " + i + " enables END ellipsize",
                    TextUtils.TruncateAt.END, targets[i].getEllipsize());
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

    private static void testVerifyingStateBilingualAndBusyCancelUsbActions() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        try {
            Context ctx = new Context();
            WifiPairingView view = new WifiPairingView(ctx);
            final int[] usbCalls = new int[]{0};
            final int[] cancelCalls = new int[]{0};
            final int[] submitCalls = new int[]{0};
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

            view.setVerifying();
            TestSupport.assertTrue("view is busy during verification", view.isBusy());
            TestSupport.assertTrue("busy progress indicator visible during verification",
                    view.isBusyIndicatorVisibleForTest());
            TestSupport.assertEquals("focus moves off keypad to BACK when verifying",
                    WifiPairingView.FOCUS_BTN_BACK, view.getFocusedIndex());
            TestSupport.assertEquals("ZH verifying hint", "正在验证配对...", view.getHintText().toString());
            TestSupport.assertTrue("not showing error while verifying", !view.isShowingError());

            // Language refresh while verifying updates to EN verifying hint
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
            view.refreshLanguage();
            TestSupport.assertEquals("EN verifying hint after refresh", "Verifying pairing...",
                    view.getHintText().toString());

            // Digit keys remain blocked and cannot steal focus while busy
            TextView[] targets = view.getFocusTargetsForTest();
            targets[WifiPairingView.FOCUS_KEY_1].performClick();
            TestSupport.assertEquals("clicking disabled key does not move focus while verifying",
                    WifiPairingView.FOCUS_BTN_BACK, view.getFocusedIndex());
            TestSupport.assertEquals("digit entry blocked while verifying", 0, view.getDigitCount());
            TestSupport.assertEquals("submit blocked while verifying", 0, submitCalls[0]);

            // Crown navigation stays isolated to USB and Back while busy
            view.moveFocus(-1);
            TestSupport.assertEquals("crown moves from BACK to USB while verifying",
                    WifiPairingView.FOCUS_BTN_USB, view.getFocusedIndex());
            view.moveFocus(-1);
            TestSupport.assertEquals("crown clamps at USB while verifying",
                    WifiPairingView.FOCUS_BTN_USB, view.getFocusedIndex());

            // USB and Back remain actionable while busy so user can interrupt verification
            view.activateFocusedItem();
            TestSupport.assertEquals("USB button actionable while verifying", 1, usbCalls[0]);

            view.moveFocus(1);
            TestSupport.assertEquals("crown moves from USB to BACK while verifying",
                    WifiPairingView.FOCUS_BTN_BACK, view.getFocusedIndex());
            view.activateFocusedItem();
            TestSupport.assertEquals("Back button actionable while verifying", 1, cancelCalls[0]);

            // Mismatch / timeout error clears busy and allows immediate re-entry
            view.showValidationError(WifiPairingError.KEY_MISMATCH);
            TestSupport.assertTrue("busy cleared on mismatch error", !view.isBusy());
            TestSupport.assertTrue("busy indicator hidden on mismatch error", !view.isBusyIndicatorVisibleForTest());
            TestSupport.assertTrue("showingError true on mismatch", view.isShowingError());
            TestSupport.assertEquals("EN mismatch hint", "Code mismatch, retry", view.getHintText().toString());
            TestSupport.assertEquals("mismatch focuses DELETE key",
                    WifiPairingView.FOCUS_KEY_DELETE, view.getFocusedIndex());

            view.showValidationError(WifiPairingError.TIMEOUT);
            TestSupport.assertEquals("EN timeout hint", "Timed out, check PC", view.getHintText().toString());
            TestSupport.assertEquals("timeout focuses CONFIRM key",
                    WifiPairingView.FOCUS_KEY_CONFIRM, view.getFocusedIndex());

            focusIndex(view, WifiPairingView.FOCUS_KEY_1);
            view.activateFocusedItem();
            TestSupport.assertEquals("digit entry re-enabled immediately after failure", 1, view.getDigitCount());
            TestSupport.assertTrue("error clears when user starts re-entering code", !view.isShowingError());
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }

    private static void enterDigits(WifiPairingView view, String code) {
        for (int i = 0; i < code.length(); i++) {
            char c = code.charAt(i);
            int idx = (c == '0') ? WifiPairingView.FOCUS_KEY_0 : (c - '1');
            focusIndex(view, idx);
            view.activateFocusedItem();
        }
    }

    private static void testSafeBufferZeroingBoundaries() {
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);

        // 1. Pairing success / hide boundary: clearDigits()
        enterDigits(view, "123456");
        TestSupport.assertEquals("6 digits entered before clearDigits", 6, view.getDigitCount());
        TestSupport.assertTrue("buffer non-zero before clearDigits", !view.isDigitBufferZeroedForTest());
        view.clearDigits();
        TestSupport.assertEquals("clearDigits resets digitCount", 0, view.getDigitCount());
        TestSupport.assertEquals("clearDigits resets display", "_ _ _  _ _ _", view.getDisplayedCodeText().toString());
        TestSupport.assertTrue("clearDigits zeroes internal buffer", view.isDigitBufferZeroedForTest());

        // 2. USB fallback click boundary
        enterDigits(view, "654321");
        focusIndex(view, WifiPairingView.FOCUS_BTN_USB);
        view.activateFocusedItem();
        TestSupport.assertEquals("USB button clears digitCount", 0, view.getDigitCount());
        TestSupport.assertTrue("USB button zeroes internal buffer", view.isDigitBufferZeroedForTest());

        // 3. Back / Cancel click boundary
        enterDigits(view, "246810");
        focusIndex(view, WifiPairingView.FOCUS_BTN_BACK);
        view.activateFocusedItem();
        TestSupport.assertEquals("Back button clears digitCount", 0, view.getDigitCount());
        TestSupport.assertTrue("Back button zeroes internal buffer", view.isDigitBufferZeroedForTest());

        // 4. reset() boundary
        enterDigits(view, "135790");
        view.reset();
        TestSupport.assertEquals("reset clears digitCount", 0, view.getDigitCount());
        TestSupport.assertTrue("reset zeroes internal buffer", view.isDigitBufferZeroedForTest());

        // 5. View hidden (setVisibility GONE) boundary
        enterDigits(view, "987654");
        view.setVisibility(View.GONE);
        TestSupport.assertEquals("setVisibility(GONE) clears digitCount", 0, view.getDigitCount());
        TestSupport.assertTrue("setVisibility(GONE) zeroes internal buffer", view.isDigitBufferZeroedForTest());
        view.setVisibility(View.VISIBLE);

        // 6. View detached from window boundary
        enterDigits(view, "112233");
        view.onDetachedFromWindow();
        TestSupport.assertEquals("onDetachedFromWindow clears digitCount", 0, view.getDigitCount());
        TestSupport.assertTrue("onDetachedFromWindow zeroes internal buffer", view.isDigitBufferZeroedForTest());
    }

    private static void testBusyKeypadLockFocusIsolationAndZeroAllocations() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);
        TextView[] targets = view.getFocusTargetsForTest();
        TextView codeDisplay = view.getCodeDisplayViewForTest();
        final int[] submitCalls = new int[]{0};
        view.setListener(new WifiPairingView.Listener() {
            @Override
            public void onPairingCodeSubmitted(char[] codeDigits) {
                submitCalls[0]++;
                view.setBusy(true);
            }

            @Override public void onSwitchToUsb() {}
            @Override public void onCancel() {}
        });

        GradientDrawable[] initialDrawables = new GradientDrawable[targets.length];
        int[] initialBgCounts = new int[targets.length];
        for (int i = 0; i < targets.length; i++) {
            initialDrawables[i] = (GradientDrawable) targets[i].getBackground();
            initialBgCounts[i] = targets[i].setBackgroundCount;
        }
        GradientDrawable codeBg = (GradientDrawable) codeDisplay.getBackground();
        int initialCodeBgCount = codeDisplay.setBackgroundCount;

        enterDigits(view, "123456");
        focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);

        int dmCountBefore = ctx.getResources().getDisplayMetricsCount;

        // Submit -> listener calls setBusy(true)
        view.activateFocusedItem();
        TestSupport.assertEquals("submit invoked once", 1, submitCalls[0]);
        TestSupport.assertTrue("busy active after submit", view.isBusy());
        TestSupport.assertTrue("busy indicator visible in DERIVING", view.isBusyIndicatorVisibleForTest());
        TestSupport.assertEquals("6 digits retained in DERIVING", 6, view.getDigitCount());
        TestSupport.assertEquals("displayed code retained in DERIVING", "1 2 3  4 5 6",
                view.getDisplayedCodeText().toString());
        TestSupport.assertEquals("focus auto-moved to BACK when entering busy",
                WifiPairingView.FOCUS_BTN_BACK, view.getFocusedIndex());
        TestSupport.assertEquals("hintView uses BUSY_ACCENT while busy",
                WifiPairingView.BUSY_ACCENT, view.getHintViewForTest().getTextColor());
        TestSupport.assertEquals("codeDisplay stroke uses BUSY_ACCENT while busy",
                WifiPairingView.BUSY_ACCENT, codeBg.strokeColor);

        // Keypad 0..11 visually locked & disabled; USB/Back remain enabled
        for (int i = 0; i <= WifiPairingView.FOCUS_KEY_CONFIRM; i++) {
            TestSupport.assertTrue("keypad target " + i + " disabled while busy", !targets[i].isEnabled());
            TestSupport.assertEquals("keypad target " + i + " dimmed text color",
                    WifiPairingView.KEY_DISABLED_FG, targets[i].getTextColor());
            TestSupport.assertEquals("keypad target " + i + " dimmed fill color",
                    WifiPairingView.KEY_DISABLED_BG, initialDrawables[i].fillColor);
            TestSupport.assertEquals("keypad target " + i + " dimmed stroke color",
                    WifiPairingView.KEY_DISABLED_STROKE, initialDrawables[i].strokeColor);
        }
        TestSupport.assertTrue("USB button enabled while busy", targets[WifiPairingView.FOCUS_BTN_USB].isEnabled());
        TestSupport.assertTrue("Back button enabled while busy", targets[WifiPairingView.FOCUS_BTN_BACK].isEnabled());

        // Clicking every disabled keypad key must not move focus or mutate digits/submit
        for (int i = 0; i <= WifiPairingView.FOCUS_KEY_CONFIRM; i++) {
            targets[i].performClick();
            TestSupport.assertEquals("click on disabled key " + i + " keeps focus on BACK",
                    WifiPairingView.FOCUS_BTN_BACK, view.getFocusedIndex());
        }
        TestSupport.assertEquals("digits unchanged after disabled clicks", "1 2 3  4 5 6",
                view.getDisplayedCodeText().toString());
        TestSupport.assertEquals("no extra submit calls from disabled confirm click", 1, submitCalls[0]);

        // Crown ticks stay strictly between USB and BACK
        view.moveFocus(-1);
        TestSupport.assertEquals("busy crown tick -1 moves to USB", WifiPairingView.FOCUS_BTN_USB, view.getFocusedIndex());
        view.moveFocus(-1);
        TestSupport.assertEquals("busy crown tick -1 clamps at USB", WifiPairingView.FOCUS_BTN_USB, view.getFocusedIndex());
        view.moveFocus(1);
        TestSupport.assertEquals("busy crown tick +1 moves to BACK", WifiPairingView.FOCUS_BTN_BACK, view.getFocusedIndex());
        view.moveFocus(1);
        TestSupport.assertEquals("busy crown tick +1 clamps at BACK", WifiPairingView.FOCUS_BTN_BACK, view.getFocusedIndex());

        // Transition to VERIFYING preserves lock & retained code
        view.setVerifying();
        TestSupport.assertTrue("still busy in VERIFYING", view.isBusy());
        TestSupport.assertTrue("busy indicator visible in VERIFYING", view.isBusyIndicatorVisibleForTest());
        TestSupport.assertEquals("focus stays on BACK in VERIFYING", WifiPairingView.FOCUS_BTN_BACK, view.getFocusedIndex());
        TestSupport.assertEquals("displayed code retained in VERIFYING", "1 2 3  4 5 6",
                view.getDisplayedCodeText().toString());

        // Exit busy via error restores keypad enabled visual style
        view.showValidationError(WifiPairingError.KEY_MISMATCH);
        TestSupport.assertTrue("busy indicator hidden after error", !view.isBusyIndicatorVisibleForTest());
        TestSupport.assertEquals("codeDisplay stroke restored to CARD_STROKE",
                WatchOverlayView.CARD_STROKE, codeBg.strokeColor);
        for (int i = 0; i <= WifiPairingView.FOCUS_KEY_CONFIRM; i++) {
            TestSupport.assertTrue("keypad target " + i + " re-enabled after error", targets[i].isEnabled());
            TestSupport.assertEquals("keypad target " + i + " primary text color restored",
                    WatchOverlayView.FG_PRIMARY, targets[i].getTextColor());
            TestSupport.assertEquals("keypad target " + i + " normal fill color restored",
                    WatchOverlayView.CARD_BG, initialDrawables[i].fillColor);
        }

        // Verify zero GradientDrawable allocations and zero DisplayMetrics lookups across busy transitions
        for (int i = 0; i < targets.length; i++) {
            TestSupport.assertTrue("target " + i + " reused GradientDrawable across busy lifecycle",
                    targets[i].getBackground() == initialDrawables[i]);
            TestSupport.assertEquals("target " + i + " zero setBackground calls across busy lifecycle",
                    initialBgCounts[i], targets[i].setBackgroundCount);
        }
        TestSupport.assertTrue("codeDisplay reused GradientDrawable across busy lifecycle",
                codeDisplay.getBackground() == codeBg);
        TestSupport.assertEquals("codeDisplay zero setBackground calls across busy lifecycle",
                initialCodeBgCount, codeDisplay.setBackgroundCount);
        TestSupport.assertEquals("zero DisplayMetrics lookups across busy lifecycle",
                dmCountBefore, ctx.getResources().getDisplayMetricsCount);
    }

    private static void testErrorRecoverySmartFocusAndBilingualRefresh() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        try {
            Context ctx = new Context();
            WifiPairingView view = new WifiPairingView(ctx);
            final List<String> submitted = new ArrayList<>();
            view.setListener(new WifiPairingView.Listener() {
                @Override
                public void onPairingCodeSubmitted(char[] codeDigits) {
                    submitted.add(new String(codeDigits));
                    view.setBusy(true);
                }

                @Override public void onSwitchToUsb() {}
                @Override public void onCancel() {}
            });

            // Scenario 1: single-digit typo -> KEY_MISMATCH -> focus DELETE -> bilingual refresh -> backspace & resubmit
            enterDigits(view, "123456");
            focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
            view.activateFocusedItem();
            view.setVerifying();

            view.showValidationError(WifiPairingError.KEY_MISMATCH);
            TestSupport.assertTrue("exited busy after KEY_MISMATCH", !view.isBusy());
            TestSupport.assertTrue("showingError true after KEY_MISMATCH", view.isShowingError());
            TestSupport.assertEquals("activeError is KEY_MISMATCH",
                    WifiPairingError.KEY_MISMATCH, view.getActiveErrorForTest());
            TestSupport.assertEquals("6 digits retained after KEY_MISMATCH", 6, view.getDigitCount());
            TestSupport.assertEquals("displayed code retained after KEY_MISMATCH", "1 2 3  4 5 6",
                    view.getDisplayedCodeText().toString());
            TestSupport.assertEquals("focus restored to DELETE on KEY_MISMATCH",
                    WifiPairingView.FOCUS_KEY_DELETE, view.getFocusedIndex());
            TestSupport.assertEquals("ZH KEY_MISMATCH message", "配对码不匹配，请重输",
                    view.getHintText().toString());

            // Bilingual refresh while error is showing
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
            view.refreshLanguage();
            TestSupport.assertTrue("still showingError after EN refresh", view.isShowingError());
            TestSupport.assertEquals("EN KEY_MISMATCH message after refresh", "Code mismatch, retry",
                    view.getHintText().toString());

            WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
            view.refreshLanguage();
            TestSupport.assertEquals("ZH KEY_MISMATCH message after refresh back", "配对码不匹配，请重输",
                    view.getHintText().toString());

            // One-press delete on focused DELETE key, fix last digit to 9, resubmit
            view.activateFocusedItem();
            TestSupport.assertEquals("5 digits left after backspace", 5, view.getDigitCount());
            TestSupport.assertEquals("display updated after backspace", "1 2 3  4 5 _",
                    view.getDisplayedCodeText().toString());
            TestSupport.assertTrue("error cleared on backspace", !view.isShowingError());
            TestSupport.assertTrue("activeError cleared on backspace", view.getActiveErrorForTest() == null);

            focusIndex(view, 8); // '9'
            view.activateFocusedItem();
            focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
            view.activateFocusedItem();
            TestSupport.assertEquals("resubmitted corrected code", "123459", submitted.get(1));

            // Scenario 2: TIMEOUT -> focus CONFIRM -> bilingual refresh -> one-press retry
            view.setVerifying();
            view.showValidationError(WifiPairingError.TIMEOUT);
            TestSupport.assertTrue("exited busy after TIMEOUT", !view.isBusy());
            TestSupport.assertEquals("activeError is TIMEOUT", WifiPairingError.TIMEOUT, view.getActiveErrorForTest());
            TestSupport.assertEquals("6 digits retained after TIMEOUT", 6, view.getDigitCount());
            TestSupport.assertEquals("focus restored to CONFIRM on TIMEOUT",
                    WifiPairingView.FOCUS_KEY_CONFIRM, view.getFocusedIndex());
            TestSupport.assertEquals("ZH TIMEOUT message", "连接超时，请检查电脑端",
                    view.getHintText().toString());

            WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
            view.refreshLanguage();
            TestSupport.assertEquals("EN TIMEOUT message after refresh", "Timed out, check PC",
                    view.getHintText().toString());

            // Immediate retry via focused CONFIRM key without retyping
            view.activateFocusedItem();
            TestSupport.assertEquals("one-press retry submits retained code", 3, submitted.size());
            TestSupport.assertEquals("retried code matches retained digits", "123459", submitted.get(2));

            // Verify INVALID_CODE -> DELETE and SERVICE_NOT_READY -> CONFIRM focus mapping
            view.showValidationError(WifiPairingError.INVALID_CODE);
            TestSupport.assertEquals("INVALID_CODE focuses DELETE",
                    WifiPairingView.FOCUS_KEY_DELETE, view.getFocusedIndex());

            view.showValidationError(WifiPairingError.SERVICE_NOT_READY);
            TestSupport.assertEquals("SERVICE_NOT_READY focuses CONFIRM",
                    WifiPairingView.FOCUS_KEY_CONFIRM, view.getFocusedIndex());
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }
}
