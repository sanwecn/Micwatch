#pragma once

#include <cstdint>

namespace nomi {

// Portable 0x00BBGGRR RGB color value (binary-compatible with Win32 COLORREF).
using ColorRgb = uint32_t;

constexpr ColorRgb rgb(uint8_t r, uint8_t g, uint8_t b) noexcept {
    return static_cast<ColorRgb>(r) | (static_cast<ColorRgb>(g) << 8) | (static_cast<ColorRgb>(b) << 16);
}

constexpr uint8_t colorR(ColorRgb c) noexcept {
    return static_cast<uint8_t>(c & 0xFFu);
}

constexpr uint8_t colorG(ColorRgb c) noexcept {
    return static_cast<uint8_t>((c >> 8) & 0xFFu);
}

constexpr uint8_t colorB(ColorRgb c) noexcept {
    return static_cast<uint8_t>((c >> 16) & 0xFFu);
}

// Snapshot of Windows GetSysColor() entries used when High Contrast is active.
struct SystemThemeColors {
    ColorRgb window = rgb(0, 0, 0);            // COLOR_WINDOW
    ColorRgb windowText = rgb(255, 255, 255);  // COLOR_WINDOWTEXT
    ColorRgb btnFace = rgb(0, 0, 0);           // COLOR_BTNFACE
    ColorRgb btnText = rgb(255, 255, 255);     // COLOR_BTNTEXT
    ColorRgb btnShadow = rgb(128, 128, 128);   // COLOR_BTNSHADOW
    ColorRgb windowFrame = rgb(255, 255, 255); // COLOR_WINDOWFRAME
    ColorRgb highlight = rgb(26, 235, 255);    // COLOR_HIGHLIGHT
    ColorRgb highlightText = rgb(0, 0, 0);     // COLOR_HIGHLIGHTTEXT
    ColorRgb grayText = rgb(63, 242, 63);      // COLOR_GRAYTEXT
    ColorRgb hotLight = rgb(255, 255, 0);      // COLOR_HOTLIGHT

    bool operator==(const SystemThemeColors&) const = default;
};

struct ThemePalette {
    bool highContrast = false;

    // Core surfaces
    ColorRgb bg = rgb(11, 13, 16);           // #0B0D10
    ColorRgb card = rgb(20, 24, 31);         // #14181F
    ColorRgb control = rgb(22, 27, 34);      // #161B22
    ColorRgb controlHover = rgb(31, 38, 48); // #1F2630
    ColorRgb controlHoverText = rgb(234, 244, 255);
    ColorRgb controlPressed = rgb(16, 20, 26); // #10141A
    ColorRgb controlPressedText = rgb(234, 244, 255);

    // Push buttons
    ColorRgb buttonBg = rgb(20, 24, 31);      // #14181F
    ColorRgb buttonText = rgb(234, 244, 255); // #EAF4FF
    ColorRgb buttonHoverBg = rgb(31, 38, 48); // #1F2630
    ColorRgb buttonHoverText = rgb(234, 244, 255);
    ColorRgb buttonPressedBg = rgb(16, 20, 26); // #10141A
    ColorRgb buttonPressedText = rgb(234, 244, 255);
    ColorRgb buttonDangerBg = rgb(11, 13, 16);        // #0B0D10
    ColorRgb buttonDangerHoverBg = rgb(42, 22, 26);   // #2A161A
    ColorRgb buttonDangerPressedBg = rgb(16, 20, 26); // #10141A
    ColorRgb buttonDangerBorder = rgb(255, 118, 118); // #FF7676
    ColorRgb buttonDangerText = rgb(255, 118, 118);   // #FF7676
    ColorRgb buttonDangerHoverText = rgb(255, 118, 118);
    ColorRgb buttonDangerPressedText = rgb(255, 118, 118);

    // Disabled states
    ColorRgb disabledBg = rgb(15, 18, 23);     // #0F1217
    ColorRgb disabledBorder = rgb(28, 33, 42); // #1C212A
    ColorRgb disabledText = rgb(92, 102, 118); // #5C6676

    // Borders, accent, and focus
    ColorRgb border = rgb(36, 43, 54);        // #242B36
    ColorRgb borderControl = rgb(58, 69, 86); // #3A4556
    ColorRgb accent = rgb(96, 165, 250);      // #60A5FA
    ColorRgb accentText = rgb(11, 13, 16);    // #0B0D10
    ColorRgb accentMuted = rgb(66, 94, 132);
    ColorRgb focusRing = rgb(96, 165, 250); // #60A5FA

    // Text and status tones
    ColorRgb text = rgb(234, 244, 255);    // #EAF4FF
    ColorRgb subText = rgb(138, 148, 166); // #8A94A6
    ColorRgb ok = rgb(96, 224, 152);
    ColorRgb warn = rgb(240, 176, 80);
    ColorRgb err = rgb(255, 118, 118);

    // Header NOMI face and level meters
    ColorRgb faceBg = rgb(6, 7, 10);
    ColorRgb meterTrack = rgb(30, 36, 46);
    ColorRgb micBarActive = rgb(230, 245, 255);
    ColorRgb micBarMuted = rgb(100, 108, 120);
    ColorRgb micZoneGreen = rgb(74, 214, 138);
    ColorRgb micZoneYellow = rgb(240, 184, 72);
    ColorRgb micZoneRed = rgb(255, 98, 98);
    ColorRgb micPeakMarker = rgb(234, 244, 255);
    ColorRgb micMeterTick = rgb(72, 82, 98);
    ColorRgb spkBar = rgb(140, 200, 255);
    ColorRgb eyeIdle = rgb(145, 155, 170);
    ColorRgb eyeConnected = rgb(248, 252, 255);
    ColorRgb eyeMuted = rgb(120, 128, 140);
    ColorRgb eyeEchoBlocked = rgb(248, 224, 176);
    ColorRgb ringMuted = rgb(105, 112, 125);
    ColorRgb ringEchoBlocked = rgb(236, 178, 88);
    ColorRgb ringIdle = rgb(180, 180, 190);
    ColorRgb ringConnected = rgb(235, 235, 245);
    ColorRgb echoBlocked = rgb(240, 184, 92);

    // Setup banner surfaces
    ColorRgb bannerBg = rgb(24, 24, 27);     // #18181B
    ColorRgb bannerHeader = rgb(36, 31, 23); // #241F17
    ColorRgb bannerBorder = rgb(164, 122, 56);
    ColorRgb bannerSep = rgb(56, 48, 36);

    // Slider track and thumb
    ColorRgb sliderTrack = rgb(36, 43, 54);
    ColorRgb sliderTrackBorder = rgb(36, 43, 54);
    ColorRgb sliderActive = rgb(96, 165, 250);
    ColorRgb sliderThumbFill = rgb(20, 24, 31);
    ColorRgb sliderThumbInner = rgb(234, 244, 255);
    ColorRgb sliderThumbBorder = rgb(96, 165, 250);
    ColorRgb sliderThumbBorderHot = rgb(234, 244, 255);

    bool operator==(const ThemePalette&) const = default;
};

constexpr ThemePalette darkNomiPalette() noexcept {
    return ThemePalette{};
}

constexpr ThemePalette resolveThemePalette(bool highContrast,
                                           const SystemThemeColors& sys = SystemThemeColors{}) noexcept {
    if (!highContrast) {
        return darkNomiPalette();
    }

    const ColorRgb accentCol = (sys.highlight != sys.window) ? sys.highlight : sys.windowText;
    const ColorRgb focusCol =
        (sys.hotLight != sys.window) ? sys.hotLight : ((sys.highlight != sys.window) ? sys.highlight : sys.windowText);
    const ColorRgb borderCol = (sys.windowFrame != sys.window) ? sys.windowFrame : sys.windowText;
    const ColorRgb btnBorderCol = (sys.btnText != sys.btnFace) ? sys.btnText : borderCol;

    ThemePalette p{};
    p.highContrast = true;

    p.bg = sys.window;
    p.card = sys.window;
    p.control = sys.window;
    p.controlHover = sys.highlight;
    p.controlHoverText = sys.highlightText;
    p.controlPressed = sys.highlight;
    p.controlPressedText = sys.highlightText;

    const ColorRgb dangerTextCol = (focusCol != sys.btnFace) ? focusCol : sys.btnText;
    p.buttonBg = sys.btnFace;
    p.buttonText = sys.btnText;
    p.buttonHoverBg = sys.highlight;
    p.buttonHoverText = sys.highlightText;
    p.buttonPressedBg = sys.highlight;
    p.buttonPressedText = sys.highlightText;
    p.buttonDangerBg = sys.btnFace;
    p.buttonDangerHoverBg = sys.highlight;
    p.buttonDangerPressedBg = sys.highlight;
    p.buttonDangerBorder = focusCol;
    p.buttonDangerText = dangerTextCol;
    p.buttonDangerHoverText = sys.highlightText;
    p.buttonDangerPressedText = sys.highlightText;

    p.disabledBg = sys.window;
    p.disabledBorder = sys.grayText;
    p.disabledText = sys.grayText;

    p.border = borderCol;
    p.borderControl = btnBorderCol;
    p.accent = accentCol;
    p.accentText = sys.highlightText;
    p.accentMuted = sys.grayText;
    p.focusRing = focusCol;

    p.text = sys.windowText;
    p.subText = sys.windowText;
    p.ok = accentCol;
    p.warn = focusCol;
    p.err = focusCol;

    p.faceBg = sys.window;
    p.meterTrack = sys.window;
    p.micBarActive = accentCol;
    p.micBarMuted = sys.grayText;
    p.micZoneGreen = accentCol;
    p.micZoneYellow = focusCol;
    p.micZoneRed = focusCol;
    p.micPeakMarker = sys.windowText;
    p.micMeterTick = borderCol;
    p.spkBar = accentCol;
    p.eyeIdle = sys.windowText;
    p.eyeConnected = sys.windowText;
    p.eyeMuted = sys.grayText;
    p.eyeEchoBlocked = sys.windowText;
    p.ringMuted = sys.grayText;
    p.ringEchoBlocked = focusCol;
    p.ringIdle = sys.windowText;
    p.ringConnected = accentCol;
    p.echoBlocked = focusCol;

    p.bannerBg = sys.window;
    p.bannerHeader = sys.window;
    p.bannerBorder = focusCol;
    p.bannerSep = borderCol;

    p.sliderTrack = sys.window;
    p.sliderTrackBorder = borderCol;
    p.sliderActive = accentCol;
    p.sliderThumbFill = sys.window;
    p.sliderThumbInner = accentCol;
    p.sliderThumbBorder = borderCol;
    p.sliderThumbBorderHot = focusCol;

    return p;
}

} // namespace nomi
