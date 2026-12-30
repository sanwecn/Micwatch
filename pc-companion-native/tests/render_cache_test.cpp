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

} // namespace

int main() {
    testHeaderStaticCacheKeyTransitions();
    testDpiResourceCacheTransitions();
    testHaloPenCacheTransitions();
    testThemeGenerationCacheInvalidation();
    testSensorRenderCacheTransitions();
    std::printf("ALL RENDER CACHE TESTS PASSED\n");
    return 0;
}
