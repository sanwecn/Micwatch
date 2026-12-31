// Unit tests for static header bitmap and DPI-scoped render cache invalidation keys.

#include "../src/render_cache.hpp"

#include <cassert>
#include <cstdio>

namespace {

void testHeaderStaticCacheKeyTransitions() {
    nomi::HeaderStaticCacheState state;

    // Initial state always requires a build
    assert(!state.valid);
    assert(state.needsRebuild(488, 134, 96, false, true));

    // After marking built, steady-state frames at identical parameters do not rebuild
    state.markBuilt(488, 134, 96, false, true);
    assert(state.valid);
    for (int frame = 0; frame < 100; ++frame) {
        assert(!state.needsRebuild(488, 134, 96, false, true));
    }

    // Width change triggers rebuild
    assert(state.needsRebuild(500, 134, 96, false, true));
    state.markBuilt(500, 134, 96, false, true);
    assert(!state.needsRebuild(500, 134, 96, false, true));

    // Height change triggers rebuild
    assert(state.needsRebuild(500, 148, 96, false, true));
    state.markBuilt(500, 148, 96, false, true);
    assert(!state.needsRebuild(500, 148, 96, false, true));

    // DPI change (e.g. 96 -> 144 for 150% DPI) triggers rebuild
    assert(state.needsRebuild(500, 148, 144, false, true));
    state.markBuilt(500, 148, 144, false, true);
    assert(!state.needsRebuild(500, 148, 144, false, true));

    // showSpeakerMeter toggle (compact <-> duplex) triggers rebuild even if dimensions were unchanged
    assert(state.needsRebuild(500, 148, 144, true, true));
    state.markBuilt(500, 148, 144, true, true);
    assert(!state.needsRebuild(500, 148, 144, true, true));

    // GDI+ availability change triggers rebuild
    assert(state.needsRebuild(500, 148, 144, true, false));
    state.markBuilt(500, 148, 144, true, false);
    assert(!state.needsRebuild(500, 148, 144, true, false));

    // Explicit invalidation forces rebuild even for identical parameters
    state.invalidate();
    assert(!state.valid);
    assert(state.needsRebuild(500, 148, 144, true, false));

    std::printf("[PASS] HeaderStaticCacheState transitions on (width, height, dpi, showSpeakerMeter, gdiplusOk)\n");
}

void testDpiResourceCacheTransitions() {
    nomi::DpiResourceCacheState state;

    assert(!state.valid);
    assert(state.needsRebuild(96, true));

    state.markBuilt(96, true);
    assert(!state.needsRebuild(96, true));

    // DPI change triggers rebuild
    assert(state.needsRebuild(144, true));
    state.markBuilt(144, true);
    assert(!state.needsRebuild(144, true));

    // GDI+ fallback switch triggers rebuild
    assert(state.needsRebuild(144, false));
    state.markBuilt(144, false);
    assert(!state.needsRebuild(144, false));

    // Explicit invalidation forces rebuild
    state.invalidate();
    assert(!state.valid);
    assert(state.needsRebuild(144, false));

    std::printf("[PASS] DpiResourceCacheState transitions on (dpi, gdiplusOk) and explicit invalidation\n");
}

void testHaloPenCacheTransitions() {
    nomi::HaloPenCacheState state;

    const uint32_t colMuted = 0x007D7069u;
    const uint32_t colActive = 0x00FFDCDCu;

    assert(!state.valid);
    assert(state.needsUpdate(colMuted, 2));

    // Steady-state muted frames reuse the same HPEN
    state.markUpdated(colMuted, 2);
    assert(!state.needsUpdate(colMuted, 2));

    // Color change triggers update
    assert(state.needsUpdate(colActive, 2));
    state.markUpdated(colActive, 2);
    assert(!state.needsUpdate(colActive, 2));

    // Width change (idle -> connected or DPI change) triggers update
    assert(state.needsUpdate(colActive, 3));
    state.markUpdated(colActive, 3);
    assert(!state.needsUpdate(colActive, 3));

    // Explicit invalidation forces update
    state.invalidate();
    assert(!state.valid);
    assert(state.needsUpdate(colActive, 3));

    std::printf("[PASS] HaloPenCacheState transitions on (ringCol, ringWidth) and explicit invalidation\n");
}

void testThemeGenerationCacheInvalidation() {
    nomi::HeaderStaticCacheState headerState;
    headerState.markBuilt(488, 134, 96, false, true, 0);
    assert(!headerState.needsRebuild(488, 134, 96, false, true, 0));

    // Incrementing themeGen forces rebuild even when width/height/dpi/meter/gdiplus are unchanged
    assert(headerState.needsRebuild(488, 134, 96, false, true, 1));
    headerState.markBuilt(488, 134, 96, false, true, 1);
    assert(!headerState.needsRebuild(488, 134, 96, false, true, 1));
    assert(headerState.needsRebuild(488, 134, 96, false, true, 2));

    nomi::DpiResourceCacheState dpiState;
    dpiState.markBuilt(120, true, 0);
    assert(!dpiState.needsRebuild(120, true, 0));

    // Incrementing themeGen forces resource cache rebuild at identical DPI and GDI+ state
    assert(dpiState.needsRebuild(120, true, 1));
    dpiState.markBuilt(120, true, 1);
    assert(!dpiState.needsRebuild(120, true, 1));
    assert(dpiState.needsRebuild(120, true, 2));

    std::printf("[PASS] HeaderStaticCacheState and DpiResourceCacheState invalidate on themeGen transitions\n");
}

void testSensorRenderCacheTransitions() {
    nomi::DpiResourceCacheState sensorCacheState;

    // Initial state always requires building cached GDI+/GDI sensor resources
    assert(!sensorCacheState.valid);
    assert(sensorCacheState.needsRebuild(96, true, 0));

    // Steady-state repaints at identical (dpi, gdiplusOk, themeGen) perform zero rebuilds
    sensorCacheState.markBuilt(96, true, 0);
    for (int frame = 0; frame < 100; ++frame) {
        assert(!sensorCacheState.needsRebuild(96, true, 0));
    }

    // DPI transition (96 -> 120 -> 144) triggers rebuild once per DPI change
    assert(sensorCacheState.needsRebuild(120, true, 0));
    sensorCacheState.markBuilt(120, true, 0);
    assert(!sensorCacheState.needsRebuild(120, true, 0));

    assert(sensorCacheState.needsRebuild(144, true, 0));
    sensorCacheState.markBuilt(144, true, 0);
    assert(!sensorCacheState.needsRebuild(144, true, 0));

    // GDI+ -> GDI fallback -> GDI+ transitions trigger rebuilds
    assert(sensorCacheState.needsRebuild(144, false, 0));
    sensorCacheState.markBuilt(144, false, 0);
    assert(!sensorCacheState.needsRebuild(144, false, 0));

    assert(sensorCacheState.needsRebuild(144, true, 0));
    sensorCacheState.markBuilt(144, true, 0);
    assert(!sensorCacheState.needsRebuild(144, true, 0));

    // themeGeneration transitions (e.g. Dark -> High Contrast -> Dark) trigger rebuilds
    assert(sensorCacheState.needsRebuild(144, true, 1));
    sensorCacheState.markBuilt(144, true, 1);
    assert(!sensorCacheState.needsRebuild(144, true, 1));
    assert(sensorCacheState.needsRebuild(144, true, 2));
    sensorCacheState.markBuilt(144, true, 2);
    assert(!sensorCacheState.needsRebuild(144, true, 2));

    // Explicit invalidation (WM_DPICHANGED / refreshTheme / release) forces rebuild
    sensorCacheState.invalidate();
    assert(!sensorCacheState.valid);
    assert(sensorCacheState.needsRebuild(144, true, 2));

    std::printf("[PASS] SensorRenderCache DpiResourceCacheState transitions on DPI, GDI+ fallback, and themeGen\n");
}

void testPaintBandIntersects() {
    // Representative stacked layout bands (half-open [top, bottom) intervals):
    // header: [0, 134), sensor: [136, 286), banner: [292, 380), wifiMismatch: [420, 452), monitorAccent: [510, 566)
    constexpr int headerTop = 0, headerBot = 134;
    constexpr int sensorTop = 136, sensorBot = 286;
    constexpr int bannerTop = 292, bannerBot = 380;
    constexpr int wifiTop = 420, wifiBot = 452;
    constexpr int monTop = 510, monBot = 566;

    // Sensor-only repaint (e.g. 16.7 Hz Room EQ calibration / live telemetry invalidation)
    assert(!nomi::paintBandIntersects(sensorTop, sensorBot, headerTop, headerBot));
    assert(nomi::paintBandIntersects(sensorTop, sensorBot, sensorTop, sensorBot));
    assert(!nomi::paintBandIntersects(sensorTop, sensorBot, bannerTop, bannerBot));
    assert(!nomi::paintBandIntersects(sensorTop, sensorBot, wifiTop, wifiBot));
    assert(!nomi::paintBandIntersects(sensorTop, sensorBot, monTop, monBot));

    // Header-only repaint culls all lower bands
    assert(nomi::paintBandIntersects(0, headerBot, headerTop, headerBot));
    assert(!nomi::paintBandIntersects(0, headerBot, sensorTop, sensorBot));
    assert(!nomi::paintBandIntersects(0, headerBot, bannerTop, bannerBot));

    // Touching half-open edges do not intersect
    assert(!nomi::paintBandIntersects(0, 100, 100, 200));
    assert(!nomi::paintBandIntersects(200, 300, 100, 200));
    assert(!nomi::paintBandIntersects(100, 200, 200, 300));
    assert(!nomi::paintBandIntersects(100, 200, 0, 100));

    // 1px and partial overlaps intersect
    assert(nomi::paintBandIntersects(99, 101, 100, 200));
    assert(nomi::paintBandIntersects(199, 201, 100, 200));
    assert(nomi::paintBandIntersects(50, 150, 100, 200));
    assert(nomi::paintBandIntersects(150, 250, 100, 200));
    assert(nomi::paintBandIntersects(120, 180, 100, 200));
    assert(nomi::paintBandIntersects(100, 200, 120, 180));

    // Full-window repaint intersects all non-empty bands
    assert(nomi::paintBandIntersects(0, 700, headerTop, headerBot));
    assert(nomi::paintBandIntersects(0, 700, sensorTop, sensorBot));
    assert(nomi::paintBandIntersects(0, 700, bannerTop, bannerBot));
    assert(nomi::paintBandIntersects(0, 700, wifiTop, wifiBot));
    assert(nomi::paintBandIntersects(0, 700, monTop, monBot));

    // Empty or inverted paint rects and bands never intersect
    assert(!nomi::paintBandIntersects(150, 150, 100, 200));
    assert(!nomi::paintBandIntersects(180, 120, 100, 200));
    assert(!nomi::paintBandIntersects(0, 700, 200, 200));
    assert(!nomi::paintBandIntersects(0, 700, 250, 200));
    assert(!nomi::paintBandIntersects(0, 0, 0, 0));

    std::printf("[PASS] paintBandIntersects culling for sensor-only, touching edges, partial, full, and empty bands\n");
}

} // namespace

int main() {
    testHeaderStaticCacheKeyTransitions();
    testDpiResourceCacheTransitions();
    testHaloPenCacheTransitions();
    testThemeGenerationCacheInvalidation();
    testSensorRenderCacheTransitions();
    testPaintBandIntersects();
    std::printf("ALL RENDER CACHE TESTS PASSED\n");
    return 0;
}
