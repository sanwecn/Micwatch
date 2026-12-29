// Unit tests for persisted three-tier buffer presets and lock-free dropout telemetry.

#include "../src/config.hpp"
#include "../src/dsp.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

using nomi::AudioRingBuffer;
using nomi::BufferPreset;
using nomi::BufferPresetTuning;
using nomi::DriftResampler;
using nomi::DropoutStats;
using nomi::RollingDropoutTracker;

void testConfigPresetParsingAndDefaults() {
    nomi::AppConfig cfg;
    assert(cfg.bufferPreset == BufferPreset::Balanced);

    assert(std::wstring(nomi::bufferPresetToString(BufferPreset::Low)) == L"low");
    assert(std::wstring(nomi::bufferPresetToString(BufferPreset::Balanced)) == L"balanced");
    assert(std::wstring(nomi::bufferPresetToString(BufferPreset::Stable)) == L"stable");

    assert(nomi::parseBufferPreset(L"low") == BufferPreset::Low);
    assert(nomi::parseBufferPreset(L"LOW") == BufferPreset::Low);
    assert(nomi::parseBufferPreset(L"  Low \t ") == BufferPreset::Low);
    assert(nomi::parseBufferPreset(L"0") == BufferPreset::Low);

    assert(nomi::parseBufferPreset(L"balanced") == BufferPreset::Balanced);
    assert(nomi::parseBufferPreset(L"Balanced") == BufferPreset::Balanced);
    assert(nomi::parseBufferPreset(L"1") == BufferPreset::Balanced);

    assert(nomi::parseBufferPreset(L"stable") == BufferPreset::Stable);
    assert(nomi::parseBufferPreset(L"STABLE") == BufferPreset::Stable);
    assert(nomi::parseBufferPreset(L"  stable\r\n") == BufferPreset::Stable);
    assert(nomi::parseBufferPreset(L"2") == BufferPreset::Stable);

    assert(nomi::parseBufferPreset(L"") == BufferPreset::Balanced);
    assert(nomi::parseBufferPreset(L"   ") == BufferPreset::Balanced);
    assert(nomi::parseBufferPreset(L"ultra") == BufferPreset::Balanced);
    assert(nomi::parseBufferPreset(L"-1") == BufferPreset::Balanced);
    assert(nomi::parseBufferPreset(L"3") == BufferPreset::Balanced);
    assert(nomi::parseBufferPreset(L"fast") == BufferPreset::Balanced);

    std::printf("[PASS] config.hpp buffer preset parsing, serialization, and fallback defaults\n");
}

void testPresetTuningAndCapBounds() {
    // USB (48 kHz)
    BufferPresetTuning lowUsb = nomi::getBufferPresetTuning(BufferPreset::Low, false);
    assert(std::fabs(lowUsb.targetMs - 10.0f) < 1e-5f);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Low, 48000u, false) == 2880u);

    BufferPresetTuning balUsb = nomi::getBufferPresetTuning(BufferPreset::Balanced, false);
    assert(std::fabs(balUsb.targetMs - 14.0f) < 1e-5f);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Balanced, 48000u, false) == 4000u);

    BufferPresetTuning stbUsb = nomi::getBufferPresetTuning(BufferPreset::Stable, false);
    assert(std::fabs(stbUsb.targetMs - 24.0f) < 1e-5f);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Stable, 48000u, false) == 5760u);

    // Wireless (16 kHz)
    BufferPresetTuning lowWifi = nomi::getBufferPresetTuning(BufferPreset::Low, true);
    assert(std::fabs(lowWifi.targetMs - 25.0f) < 1e-5f);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Low, 16000u, true) == 1920u);

    BufferPresetTuning balWifi = nomi::getBufferPresetTuning(BufferPreset::Balanced, true);
    assert(std::fabs(balWifi.targetMs - 45.0f) < 1e-5f);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Balanced, 16000u, true) == 3200u);

    BufferPresetTuning stbWifi = nomi::getBufferPresetTuning(BufferPreset::Stable, true);
    assert(std::fabs(stbWifi.targetMs - 100.0f) < 1e-5f);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Stable, 16000u, true) == 5120u);

    for (BufferPreset p : {BufferPreset::Low, BufferPreset::Balanced, BufferPreset::Stable}) {
        for (bool wireless : {false, true}) {
            size_t cap16 = nomi::computeMaxLatencySamples(p, 16000u, wireless);
            size_t cap48 = nomi::computeMaxLatencySamples(p, 48000u, wireless);
            assert(cap16 >= 1024u && cap16 < AudioRingBuffer::kCap / 2);
            assert(cap48 >= 1024u && cap48 < AudioRingBuffer::kCap / 2);
        }
    }

    std::printf("[PASS] protocol.hpp preset targets and overflow caps within kCap bounds\n");
}

void testRingBufferOverflowDropCounting() {
    AudioRingBuffer rb;
    assert(rb.overflowDrops() == 0u);

    std::vector<float> frame(480, 0.25f);
    constexpr size_t kMaxLat = 2880;

    for (int i = 0; i < 6; ++i) {
        rb.push(frame.data(), frame.size(), kMaxLat);
    }
    assert(rb.available() == 2880u);
    assert(rb.overflowDrops() == 0u);

    rb.push(frame.data(), frame.size(), kMaxLat);
    assert(rb.overflowDrops() == 1u);
    assert(rb.available() == kMaxLat / 2);

    rb.push(frame.data(), frame.size(), kMaxLat);
    assert(rb.overflowDrops() == 1u);

    for (int i = 0; i < 3; ++i) {
        rb.push(frame.data(), frame.size(), kMaxLat);
    }
    assert(rb.overflowDrops() == 2u);

    std::printf("[PASS] dsp.hpp AudioRingBuffer overflow drop counting\n");
}

void testDriftResamplerUnderrunAndSuppression() {
    AudioRingBuffer rb;
    DriftResampler resampler;
    std::vector<float> out(480, 0.0f);
    std::vector<float> in(480, 0.5f);

    for (int i = 0; i < 5; ++i) {
        resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    }
    assert(resampler.underruns() == 0u);

    rb.push(in.data(), in.size(), 4000u);
    rb.push(in.data(), in.size(), 4000u);

    resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    assert(resampler.underruns() == 0u);

    resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    assert(resampler.underruns() == 1u);

    for (int i = 0; i < 10; ++i) {
        resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    }
    assert(resampler.underruns() == 1u);

    rb.push(in.data(), in.size(), 4000u);
    rb.push(in.data(), in.size(), 4000u);
    resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    assert(resampler.underruns() == 1u);

    resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, false);
    resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, false);
    assert(resampler.underruns() == 1u);

    rb.clear();
    resampler.reset();
    std::vector<float> wirelessIn(320, 0.2f);
    std::vector<float> wirelessOut(480, 0.0f);
    for (int i = 0; i < 6; ++i) {
        rb.push(wirelessIn.data(), wirelessIn.size(), 5120u);
    }
    float bufMs = resampler.pull(rb, wirelessOut.data(), wirelessOut.size(), 16000u, 48000u, 100.0f, true);
    assert(bufMs > 90.0f);
    assert(resampler.underruns() == 1u);

    std::printf("[PASS] dsp.hpp DriftResampler active underrun counting and mute/interlock suppression\n");
}

void testRollingDropoutTracker() {
    RollingDropoutTracker tracker;
    DropoutStats s = tracker.update(1000ULL, 0u, 0u);
    assert(s.overflowDrops == 0u && s.underruns == 0u && s.total() == 0u);

    // Record 2 overflows and 3 underruns at t = 2s
    s = tracker.update(2000ULL, 2u, 3u);
    assert(s.overflowDrops == 2u && s.underruns == 3u && s.total() == 5u);

    // Record 1 more underrun at t = 15s (still within 30s window)
    s = tracker.update(15000ULL, 2u, 4u);
    assert(s.overflowDrops == 2u && s.underruns == 4u && s.total() == 6u);

    // Advance to t = 32s -> t = 2s bucket ages out, leaving only t = 15s bucket
    s = tracker.update(32000ULL, 2u, 4u);
    assert(s.overflowDrops == 0u && s.underruns == 1u && s.total() == 1u);

    // Advance to t = 46s -> all dropouts aged out
    s = tracker.update(46000ULL, 2u, 4u);
    assert(s.overflowDrops == 0u && s.underruns == 0u && s.total() == 0u);

    // Simulate long tray hide (>= 30s gap) with stale unmonitored deltas -> cleared cleanly
    s = tracker.update(47000ULL, 5u, 7u);
    assert(s.total() == 6u);
    s = tracker.update(120000ULL, 9u, 11u);
    assert(s.overflowDrops == 0u && s.underruns == 0u && s.total() == 0u);

    // Fresh dropout after resume counts normally
    s = tracker.update(121000ULL, 10u, 12u);
    assert(s.overflowDrops == 1u && s.underruns == 1u && s.total() == 2u);

    // Reset re-baselines against current monotonic totals
    tracker.reset(10u, 12u);
    s = tracker.update(122000ULL, 10u, 12u);
    assert(s.total() == 0u);

    std::printf("[PASS] dsp.hpp RollingDropoutTracker sliding window decay, long-hide reset, and reset\n");
}

} // namespace

int main() {
    testConfigPresetParsingAndDefaults();
    testPresetTuningAndCapBounds();
    testRingBufferOverflowDropCounting();
    testDriftResamplerUnderrunAndSuppression();
    testRollingDropoutTracker();

    std::printf("ALL BUFFER PRESET & DROPOUT TELEMETRY TESTS PASSED\n");
    return 0;
}
