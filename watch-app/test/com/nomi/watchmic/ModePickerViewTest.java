package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.view.View;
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
    public static void main(String[] args) {
        TestSupport.resetPassed();
        WatchStrings.setActiveLangForTest(WatchStrings.Lang.ZH);
        testSkinChipDimensionsAndLabel();
        testCrownFocusTraversalAndActivation();
        testSetFocusedModeAndKeepScreenOnToggle();
        testTouchClickOnChipFocusesAndToggles();
        testWifiUnpairFocusAndCallback();
        testKeepScreenOnDimensionsUsbLabelAndSetFocusedIndex();
        testLanguageToggleChipAndImmediateRefresh();
        testDrawableReuseTextGuardAndScrollCoalescing();
        testRecoveryOverlayFocusNoOpAndDrawableReuse();
        System.out.println("ModePickerViewTest: all " + TestSupport.passedCount() + " assertions passed.");
    }

    private static LinearLayout getContentContainer(ModePickerView view) {
        ScrollView scroll = (ScrollView) view.getChildAt(0);
        return (LinearLayout) scroll.getChildAt(0);
    }

    private static TextView findSkinChip(ModePickerView view) {
        LinearLayout headerRow = (LinearLayout) getContentContainer(view).getChildAt(0);
        return (TextView) headerRow.getChildAt(1);
    }

    private static TextView findTitleView(ModePickerView view) {
        LinearLayout headerRow = (LinearLayout) getContentContainer(view).getChildAt(0);
        return (TextView) headerRow.getChildAt(0);
    }

    private static TextView findModesSectionHeader(ModePickerView view) {
        // Children: 0=headerRow, 1=modesSection, 2..5=cards, 6=divider, 7=settingsSection,
        // 8=keepScreenOnView, 9=wifiUnpairView, 10=langChipView, 11=gestureFooter
        return (TextView) getContentContainer(view).getChildAt(1);
    }

    private static LinearLayout findModeCard(ModePickerView view, int cardIdx) {
        return (LinearLayout) getContentContainer(view).getChildAt(2 + cardIdx);
    }

    private static TextView findSettingsSectionHeader(ModePickerView view) {
        return (TextView) getContentContainer(view).getChildAt(7);
    }

    private static TextView findKeepScreenOnChip(ModePickerView view) {
        return (TextView) getContentContainer(view).getChildAt(8);
    }

    private static TextView findWifiChip(ModePickerView view) {
        return (TextView) getContentContainer(view).getChildAt(9);
    }

    private static TextView findLangChip(ModePickerView view) {
        return (TextView) getContentContainer(view).getChildAt(10);
    }

    private static TextView findGestureFooter(ModePickerView view) {
        return (TextView) getContentContainer(view).getChildAt(11);
    }

    private static void testSkinChipDimensionsAndLabel() {
        Context ctx = new Context(); // DisplayMetrics.density = 2.0f -> 36dp = 72px
        ModePickerView view = new ModePickerView(ctx);
        TextView chip = findSkinChip(view);

        TestSupport.assertTrue("skinChipView minHeight is compact touch-friendly (36-40dp => 72-80px at 2.0x)",
                chip.getMinHeight() >= 72 && chip.getMinHeight() <= 80);
        TestSupport.assertTrue("skinChipView minWidth >= 40dp (80px at 2.0x)", chip.getMinWidth() >= 80);
        TestSupport.assertTrue("skinChipView uses dp-scaled horizontal padding (>= 20px at 2.0x)",
                chip.getPaddingLeft() >= 20 && chip.getPaddingRight() >= 20);
        TestSupport.assertEquals("default NOMI chip label uses swap arrow + Skin.NOMI.label",
                "⇄ " + Skin.NOMI.label, chip.getText().toString());

        view.setSkin(Skin.BLOUB_CLOUD);
        TestSupport.assertEquals("Bloub Cloud chip label uses swap arrow + Skin.BLOUB_CLOUD.label",
                "⇄ " + Skin.BLOUB_CLOUD.label, chip.getText().toString());

        // Verify header title stays single-line with END ellipsize and section headers separate Modes from Settings
        TextView titleView = findTitleView(view);
        TestSupport.assertTrue("titleView is single-line", titleView.isSingleLine());
        TestSupport.assertEquals("titleView uses END ellipsize", TextUtils.TruncateAt.END, titleView.getEllipsize());
        TestSupport.assertEquals("ZH modes section header", "模式", findModesSectionHeader(view).getText().toString());
        TestSupport.assertEquals("ZH settings section header", "设置", findSettingsSectionHeader(view).getText().toString());

        // Verify gestureFooter wraps up to 2 lines with END ellipsize
        TextView gestureFooter = findGestureFooter(view);
        TestSupport.assertTrue("gestureFooter allows multi-line wrapping", !gestureFooter.isSingleLine());
        TestSupport.assertEquals("gestureFooter maxLines is 2", 2, gestureFooter.getMaxLines());
        TestSupport.assertEquals("gestureFooter uses END ellipsize", TextUtils.TruncateAt.END, gestureFooter.getEllipsize());

        // Verify Mode.WIFI card subtitle uses plain no-echo copy
        LinearLayout wifiCard = findModeCard(view, 1);
        TextView wifiSubtitle = (TextView) wifiCard.getChildAt(1);
        TestSupport.assertEquals("Mode.WIFI card subtitle uses plain no-echo copy",
                "双向听+说 · 防回声", wifiSubtitle.getText().toString());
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
        TestSupport.assertEquals("default focus index is 2", 2, view.getFocusedIndex());
        TestSupport.assertEquals("default focused mode is WIFI", Mode.WIFI, view.getFocusedMode());

        // Rotate crown up to USB (1) then skin chip (0)
        view.moveFocus(-1);
        TestSupport.assertEquals("focus index 1 is USB", 1, view.getFocusedIndex());
        TestSupport.assertEquals("focused mode at index 1 is USB", Mode.USB, view.getFocusedMode());

        view.moveFocus(-1);
        TestSupport.assertEquals("focus index 0 is skinChipView", 0, view.getFocusedIndex());
        TestSupport.assertEquals("focused mode at index 0 is null", null, view.getFocusedMode());

        // Clamps at 0
        view.moveFocus(-1);
        TestSupport.assertEquals("focus clamps at 0", 0, view.getFocusedIndex());

        // Skin chip shows bright white focus border when focused
        GradientDrawable chipBg = (GradientDrawable) chip.getBackground();
        TestSupport.assertEquals("focused chip has 3px stroke at 2.0x density", 3, chipBg.strokeWidth);
        TestSupport.assertEquals("focused chip has white focus border", Color.rgb(234, 244, 255), chipBg.strokeColor);

        // Side button activates focused skin chip -> toggles skin, does not enter mode
        view.activateFocusedItem();
        TestSupport.assertEquals("activate at index 0 toggles skin once", 1, changedSkins.size());
        TestSupport.assertEquals("toggled from BLOUB_CLOUD to NOMI", Skin.NOMI, changedSkins.get(0));
        TestSupport.assertEquals("chip label updates to NOMI", "⇄ " + Skin.NOMI.label, chip.getText().toString());
        TestSupport.assertEquals("activate at index 0 does not select mode", 0, selectedModes.size());

        // Traverse down through all 4 mode cards (1..4) and keep-screen-on toggle (5), clamp at 5
        view.moveFocus(1);
        TestSupport.assertEquals("index 1 is USB", Mode.USB, view.getFocusedMode());
        view.moveFocus(1);
        TestSupport.assertEquals("index 2 is WIFI", Mode.WIFI, view.getFocusedMode());
        view.moveFocus(1);
        TestSupport.assertEquals("index 3 is WIFI_MIC", Mode.WIFI_MIC, view.getFocusedMode());
        view.moveFocus(1);
        TestSupport.assertEquals("index 4 is BLUETOOTH", Mode.BLUETOOTH, view.getFocusedMode());

        // Side button activates focused mode card -> selects BLUETOOTH
        view.activateFocusedItem();
        TestSupport.assertEquals("activate at index 4 selects 1 mode", 1, selectedModes.size());
        TestSupport.assertEquals("selected mode is BLUETOOTH", Mode.BLUETOOTH, selectedModes.get(0));
        TestSupport.assertEquals("activate at index 4 does not toggle skin", 1, changedSkins.size());

        // Move to index 5 (keep-screen-on toggle), then to index 7 (language chip, skipping unpaired unpair slot 6), and clamp at 7
        view.moveFocus(1);
        TestSupport.assertEquals("index 5 is keepScreenOnView", ModePickerView.FOCUS_KEEP_SCREEN_ON, view.getFocusedIndex());
        TestSupport.assertEquals("focused mode at index 5 is null", null, view.getFocusedMode());

        // Side button activates keep-screen-on toggle -> toggles to true
        view.activateFocusedItem();
        TestSupport.assertEquals("activate at index 5 fires keepScreenOn listener", 1, keepScreenOnEvents.size());
        TestSupport.assertEquals("keepScreenOn toggled to true", Boolean.TRUE, keepScreenOnEvents.get(0));
        TestSupport.assertTrue("isKeepScreenOn returns true", view.isKeepScreenOn());

        view.moveFocus(1);
        TestSupport.assertEquals("unpaired focus skips 6 and lands on FOCUS_LANGUAGE (7)",
                ModePickerView.FOCUS_LANGUAGE, view.getFocusedIndex());
        view.moveFocus(1);
        TestSupport.assertEquals("focus clamps at FOCUS_LANGUAGE (7)",
                ModePickerView.FOCUS_LANGUAGE, view.getFocusedIndex());
    }

    private static void testSetFocusedModeAndKeepScreenOnToggle() {
        Context ctx = new Context();
        ModePickerView view = new ModePickerView(ctx);
        TextView keepChip = findKeepScreenOnChip(view);

        TestSupport.assertEquals("default keep-screen-on text", "常亮: 关", keepChip.getText().toString());
        view.setKeepScreenOn(true);
        TestSupport.assertEquals("enabled keep-screen-on text", "常亮: 开", keepChip.getText().toString());

        view.setFocusedMode(Mode.USB);
        TestSupport.assertEquals("setFocusedMode(USB) sets index 1", 1, view.getFocusedIndex());
        TestSupport.assertEquals("getFocusedMode returns USB", Mode.USB, view.getFocusedMode());

        view.setFocusedMode(Mode.BLUETOOTH);
        TestSupport.assertEquals("setFocusedMode(BLUETOOTH) sets index 4", 4, view.getFocusedIndex());
        TestSupport.assertEquals("getFocusedMode returns BLUETOOTH", Mode.BLUETOOTH, view.getFocusedMode());

        view.setFocusedMode(Mode.NONE); // ignored
        TestSupport.assertEquals("setFocusedMode(NONE) preserves focus", 4, view.getFocusedIndex());
    }

    private static void testTouchClickOnChipFocusesAndToggles() {
        Context ctx = new Context();
        ModePickerView view = new ModePickerView(ctx);
        TextView chip = findSkinChip(view);
        final List<Skin> changedSkins = new ArrayList<>();
        view.setOnSkinChangedListener(changedSkins::add);

        TestSupport.assertEquals("starts focused on index 2", 2, view.getFocusedIndex());
        TestSupport.assertTrue("chip click handled", chip.performClick());
        TestSupport.assertEquals("chip click moves focus to index 0", 0, view.getFocusedIndex());
        TestSupport.assertEquals("chip click toggles skin to BLOUB_CLOUD", Skin.BLOUB_CLOUD, changedSkins.get(0));
        TestSupport.assertEquals("chip text reflects BLOUB_CLOUD", "⇄ " + Skin.BLOUB_CLOUD.label, chip.getText().toString());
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
        final int[] pairCalls = new int[]{0};
        view.setOnWifiUnpairListener(() -> unpairCalls[0]++);
        view.setOnWifiPairListener(() -> pairCalls[0]++);

        TextView unpairView = findWifiChip(view);
        TextView gestureFooter = findGestureFooter(view);
        TestSupport.assertEquals("unpaired status label", "配对 Wi-Fi · 配对码或 USB", unpairView.getText().toString());
        TestSupport.assertTrue("gestureFooter sits below wifiUnpairView and langChipView",
                gestureFooter.getText().toString().contains("表冠"));
        TestSupport.assertTrue("wifiUnpairView minHeight >= 38dp (76px at 2.0x)", unpairView.getMinHeight() >= 76);
        TestSupport.assertEquals("wifiUnpairView enables END ellipsize", TextUtils.TruncateAt.END, unpairView.getEllipsize());
        TestSupport.assertTrue("wifiUnpairView is clickable when unpaired with pair listener", unpairView.isClickable());
        TestSupport.assertTrue("WIFI card shows 需配对 badge when unpaired", view.isWifiPairBadgeVisible(Mode.WIFI));
        TestSupport.assertTrue("WIFI_MIC card shows 需配对 badge when unpaired", view.isWifiPairBadgeVisible(Mode.WIFI_MIC));

        // When unpaired with OnWifiPairListener, crown focus reaches FOCUS_WIFI_UNPAIR and activates pairing
        view.setFocusedMode(Mode.BLUETOOTH);
        view.moveFocus(1); // index 5: keepScreenOn
        view.moveFocus(1); // index 6: FOCUS_WIFI_UNPAIR (actionable Pair Wi-Fi)
        TestSupport.assertEquals("unpaired crown focus reaches FOCUS_WIFI_UNPAIR",
                ModePickerView.FOCUS_WIFI_UNPAIR, view.getFocusedIndex());
        view.activateFocusedItem();
        TestSupport.assertEquals("unpaired activation invokes pair listener once", 1, pairCalls[0]);
        TestSupport.assertEquals("unpaired activation does not invoke unpair", 0, unpairCalls[0]);
        TestSupport.assertTrue("tapping unpaired wifiUnpairView invokes pair listener", unpairView.performClick());
        TestSupport.assertEquals("tap invokes pair listener second time", 2, pairCalls[0]);

        view.moveFocus(1); // index 7: FOCUS_LANGUAGE
        TestSupport.assertEquals("moving down from FOCUS_WIFI_UNPAIR lands on FOCUS_LANGUAGE",
                ModePickerView.FOCUS_LANGUAGE, view.getFocusedIndex());
        view.moveFocus(-1); // index 6: FOCUS_WIFI_UNPAIR
        view.moveFocus(-1); // index 5: keepScreenOn
        TestSupport.assertEquals("moving up from FOCUS_WIFI_UNPAIR lands on keepScreenOn",
                ModePickerView.FOCUS_KEEP_SCREEN_ON, view.getFocusedIndex());

        // Set paired -> plain label without raw 8-hex key ID, hides 需配对 badges, and focus reaches FOCUS_WIFI_UNPAIR
        view.setWifiPaired(true, "630DCD29");
        TestSupport.assertTrue("WIFI card hides 需配对 badge when paired", !view.isWifiPairBadgeVisible(Mode.WIFI));
        TestSupport.assertTrue("WIFI_MIC card hides 需配对 badge when paired", !view.isWifiPairBadgeVisible(Mode.WIFI_MIC));
        TestSupport.assertEquals("paired status label omits raw 8-hex keyId", "Wi-Fi 已配对 · 取消配对",
                unpairView.getText().toString());
        view.moveFocus(1); // index 6: wifiUnpair
        TestSupport.assertEquals("focus reaches FOCUS_WIFI_UNPAIR when paired",
                ModePickerView.FOCUS_WIFI_UNPAIR, view.getFocusedIndex());

        // First activation arms inline for 4s without invoking unpair callback
        view.activateFocusedItem();
        TestSupport.assertEquals("first activation arms without invoking unpair", 0, unpairCalls[0]);
        TestSupport.assertTrue("unpair pill is armed after first activation", view.isWifiUnpairArmed());
        TestSupport.assertTrue("armed label asks for second confirmation with countdown",
                unpairView.getText().toString().contains("再次点击确认取消")
                        && unpairView.getText().toString().contains("4s"));

        // Moving focus away disarms safely
        view.moveFocus(-1);
        TestSupport.assertTrue("moving focus away disarms unpair", !view.isWifiUnpairArmed());
        TestSupport.assertEquals("normal label restored after disarm", "Wi-Fi 已配对 · 取消配对",
                unpairView.getText().toString());

        // Arm again, let 4s expire -> must not invoke unpair on next tap (re-arms instead)
        view.moveFocus(1);
        view.activateFocusedItem();
        TestSupport.assertTrue("re-armed at t=1000ms", view.isWifiUnpairArmed());
        fakeNowMs[0] = 5000L; // 4000ms elapsed -> expired
        TestSupport.assertTrue("armed state expires after 4000ms", !view.isWifiUnpairArmed());
        view.activateFocusedItem();
        TestSupport.assertEquals("expired click re-arms instead of unpairing", 0, unpairCalls[0]);
        TestSupport.assertTrue("armed again at t=5000ms", view.isWifiUnpairArmed());

        // Second activation within 4s confirms unpair
        fakeNowMs[0] = 7500L;
        view.activateFocusedItem();
        TestSupport.assertEquals("second activation within 4s invokes unpair once", 1, unpairCalls[0]);
        TestSupport.assertTrue("disarmed after confirming unpair", !view.isWifiUnpairArmed());

        // Becoming unpaired while pair listener is attached keeps focus on FOCUS_WIFI_UNPAIR
        view.setWifiPaired(false, "");
        TestSupport.assertEquals("unpairing keeps focus on FOCUS_WIFI_UNPAIR when pair listener is attached",
                ModePickerView.FOCUS_WIFI_UNPAIR, view.getFocusedIndex());
        TestSupport.assertTrue("wifiUnpairView stays clickable when unpaired with pair listener",
                unpairView.isClickable());
    }

    private static void testKeepScreenOnDimensionsUsbLabelAndSetFocusedIndex() {
        Context ctx = new Context(); // DisplayMetrics.density = 2.0f -> 36dp = 72px, 6dp = 12px
        ModePickerView view = new ModePickerView(ctx);
        TextView keepChip = findKeepScreenOnChip(view);

        TestSupport.assertTrue("keepScreenOnView minHeight >= 36dp (72px at 2.0x)", keepChip.getMinHeight() >= 72);
        TestSupport.assertTrue("keepScreenOnView vertical padding >= 6dp (12px at 2.0x)",
                keepChip.getPaddingTop() >= 12 && keepChip.getPaddingBottom() >= 12);
        TestSupport.assertEquals("keepScreenOnView uses END ellipsize",
                TextUtils.TruncateAt.END, keepChip.getEllipsize());

        // Off + unplugged -> "常亮: 关" with FG_SUB
        TestSupport.assertEquals("off & unplugged label", "常亮: 关", keepChip.getText().toString());
        TestSupport.assertEquals("off & unplugged color is FG_SUB", 0xFF8A98A8, keepChip.getTextColor());

        // Off + USB docked -> "常亮: 关 · USB 常亮" with FG_PRIMARY
        view.setUsbDocked(true);
        TestSupport.assertTrue("isUsbDocked returns true", view.isUsbDocked());
        TestSupport.assertEquals("off & USB docked label", "常亮: 关 · USB 常亮", keepChip.getText().toString());
        TestSupport.assertEquals("off & USB docked color is FG_PRIMARY", 0xFFEAF4FF, keepChip.getTextColor());

        // On + USB docked -> "常亮: 开" with Color.WHITE
        view.setKeepScreenOn(true);
        TestSupport.assertEquals("on & USB docked label", "常亮: 开", keepChip.getText().toString());
        TestSupport.assertEquals("on & USB docked color is WHITE", Color.WHITE, keepChip.getTextColor());

        // Off + USB unplugged again -> reverts to "常亮: 关" with FG_SUB
        view.setKeepScreenOn(false);
        view.setUsbDocked(false);
        TestSupport.assertTrue("isUsbDocked returns false", !view.isUsbDocked());
        TestSupport.assertEquals("reverted off & unplugged label", "常亮: 关", keepChip.getText().toString());
        TestSupport.assertEquals("reverted off & unplugged color is FG_SUB", 0xFF8A98A8, keepChip.getTextColor());

        // setFocusedIndex restores FOCUS_KEEP_SCREEN_ON and clamps out-of-range indices
        view.setFocusedIndex(ModePickerView.FOCUS_KEEP_SCREEN_ON);
        TestSupport.assertEquals("setFocusedIndex restores FOCUS_KEEP_SCREEN_ON",
                ModePickerView.FOCUS_KEEP_SCREEN_ON, view.getFocusedIndex());
        GradientDrawable focusedBg = (GradientDrawable) keepChip.getBackground();
        TestSupport.assertEquals("focused keepScreenOnView has white focus border",
                Color.rgb(234, 244, 255), focusedBg.strokeColor);

        view.setFocusedIndex(-3);
        TestSupport.assertEquals("setFocusedIndex clamps negative index to FOCUS_SKIN",
                ModePickerView.FOCUS_SKIN, view.getFocusedIndex());

        view.setFocusedIndex(99);
        TestSupport.assertEquals("setFocusedIndex clamps high index to FOCUS_LANGUAGE",
                ModePickerView.FOCUS_LANGUAGE, view.getFocusedIndex());

        view.setOnWifiUnpairListener(() -> {});
        view.setFocusedIndex(ModePickerView.FOCUS_WIFI_UNPAIR);
        TestSupport.assertEquals("setFocusedIndex clamps to FOCUS_KEEP_SCREEN_ON when unpaired even with listener set",
                ModePickerView.FOCUS_KEEP_SCREEN_ON, view.getFocusedIndex());

        view.setWifiPaired(true, "a1b2c3d4");
        view.setFocusedIndex(ModePickerView.FOCUS_WIFI_UNPAIR);
        TestSupport.assertEquals("setFocusedIndex reaches FOCUS_WIFI_UNPAIR when paired and listener set",
                ModePickerView.FOCUS_WIFI_UNPAIR, view.getFocusedIndex());
    }

    private static void testLanguageToggleChipAndImmediateRefresh() {
        WatchStrings.setLanguagePref(WatchStrings.LangPref.EN);
        Context ctx = new Context();
        ModePickerView view = new ModePickerView(ctx);
        view.setLanguagePref(WatchStrings.LangPref.EN);
        final List<WatchStrings.LangPref> events = new ArrayList<>();
        view.setOnLanguageChangedListener(events::add);

        TextView titleView = findTitleView(view);
        TextView modesSection = findModesSectionHeader(view);
        TextView settingsSection = findSettingsSectionHeader(view);
        TextView langChip = findLangChip(view);
        TextView keepChip = findKeepScreenOnChip(view);

        TestSupport.assertEquals("EN title", "Audio Mode", titleView.getText().toString());
        TestSupport.assertEquals("EN modes section", "MODES", modesSection.getText().toString());
        TestSupport.assertEquals("EN settings section", "SETTINGS", settingsSection.getText().toString());
        TestSupport.assertEquals("EN keepScreenOn", "Screen On: Off", keepChip.getText().toString());
        TestSupport.assertEquals("EN langChip label", "Lang: English", langChip.getText().toString());
        TestSupport.assertTrue("langChip minHeight >= 36dp (72px at 2.0x)", langChip.getMinHeight() >= 72);

        // Click langChip -> cycles EN -> ZH and immediately refreshes all ModePickerView labels
        TestSupport.assertTrue("langChip click handled", langChip.performClick());
        TestSupport.assertEquals("langChip click focuses FOCUS_LANGUAGE", ModePickerView.FOCUS_LANGUAGE, view.getFocusedIndex());
        TestSupport.assertEquals("1 language change event", 1, events.size());
        TestSupport.assertEquals("cycled to ZH", WatchStrings.LangPref.ZH, events.get(0));
        TestSupport.assertEquals("ZH title refreshed immediately", "音频模式", titleView.getText().toString());
        TestSupport.assertEquals("ZH modes section refreshed immediately", "模式", modesSection.getText().toString());
        TestSupport.assertEquals("ZH settings section refreshed immediately", "设置", settingsSection.getText().toString());
        TestSupport.assertEquals("ZH keepScreenOn refreshed immediately", "常亮: 关", keepChip.getText().toString());
        TestSupport.assertEquals("ZH langChip label", "语言: 中文", langChip.getText().toString());

        // Crown activate cycles ZH -> AUTO -> EN
        view.activateFocusedItem();
        TestSupport.assertEquals("cycled to AUTO", WatchStrings.LangPref.AUTO, events.get(1));
        view.activateFocusedItem();
        TestSupport.assertEquals("cycled back to EN", WatchStrings.LangPref.EN, events.get(2));
        TestSupport.assertEquals("EN title restored", "Audio Mode", titleView.getText().toString());

        WatchStrings.setLanguagePref(WatchStrings.LangPref.AUTO);
    }

    private static void testDrawableReuseTextGuardAndScrollCoalescing() {
        final long[] fakeNowMs = new long[]{1000L};
        Context ctx = new Context();
        ModePickerView view = new ModePickerView(ctx) {
            @Override
            long clockNowMs() {
                return fakeNowMs[0];
            }
        };
        view.setOnWifiUnpairListener(() -> {});
        view.setWifiPaired(true, "630DCD29");

        ScrollView scroll = (ScrollView) view.getChildAt(0);
        TextView skinChip = findSkinChip(view);
        View card0 = findModeCard(view, 0);
        View card1 = findModeCard(view, 1);
        View card2 = findModeCard(view, 2);
        View card3 = findModeCard(view, 3);
        TextView keepChip = findKeepScreenOnChip(view);
        TextView unpairChip = findWifiChip(view);
        TextView langChip = findLangChip(view);

        View[] allFocusViews = new View[]{skinChip, card0, card1, card2, card3, keepChip, unpairChip, langChip};
        GradientDrawable[] initialDrawables = new GradientDrawable[allFocusViews.length];
        int[] initialBgCounts = new int[allFocusViews.length];
        for (int i = 0; i < allFocusViews.length; i++) {
            initialDrawables[i] = (GradientDrawable) allFocusViews[i].getBackground();
            TestSupport.assertTrue("focus view " + i + " has GradientDrawable after construction",
                    initialDrawables[i] != null);
            initialBgCounts[i] = allFocusViews[i].setBackgroundCount;
        }

        int skinTextBefore = skinChip.setTextCount;
        int keepTextBefore = keepChip.setTextCount;
        int unpairTextBefore = unpairChip.setTextCount;
        int langTextBefore = langChip.setTextCount;
        int dmCountBefore = ctx.getResources().getDisplayMetricsCount;

        // Simulate 100 crown ticks traversing across all items
        Runnable firstScrollRunnable = null;
        int dir = 1;
        for (int tick = 0; tick < 100; tick++) {
            int beforeIdx = view.getFocusedIndex();
            int postsBefore = scroll.postCount;
            int removesBefore = scroll.removeCallbacksCount;
            view.moveFocus(dir);
            if (view.getFocusedIndex() != beforeIdx) {
                TestSupport.assertEquals("real focus move posts scroll once", postsBefore + 1, scroll.postCount);
                TestSupport.assertEquals("real focus move removes pending scroll callback first",
                        removesBefore + 1, scroll.removeCallbacksCount);
                if (firstScrollRunnable == null) {
                    firstScrollRunnable = scroll.lastPostedRunnable;
                } else {
                    TestSupport.assertTrue("scrollTargetIntoView reuses single Runnable instance",
                            scroll.lastPostedRunnable == firstScrollRunnable);
                }
            } else {
                TestSupport.assertEquals("boundary tick does not post scroll runnable",
                        postsBefore, scroll.postCount);
                dir = -dir;
            }
        }

        // Verify zero per-tick GradientDrawable replacements, zero unchanged setText, zero DisplayMetrics lookups
        for (int i = 0; i < allFocusViews.length; i++) {
            TestSupport.assertTrue("focus view " + i + " preserves exact GradientDrawable identity across 100 ticks",
                    allFocusViews[i].getBackground() == initialDrawables[i]);
            TestSupport.assertEquals("focus view " + i + " has zero setBackground calls across 100 ticks",
                    initialBgCounts[i], allFocusViews[i].setBackgroundCount);
        }
        TestSupport.assertEquals("skinChip unchanged label triggers zero setText calls across 100 ticks",
                skinTextBefore, skinChip.setTextCount);
        TestSupport.assertEquals("keepChip unchanged label triggers zero setText calls across 100 ticks",
                keepTextBefore, keepChip.setTextCount);
        TestSupport.assertEquals("unpairChip unchanged label triggers zero setText calls across 100 ticks",
                unpairTextBefore, unpairChip.setTextCount);
        TestSupport.assertEquals("langChip unchanged label triggers zero setText calls across 100 ticks",
                langTextBefore, langChip.setTextCount);
        TestSupport.assertEquals("zero DisplayMetrics lookups across 100 crown ticks",
                dmCountBefore, ctx.getResources().getDisplayMetricsCount);

        // Verify boundary ticks at both ends do not post scroll runnables
        view.setFocusedIndex(ModePickerView.FOCUS_SKIN);
        int postsAtTop = scroll.postCount;
        view.moveFocus(-1);
        TestSupport.assertEquals("top boundary tick does not post scroll", postsAtTop, scroll.postCount);
        view.setFocusedIndex(ModePickerView.FOCUS_LANGUAGE);
        int postsAtBottom = scroll.postCount;
        view.moveFocus(1);
        TestSupport.assertEquals("bottom boundary tick does not post scroll", postsAtBottom, scroll.postCount);

        // Verify in-place color & stroke mutations on skinChipView (NOMI <-> BLOUB_CLOUD)
        view.setFocusedIndex(ModePickerView.FOCUS_FIRST_MODE); // unfocus skin chip
        view.setSkin(Skin.BLOUB_CLOUD);
        TestSupport.assertTrue("skinChip preserves GradientDrawable on BLOUB_CLOUD switch",
                skinChip.getBackground() == initialDrawables[0]);
        TestSupport.assertEquals("BLOUB_CLOUD fillColor updated in place", 0xFF10243E, initialDrawables[0].fillColor);
        TestSupport.assertEquals("BLOUB_CLOUD strokeColor updated in place", 0xFF1F87FC, initialDrawables[0].strokeColor);
        view.setSkin(Skin.NOMI);
        TestSupport.assertEquals("NOMI fillColor restored in place", WatchOverlayView.CARD_BG, initialDrawables[0].fillColor);
        TestSupport.assertEquals("NOMI strokeColor restored in place", WatchOverlayView.CARD_STROKE, initialDrawables[0].strokeColor);

        // Verify in-place color & stroke mutations on wifiUnpairView (paired -> armed -> paired -> unpaired)
        view.setFocusedIndex(ModePickerView.FOCUS_WIFI_UNPAIR);
        view.activateFocusedItem(); // arm
        TestSupport.assertTrue("unpairChip preserves GradientDrawable when armed",
                unpairChip.getBackground() == initialDrawables[6]);
        TestSupport.assertEquals("armed unpairChip fillColor updated in place", 0xFF1A0F12, initialDrawables[6].fillColor);
        TestSupport.assertEquals("armed unpairChip strokeColor updated in place", 0xFFFFB4AB, initialDrawables[6].strokeColor);
        TestSupport.assertEquals("armed unpairChip strokeWidth is 3px", 3, initialDrawables[6].strokeWidth);

        // Disarm by moving focus away -> restores CARD_BG and CARD_STROKE without stale armed colors
        view.moveFocus(-1);
        TestSupport.assertTrue("unpairChip preserves GradientDrawable after disarm",
                unpairChip.getBackground() == initialDrawables[6]);
        TestSupport.assertEquals("disarmed unpairChip fillColor restored to CARD_BG",
                WatchOverlayView.CARD_BG, initialDrawables[6].fillColor);
        TestSupport.assertEquals("disarmed unpairChip strokeColor restored to CARD_STROKE",
                WatchOverlayView.CARD_STROKE, initialDrawables[6].strokeColor);
        TestSupport.assertEquals("disarmed unpairChip strokeWidth restored to 2px", 2, initialDrawables[6].strokeWidth);

        // Transition to unpaired
        view.setWifiPaired(false, "");
        TestSupport.assertTrue("unpairChip preserves GradientDrawable when unpaired",
                unpairChip.getBackground() == initialDrawables[6]);
        TestSupport.assertEquals("unpaired unpairChip fillColor is CARD_BG",
                WatchOverlayView.CARD_BG, initialDrawables[6].fillColor);

        // Verify onDetachedFromWindow cancels pending scroll callbacks
        int removesBeforeDetach = scroll.removeCallbacksCount;
        view.onDetachedFromWindow();
        TestSupport.assertTrue("onDetachedFromWindow removes scroll callbacks",
                scroll.removeCallbacksCount > removesBeforeDetach);
    }

    private static void testRecoveryOverlayFocusNoOpAndDrawableReuse() {
        Context ctx = new Context();
        RecoveryOverlayView overlay = new RecoveryOverlayView(ctx);
        ScrollView scroll = (ScrollView) overlay.getChildAt(0);
        LinearLayout container = (LinearLayout) scroll.getChildAt(0);
        // Children: 0=badge, 1=title, 2=message, 3=spacer, 4=primaryButton, 5=backButton
        TextView primaryBtn = (TextView) container.getChildAt(4);
        TextView backBtn = (TextView) container.getChildAt(5);

        GradientDrawable primaryBg = (GradientDrawable) primaryBtn.getBackground();
        GradientDrawable backBg = (GradientDrawable) backBtn.getBackground();
        TestSupport.assertTrue("primaryBtn has GradientDrawable after construction", primaryBg != null);
        TestSupport.assertTrue("backBtn has GradientDrawable after construction", backBg != null);

        // Non-recoverable error -> primaryVisible == false, focusedIndex == BTN_BACK
        overlay.showError(BridgeError.BLUETOOTH_UNAVAILABLE, false);
        int primaryBgCount = primaryBtn.setBackgroundCount;
        int backBgCount = backBtn.setBackgroundCount;
        int scrollPosts = scroll.postCount;
        int dmCount = ctx.getResources().getDisplayMetricsCount;

        for (int i = 0; i < 100; i++) {
            overlay.moveFocus((i % 2 == 0) ? 1 : -1);
        }
        overlay.moveFocus(0);

        TestSupport.assertEquals("moveFocus is no-op on primaryBtn when primaryVisible is false",
                primaryBgCount, primaryBtn.setBackgroundCount);
        TestSupport.assertEquals("moveFocus is no-op on backBtn when primaryVisible is false",
                backBgCount, backBtn.setBackgroundCount);
        TestSupport.assertEquals("moveFocus posts no scroll callbacks when primaryVisible is false",
                scrollPosts, scroll.postCount);
        TestSupport.assertEquals("moveFocus performs zero DisplayMetrics lookups when primaryVisible is false",
                dmCount, ctx.getResources().getDisplayMetricsCount);

        // Recoverable error -> primaryVisible == true, focusedIndex == BTN_PRIMARY
        overlay.showError(BridgeError.AUDIO_INIT_FAILED, true);
        TestSupport.assertTrue("primaryBtn preserves GradientDrawable across showError",
                primaryBtn.getBackground() == primaryBg);
        TestSupport.assertTrue("backBtn preserves GradientDrawable across showError",
                backBtn.getBackground() == backBg);
        TestSupport.assertEquals("primaryBtn focused strokeColor is CARD_SEL_STROKE",
                WatchOverlayView.CARD_SEL_STROKE, primaryBg.strokeColor);
        TestSupport.assertEquals("backBtn unfocused strokeColor is CARD_STROKE",
                WatchOverlayView.CARD_STROKE, backBg.strokeColor);

        // Boundary tick up at BTN_PRIMARY does not post scroll
        int postsAtPrimary = scroll.postCount;
        overlay.moveFocus(-1);
        TestSupport.assertEquals("boundary tick at BTN_PRIMARY does not post scroll",
                postsAtPrimary, scroll.postCount);

        // Move focus down to BTN_BACK updates strokes in place and posts scroll once
        overlay.moveFocus(1);
        TestSupport.assertEquals("moving to BTN_BACK posts scroll once", postsAtPrimary + 1, scroll.postCount);
        TestSupport.assertTrue("primaryBtn preserves GradientDrawable after moveFocus",
                primaryBtn.getBackground() == primaryBg);
        TestSupport.assertTrue("backBtn preserves GradientDrawable after moveFocus",
                backBtn.getBackground() == backBg);
        TestSupport.assertEquals("primaryBtn unfocused strokeColor is CARD_STROKE",
                WatchOverlayView.CARD_STROKE, primaryBg.strokeColor);
        TestSupport.assertEquals("backBtn focused strokeColor is CARD_SEL_STROKE",
                WatchOverlayView.CARD_SEL_STROKE, backBg.strokeColor);

        // Boundary tick down at BTN_BACK does not post scroll
        int postsAtBack = scroll.postCount;
        overlay.moveFocus(1);
        TestSupport.assertEquals("boundary tick at BTN_BACK does not post scroll",
                postsAtBack, scroll.postCount);

        // Clicking already-focused backBtn invokes callback without replacing drawables
        final int[] backCalls = new int[]{0};
        overlay.setListener(new RecoveryOverlayView.Listener() {
            @Override
            public void onPrimaryAction(BridgeError error) {}

            @Override
            public void onBackToModes() {
                backCalls[0]++;
            }
        });
        int backBgBeforeClick = backBtn.setBackgroundCount;
        TestSupport.assertTrue("backBtn click handled", backBtn.performClick());
        TestSupport.assertEquals("backBtn click invokes listener", 1, backCalls[0]);
        TestSupport.assertEquals("clicking already-focused backBtn does not replace background",
                backBgBeforeClick, backBtn.setBackgroundCount);
    }
}
