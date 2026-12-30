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

void testRingBufferWrapAroundAndZeroCountPush() {
    AudioRingBuffer rb;

    // count == 0 is a safe no-op even with nullptr
    rb.push(nullptr, 0u, 4096u);
    assert(rb.available() == 0u);
    assert(rb.overflowDrops() == 0u);

    // Advance write/read indices close to the end of kCap (32768) so the next push wraps around
    constexpr size_t kChunk = 1024;
    std::vector<float> dummy(kChunk, 0.0f);
    for (size_t pushed = 0; pushed + kChunk < AudioRingBuffer::kCap - 300; pushed += kChunk) {
        rb.push(dummy.data(), kChunk, AudioRingBuffer::kCap - 1);
        rb.advance(kChunk);
    }
    assert(rb.available() == 0u);
    assert(rb.readIndex() > AudioRingBuffer::kCap - 1400);

    // Push a ramp of 2000 samples that straddles the kCap boundary
    constexpr size_t kWrapCount = 2000;
    std::vector<float> ramp(kWrapCount);
    for (size_t i = 0; i < kWrapCount; ++i) {
        ramp[i] = static_cast<float>(i) * 0.0005f - 0.5f;
    }
    rb.push(ramp.data(), kWrapCount, AudioRingBuffer::kCap - 1);
    assert(rb.available() == kWrapCount);

    const size_t base = rb.readIndex();
    const float* raw = rb.data();
    for (size_t i = 0; i < kWrapCount; ++i) {
        float peeked = rb.peekAt(i);
        float direct = raw[(base + i) & AudioRingBuffer::kMask];
        assert(std::fabs(peeked - ramp[i]) < 1e-6f);
        assert(std::fabs(direct - ramp[i]) < 1e-6f);
    }

    // Pull across the ring wrap-around boundary using DriftResampler fast path
    DriftResampler resampler;
    std::vector<float> out(480, 0.0f);
    resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    assert(resampler.underruns() == 0u);
    for (size_t i = 0; i < out.size(); ++i) {
        assert(out[i] >= -0.51f && out[i] <= 0.51f);
    }

    // Pushing >= kCap samples must clamp to kCap - 1 (not wrap available() to 0)
    AudioRingBuffer fullRb;
    std::vector<float> oversized(AudioRingBuffer::kCap + 16, 0.25f);
    oversized.back() = 0.75f;
    fullRb.push(oversized.data(), oversized.size(), AudioRingBuffer::kCap - 1);
    assert(fullRb.available() == AudioRingBuffer::kCap - 1);
    assert(std::fabs(fullRb.peekAt(AudioRingBuffer::kCap - 2) - 0.75f) < 1e-6f);

    std::printf("[PASS] dsp.hpp AudioRingBuffer wrap-around push and zero-count no-op\n");
}

void testDriftResamplerUnderrunFadeOut() {
    AudioRingBuffer rb;
    DriftResampler resampler;

    // Prime with constant 0.8f samples so the first pull primes and leaves < 480 samples
    std::vector<float> in(700, 0.8f);
    rb.push(in.data(), in.size(), 4000u);

    std::vector<float> out1(480, 0.0f);
    resampler.pull(rb, out1.data(), out1.size(), 48000u, 48000u, 14.0f, true);
    assert(resampler.underruns() == 0u);
    assert(std::fabs(out1[479] - 0.8f) < 1e-4f);

    // Next pull depletes the remaining ~220 samples mid-frame and must smoothly fade out at 0.90x per sample
    std::vector<float> out2(480, 0.0f);
    resampler.pull(rb, out2.data(), out2.size(), 48000u, 48000u, 14.0f, true);
    assert(resampler.underruns() == 1u);
    assert(std::fabs(out2[0] - 0.8f) < 1e-4f);
    // Tail of out2 must have decayed smoothly toward zero
    assert(out2[479] > 0.0f && out2[479] < 1e-4f);
    for (size_t i = 250; i + 1 < out2.size(); ++i) {
        assert(out2[i + 1] <= out2[i] + 1e-6f);
    }

    std::printf("[PASS] dsp.hpp DriftResampler mid-frame underrun fade-out\n");
}

void testAntiAliasDownsamplerChunkedEquivalence() {
    constexpr size_t kTotalIn = 1440;
    std::vector<float> signal(kTotalIn);
    for (size_t i = 0; i < kTotalIn; ++i) {
        signal[i] = 0.6f * std::sin(2.0f * 3.14159265f * 700.0f * static_cast<float>(i) / 48000.0f) +
                    0.25f * std::cos(2.0f * 3.14159265f * 3100.0f * static_cast<float>(i) / 48000.0f);
    }

    auto verifyChunked = [&](uint32_t srcRate, uint32_t dstRate, float gain) {
        nomi::AntiAliasDownsampler single;
        std::vector<int16_t> expected(kTotalIn, 0);
        size_t expectedN =
            single.process(signal.data(), kTotalIn, srcRate, expected.data(), expected.size(), dstRate, gain);
        assert(expectedN > 0);

        // Process the exact same signal in irregular chunks including sizes < 6 (1, 2, 3, 5, 6, 7, 13, 64, ...)
        const size_t chunkPattern[] = {1, 2, 3, 5, 6, 7, 1, 4, 13, 2, 64, 5, 128, 3, 256};
        nomi::AntiAliasDownsampler chunked;
        std::vector<int16_t> actual;
        actual.reserve(expectedN);
        std::vector<int16_t> tmp(kTotalIn, 0);

        size_t offset = 0;
        size_t patIdx = 0;
        while (offset < kTotalIn) {
            size_t len =
                std::min(chunkPattern[patIdx % (sizeof(chunkPattern) / sizeof(chunkPattern[0]))], kTotalIn - offset);
            ++patIdx;
            size_t produced =
                chunked.process(signal.data() + offset, len, srcRate, tmp.data(), tmp.size(), dstRate, gain);
            actual.insert(actual.end(), tmp.begin(), tmp.begin() + static_cast<ptrdiff_t>(produced));
            offset += len;
        }

        assert(actual.size() == expectedN);
        for (size_t i = 0; i < expectedN; ++i) {
            assert(actual[i] == expected[i]);
        }
    };

    // Integer decimation ratio (48 kHz -> 16 kHz, ratio = 3)
    verifyChunked(48000u, 16000u, 1.0f);
    verifyChunked(48000u, 16000u, 1.5f);
    // Non-integer decimation ratio (44.1 kHz -> 16 kHz, ratio = 2.75625)
    verifyChunked(44100u, 16000u, 1.0f);
    verifyChunked(44100u, 16000u, 0.8f);

    std::printf("[PASS] dsp.hpp AntiAliasDownsampler chunked output equivalence (integer & non-integer ratios)\n");
}

void testEffectiveTargetBufferFor20msUsbPackets() {
    // 20ms USB frames (960 samples @ 48 kHz) must raise effective target above 20ms + headroom
    // while preserving wireless presets and staying below ring overflow limits.
    const float lowUsb = nomi::effectiveTargetBufferMs(BufferPreset::Low, false, 960u, 48000u);
    const float balUsb = nomi::effectiveTargetBufferMs(BufferPreset::Balanced, false, 960u, 48000u);
    const float stbUsb = nomi::effectiveTargetBufferMs(BufferPreset::Stable, false, 960u, 48000u);
    assert(std::fabs(lowUsb - 26.0f) < 1e-4f);
    assert(std::fabs(balUsb - 30.0f) < 1e-4f);
    assert(std::fabs(stbUsb - 34.0f) < 1e-4f);

    // Wireless presets with 20ms frames (320 samples @ 16 kHz)
    assert(std::fabs(nomi::effectiveTargetBufferMs(BufferPreset::Balanced, true, 320u, 16000u) - 45.0f) < 1e-4f);
    assert(std::fabs(nomi::effectiveTargetBufferMs(BufferPreset::Stable, true, 320u, 16000u) - 100.0f) < 1e-4f);

    // Simulate 2 seconds of 20ms USB packets with 10ms WASAPI pulls on all 3 presets -> 0 underruns, 0 overflows
    std::vector<float> pkt(960, 0.25f);
    std::vector<float> out(480, 0.0f);
    for (BufferPreset preset : {BufferPreset::Low, BufferPreset::Balanced, BufferPreset::Stable}) {
        AudioRingBuffer rb;
        DriftResampler rs;
        const size_t cap = nomi::computeMaxLatencySamples(preset, 48000u, false);
        const float targetMs = nomi::effectiveTargetBufferMs(preset, false, pkt.size(), 48000u);
        for (int frame = 0; frame < 100; ++frame) {
            rb.push(pkt.data(), pkt.size(), cap);
            rs.pull(rb, out.data(), out.size(), 48000u, 48000u, targetMs, true);
            rs.pull(rb, out.data(), out.size(), 48000u, 48000u, targetMs, true);
        }
        assert(rb.overflowDrops() == 0u);
        assert(rs.underruns() == 0u);
    }

    std::printf("[PASS] protocol.hpp effectiveTargetBufferMs prevents 20ms USB packet underruns\n");
}

} // namespace

int main() {
    testConfigPresetParsingAndDefaults();
    testPresetTuningAndCapBounds();
    testRingBufferOverflowDropCounting();
    testDriftResamplerUnderrunAndSuppression();
    testRollingDropoutTracker();
    testRingBufferWrapAroundAndZeroCountPush();
    testDriftResamplerUnderrunFadeOut();
    testAntiAliasDownsamplerChunkedEquivalence();
    testEffectiveTargetBufferFor20msUsbPackets();

    std::printf("ALL BUFFER PRESET & DROPOUT TELEMETRY TESTS PASSED\n");
    return 0;
}
