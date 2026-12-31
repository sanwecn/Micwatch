#pragma once

#include "../third_party/rnnoise/include/rnnoise.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numeric>

namespace nomi {

/**
 * Allocation-free 3x polyphase linear-phase Nyquist-3 FIR upsampler (16 kHz -> 48 kHz).
 * Derived from a strictly symmetric 35-tap Kaiser-windowed sinc prototype (beta = 6.0,
 * fc = fs/6 = 8 kHz @ 48 kHz, center tap h[18] = 1.0, h[18 - d] = h[18 + d], exact constant
 * group delay of 18 samples = 0.375 ms @ 48 kHz):
 * - Phase 0 (offset +0/3): exact identity tap x[i - 6] (centroid 5.000, zero multiplies)
 * - Phase 1 (offset +1/3): 12-tap Kaiser-sinc branch (unit DC gain, exact mirror of Phase 2)
 * - Phase 2 (offset +2/3): exact time-reversal of Phase 1 (kP2[j] == kP1[11 - j])
 */
class Upsampler3x {
public:
    static constexpr size_t kTapsPerPhase = 12;
    static constexpr size_t kHistoryLen = kTapsPerPhase - 1;

    static constexpr float kP1[kTapsPerPhase] = {
        -0.00379141f, +0.01351526f, -0.03499462f, +0.07882127f, -0.18178648f, +0.82094306f,
        +0.40070902f, -0.13505648f, +0.06056001f, -0.02605808f, +0.00929155f, -0.00215310f,
    };
    static constexpr float kP2[kTapsPerPhase] = {
        -0.00215310f, +0.00929155f, -0.02605808f, +0.06056001f, -0.13505648f, +0.40070902f,
        +0.82094306f, -0.18178648f, +0.07882127f, -0.03499462f, +0.01351526f, -0.00379141f,
    };

    void reset() {
        std::memset(hist_, 0, sizeof(hist_));
        head_ = 0;
    }

    /**
     * Upsamples inCount samples at 16 kHz into 3 * inCount samples at 48 kHz.
     * Caller must ensure out has room for at least 3 * inCount floats.
     */
    size_t process(const float* in, size_t inCount, float* out) {
        if (!in || !out || inCount == 0) return 0;

        size_t outIdx = 0;
        for (size_t i = 0; i < inCount; ++i) {
            const float xNew = in[i];
            const float* hist = hist_ + head_;

            // Phase 0: exact identity tap at index 5 (x[i - 6])
            out[outIdx++] = hist[5];

            // Phase 1 & Phase 2: symmetric mirror 12-tap polyphase dot products
            float acc1 = kP1[kTapsPerPhase - 1] * xNew;
            float acc2 = kP2[kTapsPerPhase - 1] * xNew;
            for (size_t j = 0; j < kHistoryLen; ++j) {
                const float h = hist[j];
                acc1 += kP1[j] * h;
                acc2 += kP2[j] * h;
            }
            out[outIdx++] = acc1;
            out[outIdx++] = acc2;

            hist_[head_] = xNew;
            hist_[head_ + kHistoryLen] = xNew;
            if (++head_ == kHistoryLen) {
                head_ = 0;
            }
        }

        return outIdx;
    }

private:
    float hist_[2 * kHistoryLen]{};
    size_t head_ = 0;
};

// On band-limited input RNNoise can leave steady noise at unity gain even
// while its voice detector reports silence. Limit only that residual, using
// the dry frame aligned with the 10 ms overlap-add output as the reference.
class StationaryNoiseLimiter {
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
        // Track 200 ms of log energy. A speech onset or a change in level
        // immediately opens the limiter, even if the VAD is late.
        const float level = 10.0f * std::log10(1.0f + inputPower / kSamples);
        levels_[next_] = level;
        next_ = (next_ + 1) % kFrames;
        filled_ = std::min(kFrames, filled_ + 1);
        const float mean = std::accumulate(levels_, levels_ + kFrames, 0.0f) / kFrames;
        const float variance =
            std::accumulate(levels_, levels_ + kFrames, 0.0f,
                            [mean](float sum, float db) { return sum + (db - mean) * (db - mean); }) /
            kFrames;

        // Protect sustained vowels even when the neural VAD misses them.
        // Conversely, band-limited broadband noise sometimes pins VAD near
        // unity. Require a longer unvoiced, steady interval in that case.
        pushPitchHistory(dry);
        const float levelDiff = std::fabs(level - mean);
        const bool levelJump = levelDiff > 5.0f;
        const bool stationary = filled_ == kFrames && variance < 4.0f && levelDiff < 5.0f;
        const bool speech = vad >= 0.4f;
        const bool onset = speech && !prevSpeech_;
        prevSpeech_ = speech;
        // Skip the pitch search whenever voiced cannot alter steadyFrames_,
        // speechHold_, or any future stationary frame (early warm-up frames
        // where filled_ + 12 < kFrames decay any speechHold_ before frame 20).
        const bool skipPitch = levelJump || (!stationary && speech) || onset || filled_ + 12 < kFrames;
        const bool voiced = skipPitch ? false : detectPitch();
        steadyFrames_ = stationary && !voiced && !onset ? std::min(30u, steadyFrames_ + 1) : 0;
        if (voiced || levelJump || (speech && steadyFrames_ < 30))
            speechHold_ = 12;
        else if (speechHold_ > 0)
            --speechHold_;
        float target = 1.0f;
        if (stationary && speechHold_ == 0 && outputPower > 0.0f) {
            // Cap the residual at -15 dB relative to input. Do not compound
            // suppression if the neural filter already did enough.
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
    static constexpr size_t kPitchHistory = 320;

    // Decimate 480 samples at 48 kHz to 80 samples at 8 kHz with a 6-sample
    // box filter and append into the doubled ring buffer without memmove.
    void pushPitchHistory(const float* dry) {
        for (size_t i = 0; i < 80; ++i) {
            float sum = 0.0f;
            for (size_t j = 0; j < 6; ++j) sum += dry[6 * i + j];
            const float sample = sum / 6.0f;
            history_[histHead_ + i] = sample;
            history_[histHead_ + kPitchHistory + i] = sample;
        }
        histHead_ += 80;
        if (histHead_ == kPitchHistory) histHead_ = 0;
    }

    // Normalized autocorrelation on a 20 ms window at 8 kHz using O(1)
    // prefix-sum energy lookups and 4-lag unrolling.
    bool detectPitch() const {
        const float* hist = history_ + histHead_;
        const float* slice = hist + 32;
        double prefixSq[289];
        prefixSq[0] = 0.0;
        for (size_t i = 0; i < 288; ++i) {
            const double s = static_cast<double>(slice[i]);
            prefixSq[i + 1] = prefixSq[i] + s * s;
        }
        const float energy = static_cast<float>(prefixSq[288] - prefixSq[128]);
        if (energy < 160.0f) return false;

        constexpr float kPitchThresholdSq = 0.55f * 0.55f;
        const float threshEnergy = kPitchThresholdSq * energy;
        const float* window = hist + 160;
        for (int lag = 16; lag <= 124; lag += 4) {
            const float* d0 = window - lag;
            const float* d1 = d0 - 1;
            const float* d2 = d0 - 2;
            const float* d3 = d0 - 3;
            float c0 = 0.0f;
            float c1 = 0.0f;
            float c2 = 0.0f;
            float c3 = 0.0f;
            for (size_t i = 0; i < 160; ++i) {
                const float w = window[i];
                c0 += w * d0[i];
                c1 += w * d1[i];
                c2 += w * d2[i];
                c3 += w * d3[i];
            }
            const size_t base = static_cast<size_t>(128 - lag);
            const float e0 = static_cast<float>(prefixSq[base + 160] - prefixSq[base]);
            if (c0 > 0.0f && c0 * c0 > threshEnergy * e0) return true;
            const float e1 = static_cast<float>(prefixSq[base + 159] - prefixSq[base - 1]);
            if (c1 > 0.0f && c1 * c1 > threshEnergy * e1) return true;
            const float e2 = static_cast<float>(prefixSq[base + 158] - prefixSq[base - 2]);
            if (c2 > 0.0f && c2 * c2 > threshEnergy * e2) return true;
            const float e3 = static_cast<float>(prefixSq[base + 157] - prefixSq[base - 3]);
            if (c3 > 0.0f && c3 * c3 > threshEnergy * e3) return true;
        }
        // Scalar remainder for lag = 128.
        {
            const float* delayed = window - 128;
            float cross = 0.0f;
            for (size_t i = 0; i < 160; ++i) {
                cross += window[i] * delayed[i];
            }
            const float delayedEnergy = static_cast<float>(prefixSq[160] - prefixSq[0]);
            if (cross > 0.0f && cross * cross > threshEnergy * delayedEnergy) return true;
        }
        return false;
    }

    float history_[2 * kPitchHistory]{};
    size_t histHead_ = 0;
    bool prevSpeech_ = false;
    unsigned steadyFrames_ = 0;
    static constexpr size_t kFrames = 20;
    float levels_[kFrames]{};
    size_t next_ = 0;
    size_t filled_ = 0;
    unsigned speechHold_ = 0;
    float gain_ = 1.0f;
};

/**
 * Pre-allocated, zero-streaming-allocation RNNoise wrapper supporting:
 * - 48 kHz 480-sample USB frames directly (zero extra buffering)
 * - 16 kHz 320-sample Wi-Fi / Bluetooth frames upsampled 3x to two 480-sample 48 kHz frames
 * - Arbitrary frame sizes via a fixed 480-sample staging buffer (no heap allocation)
 */
class RnnoiseDenoiser {
public:
    static constexpr size_t kFrameSize = 480;
    static constexpr uint32_t kTargetRate = 48000;
    static constexpr uint32_t kWirelessRate = 16000;
    static constexpr size_t kMaxUpsampleIn = 640; // 640 * 3 = 1920 <= 2048

    RnnoiseDenoiser() : state_(rnnoise_create(nullptr)) {}

    ~RnnoiseDenoiser() {
        if (state_) {
            rnnoise_destroy(state_);
            state_ = nullptr;
        }
    }

    RnnoiseDenoiser(const RnnoiseDenoiser&) = delete;
    RnnoiseDenoiser& operator=(const RnnoiseDenoiser&) = delete;
    RnnoiseDenoiser(RnnoiseDenoiser&&) = delete;
    RnnoiseDenoiser& operator=(RnnoiseDenoiser&&) = delete;

    bool isReady() const { return state_ != nullptr; }

    void setWifiMicOnly(bool enabled) {
        if (enabled != wifiMicOnly_) {
            limiter_.reset();
            wifiMicOnly_ = enabled;
        }
    }

    /**
     * Resets RNNoise internal GRU/spectral state, 3x upsampler history, and staging buffer
     * with zero heap allocations.
     */
    void reset() {
        if (state_) {
            rnnoise_reset(state_);
        }
        upsampler3x_.reset();
        limiter_.reset();
        stagedCount_ = 0;
        std::memset(prevDryFrame_, 0, sizeof(prevDryFrame_));
    }

    /**
     * Processes PCM16 mono samples into normalized [-1.0f, 1.0f] denoised 48 kHz float samples.
     * Returns the number of output samples written to outNormalized (up to maxOut), and sets
     * outRate to the output sample rate (48000 when denoised, or srcRate if unsupported rate).
     *
     * strength in [0.0f, 1.0f] blends the 1-frame-aligned dry signal (matching RNNoise's
     * 480-sample overlap-add synthesis delay) with the denoised output.
     *
     * Zero heap allocations in all code paths.
     */
    size_t processPcm16(const int16_t* pcm, size_t samples, uint32_t srcRate, float* outNormalized, size_t maxOut,
                        uint32_t& outRate, float strength = 1.0f) {
        if (!pcm || !outNormalized || samples == 0 || maxOut == 0) {
            outRate = srcRate;
            return 0;
        }

        constexpr float kInv32768 = 1.0f / 32768.0f;

        if (!state_ || (srcRate != kTargetRate && srcRate != kWirelessRate)) {
            outRate = srcRate;
            const size_t n = std::min(samples, maxOut);
            for (size_t i = 0; i < n; ++i) {
                outNormalized[i] = static_cast<float>(pcm[i]) * kInv32768;
            }
            return n;
        }

        outRate = kTargetRate;
        const float wetGain = std::isfinite(strength) ? std::clamp(strength, 0.0f, 1.0f) : 1.0f;

        // Fast path 1: 48 kHz USB 10 ms frame (exact 480 samples, zero extra buffering)
        if (srcRate == kTargetRate && samples == kFrameSize && stagedCount_ == 0 && maxOut >= kFrameSize) {
            for (size_t i = 0; i < kFrameSize; ++i) {
                dryFrameScratch_[i] = static_cast<float>(pcm[i]);
            }
            processDryScratchBlended(outNormalized, kFrameSize, wetGain);
            return kFrameSize;
        }

        // Fast path 2: 16 kHz Wi-Fi / Bluetooth 20 ms frame (320 samples -> 3x upsample -> 2 x 480 samples)
        if (srcRate == kWirelessRate && samples == 320 && stagedCount_ == 0 && maxOut >= 2 * kFrameSize) {
            for (size_t i = 0; i < 320; ++i) {
                in16kScratch_[i] = static_cast<float>(pcm[i]);
            }
            upsampler3x_.process(in16kScratch_, 320, up48kScratch_);
            processFrameBlended(up48kScratch_, outNormalized, kFrameSize, wetGain);
            processFrameBlended(up48kScratch_ + kFrameSize, outNormalized + kFrameSize, kFrameSize, wetGain);
            return 2 * kFrameSize;
        }

        // General allocation-free fallback for non-standard chunk sizes at 48 kHz or 16 kHz
        const float* feedPtr = nullptr;
        size_t feedCount = 0;
        if (srcRate == kWirelessRate) {
            const size_t clampedIn = std::min(samples, kMaxUpsampleIn);
            for (size_t i = 0; i < clampedIn; ++i) {
                in16kScratch_[i] = static_cast<float>(pcm[i]);
            }
            feedCount = upsampler3x_.process(in16kScratch_, clampedIn, up48kScratch_);
            feedPtr = up48kScratch_;
        } else {
            feedCount = std::min(samples, kMaxUpsampleIn * 3);
            for (size_t i = 0; i < feedCount; ++i) {
                up48kScratch_[i] = static_cast<float>(pcm[i]);
            }
            feedPtr = up48kScratch_;
        }

        size_t outWritten = 0;
        size_t pos = 0;
        while (pos < feedCount) {
            const size_t need = kFrameSize - stagedCount_;
            const size_t take = std::min(need, feedCount - pos);
            std::memcpy(stageBuf_ + stagedCount_, feedPtr + pos, take * sizeof(float));
            stagedCount_ += take;
            pos += take;

            if (stagedCount_ == kFrameSize) {
                stagedCount_ = 0;
                const size_t toCopy = std::min(kFrameSize, maxOut - outWritten);
                processFrameBlended(stageBuf_, outNormalized + outWritten, toCopy, wetGain);
                outWritten += toCopy;
            }
        }
        return outWritten;
    }

private:
    void processFrameBlended(const float* inFrame, float* outNormalized, size_t toCopy, float wetGain) {
        std::memcpy(dryFrameScratch_, inFrame, kFrameSize * sizeof(float));
        processDryScratchBlended(outNormalized, toCopy, wetGain);
    }

    void processDryScratchBlended(float* outNormalized, size_t toCopy, float wetGain) {
        constexpr float kInv32768 = 1.0f / 32768.0f;
        const float vad = rnnoise_process_frame(state_, frameScratch_, dryFrameScratch_);
        if (wifiMicOnly_) limiter_.apply(prevDryFrame_, frameScratch_, vad);
        if (wetGain >= 0.9999f) {
            for (size_t i = 0; i < toCopy; ++i) {
                outNormalized[i] = frameScratch_[i] * kInv32768;
            }
        } else {
            const float dryGain = 1.0f - wetGain;
            for (size_t i = 0; i < toCopy; ++i) {
                outNormalized[i] = (prevDryFrame_[i] * dryGain + frameScratch_[i] * wetGain) * kInv32768;
            }
        }
        std::memcpy(prevDryFrame_, dryFrameScratch_, kFrameSize * sizeof(float));
    }

    DenoiseState* state_ = nullptr;
    StationaryNoiseLimiter limiter_;
    bool wifiMicOnly_ = false;
    Upsampler3x upsampler3x_;
    float in16kScratch_[kMaxUpsampleIn]{};
    float up48kScratch_[kMaxUpsampleIn * 3]{};
    float stageBuf_[kFrameSize]{};
    float frameScratch_[kFrameSize]{};
    float dryFrameScratch_[kFrameSize]{};
    float prevDryFrame_[kFrameSize]{};
    size_t stagedCount_ = 0;
};

} // namespace nomi
