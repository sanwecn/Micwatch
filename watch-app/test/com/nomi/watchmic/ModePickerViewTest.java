package com.nomi.watchmic;

import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

/**
 * Unit tests for ModePickerView 48dp dp-scaled skin switcher chip,
 * Skin.label display, crown focus traversal (index 0..4), and activateFocusedItem().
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
        testSkinChipDimensionsAndLabel();
        testCrownFocusTraversalAndActivation();
        testTouchClickOnChipFocusesAndToggles();
        System.out.println("ModePickerViewTest: all " + passed + " assertions passed.");
    }

    private static TextView findSkinChip(ModePickerView view) {
        LinearLayout headerRow = (LinearLayout) view.getChildAt(0);
        return (TextView) headerRow.getChildAt(1);
    }

    private static void testSkinChipDimensionsAndLabel() {
        Context ctx = new Context() {}; // DisplayMetrics.density = 2.0f -> 48dp = 96px
        ModePickerView view = new ModePickerView(ctx);
        TextView chip = findSkinChip(view);

        assertTrue("skinChipView minHeight >= 48dp (96px at 2.0x)", chip.getMinHeight() >= 96);
        assertTrue("skinChipView minWidth >= 48dp (96px at 2.0x)", chip.getMinWidth() >= 96);
        assertTrue("skinChipView uses dp-scaled horizontal padding (>= 24px at 2.0x)",
                chip.getPaddingLeft() >= 24 && chip.getPaddingRight() >= 24);
        assertTrue("skinChipView uses dp-scaled vertical padding (>= 16px at 2.0x)",
                chip.getPaddingTop() >= 16 && chip.getPaddingBottom() >= 16);
        assertEquals("default NOMI chip label uses swap arrow + Skin.NOMI.label",
                "⇄ " + Skin.NOMI.label, chip.getText().toString());

        view.setSkin(Skin.BLOUB_CLOUD);
        assertEquals("Bloub Cloud chip label uses swap arrow + Skin.BLOUB_CLOUD.label",
                "⇄ " + Skin.BLOUB_CLOUD.label, chip.getText().toString());
    }

    private static void testCrownFocusTraversalAndActivation() {
        Context ctx = new Context() {};
        ModePickerView view = new ModePickerView(ctx);
        view.setSkin(Skin.BLOUB_CLOUD);
        TextView chip = findSkinChip(view);

        final List<Mode> selectedModes = new ArrayList<>();
        final List<Skin> changedSkins = new ArrayList<>();
        view.setOnModeSelectedListener(selectedModes::add);
        view.setOnSkinChangedListener(changedSkins::add);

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
        assertEquals("focused chip has 3px stroke", 3, chipBg.strokeWidth);
        assertEquals("focused chip has white focus border", Color.rgb(234, 244, 255), chipBg.strokeColor);

        // Side button activates focused skin chip -> toggles skin, does not enter mode
        view.activateFocusedItem();
        assertEquals("activate at index 0 toggles skin once", 1, changedSkins.size());
        assertEquals("toggled from BLOUB_CLOUD to NOMI", Skin.NOMI, changedSkins.get(0));
        assertEquals("chip label updates to NOMI", "⇄ " + Skin.NOMI.label, chip.getText().toString());
        assertEquals("activate at index 0 does not select mode", 0, selectedModes.size());

        // Traverse down through all 4 mode cards (1..4) and clamp at 4
        view.moveFocus(1);
        assertEquals("index 1 is USB", Mode.USB, view.getFocusedMode());
        view.moveFocus(1);
        assertEquals("index 2 is WIFI", Mode.WIFI, view.getFocusedMode());
        view.moveFocus(1);
        assertEquals("index 3 is WIFI_MIC", Mode.WIFI_MIC, view.getFocusedMode());
        view.moveFocus(1);
        assertEquals("index 4 is BLUETOOTH", Mode.BLUETOOTH, view.getFocusedMode());
        view.moveFocus(1);
        assertEquals("focus clamps at 4", 4, view.getFocusedIndex());

        // Side button activates focused mode card -> selects BLUETOOTH
        view.activateFocusedItem();
        assertEquals("activate at index 4 selects 1 mode", 1, selectedModes.size());
        assertEquals("selected mode is BLUETOOTH", Mode.BLUETOOTH, selectedModes.get(0));
        assertEquals("activate at index 4 does not toggle skin", 1, changedSkins.size());
    }

    private static void testTouchClickOnChipFocusesAndToggles() {
        Context ctx = new Context() {};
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
}
