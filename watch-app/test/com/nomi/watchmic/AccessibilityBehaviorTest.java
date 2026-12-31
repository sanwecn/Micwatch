package com.nomi.watchmic;

import android.content.Context;
import android.view.View;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.List;

/**
 * Unit tests for Wear OS accessibility closure:
 * - NomiFaceView performClick, AccessibilityDelegate summary & custom actions, state announcements
 * - WifiPairingView bilingual contentDescriptions, code progress semantics, crown focus sync
 * - ModePickerView crown focus sync
 * - RecoveryOverlayView decorative badge hiding, showError announcement, and crown focus sync
 */
public class AccessibilityBehaviorTest {
    public static void main(String[] args) {
        TestSupport.resetPassed();
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        testNomiFaceViewAccessibilityAndCustomActions();
        testWifiPairingViewAccessibilityAndCrownFocus();
        testModePickerViewCrownAccessibilityFocusSync();
        testRecoveryOverlayViewAccessibilityAndBadgeHiding();
        System.out.println("AccessibilityBehaviorTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static void testNomiFaceViewAccessibilityAndCustomActions() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        try {
            Context ctx = new Context();
            NomiFaceView view = new NomiFaceView(ctx);

            final int[] muteCalls = new int[]{0};
            final int[] backCalls = new int[]{0};
            view.setGestureListener(new NomiFaceView.GestureListener() {
                @Override
                public void onDoubleTapMute() { muteCalls[0]++; }

                @Override
                public void onLongPressBackToModes() { backCalls[0]++; }

                @Override
                public void onSurfaceWedged() {}
            });

            TestSupport.assertEquals("NomiFaceView important for accessibility",
                    View.IMPORTANT_FOR_ACCESSIBILITY_YES, view.getImportantForAccessibility());
            TestSupport.assertTrue("NomiFaceView is clickable", view.isClickable());
            TestSupport.assertTrue("NomiFaceView registers AccessibilityDelegate",
                    view.getAccessibilityDelegate() != null);

            view.setMode(Mode.WIFI);
            view.setConnected(true);
            TestSupport.assertEquals("connect triggers 1 announcement", 1, view.accessibilityAnnouncements.size());
            String connectAnn = view.accessibilityAnnouncements.get(0).toString();
            TestSupport.assertTrue("connect announcement includes mode", connectAnn.contains("Wi-Fi"));
            TestSupport.assertTrue("connect announcement includes connected state", connectAnn.contains("已连接"));

            view.setMuted(true);
            TestSupport.assertEquals("mute triggers 2nd announcement", 2, view.accessibilityAnnouncements.size());
            TestSupport.assertEquals("mute announcement text", "已静音",
                    view.accessibilityAnnouncements.get(1).toString());

            // Verify AccessibilityNodeInfo summary and custom actions
            AccessibilityNodeInfo info = new AccessibilityNodeInfo();
            view.getAccessibilityDelegate().onInitializeAccessibilityNodeInfo(view, info);
            String desc = info.getContentDescription().toString();
            TestSupport.assertTrue("node description contains mode", desc.contains("Wi-Fi"));
            TestSupport.assertTrue("node description contains connected", desc.contains("已连接"));
            TestSupport.assertTrue("node description contains muted", desc.contains("已静音"));
            TestSupport.assertTrue("node is clickable", info.isClickable());
            TestSupport.assertTrue("node is longClickable", info.isLongClickable());

            List<AccessibilityNodeInfo.AccessibilityAction> actions = info.getActionList();
            TestSupport.assertEquals("node exposes 2 custom actions", 2, actions.size());
            TestSupport.assertEquals("action 0 is toggle mute",
                    NomiFaceView.ACTION_ID_TOGGLE_MUTE, actions.get(0).getId());
            TestSupport.assertEquals("action 0 label reflects muted state", "取消静音",
                    actions.get(0).getLabel().toString());
            TestSupport.assertEquals("action 1 is back to modes",
                    NomiFaceView.ACTION_ID_BACK_TO_MODES, actions.get(1).getId());
            TestSupport.assertEquals("action 1 label is back to modes", "返回模式选择",
                    actions.get(1).getLabel().toString());

            // Trigger custom actions & performClick
            TestSupport.assertTrue("performClick returns true", view.performClick());
            TestSupport.assertEquals("performClick invokes onDoubleTapMute", 1, muteCalls[0]);

            TestSupport.assertTrue("custom toggle mute action handled",
                    view.getAccessibilityDelegate().performAccessibilityAction(
                            view, NomiFaceView.ACTION_ID_TOGGLE_MUTE, null));
            TestSupport.assertEquals("custom mute action invokes onDoubleTapMute", 2, muteCalls[0]);

            TestSupport.assertTrue("custom back action handled",
                    view.getAccessibilityDelegate().performAccessibilityAction(
                            view, NomiFaceView.ACTION_ID_BACK_TO_MODES, null));
            TestSupport.assertEquals("custom back action invokes onLongPressBackToModes", 1, backCalls[0]);

            // English mode check
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
            AccessibilityNodeInfo infoEn = new AccessibilityNodeInfo();
            view.getAccessibilityDelegate().onInitializeAccessibilityNodeInfo(view, infoEn);
            String descEn = infoEn.getContentDescription().toString();
            TestSupport.assertTrue("EN description includes Connected", descEn.contains("Connected"));
            TestSupport.assertTrue("EN description includes Muted", descEn.contains("Muted"));
            TestSupport.assertEquals("EN action 0 label", "Unmute",
                    infoEn.getActionList().get(0).getLabel().toString());
            TestSupport.assertEquals("EN action 1 label", "Back to Modes",
                    infoEn.getActionList().get(1).getLabel().toString());
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }

    private static void testWifiPairingViewAccessibilityAndCrownFocus() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        try {
            Context ctx = new Context();
            WifiPairingView view = new WifiPairingView(ctx);
            TextView[] targets = view.getFocusTargetsForTest();

            TestSupport.assertEquals("ZH delete key contentDescription", "删除",
                    targets[WifiPairingView.FOCUS_KEY_DELETE].getContentDescription().toString());
            TestSupport.assertEquals("ZH confirm key contentDescription", "确认",
                    targets[WifiPairingView.FOCUS_KEY_CONFIRM].getContentDescription().toString());

            // Switch to English and refreshLanguage
            WatchStrings.setActiveLangForTest(WatchStrings.Lang.EN);
            view.refreshLanguage();
            TestSupport.assertEquals("EN delete key contentDescription", "Delete",
                    targets[WifiPairingView.FOCUS_KEY_DELETE].getContentDescription().toString());
            TestSupport.assertEquals("EN confirm key contentDescription", "Confirm",
                    targets[WifiPairingView.FOCUS_KEY_CONFIRM].getContentDescription().toString());

            // Crown moveFocus syncs system focus & accessibility focus event
            int prevFocusCount = targets[1].requestFocusCount;
            view.moveFocus(1);
            TestSupport.assertEquals("moveFocus moves to index 1", 1, view.getFocusedIndex());
            TestSupport.assertEquals("target requests focus on moveFocus", prevFocusCount + 1,
                    targets[1].requestFocusCount);
            TestSupport.assertEquals("target dispatches TYPE_VIEW_FOCUSED",
                    AccessibilityEvent.TYPE_VIEW_FOCUSED, targets[1].lastAccessibilityEventType);

            // Validation error announces via accessibility
            int prevAnn = view.accessibilityAnnouncements.size();
            view.showValidationError("Enter 6-digit code");
            TestSupport.assertEquals("validation error announces once", prevAnn + 1,
                    view.accessibilityAnnouncements.size());
            TestSupport.assertEquals("validation error announcement text", "Enter 6-digit code",
                    view.accessibilityAnnouncements.get(prevAnn).toString());
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }

    private static void testModePickerViewCrownAccessibilityFocusSync() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        try {
            Context ctx = new Context();
            ModePickerView view = new ModePickerView(ctx);
            ScrollView scroll = (ScrollView) view.getChildAt(0);
            LinearLayout container = (LinearLayout) scroll.getChildAt(0);
            // Default focus is index 2 (WIFI card). Moving -1 focuses index 1 (USB card at container child 1).
            View usbCard = container.getChildAt(1);
            view.moveFocus(-1);
            TestSupport.assertEquals("USB card requests focus", 1, usbCard.requestFocusCount);
            TestSupport.assertEquals("USB card dispatches TYPE_VIEW_FOCUSED",
                    AccessibilityEvent.TYPE_VIEW_FOCUSED, usbCard.lastAccessibilityEventType);

            // Moving -1 again focuses index 0 (skinChipView inside headerRow)
            LinearLayout headerRow = (LinearLayout) container.getChildAt(0);
            View skinChip = headerRow.getChildAt(1);
            view.moveFocus(-1);
            TestSupport.assertEquals("skinChip requests focus", 1, skinChip.requestFocusCount);
            TestSupport.assertEquals("skinChip dispatches TYPE_VIEW_FOCUSED",
                    AccessibilityEvent.TYPE_VIEW_FOCUSED, skinChip.lastAccessibilityEventType);
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }

    private static void testRecoveryOverlayViewAccessibilityAndBadgeHiding() {
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        try {
            Context ctx = new Context();
            RecoveryOverlayView view = new RecoveryOverlayView(ctx);
            ScrollView scroll = (ScrollView) view.getChildAt(0);
            LinearLayout container = (LinearLayout) scroll.getChildAt(0);

            // Child 0 is decorative "!" badge
            TextView badge = (TextView) container.getChildAt(0);
            TestSupport.assertEquals("badge text is !", "!", badge.getText().toString());
            TestSupport.assertEquals("decorative badge hidden from accessibility",
                    View.IMPORTANT_FOR_ACCESSIBILITY_NO, badge.getImportantForAccessibility());

            // Children: 0=badge, 1=title, 2=message, 3=spacer, 4=primaryButton, 5=backButton
            View primaryBtn = container.getChildAt(4);
            View backBtn = container.getChildAt(5);

            view.showError(BridgeError.AUDIO_INIT_FAILED, true);
            TestSupport.assertEquals("showError announces once", 1, view.accessibilityAnnouncements.size());
            String errAnn = view.accessibilityAnnouncements.get(0).toString();
            TestSupport.assertTrue("error announcement contains title",
                    errAnn.contains(BridgeError.AUDIO_INIT_FAILED.getTitle()));
            TestSupport.assertTrue("error announcement contains message",
                    errAnn.contains(BridgeError.AUDIO_INIT_FAILED.getMessage()));
            TestSupport.assertEquals("recoverable showError syncs focus to primaryButton",
                    1, primaryBtn.requestFocusCount);
            TestSupport.assertEquals("primaryButton dispatches TYPE_VIEW_FOCUSED",
                    AccessibilityEvent.TYPE_VIEW_FOCUSED, primaryBtn.lastAccessibilityEventType);

            // Crown moveFocus moves to backButton and syncs accessibility focus
            view.moveFocus(1);
            TestSupport.assertEquals("moveFocus syncs focus to backButton",
                    1, backBtn.requestFocusCount);
            TestSupport.assertEquals("backButton dispatches TYPE_VIEW_FOCUSED",
                    AccessibilityEvent.TYPE_VIEW_FOCUSED, backBtn.lastAccessibilityEventType);
        } finally {
            WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
        }
    }
}
