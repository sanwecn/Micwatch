// Unit tests for semantic ThemePalette resolution in dark NOMI mode and Windows High Contrast modes.

#include "../src/theme_palette.hpp"

#include <cassert>
#include <cstdio>

namespace {

void testColorRgbEncodingAndExtraction() {
    constexpr nomi::ColorRgb c = nomi::rgb(0x60, 0xA5, 0xFA);
    assert(c == 0x00FAA560u); // Win32 COLORREF 0x00BBGGRR byte order
    assert(nomi::colorR(c) == 0x60);
    assert(nomi::colorG(c) == 0xA5);
    assert(nomi::colorB(c) == 0xFA);

    std::printf("[PASS] ColorRgb Win32 COLORREF encoding and channel extraction\n");
}

void testDarkNomiPaletteDefaults() {
    const nomi::ThemePalette p = nomi::resolveThemePalette(false);
    assert(!p.highContrast);

    // Core NOMI dark monochrome palette preserved verbatim
    assert(p.bg == nomi::rgb(11, 13, 16));             // #0B0D10
    assert(p.card == nomi::rgb(20, 24, 31));           // #14181F
    assert(p.control == nomi::rgb(22, 27, 34));        // #161B22
    assert(p.controlHover == nomi::rgb(31, 38, 48));   // #1F2630
    assert(p.controlPressed == nomi::rgb(16, 20, 26)); // #10141A
    assert(p.disabledBg == nomi::rgb(15, 18, 23));     // #0F1217
    assert(p.disabledBorder == nomi::rgb(28, 33, 42)); // #1C212A
    assert(p.disabledText == nomi::rgb(92, 102, 118)); // #5C6676
    assert(p.border == nomi::rgb(36, 43, 54));         // #242B36
    assert(p.borderControl == nomi::rgb(58, 69, 86));  // #3A4556
    assert(p.accent == nomi::rgb(96, 165, 250));       // #60A5FA
    assert(p.accentText == nomi::rgb(11, 13, 16));     // #0B0D10
    assert(p.focusRing == nomi::rgb(96, 165, 250));    // #60A5FA
    assert(p.text == nomi::rgb(234, 244, 255));        // #EAF4FF
    assert(p.subText == nomi::rgb(138, 148, 166));     // #8A94A6
    assert(p.ok == nomi::rgb(96, 224, 152));
    assert(p.warn == nomi::rgb(240, 176, 80));
    assert(p.err == nomi::rgb(255, 118, 118));
    assert(p.micZoneGreen == nomi::rgb(74, 214, 138));
    assert(p.micZoneYellow == nomi::rgb(240, 184, 72));
    assert(p.micZoneRed == nomi::rgb(255, 98, 98));
    assert(p.micPeakMarker == nomi::rgb(234, 244, 255));
    assert(p.micMeterTick == nomi::rgb(72, 82, 98));
    assert(p.echoBlocked == nomi::rgb(240, 184, 92));
    assert(p.ringEchoBlocked == nomi::rgb(236, 178, 88));
    assert(p.eyeEchoBlocked == nomi::rgb(248, 224, 176));
    assert(p.ringEchoBlocked != p.ringMuted);
    assert(p.eyeEchoBlocked != p.eyeMuted);
    assert(p.buttonDangerBg == nomi::rgb(11, 13, 16));
    assert(p.buttonDangerHoverBg == nomi::rgb(42, 22, 26));
    assert(p.buttonDangerPressedBg == nomi::rgb(16, 20, 26));
    assert(p.buttonDangerBorder == nomi::rgb(255, 118, 118));
    assert(p.buttonDangerText == nomi::rgb(255, 118, 118));
    assert(p.buttonDangerHoverText == nomi::rgb(255, 118, 118));
    assert(p.buttonDangerPressedText == nomi::rgb(255, 118, 118));

    // Setup banner surfaces
    assert(p.bannerBg == nomi::rgb(24, 24, 27));     // #18181B
    assert(p.bannerHeader == nomi::rgb(36, 31, 23)); // #241F17
    assert(p.bannerBorder == nomi::rgb(164, 122, 56));
    assert(p.bannerSep == nomi::rgb(56, 48, 36));

    // Even if custom system colors are passed, highContrast=false returns dark NOMI defaults
    nomi::SystemThemeColors desert{};
    desert.window = nomi::rgb(255, 250, 239);
    desert.windowText = nomi::rgb(61, 61, 61);
    assert(nomi::resolveThemePalette(false, desert) == nomi::darkNomiPalette());

    std::printf("[PASS] Dark NOMI palette defaults preserved when High Contrast is off\n");
}

void testHighContrastAquaticAndBlack() {
    // High Contrast Black / Aquatic style dark canvas with bright highlight and yellow hotlight
    nomi::SystemThemeColors hcBlack{};
    hcBlack.window = nomi::rgb(0, 0, 0);
    hcBlack.windowText = nomi::rgb(255, 255, 255);
    hcBlack.btnFace = nomi::rgb(0, 0, 0);
    hcBlack.btnText = nomi::rgb(255, 255, 255);
    hcBlack.btnShadow = nomi::rgb(128, 128, 128);
    hcBlack.windowFrame = nomi::rgb(255, 255, 255);
    hcBlack.highlight = nomi::rgb(26, 235, 255);
    hcBlack.highlightText = nomi::rgb(0, 0, 0);
    hcBlack.grayText = nomi::rgb(63, 242, 63);
    hcBlack.hotLight = nomi::rgb(255, 255, 0);

    const nomi::ThemePalette p = nomi::resolveThemePalette(true, hcBlack);
    assert(p.highContrast);
    assert(p.bg == hcBlack.window);
    assert(p.card == hcBlack.window);
    assert(p.control == hcBlack.window);
    assert(p.text == hcBlack.windowText);
    assert(p.subText == hcBlack.windowText);
    assert(p.buttonBg == hcBlack.btnFace);
    assert(p.buttonText == hcBlack.btnText);
    assert(p.buttonHoverBg == hcBlack.highlight);
    assert(p.buttonHoverText == hcBlack.highlightText);
    assert(p.buttonDangerBg == hcBlack.btnFace);
    assert(p.buttonDangerHoverBg == hcBlack.highlight);
    assert(p.buttonDangerPressedBg == hcBlack.highlight);
    assert(p.buttonDangerBorder == hcBlack.hotLight);
    assert(p.buttonDangerText == hcBlack.hotLight);
    assert(p.buttonDangerHoverText == hcBlack.highlightText);
    assert(p.buttonDangerPressedText == hcBlack.highlightText);
    assert(p.controlHover == hcBlack.highlight);
    assert(p.controlHoverText == hcBlack.highlightText);
    assert(p.disabledBg == hcBlack.window);
    assert(p.disabledText == hcBlack.grayText);
    assert(p.disabledBorder == hcBlack.grayText);
    assert(p.accent == hcBlack.highlight);
    assert(p.accentText == hcBlack.highlightText);
    assert(p.focusRing == hcBlack.hotLight);
    assert(p.bannerBg == hcBlack.window);
    assert(p.bannerHeader == hcBlack.window);
    assert(p.bannerBorder == hcBlack.hotLight);
    assert(p.sliderActive == hcBlack.highlight);
    assert(p.micZoneGreen == hcBlack.highlight);
    assert(p.micZoneYellow == hcBlack.hotLight);
    assert(p.micZoneRed == hcBlack.hotLight);
    assert(p.micPeakMarker == hcBlack.windowText);
    assert(p.micMeterTick == hcBlack.windowFrame);
    assert(p.echoBlocked == hcBlack.hotLight);
    assert(p.ringEchoBlocked == hcBlack.hotLight);
    assert(p.eyeEchoBlocked == hcBlack.windowText);

    std::printf("[PASS] High Contrast Black/Aquatic system color mapping\n");
}

void testHighContrastDesertLightThemeAndFallbacks() {
    // Windows High Contrast Desert (light background)
    nomi::SystemThemeColors desert{};
    desert.window = nomi::rgb(255, 250, 239);
    desert.windowText = nomi::rgb(61, 61, 61);
    desert.btnFace = nomi::rgb(255, 250, 239);
    desert.btnText = nomi::rgb(32, 32, 32);
    desert.windowFrame = nomi::rgb(61, 61, 61);
    desert.highlight = nomi::rgb(144, 57, 9);
    desert.highlightText = nomi::rgb(255, 245, 227);
    desert.grayText = nomi::rgb(103, 103, 103);
    desert.hotLight = nomi::rgb(28, 94, 117);

    const nomi::ThemePalette pDesert = nomi::resolveThemePalette(true, desert);
    assert(pDesert.highContrast);
    assert(pDesert.bg == desert.window);
    assert(pDesert.text == desert.windowText);
    assert(pDesert.disabledText == desert.grayText);
    assert(pDesert.focusRing == desert.hotLight);
    assert(pDesert.controlHover == desert.highlight);
    assert(pDesert.controlHoverText == desert.highlightText);

    // Distinct themes compare unequal for live WM_SYSCOLORCHANGE / WM_SETTINGCHANGE refresh
    assert(!(pDesert == nomi::darkNomiPalette()));

    // Fallback when hotLight collides with window background
    nomi::SystemThemeColors colliding = desert;
    colliding.hotLight = colliding.window;
    const nomi::ThemePalette pFallback = nomi::resolveThemePalette(true, colliding);
    assert(pFallback.focusRing == colliding.highlight);

    // Fallback when both hotLight and highlight collide with window background
    colliding.highlight = colliding.window;
    const nomi::ThemePalette pTextFallback = nomi::resolveThemePalette(true, colliding);
    assert(pTextFallback.accent == colliding.windowText);
    assert(pTextFallback.focusRing == colliding.windowText);

    std::printf("[PASS] High Contrast Desert light theme, equality, and non-colliding fallbacks\n");
}

} // namespace

int main() {
    testColorRgbEncodingAndExtraction();
    testDarkNomiPaletteDefaults();
    testHighContrastAquaticAndBlack();
    testHighContrastDesertLightThemeAndFallbacks();
    std::printf("ALL THEME PALETTE TESTS PASSED\n");
    return 0;
}
