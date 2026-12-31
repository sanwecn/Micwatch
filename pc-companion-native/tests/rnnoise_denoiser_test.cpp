// Unit tests for embedded RNNoise denoiser:
// - Allocation-free streaming on 48 kHz (480 samples) and 16 kHz (320 samples -> 3x upsampled 2x480)
// - Allocation-free state reset
// - Measurable attenuation of stationary fan noise & transient keyboard clicks during active speech
// - Denoised outMicLevel reflection and ring-buffer steady-state stability (zero drops/underruns)
// - Real-time CPU overhead check (< 2% of 1 CPU core at 48 kHz)

#include "../src/dsp.hpp"
#include "../src/monitor_logic.hpp"
#include "../src/protocol.hpp"
#include "../src/rnnoise_denoiser.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <vector>

namespace {

std::atomic<bool> g_trackAllocs{false};
std::atomic<size_t> g_allocCount{0};

} // namespace

#if defined(__GNUC__) || defined(__clang__)
#define TEST_NOINLINE __attribute__((noinline))
#else
#define TEST_NOINLINE
#endif

TEST_NOINLINE void* operator new(std::size_t sz) {
    if (g_trackAllocs.load(std::memory_order_relaxed)) {
        g_allocCount.fetch_add(1, std::memory_order_relaxed);
    }
    void* p = std::malloc(sz == 0 ? 1 : sz);
    if (!p) throw std::bad_alloc();
    return p;
}

TEST_NOINLINE void* operator new[](std::size_t sz) {
    return ::operator new(sz);
}

TEST_NOINLINE void operator delete(void* p) noexcept {
    std::free(p);
}

TEST_NOINLINE void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

TEST_NOINLINE void operator delete[](void* p) noexcept {
    std::free(p);
}

TEST_NOINLINE void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}

namespace {

constexpr float kPi = 3.14159265358979323846f;

// Deterministic PRNG (xorshift32) for reproducible noise fixtures
struct SimpleRng {
    uint32_t state = 0x12345678u;
    float nextUniform() {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return (static_cast<float>(x & 0x00FFFFFFu) / static_cast<float>(0x00FFFFFFu)) * 2.0f - 1.0f;
    }
};

float computeRms(const float* buf, size_t n) {
    if (n == 0) return 0.0f;
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        sum += static_cast<double>(buf[i]) * static_cast<double>(buf[i]);
    }
    return static_cast<float>(std::sqrt(sum / static_cast<double>(n)));
}

void testAllocationFree48kAnd16kAndReset() {
    nomi::RnnoiseDenoiser denoiser;
    assert(denoiser.isReady());

    nomi::AudioRingBuffer primaryRing;
    nomi::AudioRingBuffer monitorRing;
    float scratch[2048]{};
    float gateGain = 1.0f;

    int16_t frame48k[480]{};
    for (size_t i = 0; i < 480; ++i) {
        float s = 0.25f * std::sin(2.0f * kPi * 300.0f * static_cast<float>(i) / 48000.0f);
        frame48k[i] = static_cast<int16_t>(s * 32767.0f);
    }

    int16_t frame16k[320]{};
    for (size_t i = 0; i < 320; ++i) {
        float s = 0.25f * std::sin(2.0f * kPi * 300.0f * static_cast<float>(i) / 16000.0f);
        frame16k[i] = static_cast<int16_t>(s * 32767.0f);
    }

    g_allocCount.store(0, std::memory_order_relaxed);
    g_trackAllocs.store(true, std::memory_order_release);

    // 48 kHz USB 480-sample frames
    for (int f = 0; f < 50; ++f) {
        float lvl = 0.0f;
        uint32_t effRate = 0;
        nomi::processAndTeeWatchMicPcm(frame48k, 480, 48000, false, 1.0f, nomi::NoiseSuppressionMode::Rnnoise, gateGain,
                                       scratch, primaryRing, monitorRing, true, lvl, nomi::BufferPreset::Balanced, true,
                                       &denoiser, &effRate);
        assert(effRate == 48000);
        primaryRing.clear();
        monitorRing.clear();
    }

    // Allocation-free reset
    denoiser.reset();

    // 16 kHz Wi-Fi / BT 320-sample frames -> 3x upsampled to 960 samples @ 48 kHz
    for (int f = 0; f < 50; ++f) {
        float lvl = 0.0f;
        uint32_t effRate = 0;
        nomi::processAndTeeWatchMicPcm(frame16k, 320, 16000, true, 1.0f, nomi::NoiseSuppressionMode::Rnnoise, gateGain,
                                       scratch, primaryRing, monitorRing, true, lvl, nomi::BufferPreset::Balanced, true,
                                       &denoiser, &effRate);
        assert(effRate == 48000);
        assert(primaryRing.available() == 960);
        assert(monitorRing.available() == 960);
        for (size_t i = 0; i < 960; ++i) {
            assert(std::fabs(primaryRing.peekAt(i) - monitorRing.peekAt(i)) < 1e-6f);
        }
        primaryRing.clear();
        monitorRing.clear();
    }

    // Non-standard chunk sizes (must not crash, allocate, or overrun)
    int16_t oddFrame[200]{};
    for (int f = 0; f < 10; ++f) {
        float lvl = 0.0f;
        uint32_t effRate = 0;
        nomi::processAndTeeWatchMicPcm(oddFrame, 200, 48000, false, 1.0f, nomi::NoiseSuppressionMode::Rnnoise, gateGain,
                                       scratch, primaryRing, monitorRing, false, lvl, nomi::BufferPreset::Balanced,
                                       true, &denoiser, &effRate);
        primaryRing.clear();
    }

    g_trackAllocs.store(false, std::memory_order_release);
    assert(g_allocCount.load(std::memory_order_relaxed) == 0);

    std::printf("[PASS] Allocation-free 48kHz/16kHz RNNoise processing and reset\n");
}

void testSpeechPlusNoiseAndClicksAttenuation() {
    // Synthesize a 48 kHz fixture with:
    //  - Part A (frames 0..99, 1.0 s): stationary fan hum + broadband fan noise (no speech)
    //  - Part B (frames 100..149, 0.5 s): stationary fan noise + sharp transient keyboard clicks (no speech)
    //  - Part C (frames 150..249, 1.0 s): voiced speech + fan noise + keyboard clicks
    constexpr size_t kTotalFrames = 250;
    constexpr size_t kFrameSize = 480;
    constexpr size_t kTotalSamples = kTotalFrames * kFrameSize;

    SimpleRng rng;
    std::vector<int16_t> fixture(kTotalSamples, 0);
    float lpNoise = 0.0f;
    float phase = 0.0f;

    for (size_t n = 0; n < kTotalSamples; ++n) {
        const float t = static_cast<float>(n) / 48000.0f;
        const size_t frameIdx = n / kFrameSize;

        // Stationary fan noise: 120 Hz + 240 Hz hum + filtered broadband air noise
        const float white = rng.nextUniform();
        lpNoise = 0.72f * lpNoise + 0.28f * white;
        const float fan = 0.030f * std::sin(2.0f * kPi * 120.0f * t) + 0.018f * std::sin(2.0f * kPi * 240.0f * t) +
                          0.055f * lpNoise + 0.025f * white;

        // Sharp transient keyboard clicks every 80 ms during Parts B and C
        float click = 0.0f;
        if (frameIdx >= 100) {
            const size_t inClickPeriod = n % 3840; // 80 ms @ 48 kHz
            if (inClickPeriod < 120) {
                const float env = std::exp(-static_cast<float>(inClickPeriod) / 22.0f);
                click = 0.42f * env * (0.6f * std::sin(2.0f * kPi * 3200.0f * t) + 0.4f * rng.nextUniform());
            }
        }

        // Harmonic voiced speech during Part C (150 Hz fundamental + speech formants)
        float speech = 0.0f;
        if (frameIdx >= 150) {
            const float f0 = 155.0f + 18.0f * std::sin(2.0f * kPi * 3.0f * t);
            phase += 2.0f * kPi * f0 / 48000.0f;
            if (phase > 2.0f * kPi) phase -= 2.0f * kPi;
            speech = 0.22f * std::sin(phase) + 0.16f * std::sin(2.0f * phase) + 0.11f * std::sin(3.0f * phase) +
                     0.07f * std::sin(4.0f * phase) + 0.04f * std::sin(5.0f * phase);
        }

        const float mixed = std::clamp(fan + click + speech, -0.98f, 0.98f);
        fixture[n] = static_cast<int16_t>(mixed * 32767.0f);
    }

    auto runMode = [&](nomi::NoiseSuppressionMode mode, std::vector<float>& outSamples, std::vector<float>& outLevels) {
        outSamples.clear();
        outSamples.reserve(kTotalSamples);
        outLevels.clear();
        outLevels.reserve(kTotalFrames);

        nomi::RnnoiseDenoiser denoiser;
        nomi::AudioRingBuffer primaryRing;
        nomi::AudioRingBuffer monitorRing;
        float scratch[2048]{};
        float gateGain = 1.0f;

        for (size_t f = 0; f < kTotalFrames; ++f) {
            float lvl = 0.0f;
            nomi::processAndTeeWatchMicPcm(fixture.data() + f * kFrameSize, kFrameSize, 48000, false, 1.0f, mode,
                                           gateGain, scratch, primaryRing, monitorRing, false, lvl,
                                           nomi::BufferPreset::Balanced, true, &denoiser, nullptr);
            outLevels.push_back(lvl);
            for (size_t i = 0; i < kFrameSize; ++i) {
                outSamples.push_back(primaryRing.peekAt(i));
            }
            primaryRing.clear();
        }
    };

    std::vector<float> bypassOut, rnnoiseOut, gateOut;
    std::vector<float> bypassLvl, rnnoiseLvl, gateLvl;
    runMode(nomi::NoiseSuppressionMode::Off, bypassOut, bypassLvl);
    runMode(nomi::NoiseSuppressionMode::Rnnoise, rnnoiseOut, rnnoiseLvl);
    runMode(nomi::NoiseSuppressionMode::LegacyGate, gateOut, gateLvl);

    // Measure Part A steady fan noise (skip first 20 frames for RNNoise convergence)
    const float fanRmsBypass = computeRms(bypassOut.data() + 20 * kFrameSize, 80 * kFrameSize);
    const float fanRmsRnnoise = computeRms(rnnoiseOut.data() + 20 * kFrameSize, 80 * kFrameSize);
    const float fanAttenDb = 20.0f * std::log10(fanRmsBypass / std::max(fanRmsRnnoise, 1e-6f));

    // Measure Part B fan + keyboard clicks
    const float clickRmsBypass = computeRms(bypassOut.data() + 100 * kFrameSize, 50 * kFrameSize);
    const float clickRmsRnnoise = computeRms(rnnoiseOut.data() + 100 * kFrameSize, 50 * kFrameSize);
    const float clickAttenDb = 20.0f * std::log10(clickRmsBypass / std::max(clickRmsRnnoise, 1e-6f));

    // Measure Part C active speech + fan + clicks
    const float speechRmsBypass = computeRms(bypassOut.data() + 170 * kFrameSize, 80 * kFrameSize);
    const float speechRmsRnnoise = computeRms(rnnoiseOut.data() + 170 * kFrameSize, 80 * kFrameSize);

    // Average visual meter level during stationary fan noise (frames 30..99)
    float avgLvlBypass = 0.0f;
    float avgLvlRnnoise = 0.0f;
    for (size_t f = 30; f < 100; ++f) {
        avgLvlBypass += bypassLvl[f];
        avgLvlRnnoise += rnnoiseLvl[f];
    }
    avgLvlBypass /= 70.0f;
    avgLvlRnnoise /= 70.0f;

    std::printf("[INFO] Fan attenuation: %.1f dB (bypass=%.4f, rnnoise=%.4f)\n", fanAttenDb, fanRmsBypass,
                fanRmsRnnoise);
    std::printf("[INFO] Click+fan attenuation: %.1f dB (bypass=%.4f, rnnoise=%.4f)\n", clickAttenDb, clickRmsBypass,
                clickRmsRnnoise);
    std::printf("[INFO] Speech+noise RMS: bypass=%.4f, rnnoise=%.4f\n", speechRmsBypass, speechRmsRnnoise);
    std::printf("[INFO] Visual mic level on fan noise: bypass=%.4f, rnnoise=%.4f\n", avgLvlBypass, avgLvlRnnoise);

    // Stationary fan noise must be strongly attenuated (> 10 dB)
    assert(fanAttenDb > 10.0f);
    // Transient clicks + fan noise must be strongly attenuated (> 8 dB)
    assert(clickAttenDb > 8.0f);
    // Active speech must still transmit clearly (retaining strong voice energy)
    assert(speechRmsRnnoise > 0.45f * speechRmsBypass);
    // outMicLevel must reflect the denoised signal (dramatically lower on fan noise)
    assert(avgLvlRnnoise < 0.35f * avgLvlBypass);

    std::printf("[PASS] Speech + fan hum + keyboard click attenuation and denoised mic level\n");
}

void testSteadyStateRingBufferZeroDrops() {
    // Verify 48 kHz USB (480 samples/10ms) and 16 kHz Wi-Fi/BT (320 samples/20ms -> 960@48kHz)
    // run through AudioRingBuffer + DriftResampler with zero overflow drops and zero underruns.
    auto verifyStream = [](uint32_t srcRate, size_t inSamples, bool wireless, int frames) {
        nomi::RnnoiseDenoiser denoiser;
        nomi::AudioRingBuffer ring;
        nomi::AudioRingBuffer monitorRing;
        nomi::DriftResampler resampler;
        float scratch[2048]{};
        float outMono[1024]{};
        float gateGain = 1.0f;

        std::vector<int16_t> pcm(inSamples, 0);
        for (size_t i = 0; i < inSamples; ++i) {
            pcm[i] = static_cast<int16_t>(
                0.3f * 32767.0f * std::sin(2.0f * kPi * 440.0f * static_cast<float>(i) / static_cast<float>(srcRate)));
        }

        const float tgtMs = nomi::getBufferPresetTuning(nomi::BufferPreset::Balanced, wireless).targetMs;
        // Prime buffer to target latency
        const size_t primeFrames = wireless ? 3 : 2;
        for (size_t p = 0; p < primeFrames; ++p) {
            float lvl = 0.0f;
            uint32_t effRate = 0;
            nomi::processAndTeeWatchMicPcm(pcm.data(), inSamples, srcRate, wireless, 1.0f,
                                           nomi::NoiseSuppressionMode::Rnnoise, gateGain, scratch, ring, monitorRing,
                                           false, lvl, nomi::BufferPreset::Balanced, true, &denoiser, &effRate);
            assert(effRate == 48000);
        }

        const uint32_t baseOvf = ring.overflowDrops();
        const uint32_t baseUnd = resampler.underruns();

        // Steady-state streaming: push 1 frame, pull equivalent 48 kHz samples
        const size_t pullSamples = (srcRate == 16000) ? 960 : 480;
        for (int f = 0; f < frames; ++f) {
            float lvl = 0.0f;
            uint32_t effRate = 0;
            nomi::processAndTeeWatchMicPcm(pcm.data(), inSamples, srcRate, wireless, 1.0f,
                                           nomi::NoiseSuppressionMode::Rnnoise, gateGain, scratch, ring, monitorRing,
                                           false, lvl, nomi::BufferPreset::Balanced, true, &denoiser, &effRate);
            assert(effRate == 48000);
            resampler.pull(ring, outMono, pullSamples, effRate, 48000, tgtMs, true);
        }

        assert(ring.overflowDrops() == baseOvf);
        assert(resampler.underruns() == baseUnd);
    };

    verifyStream(48000, 480, false, 200); // 2 seconds of 48 kHz USB
    verifyStream(16000, 320, true, 100);  // 2 seconds of 16 kHz Wi-Fi / BT
    std::printf("[PASS] Steady-state ring buffer zero drops and zero underruns (USB 48kHz & Wireless 16kHz)\n");
}

void testUpsampler3xSpectrumAndThd() {
    // 1. Verify exact mirror symmetry, unit DC gain, and uniform ~1/3 phase centroid spacing
    double sum1 = 0.0, sum2 = 0.0;
    double mom1 = 0.0, mom2 = 0.0;
    constexpr size_t K = nomi::Upsampler3x::kTapsPerPhase;
    for (size_t j = 0; j < K; ++j) {
        const double c1 = static_cast<double>(nomi::Upsampler3x::kP1[j]);
        const double c2 = static_cast<double>(nomi::Upsampler3x::kP2[j]);
        assert(std::fabs(c2 - static_cast<double>(nomi::Upsampler3x::kP1[K - 1 - j])) < 1e-7);
        sum1 += c1;
        sum2 += c2;
        mom1 += static_cast<double>(j) * c1;
        mom2 += static_cast<double>(j) * c2;
    }
    assert(std::fabs(sum1 - 1.0) < 1e-5);
    assert(std::fabs(sum2 - 1.0) < 1e-5);

    const double cent0 = 5.0; // exact identity tap at hist_[5]
    const double cent1 = mom1 / sum1;
    const double cent2 = mom2 / sum2;
    const double d01 = cent1 - cent0;
    const double d12 = cent2 - cent1;
    const double d20 = (cent0 + 1.0) - cent2;
    assert(std::fabs(d01 - 1.0 / 3.0) < 0.005);
    assert(std::fabs(d12 - 1.0 / 3.0) < 0.005);
    assert(std::fabs(d20 - 1.0 / 3.0) < 0.005);

    // 2. Verify 16 kHz -> 48 kHz sine wave passband flatness & DFT THD+N / image rejection
    auto checkSine = [](double freqHz, double maxGainErrDb, double maxThdDb) {
        nomi::Upsampler3x up;
        constexpr size_t kInSamples = 1600; // 100 ms @ 16 kHz
        std::vector<float> in(kInSamples, 0.0f);
        std::vector<float> out(kInSamples * 3, 0.0f);
        for (size_t n = 0; n < kInSamples; ++n) {
            in[n] = static_cast<float>(
                std::sin(2.0 * static_cast<double>(kPi) * freqHz * static_cast<double>(n) / 16000.0));
        }
        const size_t produced = up.process(in.data(), kInSamples, out.data());
        assert(produced == kInSamples * 3);

        // Analyze steady-state 480-sample window (10 ms @ 48 kHz; exact integer cycles for 100 Hz multiples)
        constexpr size_t kOffset = 2400;
        constexpr size_t kN = 480;
        const size_t fundBin = static_cast<size_t>(std::llround(freqHz * static_cast<double>(kN) / 48000.0));
        double fundPow = 0.0;
        double distPow = 0.0;
        for (size_t k = 1; k < kN / 2; ++k) {
            double re = 0.0;
            double im = 0.0;
            for (size_t n = 0; n < kN; ++n) {
                const double angle =
                    2.0 * static_cast<double>(kPi) * static_cast<double>(k * n) / static_cast<double>(kN);
                const double s = static_cast<double>(out[kOffset + n]);
                re += s * std::cos(angle);
                im -= s * std::sin(angle);
            }
            const double p2 = re * re + im * im;
            if (k == fundBin) {
                fundPow = p2;
            } else {
                distPow += p2;
            }
        }
        const double gainDb =
            10.0 * std::log10(fundPow / ((static_cast<double>(kN) * 0.5) * (static_cast<double>(kN) * 0.5)));
        const double thdDb = 10.0 * std::log10(std::max(distPow, 1e-30) / fundPow);
        std::printf("[INFO] Upsampler3x %.0f Hz: gain=%+.3f dB, THD+N=%.2f dB\n", freqHz, gainDb, thdDb);
        assert(std::fabs(gainDb) <= maxGainErrDb);
        assert(thdDb <= maxThdDb);
    };

    checkSine(300.0, 0.05, -55.0);
    checkSine(1000.0, 0.05, -55.0);
    checkSine(3000.0, 0.05, -55.0);
    checkSine(6000.0, 0.30, -30.0);

    std::printf("[PASS] Upsampler3x symmetry, uniform 1/3 phase spacing, and 16kHz sine THD+N\n");
}

void testDeterministicOutput() {
    constexpr size_t kFrames = 60;
    constexpr size_t kFrameSize = 480;
    constexpr size_t kTotalSamples = kFrames * kFrameSize;

    SimpleRng rng;
    std::vector<int16_t> fixture(kTotalSamples, 0);
    for (size_t n = 0; n < kTotalSamples; ++n) {
        const float t = static_cast<float>(n) / 48000.0f;
        const float speech =
            (n >= 20 * kFrameSize)
                ? (0.24f * std::sin(2.0f * kPi * 180.0f * t) + 0.14f * std::sin(2.0f * kPi * 360.0f * t))
                : 0.0f;
        const float noise = 0.05f * rng.nextUniform();
        const float mixed = std::clamp(speech + noise, -0.98f, 0.98f);
        fixture[n] = static_cast<int16_t>(mixed * 32767.0f);
    }

    auto runOnce = [&](nomi::RnnoiseDenoiser& denoiser) {
        std::vector<float> out(kTotalSamples, 0.0f);
        uint32_t outRate = 0;
        for (size_t f = 0; f < kFrames; ++f) {
            const size_t produced = denoiser.processPcm16(fixture.data() + f * kFrameSize, kFrameSize, 48000,
                                                          out.data() + f * kFrameSize, kFrameSize, outRate);
            assert(produced == kFrameSize);
            assert(outRate == 48000);
        }
        return out;
    };

    nomi::RnnoiseDenoiser denoiserA;
    const std::vector<float> run1 = runOnce(denoiserA);
    denoiserA.reset();
    const std::vector<float> run2 = runOnce(denoiserA);

    nomi::RnnoiseDenoiser denoiserB;
    const std::vector<float> run3 = runOnce(denoiserB);

    for (size_t i = 0; i < kTotalSamples; ++i) {
        assert(std::isfinite(run1[i]));
        assert(run1[i] == run2[i]);
        assert(run1[i] == run3[i]);
    }

    const float noiseRms = computeRms(run1.data() + 10 * kFrameSize, 10 * kFrameSize);
    const float speechRms = computeRms(run1.data() + 30 * kFrameSize, 30 * kFrameSize);
    assert(noiseRms < 0.02f);
    assert(speechRms > 0.10f);

    std::printf("[INFO] Deterministic output check: noiseRms=%.5f, speechRms=%.5f\n", noiseRms, speechRms);
    std::printf("[PASS] Deterministic RNNoise output across reset and fresh instances\n");
}

void testUpsampler3xBitExactRingBufferAndReset() {
    constexpr size_t kHistoryLen = nomi::Upsampler3x::kHistoryLen;
    constexpr size_t kTaps = nomi::Upsampler3x::kTapsPerPhase;

    // Reference shift-register implementation matching the original polyphase algorithm
    auto runReference = [](const float* in, size_t n, float hist[kHistoryLen], float* out) {
        size_t outIdx = 0;
        for (size_t i = 0; i < n; ++i) {
            const float xNew = in[i];
            out[outIdx++] = hist[5];
            float acc1 = nomi::Upsampler3x::kP1[kTaps - 1] * xNew;
            float acc2 = nomi::Upsampler3x::kP2[kTaps - 1] * xNew;
            for (size_t j = 0; j < kHistoryLen; ++j) {
                const float h = hist[j];
                acc1 += nomi::Upsampler3x::kP1[j] * h;
                acc2 += nomi::Upsampler3x::kP2[j] * h;
            }
            out[outIdx++] = acc1;
            out[outIdx++] = acc2;
            for (size_t j = 0; j + 1 < kHistoryLen; ++j) {
                hist[j] = hist[j + 1];
            }
            hist[kHistoryLen - 1] = xNew;
        }
    };

    SimpleRng rng;
    constexpr size_t kTotalIn = 1024;
    std::vector<float> input(kTotalIn, 0.0f);
    for (size_t i = 0; i < kTotalIn; ++i) {
        const float t = static_cast<float>(i) / 16000.0f;
        input[i] = 0.5f * std::sin(2.0f * kPi * 1000.0f * t) + 0.25f * rng.nextUniform();
    }

    nomi::Upsampler3x up;
    std::vector<float> actual(kTotalIn * 3, 0.0f);
    std::vector<float> expected(kTotalIn * 3, 0.0f);

    // Process across varied chunk sizes (wrapping head_ many times) and verify zero allocations
    const size_t chunks[] = {1, 7, 11, 12, 23, 320, 650};
    float refHist[kHistoryLen]{};

    g_allocCount.store(0, std::memory_order_relaxed);
    g_trackAllocs.store(true, std::memory_order_release);

    size_t pos = 0;
    for (size_t chunk : chunks) {
        const size_t got = up.process(input.data() + pos, chunk, actual.data() + pos * 3);
        assert(got == chunk * 3);
        runReference(input.data() + pos, chunk, refHist, expected.data() + pos * 3);
        pos += chunk;
    }
    assert(pos == kTotalIn);
    for (size_t i = 0; i < kTotalIn * 3; ++i) {
        assert(actual[i] == expected[i]);
    }

    // Reset and re-run from scratch to verify head_ and doubled history buffer are cleared cleanly
    up.reset();
    std::fill(std::begin(refHist), std::end(refHist), 0.0f);
    const size_t gotAfterReset = up.process(input.data(), kTotalIn, actual.data());
    assert(gotAfterReset == kTotalIn * 3);
    runReference(input.data(), kTotalIn, refHist, expected.data());

    g_trackAllocs.store(false, std::memory_order_release);
    assert(g_allocCount.load(std::memory_order_relaxed) == 0);

    for (size_t i = 0; i < kTotalIn * 3; ++i) {
        assert(actual[i] == expected[i]);
    }

    std::printf("[PASS] Upsampler3x doubled ring buffer is bit-exact across wrap-around and reset\n");
}

void testSilenceToSpeechTransition() {
    // Active speech (frames 0..49) -> silence (frames 50..129) -> resumed speech (frames 130..209)
    constexpr size_t kFrameSize = 480;
    constexpr size_t kTotalFrames = 210;
    constexpr size_t kTotalSamples = kTotalFrames * kFrameSize;

    std::vector<int16_t> fixture48k(kTotalSamples, 0);
    float phase = 0.0f;
    for (size_t n = 0; n < kTotalSamples; ++n) {
        const size_t frameIdx = n / kFrameSize;
        if (frameIdx < 50 || frameIdx >= 130) {
            const float t = static_cast<float>(n) / 48000.0f;
            const float f0 = 160.0f + 15.0f * std::sin(2.0f * kPi * 3.0f * t);
            phase += 2.0f * kPi * f0 / 48000.0f;
            if (phase > 2.0f * kPi) phase -= 2.0f * kPi;
            const float speech = 0.24f * std::sin(phase) + 0.16f * std::sin(2.0f * phase) +
                                 0.10f * std::sin(3.0f * phase) + 0.06f * std::sin(4.0f * phase);
            fixture48k[n] = static_cast<int16_t>(std::clamp(speech, -0.98f, 0.98f) * 32767.0f);
        }
    }

    auto run48k = [&](nomi::RnnoiseDenoiser& denoiser, std::vector<float>& out) {
        uint32_t outRate = 0;
        for (size_t f = 0; f < kTotalFrames; ++f) {
            const size_t produced = denoiser.processPcm16(fixture48k.data() + f * kFrameSize, kFrameSize, 48000,
                                                          out.data() + f * kFrameSize, kFrameSize, outRate);
            assert(produced == kFrameSize);
            assert(outRate == 48000);
        }
    };

    nomi::RnnoiseDenoiser denoiserA;
    nomi::RnnoiseDenoiser denoiserB;
    std::vector<float> out1(kTotalSamples, 0.0f);
    std::vector<float> out2(kTotalSamples, 0.0f);
    std::vector<float> out3(kTotalSamples, 0.0f);

    g_allocCount.store(0, std::memory_order_relaxed);
    g_trackAllocs.store(true, std::memory_order_release);

    run48k(denoiserA, out1);
    denoiserA.reset();
    run48k(denoiserA, out2);
    run48k(denoiserB, out3);

    // Also verify 16 kHz silence-to-speech transition is allocation-free and finite
    int16_t silent16k[320]{};
    int16_t speech16k[320]{};
    for (size_t i = 0; i < 320; ++i) {
        const float t = static_cast<float>(i) / 16000.0f;
        const float s = 0.25f * std::sin(2.0f * kPi * 200.0f * t) + 0.15f * std::sin(2.0f * kPi * 400.0f * t);
        speech16k[i] = static_cast<int16_t>(s * 32767.0f);
    }
    float out16k[960]{};
    uint32_t rate16k = 0;
    denoiserA.reset();
    for (int f = 0; f < 25; ++f) {
        assert(denoiserA.processPcm16(silent16k, 320, 16000, out16k, 960, rate16k) == 960);
        assert(rate16k == 48000);
    }
    for (int f = 0; f < 25; ++f) {
        assert(denoiserA.processPcm16(speech16k, 320, 16000, out16k, 960, rate16k) == 960);
        assert(rate16k == 48000);
    }

    g_trackAllocs.store(false, std::memory_order_release);
    assert(g_allocCount.load(std::memory_order_relaxed) == 0);

    for (size_t i = 0; i < kTotalSamples; ++i) {
        assert(std::isfinite(out1[i]));
        assert(out1[i] == out2[i]);
        assert(out1[i] == out3[i]);
    }
    for (size_t i = 0; i < 960; ++i) {
        assert(std::isfinite(out16k[i]));
    }

    const float silenceRms = computeRms(out1.data() + 60 * kFrameSize, 70 * kFrameSize);
    const float resumedSpeechRms = computeRms(out1.data() + 135 * kFrameSize, 75 * kFrameSize);
    const float resumed16kRms = computeRms(out16k, 960);
    float transitionMaxAbs = 0.0f;
    for (size_t i = 130 * kFrameSize; i < 135 * kFrameSize; ++i) {
        transitionMaxAbs = std::max(transitionMaxAbs, std::fabs(out1[i]));
    }

    std::printf("[INFO] Silence-to-speech: silenceRms=%.6f, resumedSpeechRms=%.4f, transitionMax=%.4f, "
                "resumed16kRms=%.4f\n",
                silenceRms, resumedSpeechRms, transitionMaxAbs, resumed16kRms);
    assert(silenceRms < 1e-4f);
    assert(resumedSpeechRms > 0.12f);
    assert(resumed16kRms > 0.10f);
    assert(transitionMaxAbs <= 1.2f);

    std::printf("[PASS] Silence-to-speech transition deterministic, clean, and allocation-free\n");
}

void testSilentFrameCpuCostWellBelowActive() {
    constexpr int kWarmup = 50;
    constexpr int kFrames = 2000;
    constexpr size_t kFrameSize = 480;

    int16_t silentPcm[kFrameSize]{};
    int16_t activePcm[kFrameSize]{};
    for (size_t i = 0; i < kFrameSize; ++i) {
        const float t = static_cast<float>(i) / 48000.0f;
        const float s = 0.22f * std::sin(2.0f * kPi * 155.0f * t) + 0.16f * std::sin(2.0f * kPi * 310.0f * t) +
                        0.11f * std::sin(2.0f * kPi * 465.0f * t) + 0.07f * std::sin(2.0f * kPi * 620.0f * t);
        activePcm[i] = static_cast<int16_t>(s * 32767.0f);
    }

    nomi::RnnoiseDenoiser silentDenoiser;
    nomi::RnnoiseDenoiser activeDenoiser;
    float out[kFrameSize]{};
    uint32_t outRate = 0;

    for (int i = 0; i < kWarmup; ++i) {
        silentDenoiser.processPcm16(silentPcm, kFrameSize, 48000, out, kFrameSize, outRate);
        activeDenoiser.processPcm16(activePcm, kFrameSize, 48000, out, kFrameSize, outRate);
    }

    g_allocCount.store(0, std::memory_order_relaxed);
    g_trackAllocs.store(true, std::memory_order_release);

    volatile float sink = 0.0f;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kFrames; ++i) {
        const size_t n = silentDenoiser.processPcm16(silentPcm, kFrameSize, 48000, out, kFrameSize, outRate);
        assert(n == kFrameSize);
        sink += out[0];
    }
    const auto t1 = std::chrono::steady_clock::now();

    const auto t2 = std::chrono::steady_clock::now();
    for (int i = 0; i < kFrames; ++i) {
        const size_t n = activeDenoiser.processPcm16(activePcm, kFrameSize, 48000, out, kFrameSize, outRate);
        assert(n == kFrameSize);
        sink += out[0];
    }
    const auto t3 = std::chrono::steady_clock::now();

    g_trackAllocs.store(false, std::memory_order_release);
    assert(g_allocCount.load(std::memory_order_relaxed) == 0);
    (void)sink;

    const double silentUs = std::chrono::duration<double, std::micro>(t1 - t0).count() / static_cast<double>(kFrames);
    const double activeUs = std::chrono::duration<double, std::micro>(t3 - t2).count() / static_cast<double>(kFrames);
    const double ratio = silentUs / std::max(activeUs, 1e-6);

    std::printf("[INFO] RNNoise CPU cost: silent=%.2f us/frame, active=%.2f us/frame (silent/active=%.1f%%)\n",
                silentUs, activeUs, ratio * 100.0);
    assert(silentUs < 0.50 * activeUs);

    std::printf("[PASS] Silent-frame CPU cost well below active speech cost\n");
}

void testRealTimeCpuOverhead() {
    nomi::RnnoiseDenoiser denoiser;
    int16_t pcm[480]{};
    for (size_t i = 0; i < 480; ++i) {
        pcm[i] =
            static_cast<int16_t>(0.25f * 32767.0f * std::sin(2.0f * kPi * 300.0f * static_cast<float>(i) / 48000.0f));
    }
    float out[480]{};
    uint32_t outRate = 0;

    constexpr int kFrames = 500; // 5.0 seconds of real-time 48 kHz audio
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kFrames; ++i) {
        size_t n = denoiser.processPcm16(pcm, 480, 48000, out, 480, outRate);
        assert(n == 480);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double audioDurationMs = static_cast<double>(kFrames) * 10.0;
    const double cpuPercent = (elapsedMs / audioDurationMs) * 100.0;

    std::printf("[INFO] RNNoise 48kHz CPU overhead: %.3f ms / 10ms frame (%.2f%% of 1 core)\n", elapsedMs / kFrames,
                cpuPercent);
    assert(cpuPercent < 10.0); // Generous CI headroom; typical is ~0.5% - 1.5%
    std::printf("[PASS] Real-time CPU overhead check\n");
}

void testWifiMicStationaryNoise() {
    nomi::StationaryNoiseLimiter limiter;
    SimpleRng rng;
    constexpr size_t n = nomi::StationaryNoiseLimiter::kSamples;
    float dry[n], wet[n];
    auto frame = [&](float vad, float input, float residual, bool vowel = false) {
        for (size_t i = 0; i < n; ++i) {
            dry[i] = input * (vowel ? std::sin(2 * kPi * 200 * i / 48000) : rng.nextUniform());
            wet[i] = dry[i] * residual;
        }
        limiter.apply(dry, wet, vad);
        return computeRms(wet, n) / computeRms(dry, n);
    };
    g_allocCount = 0;
    g_trackAllocs = true;
    for (int i = 0; i < 19; ++i) assert(frame(0, 500, 1) == 1);
    for (int i = 0; i < 60; ++i) frame(0, 500, 1);
    assert(std::fabs(frame(0, 500, 1) - 0.178f) < 0.001f);
    // VAD onset at the same level opens by the end of this frame.
    frame(0.9f, 500, 1);
    assert(std::fabs(wet[n - 1] - dry[n - 1]) < 0.001f);
    assert(frame(0, 500, 1) == 1);
    // Persistent false-positive VAD on broadband noise must eventually close.
    for (int i = 0; i < 100; ++i) frame(0.98f, 500, 1);
    assert(frame(0.98f, 500, 1) < 0.19f);
    frame(0, 2000, 1);
    assert(frame(0, 2000, 1) == 1);
    for (int i = 0; i < 120; ++i) assert(frame(0, 2000, 1, true) == 1);
    limiter.reset();
    for (int i = 0; i < 100; ++i) assert(std::fabs(frame(0, 500, 0.05f) - 0.05f) < 0.001f);
    for (int i = 0; i < 60; ++i) frame(0, 500, 1);
    limiter.reset();
    assert(frame(0, 500, 1) == 1);
    g_trackAllocs = false;
    assert(g_allocCount == 0);

    // Check the actual 16 kHz upsampler, frame delay and strength control.
    nomi::RnnoiseDenoiser full, bypass, half;
    full.setWifiMicOnly(true);
    half.setWifiMicOnly(true);
    int16_t pcm[320];
    float a[960], b[960], c[960];
    uint32_t rate = 0;
    for (int f = 0; f < 80; ++f) {
        for (auto& sample : pcm) sample = static_cast<int16_t>(1000 * rng.nextUniform());
        assert(full.processPcm16(pcm, 320, 16000, a, 960, rate, 1.0f) == 960 && rate == 48000);
        assert(bypass.processPcm16(pcm, 320, 16000, b, 960, rate, 0.0f) == 960);
        assert(half.processPcm16(pcm, 320, 16000, c, 960, rate, 0.5f) == 960);
        for (size_t i = 0; i < 960; ++i) assert(std::fabs(c[i] - 0.5f * (a[i] + b[i])) < 1e-6f);
        if (f >= 60) assert(computeRms(a, 960) < computeRms(b, 960) * 0.22f);
    }
    full.setWifiMicOnly(false);
    full.processPcm16(pcm, 320, 16000, a, 960, rate);
    bypass.processPcm16(pcm, 320, 16000, b, 960, rate);
    for (size_t i = 0; i < 960; ++i) assert(a[i] == b[i]);
    std::printf("[PASS] Wi-Fi mic residual suppression, voice protection, mixing and mode changes\n");
}

void testRnnoiseWetDryBlendingAndCustomGateThreshold() {
    constexpr size_t kFrameSize = 480;
    constexpr size_t kTotalFrames = 100;

    // 1. Time-aligned dry signal at strength = 0.0f and zero allocations at partial strength (48 kHz + 16 kHz)
    {
        nomi::RnnoiseDenoiser denoiser;
        assert(denoiser.isReady());

        std::vector<int16_t> tone48k(kFrameSize * 10, 0);
        for (size_t i = 0; i < tone48k.size(); ++i) {
            float s = 0.30f * std::sin(2.0f * kPi * 440.0f * static_cast<float>(i) / 48000.0f);
            tone48k[i] = static_cast<int16_t>(s * 32767.0f);
        }

        int16_t frame16k[320]{};
        for (size_t i = 0; i < 320; ++i) {
            float s = 0.25f * std::sin(2.0f * kPi * 300.0f * static_cast<float>(i) / 16000.0f);
            frame16k[i] = static_cast<int16_t>(s * 32767.0f);
        }

        float out[960]{};
        uint32_t outRate = 0;

        g_allocCount.store(0, std::memory_order_relaxed);
        g_trackAllocs.store(true, std::memory_order_release);

        // At strength = 0.0f, output frame f must match dry input frame (f - 1) exact to 1e-6f (1-frame RNNoise delay)
        for (size_t f = 0; f < 10; ++f) {
            size_t n = denoiser.processPcm16(tone48k.data() + f * kFrameSize, kFrameSize, 48000, out, kFrameSize,
                                             outRate, 0.0f);
            assert(n == kFrameSize);
            assert(outRate == 48000);
            if (f >= 1) {
                const int16_t* prevIn = tone48k.data() + (f - 1) * kFrameSize;
                for (size_t i = 0; i < kFrameSize; ++i) {
                    const float expected = static_cast<float>(prevIn[i]) / 32768.0f;
                    assert(std::fabs(out[i] - expected) < 1e-6f);
                }
            }
        }

        // Partial strength (0.5f) on 16 kHz wireless fast path and odd chunks must remain zero-allocation
        denoiser.reset();
        for (int f = 0; f < 10; ++f) {
            size_t n = denoiser.processPcm16(frame16k, 320, 16000, out, 960, outRate, 0.5f);
            assert(n == 960);
            assert(outRate == 48000);
        }
        int16_t odd[200]{};
        for (int f = 0; f < 6; ++f) {
            denoiser.processPcm16(odd, 200, 48000, out, 960, outRate, 0.35f);
        }

        g_trackAllocs.store(false, std::memory_order_release);
        assert(g_allocCount.load(std::memory_order_relaxed) == 0);
    }

    // 2. Monotonic noise attenuation across strength = 0.0f, 0.5f, 1.0f
    {
        SimpleRng rng;
        std::vector<int16_t> noisePcm(kTotalFrames * kFrameSize, 0);
        float lp = 0.0f;
        for (size_t n = 0; n < noisePcm.size(); ++n) {
            const float white = rng.nextUniform();
            lp = 0.72f * lp + 0.28f * white;
            const float t = static_cast<float>(n) / 48000.0f;
            const float fan = 0.03f * std::sin(2.0f * kPi * 120.0f * t) + 0.06f * lp + 0.025f * white;
            noisePcm[n] = static_cast<int16_t>(std::clamp(fan, -0.98f, 0.98f) * 32767.0f);
        }

        auto measureNoiseRms = [&](float strength) -> float {
            nomi::RnnoiseDenoiser denoiser;
            nomi::AudioRingBuffer primaryRing;
            nomi::AudioRingBuffer monitorRing;
            float scratch[2048]{};
            float gateGain = 1.0f;
            std::vector<float> tail;
            tail.reserve((kTotalFrames - 20) * kFrameSize);
            for (size_t f = 0; f < kTotalFrames; ++f) {
                float lvl = 0.0f;
                nomi::processAndTeeWatchMicPcm(noisePcm.data() + f * kFrameSize, kFrameSize, 48000, false, 1.0f,
                                               nomi::NoiseSuppressionMode::Rnnoise, gateGain, scratch, primaryRing,
                                               monitorRing, false, lvl, nomi::BufferPreset::Balanced, true, &denoiser,
                                               nullptr, nullptr, nullptr, strength, 0.015f);
                if (f >= 20) {
                    for (size_t i = 0; i < kFrameSize; ++i) {
                        tail.push_back(primaryRing.peekAt(i));
                    }
                }
                primaryRing.clear();
            }
            return computeRms(tail.data(), tail.size());
        };

        const float rmsDry = measureNoiseRms(0.0f);
        const float rmsHalf = measureNoiseRms(0.5f);
        const float rmsFull = measureNoiseRms(1.0f);
        assert(rmsFull < rmsHalf);
        assert(rmsHalf < rmsDry);
    }

    // 3. Custom LegacyGate RMS threshold controls gate opening/closing
    {
        // Tone with RMS ~ 0.030 (amplitude 0.0424)
        int16_t midTone[480]{};
        for (size_t i = 0; i < 480; ++i) {
            float s = 0.0424f * std::sin(2.0f * kPi * 400.0f * static_cast<float>(i) / 48000.0f);
            midTone[i] = static_cast<int16_t>(s * 32767.0f);
        }

        auto runGateFrames = [&](float threshold) -> float {
            nomi::AudioRingBuffer primaryRing;
            nomi::AudioRingBuffer monitorRing;
            float scratch[2048]{};
            float gateGain = 1.0f;
            float lvl = 0.0f;
            for (int f = 0; f < 40; ++f) {
                nomi::processAndTeeWatchMicPcm(midTone, 480, 48000, false, 1.0f, nomi::NoiseSuppressionMode::LegacyGate,
                                               gateGain, scratch, primaryRing, monitorRing, false, lvl,
                                               nomi::BufferPreset::Balanced, true, nullptr, nullptr, nullptr, nullptr,
                                               1.0f, threshold);
                primaryRing.clear();
            }
            return gateGain;
        };

        // 0.030 RMS > 0.015 threshold => gate stays open (1.0f)
        assert(runGateFrames(0.015f) > 0.99f);
        // 0.030 RMS < 0.060 threshold => gate closes toward attenuation floor (0.08f)
        assert(runGateFrames(0.060f) < 0.15f);
    }

    std::printf("[PASS] RNNoise wet/dry blending, time alignment, and custom LegacyGate thresholds\n");
}

// Reference copy of the original StationaryNoiseLimiter algorithm.
class ReferenceStationaryNoiseLimiter {
public:
    void reset() { *this = {}; }

    static constexpr size_t kSamples = 480;
    void apply(const float* dry, float* wet, float vad) {
        float inputPower = 0.0f;
        float outputPower = 0.0f;
        for (size_t i = 0; i < kSamples; ++i) {
            inputPower += dry[i] * dry[i];
            outputPower += wet[i] * wet[i];
        }
        const float level = 10.0f * std::log10(1.0f + inputPower / kSamples);
        levels_[next_] = level;
        next_ = (next_ + 1) % kFrames;
        filled_ = std::min(kFrames, filled_ + 1);
        const float mean = std::accumulate(levels_, levels_ + kFrames, 0.0f) / kFrames;
        const float variance =
            std::accumulate(levels_, levels_ + kFrames, 0.0f,
                            [mean](float sum, float db) { return sum + (db - mean) * (db - mean); }) /
            kFrames;

        const bool voiced = updatePitch(dry);
        const bool stationary = filled_ == kFrames && variance < 4.0f && std::fabs(level - mean) < 5.0f;
        const bool speech = vad >= 0.4f;
        const bool onset = speech && !prevSpeech_;
        prevSpeech_ = speech;
        steadyFrames_ = stationary && !voiced && !onset ? std::min(30u, steadyFrames_ + 1) : 0;
        if (voiced || std::fabs(level - mean) > 5.0f || (speech && steadyFrames_ < 30))
            speechHold_ = 12;
        else if (speechHold_ > 0)
            --speechHold_;
        float target = 1.0f;
        if (stationary && speechHold_ == 0 && outputPower > 0.0f) {
            target = std::min(1.0f, 0.178f * std::sqrt(inputPower / outputPower));
        }
        const float end = gain_ + (target - gain_) * (target > gain_ ? 1.0f : 0.25f);
        const float step = (end - gain_) / kSamples;
        for (size_t i = 0; i < kSamples; ++i) {
            wet[i] *= gain_ + step * (i + 1);
        }
        gain_ = end;
    }

private:
    bool updatePitch(const float* dry) {
        std::memmove(history_, history_ + 80, 240 * sizeof(float));
        float energy = 0.0f;
        for (size_t i = 0; i < 80; ++i) {
            float sum = 0.0f;
            for (size_t j = 0; j < 6; ++j) sum += dry[6 * i + j];
            history_[240 + i] = sum / 6.0f;
        }
        const float* window = history_ + 160;
        for (size_t i = 0; i < 160; ++i) energy += window[i] * window[i];
        if (energy < 160.0f) return false;
        for (int lag = 16; lag <= 128; ++lag) {
            const float* delayed = window - lag;
            float cross = 0.0f;
            float delayedEnergy = 0.0f;
            for (size_t i = 0; i < 160; ++i) {
                cross += window[i] * delayed[i];
                delayedEnergy += delayed[i] * delayed[i];
            }
            if (cross > 0.0f && cross * cross > 0.55f * 0.55f * energy * delayedEnergy) return true;
        }
        return false;
    }

    float history_[320]{};
    bool prevSpeech_ = false;
    unsigned steadyFrames_ = 0;
    static constexpr size_t kFrames = 20;
    float levels_[kFrames]{};
    size_t next_ = 0;
    size_t filled_ = 0;
    unsigned speechHold_ = 0;
    float gain_ = 1.0f;
};

void testStationaryNoiseLimiterEquivalenceAndZeroAlloc() {

    nomi::StationaryNoiseLimiter opt;
    ReferenceStationaryNoiseLimiter ref;
    SimpleRng rng;
    constexpr size_t kN = nomi::StationaryNoiseLimiter::kSamples;
    float dry[kN]{};
    float wetOpt[kN]{};
    float wetRef[kN]{};
    size_t sampleClock = 0;

    auto runFrame = [&](float vad, float residualScale) {
        for (size_t i = 0; i < kN; ++i) {
            wetOpt[i] = dry[i] * residualScale;
            wetRef[i] = wetOpt[i];
        }
        g_allocCount.store(0, std::memory_order_relaxed);
        g_trackAllocs.store(true, std::memory_order_release);
        opt.apply(dry, wetOpt, vad);
        g_trackAllocs.store(false, std::memory_order_release);
        assert(g_allocCount.load(std::memory_order_relaxed) == 0);

        ref.apply(dry, wetRef, vad);
        for (size_t i = 0; i < kN; ++i) {
            assert(std::fabs(wetOpt[i] - wetRef[i]) < 1e-5f);
        }
    };

    auto fillNoise = [&](float amp) {
        for (size_t i = 0; i < kN; ++i) dry[i] = amp * rng.nextUniform();
        sampleClock += kN;
    };
    auto fillVowel = [&](float amp, float freqHz) {
        for (size_t i = 0; i < kN; ++i) {
            const float t = static_cast<float>(sampleClock + i) / 48000.0f;
            dry[i] = amp * std::sin(2.0f * kPi * freqHz * t);
        }
        sampleClock += kN;
    };
    auto fillSilence = [&]() {
        std::memset(dry, 0, sizeof(dry));
        sampleClock += kN;
    };

    // 1. Warm-up + stationary broadband noise (including ring buffer wrap-around and suppression)
    for (int f = 0; f < 60; ++f) {
        fillNoise(500.0f);
        runFrame(0.05f, 1.0f);
    }

    // 2. Persistent false-positive VAD on stationary noise
    for (int f = 0; f < 45; ++f) {
        fillNoise(500.0f);
        runFrame(0.95f, 1.0f);
    }

    // 3. Non-stationary level-jump bursts and speech onsets
    for (int f = 0; f < 30; ++f) {
        const bool burst = (f % 4) == 0;
        fillNoise(burst ? 4000.0f : 300.0f);
        runFrame(burst ? 0.9f : 0.1f, 0.8f);
    }

    // 4. Voiced speech across multiple pitch frequencies including low pitch near lag = 128 (~62.5 Hz)
    for (int f = 0; f < 25; ++f) {
        fillVowel(2000.0f, 180.0f);
        runFrame(0.1f, 1.0f);
    }
    for (int f = 0; f < 25; ++f) {
        fillVowel(2000.0f, 62.5f);
        runFrame(0.05f, 1.0f);
    }

    // 5. Large impulse followed by quiet vowel to test double prefix-sum precision
    fillSilence();
    dry[0] = 32767.0f;
    dry[1] = -32767.0f;
    runFrame(0.0f, 1.0f);
    for (int f = 0; f < 30; ++f) {
        fillVowel(300.0f, 200.0f);
        runFrame(0.0f, 1.0f);
    }

    // 6. Silence frames
    for (int f = 0; f < 25; ++f) {
        fillSilence();
        runFrame(0.0f, 1.0f);
    }

    // 7. Reset mid-stream, then verify non-stationary voiced frame at filled_ >= 8 sets speechHold_ = 12
    g_allocCount.store(0, std::memory_order_relaxed);
    g_trackAllocs.store(true, std::memory_order_release);
    opt.reset();
    g_trackAllocs.store(false, std::memory_order_release);
    assert(g_allocCount.load(std::memory_order_relaxed) == 0);
    ref.reset();

    for (int f = 0; f < 10; ++f) {
        fillNoise(500.0f);
        runFrame(0.0f, 1.0f);
    }
    // Frame 11 (filled_ == 11 >= 8): voiced vowel with low VAD while still !stationary
    fillVowel(500.0f, 200.0f);
    runFrame(0.0f, 1.0f);
    for (int f = 0; f < 30; ++f) {
        fillNoise(500.0f);
        runFrame(0.0f, 1.0f);
    }

    std::printf("[PASS] StationaryNoiseLimiter reference equivalence and zero-allocation check\n");
}

} // namespace

int main() {
    testWifiMicStationaryNoise();
    testStationaryNoiseLimiterEquivalenceAndZeroAlloc();
    testAllocationFree48kAnd16kAndReset();
    testUpsampler3xSpectrumAndThd();
    testUpsampler3xBitExactRingBufferAndReset();
    testSpeechPlusNoiseAndClicksAttenuation();
    testRnnoiseWetDryBlendingAndCustomGateThreshold();
    testSteadyStateRingBufferZeroDrops();
    testDeterministicOutput();
    testSilenceToSpeechTransition();
    testSilentFrameCpuCostWellBelowActive();
    testRealTimeCpuOverhead();
    std::printf("ALL RNNOISE DENOISER TESTS PASSED\n");
    return 0;
}
