#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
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

    struct ReadSnapshot {
        uint64_t readPos = 0;
        size_t available = 0;
        uint64_t writePos() const noexcept { return readPos + available; }
    };

    void clear() {
        uint64_t w = writePos_.load(std::memory_order_acquire);
        advanceFloor(w);
    }

    size_t available() const {
        uint64_t w = writePos_.load(std::memory_order_acquire);
        uint64_t eff = effectiveReadPos();
        return (w > eff) ? static_cast<size_t>(w - eff) : 0u;
    }

    ReadSnapshot readSnapshot() const {
        uint64_t w = writePos_.load(std::memory_order_acquire);
        uint64_t eff = effectiveReadPos();
        size_t avail = (w > eff) ? static_cast<size_t>(w - eff) : 0u;
        return {eff, avail};
    }

    ReadSnapshot beginRead() {
        uint64_t eff = effectiveReadPos();
        readPos_.store(eff, std::memory_order_release);
        reading_.store(true, std::memory_order_seq_cst);
        return readSnapshot();
    }

    void commitRead(uint64_t targetPos) {
        uint64_t w = writePos_.load(std::memory_order_acquire);
        uint64_t eff = effectiveReadPos();
        uint64_t next = std::max(eff, targetPos);
        if (next > w) next = w;
        readPos_.store(next, std::memory_order_release);
    }

    void endRead(uint64_t targetPos) {
        commitRead(targetPos);
        reading_.store(false, std::memory_order_release);
    }

    void push(const float* samples, size_t count, size_t maxLatencySamples) {
        if (count == 0) return;
        constexpr size_t kMaxPush = kCap - 1;
        if (count > kMaxPush) {
            samples += (count - kMaxPush);
            count = kMaxPush;
        }

        uint64_t w = writePos_.load(std::memory_order_relaxed);
        uint64_t r = readPos_.load(std::memory_order_acquire);
        uint64_t f = floorPos_.load(std::memory_order_seq_cst);
        uint64_t eff = std::max(r, f);
        uint64_t avail = (w > eff) ? (w - eff) : 0ULL;

        // Hard cap to prevent runaway latency on OS sleep/resume
        bool dropped = false;
        if (avail + count > maxLatencySamples) {
            uint64_t target = maxLatencySamples / 2;
            uint64_t drop = (avail + count > target) ? (avail + count - target) : 0ULL;
            if (drop > avail) drop = avail;
            if (drop > 0) {
                eff += drop;
                advanceFloor(eff);
                avail -= drop;
                dropped = true;
            }
        }

        // Never allow unread span to exceed kCap - 1
        if (avail + count > kMaxPush) {
            uint64_t extraDrop = (avail + count) - kMaxPush;
            if (extraDrop > avail) extraDrop = avail;
            if (extraDrop > 0) {
                eff += extraDrop;
                advanceFloor(eff);
                dropped = true;
            }
        }

        // Publish the floor BEFORE testing reading_. With the reader's matching
        // seq_cst store/load pair, either it sees the new floor or we see its
        // reservation. Never overwrite a slot from an outstanding snapshot.
        if (w >= r && (w - r) + count > kCap && reading_.load(std::memory_order_seq_cst)) {
            overflowDrops_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (dropped) {
            overflowDrops_.fetch_add(1, std::memory_order_relaxed);
        }

        size_t writeIdx = static_cast<size_t>(w & kMask);
        size_t first = std::min(count, kCap - writeIdx);
        std::memcpy(buf_ + writeIdx, samples, first * sizeof(float));
        if (first < count) {
            std::memcpy(buf_, samples + first, (count - first) * sizeof(float));
        }
        writePos_.store(w + count, std::memory_order_release);
    }

    // Peek sample at offset from effective read position without advancing
    float peekAt(size_t offset) const {
        uint64_t eff = effectiveReadPos();
        return buf_[static_cast<size_t>((eff + offset) & kMask)];
    }

    size_t readIndex() const { return static_cast<size_t>(effectiveReadPos() & kMask); }

    const float* data() const { return buf_; }

    void advance(size_t n) {
        uint64_t w = writePos_.load(std::memory_order_acquire);
        uint64_t eff = effectiveReadPos();
        uint64_t next = eff + n;
        if (next > w) next = w;
        readPos_.store(next, std::memory_order_release);
    }

    uint32_t overflowDrops() const { return overflowDrops_.load(std::memory_order_relaxed); }

private:
    uint64_t effectiveReadPos() const {
        uint64_t r = readPos_.load(std::memory_order_acquire);
        uint64_t f = floorPos_.load(std::memory_order_seq_cst);
        return std::max(r, f);
    }

    void advanceFloor(uint64_t target) {
        uint64_t cur = floorPos_.load(std::memory_order_seq_cst);
        while (cur < target &&
               !floorPos_.compare_exchange_weak(cur, target, std::memory_order_seq_cst, std::memory_order_acquire)) {
        }
    }

    float buf_[kCap]{};
    alignas(64) std::atomic<uint64_t> writePos_{0};
    alignas(64) std::atomic<uint64_t> floorPos_{0};
    alignas(64) std::atomic<uint64_t> readPos_{0};
    std::atomic<bool> reading_{false};
    std::atomic<uint32_t> overflowDrops_{0};
};

/**
 * PI-controlled crystal clock-drift micro-resampler.
 * Smoothly matches watch crystal to Windows WASAPI crystal within +/-0.15% (inaudible),
 * tracking the mean fill across render and capture clock differences.
 */
class DriftResampler {
public:
    void reset() {
        fracPos_ = 0.0;
        integral_ = 0.0;
        primed_ = false;
        lastSample_ = 0.0f;
    }

    bool isPrimed() const noexcept { return primed_; }

    float pull(AudioRingBuffer& rb, float* dstMono, size_t outCount, uint32_t srcRate, uint32_t dstRate, float targetMs,
               bool countUnderruns = true, bool primeToTarget = false, bool* outSilent = nullptr) {
        if (srcRate == 0 || dstRate == 0) {
            if (outCount > 0) {
                std::memset(dstMono, 0, outCount * sizeof(float));
            }
            if (outSilent) *outSilent = true;
            return 0.0f;
        }

        const AudioRingBuffer::ReadSnapshot snap = rb.beginRead();
        const uint64_t readBasePos = snap.readPos;
        const size_t avail = snap.available;
        double targetSamples = (static_cast<double>(srcRate) * targetMs) / 1000.0;

        if (!primed_) {
            // A coalesced callback can request more than the normal priming
            // threshold. Wait for one complete pull including interpolation
            // lookahead rather than playing a partial frame and starving.
            const double firstPull = std::ceil(static_cast<double>(outCount) * srcRate / dstRate * 1.0015) + 1;
            // Startup on a bursty link is the only chance to build the full
            // jitter reserve without inserting silence during playback.
            const double primeSamples = std::max({64.0, targetSamples * (primeToTarget ? 1.0 : 0.85), firstPull});
            if (static_cast<double>(avail) < primeSamples) {
                rb.endRead(readBasePos);
                // Smooth fade to zero while waiting / during DTX mute
                float lastSample = lastSample_;
                if (std::fabs(lastSample) < 1e-6f) {
                    lastSample_ = 0.0f;
                    if (outCount > 0) {
                        std::memset(dstMono, 0, outCount * sizeof(float));
                    }
                    if (outSilent) *outSilent = true;
                    return static_cast<float>(avail * 1000.0 / srcRate);
                }
                bool allSilent = true;
                for (size_t i = 0; i < outCount; ++i) {
                    lastSample *= 0.92f;
                    if (std::fabs(lastSample) < 1e-6f) {
                        lastSample = 0.0f;
                        std::memset(dstMono + i, 0, (outCount - i) * sizeof(float));
                        break;
                    }
                    dstMono[i] = lastSample;
                    allSilent = false;
                }
                lastSample_ = lastSample;
                if (outSilent) *outSilent = allSilent;
                return static_cast<float>(avail * 1000.0 / srcRate);
            }
            primed_ = true;
        }
        if (outSilent) *outSilent = false;

        // PI clock-drift controller: positive error means buffer fuller than target -> consume slightly faster
        double err = (static_cast<double>(avail) - targetSamples) / std::max(100.0, targetSamples);
        integral_ = std::clamp(integral_ + err * 0.00015, -0.0012, 0.0012);
        double adj = std::clamp(err * 0.0008 + integral_, -0.0015, 0.0015);
        double step = (static_cast<double>(srcRate) / static_cast<double>(dstRate)) * (1.0 + adj);

        size_t consumed = 0;
        double pos = fracPos_;
        float lastSample = lastSample_;
        const size_t readBase = static_cast<size_t>(readBasePos & AudioRingBuffer::kMask);
        const float* buf = rb.data();
        constexpr size_t kMask = AudioRingBuffer::kMask;

        const size_t maxIdx0 = (outCount > 0) ? static_cast<size_t>(pos + static_cast<double>(outCount - 1) * step) : 0;
        if (outCount == 0 || maxIdx0 + 2 < avail) {
            if (outCount > 0 && readBase + maxIdx0 + 2 < AudioRingBuffer::kCap) {
                const float* src = buf + readBase;
                for (size_t i = 0; i < outCount; ++i) {
                    size_t idx0 = static_cast<size_t>(pos);
                    float s0 = src[idx0];
                    float s1 = src[idx0 + 1];
                    float frac = static_cast<float>(pos - static_cast<double>(idx0));
                    dstMono[i] = s0 + (s1 - s0) * frac;
                    pos += step;
                }
                lastSample = dstMono[outCount - 1];
            } else {
                for (size_t i = 0; i < outCount; ++i) {
                    size_t idx0 = static_cast<size_t>(pos);
                    size_t ringIdx0 = (readBase + idx0) & kMask;
                    float s0 = buf[ringIdx0];
                    float s1 = buf[(ringIdx0 + 1) & kMask];
                    float frac = static_cast<float>(pos - static_cast<double>(idx0));
                    dstMono[i] = s0 + (s1 - s0) * frac;
                    pos += step;
                }
                if (outCount > 0) {
                    lastSample = dstMono[outCount - 1];
                }
            }
        } else {
            for (size_t i = 0; i < outCount; ++i) {
                size_t idx0 = static_cast<size_t>(pos);
                if (idx0 + 1 >= avail) {
                    // Buffer depleted (watch entered DTX mute or brief gap): smooth fade-out
                    primed_ = false;
                    integral_ = 0.0; // Do not carry the depleted session's drift into re-priming.
                    if (countUnderruns) {
                        underruns_.fetch_add(1, std::memory_order_relaxed);
                    }
                    for (size_t j = i; j < outCount; ++j) {
                        lastSample *= 0.90f;
                        dstMono[j] = lastSample;
                    }
                    consumed = avail;
                    pos = 0.0;
                    break;
                }
                size_t ringIdx0 = (readBase + idx0) & kMask;
                float s0 = buf[ringIdx0];
                float s1 = buf[(ringIdx0 + 1) & kMask];
                float frac = static_cast<float>(pos - static_cast<double>(idx0));
                float val = s0 + (s1 - s0) * frac;
                dstMono[i] = val;
                lastSample = val;
                pos += step;
            }
        }
        lastSample_ = lastSample;

        if (primed_) {
            consumed = static_cast<size_t>(pos);
            if (consumed > avail) consumed = avail;
            fracPos_ = pos - static_cast<double>(consumed);
        } else {
            fracPos_ = 0.0;
        }

        rb.endRead(readBasePos + consumed);

        size_t rem = rb.available();
        return static_cast<float>(rem * 1000.0 / srcRate);
    }

    uint32_t underruns() const { return underruns_.load(std::memory_order_relaxed); }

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

// The hardware counters never reset. Unsigned subtraction also handles a
// counter wrapping during a session and does not depend on UI polling.
class SessionDropoutTracker {
public:
    void reset(uint32_t overflows, uint32_t underruns) {
        baseline_ = {overflows, underruns};
        current_ = {};
    }

    DropoutStats sample(uint32_t overflows, uint32_t underruns) {
        current_ = {overflows - baseline_.overflowDrops, underruns - baseline_.underruns};
        return current_;
    }

    uint32_t sessionOverflows() const { return current_.overflowDrops; }
    uint32_t sessionUnderruns() const { return current_.underruns; }

private:
    DropoutStats baseline_{};
    DropoutStats current_{};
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

    size_t process(const float* inMono, size_t inCount, uint32_t srcRate, int16_t* outPcm16, size_t maxOut,
                   uint32_t dstRate, float gain) {
        if (srcRate == 0 || dstRate == 0 || inCount == 0) return 0;
        // Exact 7-tap symmetric low-pass kernel (normalized sum = 1.0): {-0.044, 0, 0.294, 0.500, 0.294, 0, -0.044}
        static constexpr float kTap0 = -0.044f;
        static constexpr float kTap2 = 0.294f;
        static constexpr float kTap3 = 0.500f;

        const double ratio = static_cast<double>(srcRate) / static_cast<double>(dstRate);
        double phase = phase_;
        size_t outIdx = 0;

        const size_t boundaryEnd = std::min<size_t>(inCount, 6);
        for (size_t i = 0; i < boundaryEnd; ++i) {
            phase += 1.0;
            if (phase >= ratio) {
                phase -= ratio;
                if (outIdx < maxOut) {
                    float x0 = hist_[i];
                    float x2 = (i + 2 < 6) ? hist_[i + 2] : inMono[i - 4];
                    float x3 = (i + 3 < 6) ? hist_[i + 3] : inMono[i - 3];
                    float x4 = (i + 4 < 6) ? hist_[i + 4] : inMono[i - 2];
                    float x6 = inMono[i];
                    float y = kTap0 * (x0 + x6) + kTap2 * (x2 + x4) + kTap3 * x3;
                    y = std::clamp(y * gain, -1.0f, 1.0f);
                    outPcm16[outIdx++] = static_cast<int16_t>(y * 32767.0f);
                }
            }
        }

        if (boundaryEnd < inCount) {
            if (srcRate >= dstRate && (srcRate % dstRate) == 0 && phase < ratio && phase == std::floor(phase)) {
                const size_t intRatio = static_cast<size_t>(srcRate / dstRate);
                const size_t delta = static_cast<size_t>(std::ceil(ratio - phase));
                const size_t firstTrigger = boundaryEnd + delta - 1;
                if (firstTrigger < inCount) {
                    const size_t numTriggers = 1 + (inCount - 1 - firstTrigger) / intRatio;
                    const size_t emitCount = (outIdx < maxOut) ? std::min(numTriggers, maxOut - outIdx) : 0;
                    size_t i = firstTrigger;
                    for (size_t e = 0; e < emitCount; ++e, i += intRatio) {
                        float y = kTap0 * (inMono[i - 6] + inMono[i]) + kTap2 * (inMono[i - 4] + inMono[i - 2]) +
                                  kTap3 * inMono[i - 3];
                        y = std::clamp(y * gain, -1.0f, 1.0f);
                        outPcm16[outIdx++] = static_cast<int16_t>(y * 32767.0f);
                    }
                    const size_t lastTrigger = firstTrigger + (numTriggers - 1) * intRatio;
                    const size_t rem = (inCount - 1) - lastTrigger;
                    phase = (phase + static_cast<double>(delta) - ratio) + static_cast<double>(rem);
                } else {
                    phase += static_cast<double>(inCount - boundaryEnd);
                }
            } else {
                for (size_t i = boundaryEnd; i < inCount; ++i) {
                    phase += 1.0;
                    if (phase >= ratio) {
                        phase -= ratio;
                        if (outIdx < maxOut) {
                            float y = kTap0 * (inMono[i - 6] + inMono[i]) + kTap2 * (inMono[i - 4] + inMono[i - 2]) +
                                      kTap3 * inMono[i - 3];
                            y = std::clamp(y * gain, -1.0f, 1.0f);
                            outPcm16[outIdx++] = static_cast<int16_t>(y * 32767.0f);
                        }
                    }
                }
            }
        }

        phase_ = phase;
        if (inCount >= 6) {
            std::memcpy(hist_, inMono + (inCount - 6), 6 * sizeof(float));
        } else {
            size_t keep = 6 - inCount;
            std::memmove(hist_, hist_ + inCount, keep * sizeof(float));
            std::memcpy(hist_ + keep, inMono, inCount * sizeof(float));
        }
        return outIdx;
    }

private:
    float hist_[6]{};
    double phase_ = 0.0;
};

} // namespace nomi
