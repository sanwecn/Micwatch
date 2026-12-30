package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

/**
 * Unit tests for ModePickerView compact touch-friendly skin switcher chip,
 * keep-screen-on toggle, Skin.label display, unified crown focus traversal (index 0..5),
 * setFocusedMode(Mode), and activateFocusedItem().
 */
public class ModePickerViewTest {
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
        testSkinChipDimensionsAndLabel();
        testCrownFocusTraversalAndActivation();
        testSetFocusedModeAndKeepScreenOnToggle();
        testTouchClickOnChipFocusesAndToggles();
        testWifiUnpairFocusAndCallback();
        testKeepScreenOnDimensionsUsbLabelAndSetFocusedIndex();
        testLanguageToggleChipAndImmediateRefresh();
        System.out.println("ModePickerViewTest: all " + passed + " assertions passed.");
    }

    private static LinearLayout getContentContainer(ModePickerView view) {
        ScrollView scroll = (ScrollView) view.getChildAt(0);
        return (LinearLayout) scroll.getChildAt(0);
    }

    private static TextView findSkinChip(ModePickerView view) {
        LinearLayout headerRow = (LinearLayout) getContentContainer(view).getChildAt(0);
        return (TextView) headerRow.getChildAt(1);
    }

    private static TextView findKeepScreenOnChip(ModePickerView view) {
        // Children of contentContainer: 0=headerRow, 1..4=cards, 5=keepScreenOnView, 6=gestureFooter
        return (TextView) getContentContainer(view).getChildAt(5);
    }

    private static void testSkinChipDimensionsAndLabel() {
        Context ctx = new Context(); // DisplayMetrics.density = 2.0f -> 36dp = 72px
        ModePickerView view = new ModePickerView(ctx);
        TextView chip = findSkinChip(view);

        assertTrue("skinChipView minHeight is compact touch-friendly (36-40dp => 72-80px at 2.0x)",
                chip.getMinHeight() >= 72 && chip.getMinHeight() <= 80);
        assertTrue("skinChipView minWidth >= 40dp (80px at 2.0x)", chip.getMinWidth() >= 80);
        assertTrue("skinChipView uses dp-scaled horizontal padding (>= 20px at 2.0x)",
                chip.getPaddingLeft() >= 20 && chip.getPaddingRight() >= 20);
        assertEquals("default NOMI chip label uses swap arrow + Skin.NOMI.label",
                "⇄ " + Skin.NOMI.label, chip.getText().toString());

        view.setSkin(Skin.BLOUB_CLOUD);
        assertEquals("Bloub Cloud chip label uses swap arrow + Skin.BLOUB_CLOUD.label",
                "⇄ " + Skin.BLOUB_CLOUD.label, chip.getText().toString());

        // Verify Mode.WIFI card subtitle uses accurate echo interlock copy
        LinearLayout wifiCard = (LinearLayout) getContentContainer(view).getChildAt(2);
        TextView wifiSubtitle = (TextView) wifiCard.getChildAt(1);
        assertEquals("Mode.WIFI card subtitle uses echo interlock copy",
                "双向听+说 · 防回声互锁", wifiSubtitle.getText().toString());
    }

    private static void testCrownFocusTraversalAndActivation() {
        Context ctx = new Context();
        ModePickerView view = new ModePickerView(ctx);
        view.setSkin(Skin.BLOUB_CLOUD);
        TextView chip = findSkinChip(view);

        final List<Mode> selectedModes = new ArrayList<>();
        final List<Skin> changedSkins = new ArrayList<>();
        final List<Boolean> keepScreenOnEvents = new ArrayList<>();
        view.setOnModeSelectedListener(selectedModes::add);
        view.setOnSkinChangedListener(changedSkins::add);
        view.setOnKeepScreenOnChangedListener(keepScreenOnEvents::add);

        // Default focus is index 2 (Mode.WIFI)
        assertEquals("default focus index is 2", 2, view.getFocusedIndex());
        assertEquals("default focused mode is WIFI", Mode.WIFI, view.getFocusedMode());

        // Rotate crown up to USB (1) then skin chip (0)
        view.moveFocus(-1);
        assertEquals("focus index 1 is USB", 1, view.getFocusedIndex());
        assertEquals("focused mode at index 1 is USB", Mode.USB, view.getFocusedMode());

        view.moveFocus(-1);
        assertEquals("focus index 0 is skinChipView", 0, view.getFocusedIndex());
        assertEquals("focused mode at index 0 is null", null, view.getFocusedMode());

        // Clamps at 0
        view.moveFocus(-1);
        assertEquals("focus clamps at 0", 0, view.getFocusedIndex());

        // Skin chip shows bright white focus border when focused
        GradientDrawable chipBg = (GradientDrawable) chip.getBackground();
        assertEquals("focused chip has 3px stroke at 2.0x density", 3, chipBg.strokeWidth);
        assertEquals("focused chip has white focus border", Color.rgb(234, 244, 255), chipBg.strokeColor);

        // Side button activates focused skin chip -> toggles skin, does not enter mode
        view.activateFocusedItem();
        assertEquals("activate at index 0 toggles skin once", 1, changedSkins.size());
        assertEquals("toggled from BLOUB_CLOUD to NOMI", Skin.NOMI, changedSkins.get(0));
        assertEquals("chip label updates to NOMI", "⇄ " + Skin.NOMI.label, chip.getText().toString());
        assertEquals("activate at index 0 does not select mode", 0, selectedModes.size());

        // Traverse down through all 4 mode cards (1..4) and keep-screen-on toggle (5), clamp at 5
        view.moveFocus(1);
        assertEquals("index 1 is USB", Mode.USB, view.getFocusedMode());
        view.moveFocus(1);
        assertEquals("index 2 is WIFI", Mode.WIFI, view.getFocusedMode());
        view.moveFocus(1);
        assertEquals("index 3 is WIFI_MIC", Mode.WIFI_MIC, view.getFocusedMode());
        view.moveFocus(1);
        assertEquals("index 4 is BLUETOOTH", Mode.BLUETOOTH, view.getFocusedMode());

        // Side button activates focused mode card -> selects BLUETOOTH
        view.activateFocusedItem();
        assertEquals("activate at index 4 selects 1 mode", 1, selectedModes.size());
        assertEquals("selected mode is BLUETOOTH", Mode.BLUETOOTH, selectedModes.get(0));
        assertEquals("activate at index 4 does not toggle skin", 1, changedSkins.size());

        // Move to index 5 (keep-screen-on toggle), then to index 7 (language chip, skipping unpaired unpair slot 6), and clamp at 7
        view.moveFocus(1);
        assertEquals("index 5 is keepScreenOnView", ModePickerView.FOCUS_KEEP_SCREEN_ON, view.getFocusedIndex());
        assertEquals("focused mode at index 5 is null", null, view.getFocusedMode());

        // Side button activates keep-screen-on toggle -> toggles to true
        view.activateFocusedItem();
        assertEquals("activate at index 5 fires keepScreenOn listener", 1, keepScreenOnEvents.size());
        assertEquals("keepScreenOn toggled to true", Boolean.TRUE, keepScreenOnEvents.get(0));
        assertTrue("isKeepScreenOn returns true", view.isKeepScreenOn());

        view.moveFocus(1);
        assertEquals("unpaired focus skips 6 and lands on FOCUS_LANGUAGE (7)",
                ModePickerView.FOCUS_LANGUAGE, view.getFocusedIndex());
        view.moveFocus(1);
        assertEquals("focus clamps at FOCUS_LANGUAGE (7)",
                ModePickerView.FOCUS_LANGUAGE, view.getFocusedIndex());
    }

    private static void testSetFocusedModeAndKeepScreenOnToggle() {
        Context ctx = new Context();
        ModePickerView view = new ModePickerView(ctx);
        TextView keepChip = findKeepScreenOnChip(view);

        assertEquals("default keep-screen-on text", "常亮: 关", keepChip.getText().toString());
        view.setKeepScreenOn(true);
        assertEquals("enabled keep-screen-on text", "常亮: 开", keepChip.getText().toString());

        view.setFocusedMode(Mode.USB);
        assertEquals("setFocusedMode(USB) sets index 1", 1, view.getFocusedIndex());
        assertEquals("getFocusedMode returns USB", Mode.USB, view.getFocusedMode());

        view.setFocusedMode(Mode.BLUETOOTH);
        assertEquals("setFocusedMode(BLUETOOTH) sets index 4", 4, view.getFocusedIndex());
        assertEquals("getFocusedMode returns BLUETOOTH", Mode.BLUETOOTH, view.getFocusedMode());

        view.setFocusedMode(Mode.NONE); // ignored
        assertEquals("setFocusedMode(NONE) preserves focus", 4, view.getFocusedIndex());
    }

    private static void testTouchClickOnChipFocusesAndToggles() {
        Context ctx = new Context();
        ModePickerView view = new ModePickerView(ctx);
        TextView chip = findSkinChip(view);
        final List<Skin> changedSkins = new ArrayList<>();
        view.setOnSkinChangedListener(changedSkins::add);

        assertEquals("starts focused on index 2", 2, view.getFocusedIndex());
        assertTrue("chip click handled", chip.performClick());
        assertEquals("chip click moves focus to index 0", 0, view.getFocusedIndex());
        assertEquals("chip click toggles skin to BLOUB_CLOUD", Skin.BLOUB_CLOUD, changedSkins.get(0));
        assertEquals("chip text reflects BLOUB_CLOUD", "⇄ " + Skin.BLOUB_CLOUD.label, chip.getText().toString());
    }

    private static void testWifiUnpairFocusAndCallback() {
        final long[] fakeNowMs = new long[]{1000L};
        Context ctx = new Context(); // density = 2.0f -> 38dp = 76px
        ModePickerView view = new ModePickerView(ctx) {
            @Override
            long clockNowMs() {
                return fakeNowMs[0];
            }
        };
        final int[] unpairCalls = new int[]{0};
        view.setOnWifiUnpairListener(() -> unpairCalls[0]++);

        // wifiUnpairView sits at index 6, langChipView at index 7, gestureFooter at index 8
        TextView unpairView = (TextView) getContentContainer(view).getChildAt(6);
        TextView gestureFooter = (TextView) getContentContainer(view).getChildAt(8);
        assertEquals("unpaired status label", "Wi-Fi 未配对 · 插 USB 自动配对", unpairView.getText().toString());
        assertTrue("gestureFooter sits below wifiUnpairView and langChipView",
                gestureFooter.getText().toString().contains("表冠"));
        assertTrue("wifiUnpairView minHeight >= 38dp (76px at 2.0x)", unpairView.getMinHeight() >= 76);
        assertEquals("wifiUnpairView enables END ellipsize", TextUtils.TruncateAt.END, unpairView.getEllipsize());
        assertTrue("WIFI card shows 需配对 badge when unpaired", view.isWifiPairBadgeVisible(Mode.WIFI));
        assertTrue("WIFI_MIC card shows 需配对 badge when unpaired", view.isWifiPairBadgeVisible(Mode.WIFI_MIC));

        // When unpaired, crown focus MUST NOT reach FOCUS_WIFI_UNPAIR (skips directly to FOCUS_LANGUAGE)
        view.setFocusedMode(Mode.BLUETOOTH);
        view.moveFocus(1); // index 5: keepScreenOn
        view.moveFocus(1); // must skip index 6 and land on index 7 (FOCUS_LANGUAGE)
        assertEquals("unpaired crown focus skips FOCUS_WIFI_UNPAIR",
                ModePickerView.FOCUS_LANGUAGE, view.getFocusedIndex());
        view.moveFocus(-1); // back to index 5: keepScreenOn
        assertEquals("moving up from FOCUS_LANGUAGE skips FOCUS_WIFI_UNPAIR to keepScreenOn",
                ModePickerView.FOCUS_KEEP_SCREEN_ON, view.getFocusedIndex());

        // Activating while on keepScreenOn does not fire unpair callback
        view.activateFocusedItem();
        assertEquals("unpaired activation does not invoke unpair", 0, unpairCalls[0]);

        // Set paired -> label shows short key fingerprint, hides 需配对 badges, and focus can reach FOCUS_WIFI_UNPAIR
        view.setWifiPaired(true, "630DCD29");
        assertTrue("WIFI card hides 需配对 badge when paired", !view.isWifiPairBadgeVisible(Mode.WIFI));
        assertTrue("WIFI_MIC card hides 需配对 badge when paired", !view.isWifiPairBadgeVisible(Mode.WIFI_MIC));
        assertEquals("paired status label includes keyId", "Wi-Fi 密钥 630DCD29 · 取消配对",
                unpairView.getText().toString());
        view.moveFocus(1); // index 6: wifiUnpair
        assertEquals("focus reaches FOCUS_WIFI_UNPAIR when paired",
                ModePickerView.FOCUS_WIFI_UNPAIR, view.getFocusedIndex());

        // First activation arms inline for 4s without invoking unpair callback
        view.activateFocusedItem();
        assertEquals("first activation arms without invoking unpair", 0, unpairCalls[0]);
        assertTrue("unpair pill is armed after first activation", view.isWifiUnpairArmed());
        assertTrue("armed label asks for second confirmation with countdown",
                unpairView.getText().toString().contains("再次点击确认取消")
                        && unpairView.getText().toString().contains("4s"));

        // Moving focus away disarms safely
        view.moveFocus(-1);
        assertTrue("moving focus away disarms unpair", !view.isWifiUnpairArmed());
        assertEquals("normal label restored after disarm", "Wi-Fi 密钥 630DCD29 · 取消配对",
                unpairView.getText().toString());

        // Arm again, let 4s expire -> must not invoke unpair on next tap (re-arms instead)
        view.moveFocus(1);
        view.activateFocusedItem();
        assertTrue("re-armed at t=1000ms", view.isWifiUnpairArmed());
        fakeNowMs[0] = 5000L; // 4000ms elapsed -> expired
        assertTrue("armed state expires after 4000ms", !view.isWifiUnpairArmed());
        view.activateFocusedItem();
        assertEquals("expired click re-arms instead of unpairing", 0, unpairCalls[0]);
        assertTrue("armed again at t=5000ms", view.isWifiUnpairArmed());

        // Second activation within 4s confirms unpair
        fakeNowMs[0] = 7500L;
        view.activateFocusedItem();
        assertEquals("second activation within 4s invokes unpair once", 1, unpairCalls[0]);
        assertTrue("disarmed after confirming unpair", !view.isWifiUnpairArmed());

        // Becoming unpaired while focused clamps focus back to FOCUS_KEEP_SCREEN_ON
        view.setWifiPaired(false, "");
        assertEquals("unpairing clamps focus away from FOCUS_WIFI_UNPAIR",
                ModePickerView.FOCUS_KEEP_SCREEN_ON, view.getFocusedIndex());
    }

    private static void testKeepScreenOnDimensionsUsbLabelAndSetFocusedIndex() {
        Context ctx = new Context(); // DisplayMetrics.density = 2.0f -> 36dp = 72px, 6dp = 12px
        ModePickerView view = new ModePickerView(ctx);
        TextView keepChip = findKeepScreenOnChip(view);

        assertTrue("keepScreenOnView minHeight >= 36dp (72px at 2.0x)", keepChip.getMinHeight() >= 72);
        assertTrue("keepScreenOnView vertical padding >= 6dp (12px at 2.0x)",
                keepChip.getPaddingTop() >= 12 && keepChip.getPaddingBottom() >= 12);
        assertEquals("keepScreenOnView uses END ellipsize",
                TextUtils.TruncateAt.END, keepChip.getEllipsize());

        // Off + unplugged -> "常亮: 关" with FG_SUB
        assertEquals("off & unplugged label", "常亮: 关", keepChip.getText().toString());
        assertEquals("off & unplugged color is FG_SUB", 0xFF8A98A8, keepChip.getTextColor());

        // Off + USB docked -> "常亮: 关 · USB 常亮" with FG_PRIMARY
        view.setUsbDocked(true);
        assertTrue("isUsbDocked returns true", view.isUsbDocked());
        assertEquals("off & USB docked label", "常亮: 关 · USB 常亮", keepChip.getText().toString());
        assertEquals("off & USB docked color is FG_PRIMARY", 0xFFEAF4FF, keepChip.getTextColor());

        // On + USB docked -> "常亮: 开" with Color.WHITE
        view.setKeepScreenOn(true);
        assertEquals("on & USB docked label", "常亮: 开", keepChip.getText().toString());
        assertEquals("on & USB docked color is WHITE", Color.WHITE, keepChip.getTextColor());

        // Off + USB unplugged again -> reverts to "常亮: 关" with FG_SUB
        view.setKeepScreenOn(false);
        view.setUsbDocked(false);
        assertTrue("isUsbDocked returns false", !view.isUsbDocked());
        assertEquals("reverted off & unplugged label", "常亮: 关", keepChip.getText().toString());
        assertEquals("reverted off & unplugged color is FG_SUB", 0xFF8A98A8, keepChip.getTextColor());

        // setFocusedIndex restores FOCUS_KEEP_SCREEN_ON and clamps out-of-range indices
        view.setFocusedIndex(ModePickerView.FOCUS_KEEP_SCREEN_ON);
        assertEquals("setFocusedIndex restores FOCUS_KEEP_SCREEN_ON",
                ModePickerView.FOCUS_KEEP_SCREEN_ON, view.getFocusedIndex());
        GradientDrawable focusedBg = (GradientDrawable) keepChip.getBackground();
        assertEquals("focused keepScreenOnView has white focus border",
                Color.rgb(234, 244, 255), focusedBg.strokeColor);

        view.setFocusedIndex(-3);
        assertEquals("setFocusedIndex clamps negative index to FOCUS_SKIN",
                ModePickerView.FOCUS_SKIN, view.getFocusedIndex());

        view.setFocusedIndex(99);
        assertEquals("setFocusedIndex clamps high index to FOCUS_LANGUAGE",
                ModePickerView.FOCUS_LANGUAGE, view.getFocusedIndex());

        view.setOnWifiUnpairListener(() -> {});
        view.setFocusedIndex(ModePickerView.FOCUS_WIFI_UNPAIR);
        assertEquals("setFocusedIndex clamps to FOCUS_KEEP_SCREEN_ON when unpaired even with listener set",
                ModePickerView.FOCUS_KEEP_SCREEN_ON, view.getFocusedIndex());

        view.setWifiPaired(true, "a1b2c3d4");
        view.setFocusedIndex(ModePickerView.FOCUS_WIFI_UNPAIR);
        assertEquals("setFocusedIndex reaches FOCUS_WIFI_UNPAIR when paired and listener set",
                ModePickerView.FOCUS_WIFI_UNPAIR, view.getFocusedIndex());
    }

    private static void testLanguageToggleChipAndImmediateRefresh() {
        WatchStrings.setLanguagePref(WatchStrings.LangPref.EN);
        Context ctx = new Context();
        ModePickerView view = new ModePickerView(ctx);
        view.setLanguagePref(WatchStrings.LangPref.EN);
        final List<WatchStrings.LangPref> events = new ArrayList<>();
        view.setOnLanguageChangedListener(events::add);

        LinearLayout container = getContentContainer(view);
        LinearLayout headerRow = (LinearLayout) container.getChildAt(0);
        TextView titleView = (TextView) headerRow.getChildAt(0);
        TextView langChip = (TextView) container.getChildAt(7);
        TextView keepChip = findKeepScreenOnChip(view);

        assertEquals("EN title", "Audio Mode", titleView.getText().toString());
        assertEquals("EN keepScreenOn", "Screen On: Off", keepChip.getText().toString());
        assertEquals("EN langChip label", "Lang: English", langChip.getText().toString());
        assertTrue("langChip minHeight >= 36dp (72px at 2.0x)", langChip.getMinHeight() >= 72);

        // Click langChip -> cycles EN -> ZH and immediately refreshes all ModePickerView labels
        assertTrue("langChip click handled", langChip.performClick());
        assertEquals("langChip click focuses FOCUS_LANGUAGE", ModePickerView.FOCUS_LANGUAGE, view.getFocusedIndex());
        assertEquals("1 language change event", 1, events.size());
        assertEquals("cycled to ZH", WatchStrings.LangPref.ZH, events.get(0));
        assertEquals("ZH title refreshed immediately", "音频模式", titleView.getText().toString());
        assertEquals("ZH keepScreenOn refreshed immediately", "常亮: 关", keepChip.getText().toString());
        assertEquals("ZH langChip label", "语言: 中文", langChip.getText().toString());

        // Crown activate cycles ZH -> AUTO -> EN
        view.activateFocusedItem();
        assertEquals("cycled to AUTO", WatchStrings.LangPref.AUTO, events.get(1));
        view.activateFocusedItem();
        assertEquals("cycled back to EN", WatchStrings.LangPref.EN, events.get(2));
        assertEquals("EN title restored", "Audio Mode", titleView.getText().toString());

        WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
    }
}
