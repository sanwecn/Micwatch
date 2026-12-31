// Unit tests for persisted three-tier buffer presets and lock-free dropout telemetry.

#include "../src/config.hpp"
#include "../src/dsp.hpp"

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <thread>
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

void testWirelessJitterReserve() {
    nomi::PacketJitterReserve reserve;
    constexpr float base = 45.0f;
    uint64_t now = 1000;
    assert(reserve.observe(base, now) == 80.0f);
    for (unsigned i = 0; i < 100; ++i) reserve.observe(base, now += 20000);
    assert(std::fabs(reserve.observe(base, now += 20000) - 77.98f) < 0.01f);
    assert(reserve.observe(base, now += 65000) == 80.0f);
    assert(reserve.observe(base, now += 1000) > 79.9f);
    assert(reserve.observe(base, now += 110000) == 85.0f);
    for (unsigned i = 0; i < 2100; ++i) reserve.observe(base, now += 20000);
    assert(reserve.observe(base, now += 20000) == base);
    assert(reserve.observe(base, now += 32000) == 80.0f);
    assert(reserve.observe(base, now += 500000) == 80.0f);
    reserve.reset();
    assert(reserve.observe(base, now += 65000) == 80.0f);

    // Every few seconds the next three packets arrive together, 60 ms
    // after the last one, as seen in wireless capture traces.
    reserve.reset();
    AudioRingBuffer ring;
    DriftResampler rs;
    float in[960], out[480];
    std::fill_n(in, 960, 0.25f);
    const size_t cap = nomi::computeMaxLatencySamples(BufferPreset::Balanced, 48000, true);
    float target = base;
    for (unsigned i = 0; i < 6000; ++i) {
        if (i % 2 == 0) {
            const unsigned phase = i % 400;
            const unsigned count = phase == 204 ? 3 : (phase == 200 || phase == 202 ? 0 : 1);
            for (unsigned j = 0; j < count; ++j) {
                target = reserve.observe(base, i * 10000ULL + 1000 + j * 150);
                ring.push(in, 960, cap);
            }
        }
        rs.pull(ring, out, 480, 48000, 48000, target);
        if (i >= 7) assert(out[0] > 0.24f && out[479] > 0.24f);
    }
    assert(rs.underruns() == 0);
    assert(ring.overflowDrops() == 0);
    std::printf("[PASS] Balanced wireless jitter reserve, cap, decay and reconnect\n");
}

void testBatchedUsbCadence() {
    nomi::UsbPacketCadence cadence;
    constexpr uint32_t rate = 48000;
    constexpr size_t packet = 480;
    for (unsigned i = 0; i < 100; ++i) {
        assert(cadence.observe(packet, rate, i * 10000ULL) == packet);
    }
    // A delayed packet alone must not turn into a large latency target.
    assert(cadence.observe(packet, rate, 1200000) == packet);
    assert(cadence.observe(packet, rate, 1200060) == 2 * packet);
    assert(cadence.observe(packet, rate, 1220000) == 2 * packet);
    for (unsigned i = 1; i <= 210; ++i) cadence.observe(packet, rate, 1220000 + i * 10000ULL);
    assert(cadence.observe(packet, rate, 3330000) == packet);
    assert(cadence.observe(packet, rate, 3330100) == 2 * packet);
    assert(cadence.observe(960, rate, 3330200) == 960);
    assert(cadence.observe(packet, rate, 3330300) == packet);
    cadence.reset();

    // Every other packet follows its partner immediately. Move a whole
    // batch across the render deadline periodically, then catch up.
    AudioRingBuffer ring;
    DriftResampler rs;
    float in[packet], out[2 * packet];
    std::fill_n(in, packet, 0.25f);
    float target = 14.0f;
    constexpr auto preset = BufferPreset::Balanced;
    const size_t cap = nomi::computeMaxLatencySamples(preset, rate, false);
    for (unsigned i = 0; i < 6000; ++i) {
        const bool late = (i / 2) % 13 == 7;
        if (i % 2 == static_cast<unsigned>(late)) {
            const uint64_t at = (i / 2) * 20000ULL + (late ? 10500 : 9000);
            for (unsigned j = 0; j < 2; ++j) {
                const auto batch = cadence.observe(packet, rate, at + j * 50);
                target = nomi::effectiveTargetBufferMs(preset, false, batch, rate, batch > packet);
                if (j == 1) assert(target == 40.0f);
                ring.push(in, packet, cap);
            }
        }
        // Every 500 ms a render callback catches up by pulling 20 ms.
        if (i % 50 == 13) continue;
        const size_t pull = i % 50 == 14 ? 2 * packet : packet;
        rs.pull(ring, out, pull, rate, rate, target);
        if (i >= 4) {
            assert(out[0] > 0.24f && out[packet - 1] > 0.24f && out[pull - 1] > 0.24f);
            assert(ring.available() < 5 * packet);
        }
    }
    assert(rs.underruns() == 0);
    assert(ring.overflowDrops() == 0);
    std::printf("[PASS] Balanced USB paired reads, delayed batches and cadence recovery\n");
}

void testDesktopRenderReserve() {
    assert(nomi::desktopRenderTargetMs(14, false, false) == 14);
    assert(nomi::desktopRenderTargetMs(40, true, false) == 50);
    assert(nomi::desktopRenderTargetMs(45, false, true) == 45);
    assert(nomi::desktopRenderTargetMs(80, false, true) == 90);
    assert(nomi::desktopRenderTargetMs(85, false, true) == 95);

    AudioRingBuffer ring;
    DriftResampler rs;
    float in[960], out[960];
    std::fill_n(in, 960, 0.25f);
    // 80 ms used to exceed 85% of the 90 ms target. A 90 ms blackout
    // shortly after startup must be covered in full on both outputs.
    for (bool count : {true, false}) {
        for (int i = 0; i < 4; ++i) ring.push(in, 960, 6720);
        rs.pull(ring, out, 480, 48000, 48000, 90, count, true);
        assert(ring.available() == 3840 && out[479] == 0.0f);
        ring.push(in, 960, 6720);
        for (int i = 0; i < 9; ++i) {
            rs.pull(ring, out, 480, 48000, 48000, 90, count, true);
            assert(out[0] > 0.24f && out[479] > 0.24f);
        }
        assert(rs.underruns() == 0);
        ring.clear();
        rs.reset();
    }
    // A late first callback requests a full 20 ms. It needs interpolation
    // lookahead as well. The first packet must not be partially consumed.
    ring.push(in, 960, 4000);
    rs.pull(ring, out, 960, 48000, 48000, 14);
    assert(ring.available() == 960 && rs.underruns() == 0);
    assert(out[0] == 0 && out[959] == 0);
    ring.push(in, 960, 4000);
    rs.pull(ring, out, 960, 48000, 48000, 14);
    assert(out[0] > 0.24f && out[959] > 0.24f);
    assert(rs.underruns() == 0);

    // Repeated 40 ms gaps, followed by two batches, with concurrent
    // coalescing of two WASAPI wakes. Check the output, not just the counters.
    ring.clear();
    rs.reset();
    const float target = nomi::desktopRenderTargetMs(40, true, false);
    for (unsigned i = 0; i < 12000; ++i) {
        const unsigned phase = i % 100;
        if (i % 2 == 0 && phase != 80) ring.push(in, 960, 4000);
        if (phase == 82) ring.push(in, 960, 4000);
        if (phase == 80) continue;
        const size_t n = phase == 81 ? 960 : 480;
        rs.pull(ring, out, n, 48000, 48000, target);
        if (i >= 5) assert(out[0] > 0.24f && out[n - 1] > 0.24f);
    }
    assert(rs.underruns() == 0 && ring.overflowDrops() == 0);
    // A 60 ms gap followed by a 70 ms gap was observed when a notification
    // arrived. Replaying the burst must not hit the previous 83 ms hard cap.
    ring.clear();
    rs.reset();
    nomi::PacketJitterReserve reserve;
    const auto cap = nomi::computeMaxLatencySamples(BufferPreset::Balanced, 48000, false, true);
    assert(cap == 6720);
    float jitterTarget = 0;
    for (unsigned i = 0; i < 12000; ++i) {
        unsigned phase = i % 200;
        if (i % 2 == 0 && (phase < 80 || phase >= 92 || phase == 84)) {
            const unsigned packets = phase == 84 ? 3 : (phase == 92 ? 4 : 1);
            for (unsigned j = 0; j < packets; ++j) {
                jitterTarget =
                    nomi::desktopRenderTargetMs(reserve.observe(40, 1000 + i * 10000ULL + j * 100), true, false);
                ring.push(in, 960, cap);
            }
        }
        rs.pull(ring, out, 480, 48000, 48000, jitterTarget);
        if (i >= 7) assert(out[0] > 0.24f && out[479] > 0.24f);
    }
    assert(rs.underruns() == 0 && ring.overflowDrops() == 0);
    std::printf("[PASS] Desktop render priming, delayed pairs and coalesced callbacks\n");
}

void testRingBufferClearAndOverflowBetweenSnapshotAndCommit() {
    struct Case {
        uint32_t srcRate;
        size_t frameSamples;
        size_t consumedSamples;
        size_t maxLatencySamples;
        float targetMs;
    };
    const Case cases[] = {
        {48000u, 480u, 480u, 2880u, 14.0f},
        {16000u, 320u, 160u, 1920u, 25.0f},
    };

    for (const Case& c : cases) {
        // 1. Producer clear() lands between consumer readSnapshot() and commitRead()
        {
            AudioRingBuffer rb;
            std::vector<float> stale(c.frameSamples * 2, -0.75f);
            std::vector<float> fresh(c.frameSamples * 2, 0.50f);
            rb.push(stale.data(), stale.size(), c.maxLatencySamples);
            assert(rb.available() == stale.size());

            const AudioRingBuffer::ReadSnapshot snap = rb.readSnapshot();
            assert(snap.available == stale.size());

            rb.clear();
            assert(rb.available() == 0u);

            rb.commitRead(snap.readPos + c.consumedSamples);
            assert(rb.available() == 0u);
            assert(rb.overflowDrops() == 0u);

            rb.push(fresh.data(), fresh.size(), c.maxLatencySamples);
            assert(rb.available() == fresh.size());
            assert(rb.overflowDrops() == 0u);

            DriftResampler rs;
            std::vector<float> out(480, 0.0f);
            rs.pull(rb, out.data(), out.size(), c.srcRate, 48000u, c.targetMs, true);
            assert(rb.available() < c.maxLatencySamples);
            for (float s : out) {
                assert(s >= -1e-4f && s <= 0.55f);
            }
        }

        // 2. Producer clear() followed by fresh push() lands between readSnapshot() and commitRead()
        {
            AudioRingBuffer rb;
            std::vector<float> stale(c.frameSamples * 2, -0.75f);
            std::vector<float> fresh(c.frameSamples, 0.60f);
            rb.push(stale.data(), stale.size(), c.maxLatencySamples);

            const AudioRingBuffer::ReadSnapshot snap = rb.readSnapshot();
            rb.clear();
            rb.push(fresh.data(), fresh.size(), c.maxLatencySamples);
            assert(rb.available() == fresh.size());

            rb.commitRead(snap.readPos + c.consumedSamples);
            assert(rb.available() == fresh.size());
            assert(rb.overflowDrops() == 0u);
            for (size_t i = 0; i < fresh.size(); ++i) {
                assert(std::fabs(rb.peekAt(i) - 0.60f) < 1e-6f);
            }
        }

        // 3. Producer overflow drop lands between readSnapshot() and commitRead()
        {
            AudioRingBuffer rb;
            std::vector<float> stale(c.frameSamples, -0.50f);
            std::vector<float> fresh(c.frameSamples, 0.40f);
            while (rb.available() + c.frameSamples <= c.maxLatencySamples) {
                rb.push(stale.data(), stale.size(), c.maxLatencySamples);
            }
            assert(rb.available() == c.maxLatencySamples);
            assert(rb.overflowDrops() == 0u);

            const AudioRingBuffer::ReadSnapshot snap = rb.readSnapshot();
            rb.push(fresh.data(), fresh.size(), c.maxLatencySamples);
            assert(rb.overflowDrops() == 1u);
            assert(rb.available() == c.maxLatencySamples / 2);

            rb.commitRead(snap.readPos + c.consumedSamples);
            assert(rb.available() == c.maxLatencySamples / 2);
            assert(rb.overflowDrops() == 1u);
            assert(std::fabs(rb.peekAt(rb.available() - 1) - 0.40f) < 1e-6f);
        }
    }

    std::printf("[PASS] dsp.hpp AudioRingBuffer deterministic mid-pull clear and overflow (48kHz & 16kHz)\n");
}

void testReservedSamplesSurviveWrap() {
    AudioRingBuffer rb;
    std::vector<float> old(AudioRingBuffer::kCap - 1, 0.25f);
    rb.push(old.data(), old.size(), old.size());
    const auto snap = rb.beginRead();
    rb.clear();
    const float fresh[] = {-0.5f, -0.75f};
    rb.push(fresh, 2, old.size());
    assert(rb.overflowDrops() == 1);
    assert(rb.data()[snap.readPos & AudioRingBuffer::kMask] == 0.25f);
    rb.endRead(snap.readPos + 1);
    rb.push(fresh, 2, old.size());
    assert(rb.available() == 2);
    assert(rb.peekAt(0) == fresh[0] && rb.peekAt(1) == fresh[1]);
}

void testRingBufferConcurrentClearPushAndPull() {
    struct StressCase {
        uint32_t srcRate;
        size_t frameSamples;
        size_t maxLatencySamples;
        float targetMs;
    };
    const StressCase cases[] = {
        {48000u, 480u, 2880u, 14.0f},
        {16000u, 320u, 1920u, 25.0f},
    };

    for (const StressCase& c : cases) {
        AudioRingBuffer rb;
        DriftResampler rs;
        std::atomic<bool> stop{false};
        std::atomic<uint32_t> wrapViolations{0};
        std::atomic<uint32_t> badSamples{0};
        std::atomic<uint32_t> pullsCompleted{0};

        std::thread consumer([&]() {
            std::vector<float> out(480, 0.0f);
            while (!stop.load(std::memory_order_acquire) || pullsCompleted.load(std::memory_order_relaxed) < 200u) {
                float bufMs = rs.pull(rb, out.data(), out.size(), c.srcRate, 48000u, c.targetMs, false);
                size_t avail = rb.available();
                if (avail > c.maxLatencySamples || !std::isfinite(bufMs) || bufMs < 0.0f ||
                    bufMs > static_cast<float>(c.maxLatencySamples * 1000.0 / c.srcRate) + 1.0f) {
                    wrapViolations.fetch_add(1, std::memory_order_relaxed);
                }
                for (float s : out) {
                    if (!std::isfinite(s) || std::fabs(s) > 1.05f) {
                        badSamples.fetch_add(1, std::memory_order_relaxed);
                        break;
                    }
                }
                pullsCompleted.fetch_add(1, std::memory_order_relaxed);
                if (stop.load(std::memory_order_acquire)) {
                    break;
                }
            }
        });

        std::vector<float> frame(c.frameSamples, 0.25f);
        for (int iter = 0; iter < 4000; ++iter) {
            float val = (iter % 2 == 0) ? 0.25f : -0.25f;
            std::fill(frame.begin(), frame.end(), val);
            rb.push(frame.data(), frame.size(), c.maxLatencySamples);
            if ((iter % 17) == 0) {
                rb.clear();
            } else if ((iter % 31) == 0) {
                // Burst to exercise concurrent overflow drops
                for (int b = 0; b < 8; ++b) {
                    rb.push(frame.data(), frame.size(), c.maxLatencySamples);
                }
            }
            if ((iter % 64) == 0) {
                std::this_thread::yield();
            }
        }

        stop.store(true, std::memory_order_release);
        consumer.join();

        assert(wrapViolations.load() == 0u);
        assert(badSamples.load() == 0u);
        assert(rb.available() <= c.maxLatencySamples);
    }

    std::printf("[PASS] dsp.hpp AudioRingBuffer concurrent push/clear/pull stress (48kHz & 16kHz)\n");
}

void testSessionDropoutTrackerAcrossLongTrayHide() {
    AudioRingBuffer rb;
    DriftResampler resampler;
    RollingDropoutTracker rolling;
    nomi::SessionDropoutTracker session;

    // Seed baseline (simulates prior session activity before reset)
    std::vector<float> frame(480, 0.25f);
    std::vector<float> out(480, 0.0f);
    constexpr size_t kMaxLat = 2880;
    for (int i = 0; i < 7; ++i) {
        rb.push(frame.data(), frame.size(), kMaxLat);
    }
    assert(rb.overflowDrops() == 1u);

    // Session start resets both trackers to current monotonic totals
    rolling.reset(rb.overflowDrops(), resampler.underruns());
    session.reset(rb.overflowDrops(), resampler.underruns());
    DropoutStats initRoll = rolling.update(1000ULL, rb.overflowDrops(), resampler.underruns());
    DropoutStats initSess = session.sample(rb.overflowDrops(), resampler.underruns());
    assert(initRoll.total() == 0u && initSess.total() == 0u);

    // Generate 3 overflows and 2 underruns during a 45s minimized-to-tray gap (no UI polling)
    for (int ov = 0; ov < 3; ++ov) {
        for (int i = 0; i < 7; ++i) {
            rb.push(frame.data(), frame.size(), kMaxLat);
        }
    }
    rb.clear();
    resampler.reset();
    for (int und = 0; und < 2; ++und) {
        rb.push(frame.data(), frame.size(), kMaxLat);
        rb.push(frame.data(), frame.size(), kMaxLat);
        resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
        resampler.pull(rb, out.data(), out.size(), 48000u, 48000u, 14.0f, true);
    }
    const uint32_t expectedOvf = rb.overflowDrops() - 1u;
    const uint32_t expectedUnd = resampler.underruns();
    assert(expectedOvf >= 3u && expectedUnd == 2u);

    // After 45s gap without UI polling: RollingDropoutTracker clears to 0 (30s UI badge),
    // while SessionDropoutTracker preserves exact cumulative session totals.
    DropoutStats afterGapRoll = rolling.update(46000ULL, rb.overflowDrops(), resampler.underruns());
    assert(afterGapRoll.overflowDrops == 0u && afterGapRoll.underruns == 0u && afterGapRoll.total() == 0u);

    DropoutStats afterGapSess = session.sample(rb.overflowDrops(), resampler.underruns());
    assert(afterGapSess.overflowDrops == expectedOvf);
    assert(afterGapSess.underruns == expectedUnd);
    assert(afterGapSess.total() == expectedOvf + expectedUnd);

    // Another 35s gap with additional simulated totals still accumulates monotonically
    DropoutStats laterSess = session.sample(rb.overflowDrops() + 7u, resampler.underruns() + 4u);
    assert(laterSess.overflowDrops == expectedOvf + 7u);
    assert(laterSess.underruns == expectedUnd + 4u);
    assert(laterSess.total() == expectedOvf + expectedUnd + 11u);
    assert(session.sessionOverflows() == expectedOvf + 7u);
    assert(session.sessionUnderruns() == expectedUnd + 4u);

    // Reset on disconnect clears cumulative baseline for next session
    session.reset(rb.overflowDrops() + 7u, resampler.underruns() + 4u);
    DropoutStats nextSess = session.sample(rb.overflowDrops() + 7u, resampler.underruns() + 4u);
    assert(nextSess.overflowDrops == 0u && nextSess.underruns == 0u && nextSess.total() == 0u);

    std::printf("[PASS] dsp.hpp SessionDropoutTracker cumulative totals preserved across 35s+/45s+ tray gaps\n");
}

} // namespace

int main() {
    testDesktopRenderReserve();
    testWirelessJitterReserve();
    testBatchedUsbCadence();
    testConfigPresetParsingAndDefaults();
    testPresetTuningAndCapBounds();
    testRingBufferOverflowDropCounting();
    testDriftResamplerUnderrunAndSuppression();
    testRollingDropoutTracker();
    testSessionDropoutTrackerAcrossLongTrayHide();
    nomi::SessionDropoutTracker wrapped;
    wrapped.reset(UINT32_MAX, UINT32_MAX - 1);
    assert(wrapped.sample(1, 0).total() == 4);
    testRingBufferWrapAroundAndZeroCountPush();
    testDriftResamplerUnderrunFadeOut();
    testAntiAliasDownsamplerChunkedEquivalence();
    testEffectiveTargetBufferFor20msUsbPackets();
    testRingBufferClearAndOverflowBetweenSnapshotAndCommit();
    testReservedSamplesSurviveWrap();
    testRingBufferConcurrentClearPushAndPull();

    std::printf("ALL BUFFER PRESET & DROPOUT TELEMETRY TESTS PASSED\n");
    return 0;
}
