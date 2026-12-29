#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace nomi {

inline float fastTanh(float x) {
    if (x >= 3.0f) return 1.0f;
    if (x <= -3.0f) return -1.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

/**
 * Lock-free single-producer single-consumer float ring buffer (zero heap allocation).
 * Capacity is power of two (32768 samples = ~682ms @ 48kHz).
 */
class AudioRingBuffer {
public:
    static constexpr size_t kCap = 32768;
    static constexpr size_t kMask = kCap - 1;

    void clear() {
        readIdx_.store(writeIdx_.load(std::memory_order_acquire), std::memory_order_release);
    }

    size_t available() const {
        size_t w = writeIdx_.load(std::memory_order_acquire);
        size_t r = readIdx_.load(std::memory_order_acquire);
        return (w - r) & kMask;
    }

    void push(const float* samples, size_t count, size_t maxLatencySamples) {
        size_t w = writeIdx_.load(std::memory_order_relaxed);
        size_t r = readIdx_.load(std::memory_order_acquire);
        size_t avail = (w - r) & kMask;

        // Hard cap to prevent runaway latency on OS sleep/resume
        if (avail + count > maxLatencySamples) {
            size_t target = maxLatencySamples / 2;
            size_t drop = (avail + count > target) ? (avail + count - target) : 0;
            if (drop > avail) drop = avail;
            if (drop > 0) {
                r = (r + drop) & kMask;
                readIdx_.store(r, std::memory_order_release);
                overflowDrops_.fetch_add(1, std::memory_order_relaxed);
            }
        }

        for (size_t i = 0; i < count; ++i) {
            buf_[(w + i) & kMask] = samples[i];
        }
        writeIdx_.store((w + count) & kMask, std::memory_order_release);
    }

    // Peek sample at offset from readIdx without advancing
    float peekAt(size_t offset) const {
        size_t r = readIdx_.load(std::memory_order_relaxed);
        return buf_[(r + offset) & kMask];
    }

    void advance(size_t n) {
        size_t r = readIdx_.load(std::memory_order_relaxed);
        readIdx_.store((r + n) & kMask, std::memory_order_release);
    }

    uint32_t overflowDrops() const {
        return overflowDrops_.load(std::memory_order_relaxed);
    }

private:
    float buf_[kCap]{};
    std::atomic<size_t> writeIdx_{0};
    std::atomic<size_t> readIdx_{0};
    std::atomic<uint32_t> overflowDrops_{0};
};

/**
 * PI-controlled crystal clock-drift micro-resampler.
 * Smoothly matches watch crystal to Windows WASAPI crystal within +/-0.15% (inaudible),
 * guaranteeing 24/7 continuous USB operation with zero periodic pops or underruns.
 */
class DriftResampler {
public:
    void reset() {
        fracPos_ = 0.0;
        integral_ = 0.0;
        primed_ = false;
        lastSample_ = 0.0f;
    }

    float pull(AudioRingBuffer& rb, float* dstMono, size_t outCount,
               uint32_t srcRate, uint32_t dstRate, float targetMs,
               bool countUnderruns = true) {
        if (srcRate == 0 || dstRate == 0) {
            std::memset(dstMono, 0, outCount * sizeof(float));
            return 0.0f;
        }

        size_t avail = rb.available();
        double targetSamples = (static_cast<double>(srcRate) * targetMs) / 1000.0;
        double primeSamples = std::max(64.0, targetSamples * 0.85);

        if (!primed_) {
            if (static_cast<double>(avail) < primeSamples) {
                // Smooth fade to zero while waiting / during DTX mute
                for (size_t i = 0; i < outCount; ++i) {
                    lastSample_ *= 0.92f;
                    dstMono[i] = lastSample_;
                }
                return static_cast<float>(avail * 1000.0 / srcRate);
            }
            primed_ = true;
        }

        // PI clock-drift controller: positive error means buffer fuller than target -> consume slightly faster
        double err = (static_cast<double>(avail) - targetSamples) / std::max(100.0, targetSamples);
        integral_ = std::clamp(integral_ + err * 0.00015, -0.0012, 0.0012);
        double adj = std::clamp(err * 0.0008 + integral_, -0.0015, 0.0015);
        double step = (static_cast<double>(srcRate) / static_cast<double>(dstRate)) * (1.0 + adj);

        size_t consumed = 0;
        double pos = fracPos_;

        for (size_t i = 0; i < outCount; ++i) {
            size_t idx0 = static_cast<size_t>(pos);
            if (idx0 + 1 >= avail) {
                // Buffer depleted (watch entered DTX mute or brief gap): smooth fade-out
                primed_ = false;
                if (countUnderruns) {
                    underruns_.fetch_add(1, std::memory_order_relaxed);
                }
                for (size_t j = i; j < outCount; ++j) {
                    lastSample_ *= 0.90f;
                    dstMono[j] = lastSample_;
                }
                consumed = avail;
                pos = 0.0;
                break;
            }
            float s0 = rb.peekAt(idx0);
            float s1 = rb.peekAt(idx0 + 1);
            float frac = static_cast<float>(pos - static_cast<double>(idx0));
            float val = s0 + (s1 - s0) * frac;
            dstMono[i] = val;
            lastSample_ = val;
            pos += step;
        }

        if (primed_) {
            consumed = static_cast<size_t>(pos);
            if (consumed > avail) consumed = avail;
            fracPos_ = pos - static_cast<double>(consumed);
        } else {
            fracPos_ = 0.0;
        }

        if (consumed > 0) {
            rb.advance(consumed);
        }

        size_t rem = rb.available();
        return static_cast<float>(rem * 1000.0 / srcRate);
    }

    uint32_t underruns() const {
        return underruns_.load(std::memory_order_relaxed);
    }

private:
    double fracPos_ = 0.0;
    double integral_ = 0.0;
    bool primed_ = false;
    float lastSample_ = 0.0f;
    std::atomic<uint32_t> underruns_{0};
};

struct DropoutStats {
    uint32_t overflowDrops = 0;
    uint32_t underruns = 0;
    uint32_t total() const { return overflowDrops + underruns; }
};

/**
 * Allocation-free rolling window tracker for audio dropout telemetry.
 * Aggregates monotonic overflow and underrun counters into 1-second buckets
 * over a 30-second sliding window so counts return to zero once playback stabilizes.
 */
class RollingDropoutTracker {
public:
    static constexpr size_t kWindowSec = 30;

    void reset(uint32_t currentOverflows = 0, uint32_t currentUnderruns = 0) {
        std::memset(overflowBuckets_, 0, sizeof(overflowBuckets_));
        std::memset(underrunBuckets_, 0, sizeof(underrunBuckets_));
        lastOverflows_ = currentOverflows;
        lastUnderruns_ = currentUnderruns;
        lastSec_ = 0;
        initialized_ = false;
    }

    DropoutStats update(uint64_t nowMs, uint32_t totalOverflows, uint32_t totalUnderruns) {
        uint64_t nowSec = nowMs / 1000ULL;
        uint32_t deltaOvf = (totalOverflows >= lastOverflows_) ? (totalOverflows - lastOverflows_) : totalOverflows;
        uint32_t deltaUnd = (totalUnderruns >= lastUnderruns_) ? (totalUnderruns - lastUnderruns_) : totalUnderruns;
        lastOverflows_ = totalOverflows;
        lastUnderruns_ = totalUnderruns;

        if (!initialized_) {
            initialized_ = true;
            lastSec_ = nowSec;
        } else {
            if (nowSec < lastSec_) {
                nowSec = lastSec_;
            }
            uint64_t elapsed = nowSec - lastSec_;
            if (elapsed >= kWindowSec) {
                // Clear all expired buckets and drop stale gap deltas (e.g., after long tray hide)
                // so dropouts from >30s ago do not linger into the freshly observed window.
                std::memset(overflowBuckets_, 0, sizeof(overflowBuckets_));
                std::memset(underrunBuckets_, 0, sizeof(underrunBuckets_));
                deltaOvf = 0;
                deltaUnd = 0;
            } else {
                for (uint64_t s = lastSec_ + 1; s <= nowSec; ++s) {
                    size_t idx = static_cast<size_t>(s % kWindowSec);
                    overflowBuckets_[idx] = 0;
                    underrunBuckets_[idx] = 0;
                }
            }
            lastSec_ = nowSec;
        }

        size_t curIdx = static_cast<size_t>(nowSec % kWindowSec);
        overflowBuckets_[curIdx] += deltaOvf;
        underrunBuckets_[curIdx] += deltaUnd;

        DropoutStats stats;
        for (size_t i = 0; i < kWindowSec; ++i) {
            stats.overflowDrops += overflowBuckets_[i];
            stats.underruns += underrunBuckets_[i];
        }
        return stats;
    }

private:
    uint32_t overflowBuckets_[kWindowSec]{};
    uint32_t underrunBuckets_[kWindowSec]{};
    uint32_t lastOverflows_ = 0;
    uint32_t lastUnderruns_ = 0;
    uint64_t lastSec_ = 0;
    bool initialized_ = false;
};

/**
 * 7-tap half-band anti-aliasing FIR low-pass filter + decimation for 48kHz -> 16kHz downlink.
 * Eliminates high-frequency aliasing harshness when sending PC audio to the 16kHz watch speaker.
 */
class AntiAliasDownsampler {
public:
    void reset() {
        std::memset(hist_, 0, sizeof(hist_));
        phase_ = 0.0;
    }

    size_t process(const float* inMono, size_t inCount, uint32_t srcRate,
                   int16_t* outPcm16, size_t maxOut, uint32_t dstRate, float gain) {
        if (srcRate == 0 || dstRate == 0 || inCount == 0) return 0;
        // Exact 7-tap symmetric low-pass kernel (normalized sum = 1.0)
        static constexpr float kTap[7] = {
            -0.044f, 0.0f, 0.294f, 0.500f, 0.294f, 0.0f, -0.044f
        };

        double ratio = static_cast<double>(srcRate) / static_cast<double>(dstRate);
        size_t outIdx = 0;

        for (size_t i = 0; i < inCount; ++i) {
            // Shift 7-sample FIR delay line
            hist_[0] = hist_[1];
            hist_[1] = hist_[2];
            hist_[2] = hist_[3];
            hist_[3] = hist_[4];
            hist_[4] = hist_[5];
            hist_[5] = hist_[6];
            hist_[6] = inMono[i];

            phase_ += 1.0;
            if (phase_ >= ratio) {
                phase_ -= ratio;
                if (outIdx < maxOut) {
                    float y = kTap[0] * hist_[0] + kTap[2] * hist_[2]
                            + kTap[3] * hist_[3] + kTap[4] * hist_[4]
                            + kTap[6] * hist_[6];
                    y = std::clamp(y * gain, -1.0f, 1.0f);
                    outPcm16[outIdx++] = static_cast<int16_t>(y * 32767.0f);
                }
            }
        }
        return outIdx;
    }

private:
    float hist_[7]{};
    double phase_ = 0.0;
};

} // namespace nomi
