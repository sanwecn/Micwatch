#pragma once

#include "../third_party/rnnoise/include/rnnoise.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace nomi {

/**
 * Allocation-free 3x polyphase windowed-sinc FIR upsampler (16 kHz -> 48 kHz).
 * Uses 4 taps per phase (12-tap prototype at 48 kHz, ~0.09 ms group delay) to
 * suppress 16 kHz spectral images before feeding 48 kHz RNNoise Bark bands.
 */
class Upsampler3x {
public:
    void reset() { std::memset(hist_, 0, sizeof(hist_)); }

    /**
     * Upsamples inCount samples at 16 kHz into 3 * inCount samples at 48 kHz.
     * Caller must ensure out has room for at least 3 * inCount floats.
     */
    size_t process(const float* in, size_t inCount, float* out) {
        if (!in || !out || inCount == 0) return 0;

        // 12-tap Kaiser/Hann windowed-sinc prototype for 3x interpolation (cutoff ~7.2 kHz @ 48 kHz),
        // split into 3 polyphase branches, each normalized to unit DC gain (sum = 1.0).
        // Phase 0 (offset +0/3): exact sample alignment at tap 1 with slight smoothing
        // Phase 1 (offset +1/3): cubic-like sinc interpolation
        // Phase 2 (offset +2/3): symmetric mirror of Phase 1
        static constexpr float kP0[4] = {-0.0360f, 0.9640f, 0.0900f, -0.0180f};
        static constexpr float kP1[4] = {-0.0680f, 0.7220f, 0.4040f, -0.0580f};
        static constexpr float kP2[4] = {-0.0580f, 0.4040f, 0.7220f, -0.0680f};

        float h0 = hist_[0];
        float h1 = hist_[1];
        float h2 = hist_[2];

        size_t outIdx = 0;
        for (size_t i = 0; i < inCount; ++i) {
            const float x3 = in[i];
            out[outIdx++] = kP0[0] * h0 + kP0[1] * h1 + kP0[2] * h2 + kP0[3] * x3;
            out[outIdx++] = kP1[0] * h0 + kP1[1] * h1 + kP1[2] * h2 + kP1[3] * x3;
            out[outIdx++] = kP2[0] * h0 + kP2[1] * h1 + kP2[2] * h2 + kP2[3] * x3;
            h0 = h1;
            h1 = h2;
            h2 = x3;
        }

        hist_[0] = h0;
        hist_[1] = h1;
        hist_[2] = h2;
        return outIdx;
    }

private:
    float hist_[3]{};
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

    /**
     * Resets RNNoise internal GRU/spectral state, 3x upsampler history, and staging buffer
     * with zero heap allocations.
     */
    void reset() {
        if (state_) {
            rnnoise_reset(state_);
        }
        upsampler3x_.reset();
        stagedCount_ = 0;
    }

    /**
     * Processes PCM16 mono samples into normalized [-1.0f, 1.0f] denoised 48 kHz float samples.
     * Returns the number of output samples written to outNormalized (up to maxOut), and sets
     * outRate to the output sample rate (48000 when denoised, or srcRate if unsupported rate).
     *
     * Zero heap allocations in all code paths.
     */
    size_t processPcm16(const int16_t* pcm, size_t samples, uint32_t srcRate, float* outNormalized, size_t maxOut,
                        uint32_t& outRate) {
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

        // Fast path 1: 48 kHz USB 10 ms frame (exact 480 samples, zero extra buffering)
        if (srcRate == kTargetRate && samples == kFrameSize && stagedCount_ == 0 && maxOut >= kFrameSize) {
            for (size_t i = 0; i < kFrameSize; ++i) {
                frameScratch_[i] = static_cast<float>(pcm[i]);
            }
            rnnoise_process_frame(state_, frameScratch_, frameScratch_);
            for (size_t i = 0; i < kFrameSize; ++i) {
                outNormalized[i] = frameScratch_[i] * kInv32768;
            }
            return kFrameSize;
        }

        // Fast path 2: 16 kHz Wi-Fi / Bluetooth 20 ms frame (320 samples -> 3x upsample -> 2 x 480 samples)
        if (srcRate == kWirelessRate && samples == 320 && stagedCount_ == 0 && maxOut >= 2 * kFrameSize) {
            for (size_t i = 0; i < 320; ++i) {
                in16kScratch_[i] = static_cast<float>(pcm[i]);
            }
            upsampler3x_.process(in16kScratch_, 320, up48kScratch_);
            rnnoise_process_frame(state_, up48kScratch_, up48kScratch_);
            rnnoise_process_frame(state_, up48kScratch_ + kFrameSize, up48kScratch_ + kFrameSize);
            for (size_t i = 0; i < 2 * kFrameSize; ++i) {
                outNormalized[i] = up48kScratch_[i] * kInv32768;
            }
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
                rnnoise_process_frame(state_, frameScratch_, stageBuf_);
                stagedCount_ = 0;
                const size_t toCopy = std::min(kFrameSize, maxOut - outWritten);
                for (size_t i = 0; i < toCopy; ++i) {
                    outNormalized[outWritten + i] = frameScratch_[i] * kInv32768;
                }
                outWritten += toCopy;
            }
        }
        return outWritten;
    }

private:
    DenoiseState* state_ = nullptr;
    Upsampler3x upsampler3x_;
    float in16kScratch_[kMaxUpsampleIn]{};
    float up48kScratch_[kMaxUpsampleIn * 3]{};
    float stageBuf_[kFrameSize]{};
    float frameScratch_[kFrameSize]{};
    size_t stagedCount_ = 0;
};

} // namespace nomi
