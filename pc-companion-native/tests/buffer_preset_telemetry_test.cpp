// Unit tests for persisted three-tier buffer presets and lock-free dropout telemetry.
// Build & run on Linux:
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/buffer_preset_telemetry_test.cpp -o /tmp/buffer_preset_telemetry_test && /tmp/buffer_preset_telemetry_test
//   clang++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/buffer_preset_telemetry_test.cpp -o /tmp/buffer_preset_telemetry_test && /tmp/buffer_preset_telemetry_test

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

    // Exact names, case-insensitivity, whitespace trimming, and numeric fallback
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

    // Missing or invalid values fall back to Balanced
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
    assert(nomi::computeMaxLatencySamples(BufferPreset::Low, 48000u, false) == 2880u); // 60 ms

    BufferPresetTuning balUsb = nomi::getBufferPresetTuning(BufferPreset::Balanced, false);
    assert(std::fabs(balUsb.targetMs - 14.0f) < 1e-5f);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Balanced, 48000u, false) == 4000u); // ~83.3 ms (48000 / 12)

    BufferPresetTuning stbUsb = nomi::getBufferPresetTuning(BufferPreset::Stable, false);
    assert(std::fabs(stbUsb.targetMs - 24.0f) < 1e-5f);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Stable, 48000u, false) == 5760u); // 120 ms

    // Wireless (16 kHz)
    BufferPresetTuning lowWifi = nomi::getBufferPresetTuning(BufferPreset::Low, true);
    assert(std::fabs(lowWifi.targetMs - 25.0f) < 1e-5f);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Low, 16000u, true) == 1920u); // 120 ms

    BufferPresetTuning balWifi = nomi::getBufferPresetTuning(BufferPreset::Balanced, true);
    assert(std::fabs(balWifi.targetMs - 45.0f) < 1e-5f);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Balanced, 16000u, true) == 3200u); // 200 ms (16000 / 5)

    BufferPresetTuning stbWifi = nomi::getBufferPresetTuning(BufferPreset::Stable, true);
    assert(std::fabs(stbWifi.targetMs - 100.0f) < 1e-5f);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Stable, 16000u, true) == 5120u); // 320 ms

    // All caps stay well below AudioRingBuffer::kCap (32768) even at 48 kHz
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
    constexpr size_t kMaxLat = 2880; // Low USB cap (60 ms @ 48 kHz)

    // Pushing up to cap causes zero overflow drops
    for (int i = 0; i < 6; ++i) {
        rb.push(frame.data(), frame.size(), kMaxLat);
    }
    assert(rb.available() == 2880u);
    assert(rb.overflowDrops() == 0u);

    // Next push exceeds cap -> trims to kMaxLat/2 and increments overflowDrops once
    rb.push(frame.data(), frame.size(), kMaxLat);
    assert(rb.overflowDrops() == 1u);
    assert(rb.available() == kMaxLat / 2);

    // Pushing again within cap does not increment overflowDrops
    rb.push(frame.data(), frame.size(), kMaxLat);
    assert(rb.overflowDrops() == 1u);

    // Trigger a second overflow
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

    // Pulling while unprimed must NOT count as underrun
    for (int i = 0; i < 5; ++i) {
        resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    }
    assert(resampler.underruns() == 0u);

    // Prime buffer (14 ms @ 48 kHz = 672 samples; push 2 frames = 960 samples)
    rb.push(in.data(), in.size(), 4000u);
    rb.push(in.data(), in.size(), 4000u);

    // First pull plays smoothly while primed
    resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    assert(resampler.underruns() == 0u);

    // Next pull depletes the active buffer -> counts 1 underrun
    resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    assert(resampler.underruns() == 1u);

    // Subsequent pulls while unprimed/empty must NOT keep incrementing underruns
    for (int i = 0; i < 10; ++i) {
        resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    }
    assert(resampler.underruns() == 1u);

    // Simulate mute / TYPE_HEARTBEAT / echo-interlock suppression:
    // Re-prime buffer, then drain with countUnderruns = false -> must NOT increment!
    rb.push(in.data(), in.size(), 4000u);
    rb.push(in.data(), in.size(), 4000u);
    resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    assert(resampler.underruns() == 1u);

    // Now intentional mute/interlock suppresses underrun counting while buffer drains
    resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, false);
    resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, false);
    assert(resampler.underruns() == 1u);

    // Live targetMs change (e.g., Balanced 45ms -> Stable 100ms wireless) works without reset
    rb.clear();
    resampler.reset();
    std::vector<float> wirelessIn(320, 0.2f); // 20 ms @ 16 kHz
    std::vector<float> wirelessOut(480, 0.0f); // 10 ms @ 48 kHz
    for (int i = 0; i < 6; ++i) {
        rb.push(wirelessIn.data(), wirelessIn.size(), 5120u); // 120 ms buffered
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

    // Advance to t = 32s -> t = 2s bucket (2 ovf, 3 und) ages out, leaving only t = 15s bucket (0 ovf, 1 und)
    s = tracker.update(32000ULL, 2u, 4u);
    assert(s.overflowDrops == 0u && s.underruns == 1u && s.total() == 1u);

    // Advance to t = 46s -> all dropouts aged out, count drops back to zero
    s = tracker.update(46000ULL, 2u, 4u);
    assert(s.overflowDrops == 0u && s.underruns == 0u && s.total() == 0u);

    // Reset re-baselines against current monotonic totals
    s = tracker.update(47000ULL, 5u, 7u);
    assert(s.total() == 6u);
    tracker.reset(5u, 7u);
    s = tracker.update(48000ULL, 5u, 7u);
    assert(s.total() == 0u);

    std::printf("[PASS] dsp.hpp RollingDropoutTracker sliding window decay and reset\n");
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
