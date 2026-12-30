package com.nomi.watchmic;

import android.content.Context;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

/**
 * Unit tests for WifiPairingView numeric keypad entry, validation, rotary crown navigation,
 * stem activation, buffer zeroing, USB fallback, and cancel actions.
 */
public class WifiPairingViewTest {
    private static int passed = 0;

    private static void assertTrue(String name, boolean cond) {
        if (!cond) {
            throw new AssertionError("FAILED: " + name);
        }
        passed++;
    }

    private static void assertEquals(String name, Object expected, Object actual) {
        if (expected == null ? actual != null : !expected.equals(actual)) {
            throw new AssertionError(name + ": expected [" + expected + "], got [" + actual + "]");
        }
        passed++;
    }

    public static void main(String[] args) {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        testDigitEntryValidationAndSubmit();
        testDeleteAndBufferZeroing();
        testCrownNavigationUsbFallbackAndCancel();
        testTouchTargetHeights();
        testEnglishPairingLabelsAndRefresh();
        System.out.println("WifiPairingViewTest: all " + passed + " assertions passed.");
    }

    private static void testEnglishPairingLabelsAndRefresh() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
        try {
            Context ctx = new Context();
            WifiPairingView view = new WifiPairingView(ctx);
            assertEquals("EN default hint", "Enter 6-digit PC code", view.getHintText().toString());
            focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
            view.activateFocusedItem();
            assertTrue("EN validation error shown", view.isShowingError());
            assertEquals("EN validation message", "Enter 6-digit code", view.getHintText().toString());
            view.reset();
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
            view.refreshLanguage();
            assertEquals("ZH refreshed hint", "输入电脑端 6 位配对码", view.getHintText().toString());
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
        assertEquals("focused index reaches " + target, target, view.getFocusedIndex());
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

        assertEquals("initial displayed code", "_ _ _  _ _ _", view.getDisplayedCodeText().toString());
        assertEquals("initial digit count is 0", 0, view.getDigitCount());

        // Enter 4, 8, 2 (indices 3, 7, 1) and try confirming early (< 6 digits)
        focusIndex(view, 3); // '4'
        view.activateFocusedItem();
        focusIndex(view, 7); // '8'
        view.activateFocusedItem();
        focusIndex(view, 1); // '2'
        view.activateFocusedItem();
        assertEquals("3 digits entered", 3, view.getDigitCount());
        assertEquals("partial displayed code", "4 8 2  _ _ _", view.getDisplayedCodeText().toString());

        focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
        view.activateFocusedItem();
        assertEquals("submitting < 6 digits does not invoke callback", 0, submitted.size());
        assertTrue("inline validation error shown", view.isShowingError());
        assertEquals("validation message prompts 6 digits", "请输入 6 位配对码", view.getHintText().toString());

        // Enter remaining 9, 1, 5 (indices 8, 0, 4) -> error clears on digit entry
        focusIndex(view, 8); // '9'
        view.activateFocusedItem();
        assertTrue("error clears after typing next digit", !view.isShowingError());
        focusIndex(view, 0); // '1'
        view.activateFocusedItem();
        focusIndex(view, 4); // '5'
        view.activateFocusedItem();
        assertEquals("6 digits entered", 6, view.getDigitCount());
        assertEquals("full displayed code", "4 8 2  9 1 5", view.getDisplayedCodeText().toString());

        // Confirm submits "482915", zeroes internal digits and zeroes passed char[] after callback
        focusIndex(view, WifiPairingView.FOCUS_KEY_CONFIRM);
        view.activateFocusedItem();
        assertEquals("submitting 6 digits invokes callback once", 1, submitted.size());
        assertEquals("submitted code matches", "482915", submitted.get(0));
        assertEquals("digit buffer cleared after submit", 0, view.getDigitCount());
        assertEquals("display reset after submit", "_ _ _  _ _ _", view.getDisplayedCodeText().toString());
        assertTrue("captured char[] buffer is zeroed after callback", capturedRef[0] != null);
        for (char c : capturedRef[0]) {
            assertEquals("zeroed char", '\0', c);
        }
    }

    private static void testDeleteAndBufferZeroing() {
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);

        focusIndex(view, 0); // '1'
        view.activateFocusedItem();
        focusIndex(view, WifiPairingView.FOCUS_KEY_0); // '0'
        view.activateFocusedItem();
        assertEquals("2 digits entered", 2, view.getDigitCount());
        assertEquals("displayed 1 0", "1 0 _  _ _ _", view.getDisplayedCodeText().toString());

        focusIndex(view, WifiPairingView.FOCUS_KEY_DELETE);
        view.activateFocusedItem();
        assertEquals("1 digit left after delete", 1, view.getDigitCount());
        assertEquals("displayed 1", "1 _ _  _ _ _", view.getDisplayedCodeText().toString());

        view.reset();
        assertEquals("reset clears digits", 0, view.getDigitCount());
        assertEquals("reset restores focus to key 1", WifiPairingView.FOCUS_KEY_1, view.getFocusedIndex());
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
        assertEquals("clamps at 0", 0, view.getFocusedIndex());

        // Move to USB fallback button and activate
        focusIndex(view, WifiPairingView.FOCUS_BTN_USB);
        view.activateFocusedItem();
        assertEquals("USB fallback callback invoked", 1, usbCalls[0]);

        // Move to Back button, clamp at upper bound, and activate
        focusIndex(view, WifiPairingView.FOCUS_BTN_BACK);
        view.moveFocus(1);
        assertEquals("clamps at FOCUS_BTN_BACK", WifiPairingView.FOCUS_BTN_BACK, view.getFocusedIndex());
        view.activateFocusedItem();
        assertEquals("cancel callback invoked", 1, cancelCalls[0]);
    }

    private static void testTouchTargetHeights() {
        Context ctx = new Context();
        WifiPairingView view = new WifiPairingView(ctx);
        TextView[] targets = view.getFocusTargetsForTest();
        assertEquals("all 14 focus targets present", WifiPairingView.FOCUS_COUNT, targets.length);
        for (int i = 0; i < targets.length; i++) {
            assertTrue("target " + i + " non-null", targets[i] != null);
            assertTrue("target " + i + " minHeight >= 36dp", targets[i].getMinHeight() >= 36);
            assertTrue("target " + i + " minimumHeight >= 36dp", targets[i].getMinimumHeight() >= 36);
        }
    }
}
