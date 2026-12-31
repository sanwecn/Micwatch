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
    // Longer hysteresis holds paired mode well past the previous 2 s cliff.
    for (unsigned i = 1; i <= 210; ++i) cadence.observe(packet, rate, 1220000 + i * 10000ULL);
    assert(cadence.observe(packet, rate, 3330000) == 2 * packet);
    // After kPairedHoldUs (8 s), cadence decays gradually over kDecayUs (4 s) before returning to packet.
    const size_t midDecay = cadence.observe(
        packet, rate, 1200060 + nomi::UsbPacketCadence::kPairedHoldUs + nomi::UsbPacketCadence::kDecayUs / 2);
    assert(midDecay > packet && midDecay < 2 * packet);
    assert(cadence.observe(packet, rate,
                           1200060 + nomi::UsbPacketCadence::kPairedHoldUs + nomi::UsbPacketCadence::kDecayUs) ==
           packet);
    assert(cadence.observe(packet, rate,
                           1200060 + nomi::UsbPacketCadence::kPairedHoldUs + nomi::UsbPacketCadence::kDecayUs + 100) ==
           2 * packet);
    assert(cadence.observe(960, rate,
                           1200060 + nomi::UsbPacketCadence::kPairedHoldUs + nomi::UsbPacketCadence::kDecayUs + 200) ==
           960);
    assert(cadence.observe(packet, rate,
                           1200060 + nomi::UsbPacketCadence::kPairedHoldUs + nomi::UsbPacketCadence::kDecayUs + 300) ==
           packet);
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

void testUsbPresetPairedTargetsAndCeilings() {
    constexpr uint32_t rate = 48000;
    constexpr size_t packet = 480;

    // Clean unbatched 10 ms USB frames remain at their base preset targets.
    assert(std::fabs(nomi::effectiveTargetBufferMs(BufferPreset::Low, false, packet, rate, false) - 10.0f) < 1e-4f);
    assert(std::fabs(nomi::effectiveTargetBufferMs(BufferPreset::Balanced, false, packet, rate, false) - 14.0f) <
           1e-4f);
    assert(std::fabs(nomi::effectiveTargetBufferMs(BufferPreset::Stable, false, packet, rate, false) - 24.0f) < 1e-4f);

    // Paired 10 ms USB batches (deliverySamples = 960): Low gets a bounded floor,
    // Stable stays >= Balanced, and Balanced/Stable both receive the 140 ms ring ceiling.
    const float lowPaired = nomi::effectiveTargetBufferMs(BufferPreset::Low, false, 2 * packet, rate, true);
    const float balPaired = nomi::effectiveTargetBufferMs(BufferPreset::Balanced, false, 2 * packet, rate, true);
    const float stbPaired = nomi::effectiveTargetBufferMs(BufferPreset::Stable, false, 2 * packet, rate, true);
    assert(std::fabs(lowPaired - 30.0f) < 1e-4f);
    assert(lowPaired <= 60.0f * 0.65f);
    assert(std::fabs(balPaired - 40.0f) < 1e-4f);
    assert(std::fabs(stbPaired - 44.0f) < 1e-4f);
    assert(stbPaired >= balPaired);

    assert(nomi::computeMaxLatencySamples(BufferPreset::Low, rate, false, true) == 2880u);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Balanced, rate, false, true) == 6720u);
    assert(nomi::computeMaxLatencySamples(BufferPreset::Stable, rate, false, true) == 6720u);

    // Paired USB Stable reserve stays >= Balanced reserve both at startup and after decay.
    nomi::PacketJitterReserve balRes, stbRes;
    uint64_t now = 1000;
    float balT = nomi::desktopRenderTargetMs(balRes.observe(balPaired, now), true, false);
    float stbT = nomi::desktopRenderTargetMs(stbRes.observe(stbPaired, now), true, false);
    assert(stbT >= balT && stbT == 90.0f);
    for (unsigned i = 0; i < 3000; ++i) {
        now += 20000;
        balT = nomi::desktopRenderTargetMs(balRes.observe(balPaired, now), true, false);
        stbT = nomi::desktopRenderTargetMs(stbRes.observe(stbPaired, now), true, false);
        assert(stbT >= balT);
    }
    assert(std::fabs(balT - 50.0f) < 1e-4f);
    assert(std::fabs(stbT - 54.0f) < 1e-4f);

    // USB Stable with batched 140 ms ceiling survives 60-70 ms notification stalls cleanly.
    AudioRingBuffer ring;
    DriftResampler rs;
    std::vector<float> in(2 * packet, 0.25f);
    std::vector<float> out(packet, 0.0f);
    nomi::PacketJitterReserve stableReserve;
    const size_t stableCap = nomi::computeMaxLatencySamples(BufferPreset::Stable, rate, false, true);
    float stableTarget = stbPaired;
    for (unsigned i = 0; i < 6000; ++i) {
        unsigned phase = i % 200;
        if (i % 2 == 0 && (phase < 80 || phase >= 92 || phase == 84)) {
            const unsigned packets = phase == 84 ? 3 : (phase == 92 ? 4 : 1);
            for (unsigned j = 0; j < packets; ++j) {
                stableTarget = nomi::desktopRenderTargetMs(
                    stableReserve.observe(stbPaired, 1000 + i * 10000ULL + j * 100), true, false);
                ring.push(in.data(), in.size(), stableCap);
            }
        }
        const bool fullPrime = nomi::shouldFullPrime(BufferPreset::Stable, stableTarget);
        assert(fullPrime);
        rs.pull(ring, out.data(), out.size(), rate, rate, stableTarget, true, fullPrime);
        if (i >= 10) assert(out[0] > 0.24f && out[packet - 1] > 0.24f);
    }
    assert(rs.underruns() == 0 && ring.overflowDrops() == 0);

    // USB Low with bounded paired floor runs paired 20 ms delivery without underruns or overflows.
    ring.clear();
    rs.reset();
    const size_t lowCap = nomi::computeMaxLatencySamples(BufferPreset::Low, rate, false, true);
    for (unsigned i = 0; i < 2000; ++i) {
        if (i % 2 == 0) {
            ring.push(in.data(), in.size(), lowCap);
        }
        rs.pull(ring, out.data(), out.size(), rate, rate, lowPaired, true,
                nomi::shouldFullPrime(BufferPreset::Low, lowPaired));
        if (i >= 4) assert(out[0] > 0.24f && out[packet - 1] > 0.24f);
    }
    assert(rs.underruns() == 0 && ring.overflowDrops() == 0);

    std::printf("[PASS] USB Low/Balanced/Stable paired targets, 140ms ceiling, and stall resilience\n");
}

void testWifiDuplexPrimingAndReserve() {
    // shouldFullPrime enables full priming for Balanced and Stable when target > 45 ms, never Low.
    assert(!nomi::shouldFullPrime(BufferPreset::Low, 30.0f));
    assert(!nomi::shouldFullPrime(BufferPreset::Low, 90.0f));
    assert(!nomi::shouldFullPrime(BufferPreset::Balanced, 45.0f));
    assert(nomi::shouldFullPrime(BufferPreset::Balanced, 90.0f));
    assert(!nomi::shouldFullPrime(BufferPreset::Stable, 24.0f));
    assert(nomi::shouldFullPrime(BufferPreset::Stable, 54.0f));
    assert(nomi::shouldFullPrime(BufferPreset::Stable, 100.0f));

    // Wi-Fi Duplex Balanced (16 kHz, 320-sample 20 ms frames) with adaptive reserve and fullPrime
    // primes to the full 90 ms target so a 90 ms stall right after startup produces zero underruns.
    AudioRingBuffer ring;
    DriftResampler rs;
    nomi::PacketJitterReserve reserve;
    std::vector<float> pkt16(320, 0.25f);
    std::vector<float> out48(480, 0.0f);
    const size_t cap = nomi::computeMaxLatencySamples(BufferPreset::Balanced, 16000u, true);
    const float baseMs = nomi::effectiveTargetBufferMs(BufferPreset::Balanced, true, 320u, 16000u);
    assert(std::fabs(baseMs - 45.0f) < 1e-4f);

    uint64_t now = 1000;
    float targetMs = baseMs;
    for (int i = 0; i < 4; ++i) {
        targetMs = nomi::desktopRenderTargetMs(reserve.observe(baseMs, now += 20000), false, true);
        ring.push(pkt16.data(), pkt16.size(), cap);
    }
    assert(targetMs >= 89.0f);
    assert(nomi::shouldFullPrime(BufferPreset::Balanced, targetMs));
    // 80 ms in ring is below full 90 ms prime threshold -> waits cleanly without consuming.
    rs.pull(ring, out48.data(), out48.size(), 16000u, 48000u, targetMs, true, true);
    assert(ring.available() == 1280u && out48[479] == 0.0f);
    // 5th packet reaches 100 ms -> primes and covers 90 ms blackout (9 x 10 ms pulls).
    ring.push(pkt16.data(), pkt16.size(), cap);
    for (int i = 0; i < 9; ++i) {
        rs.pull(ring, out48.data(), out48.size(), 16000u, 48000u, targetMs, true, true);
        assert(out48[0] > 0.24f && out48[479] > 0.24f);
    }
    assert(rs.underruns() == 0 && ring.overflowDrops() == 0);

    // Wi-Fi Duplex Stable (100 ms target) also primes to 100% rather than 85%.
    ring.clear();
    rs.reset();
    const size_t stbCap = nomi::computeMaxLatencySamples(BufferPreset::Stable, 16000u, true);
    const float stbTarget = nomi::effectiveTargetBufferMs(BufferPreset::Stable, true, 320u, 16000u);
    assert(std::fabs(stbTarget - 100.0f) < 1e-4f);
    assert(nomi::shouldFullPrime(BufferPreset::Stable, stbTarget));
    for (int i = 0; i < 4; ++i) ring.push(pkt16.data(), pkt16.size(), stbCap); // 80 ms < 100 ms
    rs.pull(ring, out48.data(), out48.size(), 16000u, 48000u, stbTarget, true, true);
    assert(ring.available() == 1280u && out48[479] == 0.0f);
    ring.push(pkt16.data(), pkt16.size(), stbCap); // 100 ms -> primes
    rs.pull(ring, out48.data(), out48.size(), 16000u, 48000u, stbTarget, true, true);
    assert(out48[0] > 0.24f && out48[479] > 0.24f);
    assert(rs.underruns() == 0);

    std::printf("[PASS] Wi-Fi Duplex Balanced/Stable adaptive reserve and fullPrime behavior\n");
}

void testCadenceHysteresisDecayAndResumeAfterPause() {
    constexpr uint32_t rate = 48000;
    constexpr size_t packet = 480;
    nomi::UsbPacketCadence cadence;
    nomi::PacketJitterReserve reserve;

    // Clean stream must never activate PacketJitterReserve::decay.
    assert(std::fabs(reserve.decay(14.0f, 10000ULL) - 14.0f) < 1e-4f);
    assert(std::fabs(reserve.decay(14.0f, 20000ULL) - 14.0f) < 1e-4f);

    // Trigger paired USB mode.
    uint64_t now = 100000ULL;
    assert(cadence.observe(packet, rate, now) == packet);
    assert(cadence.observe(packet, rate, now += 80) == 2 * packet);
    assert(reserve.observe(40.0f, now) == 80.0f);

    // A 250 ms stall (> old 100 ms reset) and a 3.5 s pause (> old 2 s expiry) must NOT
    // wipe paired mode when batching resumes.
    now += 250000ULL;
    assert(cadence.observe(packet, rate, now) == 2 * packet);
    now += 3500000ULL;
    assert(cadence.observe(packet, rate, now) == 2 * packet);
    // Resumed paired burst refreshes the hysteresis window.
    now += 60ULL;
    assert(cadence.observe(packet, rate, now) == 2 * packet);

    // Sustained clean 10 ms delivery holds for kPairedHoldUs, decays gradually over kDecayUs,
    // and once pairedUsb becomes false, PacketJitterReserve::decay lowers target smoothly at 1 ms/s.
    uint64_t cleanStart = now;
    bool sawIntermediateCadence = false;
    while (now < cleanStart + nomi::UsbPacketCadence::kPairedHoldUs + nomi::UsbPacketCadence::kDecayUs + 100000ULL) {
        now += 10000ULL;
        const size_t batch = cadence.observe(packet, rate, now);
        if (batch > packet && batch < 2 * packet) {
            sawIntermediateCadence = true;
        }
        if (batch > packet) {
            reserve.observe(nomi::effectiveTargetBufferMs(BufferPreset::Balanced, false, batch, rate, true), now);
        }
    }
    assert(sawIntermediateCadence);
    assert(cadence.observe(packet, rate, now += 10000ULL) == packet);

    // Right after pairedUsb expires, reserve.decay() stays near the active reserve instead of
    // dropping instantaneously to 14 ms, then decays smoothly to 14 ms.
    const float firstDecay = reserve.decay(14.0f, now);
    assert(firstDecay > 60.0f);
    float prev = firstDecay;
    for (unsigned i = 0; i < 8000; ++i) {
        now += 10000ULL;
        const float cur = reserve.decay(14.0f, now);
        assert(cur <= prev + 1e-5f);
        assert(prev - cur <= 0.02f); // <= 1 ms/s (0.01 ms per 10 ms step)
        prev = cur;
    }
    assert(std::fabs(prev - 14.0f) < 1e-4f);

    std::printf("[PASS] UsbPacketCadence hysteresis/decay after >2s pauses and smooth reserve decay\n");
}

void testDriftResamplerBoundedFillRecovery() {
    constexpr uint32_t rate = 48000;
    constexpr size_t frame = 480; // 10 ms

    // 1. Sharp target jump (14 ms -> 90 ms): bounded faster recovery rebuilds fill well under 10 s
    //    (previously 30-50 s at -0.15%) with 0 underruns.
    {
        AudioRingBuffer ring;
        DriftResampler rs;
        std::vector<float> in(frame, 0.25f);
        std::vector<float> out(frame, 0.0f);

        // Prime and settle at 14 ms (~672 samples).
        ring.push(in.data(), frame, 6720u);
        ring.push(in.data(), frame, 6720u);
        rs.pull(ring, out.data(), frame, rate, rate, 14.0f, true);
        for (int i = 0; i < 20; ++i) {
            ring.push(in.data(), frame, 6720u);
            rs.pull(ring, out.data(), frame, rate, rate, 14.0f, true);
        }
        const float beforeMs = static_cast<float>(ring.available()) * 1000.0f / static_cast<float>(rate);
        assert(beforeMs < 22.0f);

        // Jump target to 90 ms and run 5 seconds (500 x 10 ms frames).
        // At -0.15% (1.5 ms/s) fill could only grow by 7.5 ms; with bounded recovery (-1.0%) it grows > 35 ms.
        for (int i = 0; i < 500; ++i) {
            ring.push(in.data(), frame, 6720u);
            rs.pull(ring, out.data(), frame, rate, rate, 90.0f, true);
        }
        const float afterMs = static_cast<float>(ring.available()) * 1000.0f / static_cast<float>(rate);
        assert(afterMs > beforeMs + 35.0f);
        assert(afterMs < 95.0f); // Bounded, no overshoot/overflow
        assert(rs.underruns() == 0u && ring.overflowDrops() == 0u);
    }

    // 2. Normal clock-drift regime (fill 5 ms below 50 ms target at pull time -> err = -0.10):
    //    adjustment remains strictly within +/-0.15% (1.5 ms/s).
    {
        AudioRingBuffer ring;
        DriftResampler rs;
        std::vector<float> in(frame, 0.25f);
        std::vector<float> out(frame, 0.0f);

        // Prime with 45 ms (4.5 frames); 1 pull leaves 35 ms so each loop's push(10 ms)
        // brings avail to 45 ms (5 ms deficit vs 50 ms target -> err = -0.10).
        for (int i = 0; i < 4; ++i) ring.push(in.data(), frame, 6720u);
        ring.push(in.data(), frame / 2, 6720u);
        rs.pull(ring, out.data(), frame, rate, rate, 45.0f, true);
        const size_t startAvail = ring.available();

        for (int i = 0; i < 100; ++i) { // 1 second
            ring.push(in.data(), frame, 6720u);
            rs.pull(ring, out.data(), frame, rate, rate, 50.0f, true);
        }
        const double gainedMs =
            (static_cast<double>(ring.available()) - static_cast<double>(startAvail)) * 1000.0 / rate;
        // Must stay strictly within +/-0.15% (1.5 ms/s) in normal regime.
        assert(gainedMs > 0.05 && gainedMs <= 1.55);
        assert(rs.underruns() == 0u);
    }

    std::printf("[PASS] DriftResampler bounded faster fill recovery and normal +/-0.15%% clock drift cap\n");
}

} // namespace

int main() {
    testDesktopRenderReserve();
    testWirelessJitterReserve();
    testBatchedUsbCadence();
    testUsbPresetPairedTargetsAndCeilings();
    testWifiDuplexPrimingAndReserve();
    testCadenceHysteresisDecayAndResumeAfterPause();
    testDriftResamplerBoundedFillRecovery();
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
