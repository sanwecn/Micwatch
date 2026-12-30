#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>

namespace nomi {

constexpr double kPi = 3.14159265358979323846;

/**
 * Direct Form II Transposed biquad filter (zero heap allocations, realtime safe).
 */
class BiquadFilter {
public:
    void setIdentity() {
        b0_ = 1.0f;
        b1_ = 0.0f;
        b2_ = 0.0f;
        a1_ = 0.0f;
        a2_ = 0.0f;
        active_ = false;
    }

    void reset() {
        z1_ = 0.0f;
        z2_ = 0.0f;
    }

    void setPeakingEq(double sampleRate, double centerHz, double q, double gainDb) {
        if (sampleRate <= 0.0 || centerHz <= 10.0 || centerHz >= sampleRate * 0.48 || q <= 0.05 ||
            std::fabs(gainDb) < 0.05) {
            setIdentity();
            return;
        }
        const double a = std::pow(10.0, gainDb / 40.0);
        const double w0 = 2.0 * kPi * centerHz / sampleRate;
        const double cosW0 = std::cos(w0);
        const double alpha = std::sin(w0) / (2.0 * q);

        const double b0 = 1.0 + alpha * a;
        const double b1 = -2.0 * cosW0;
        const double b2 = 1.0 - alpha * a;
        const double a0 = 1.0 + alpha / a;
        const double a1 = -2.0 * cosW0;
        const double a2 = 1.0 - alpha / a;

        const double invA0 = 1.0 / a0;
        b0_ = static_cast<float>(b0 * invA0);
        b1_ = static_cast<float>(b1 * invA0);
        b2_ = static_cast<float>(b2 * invA0);
        a1_ = static_cast<float>(a1 * invA0);
        a2_ = static_cast<float>(a2 * invA0);
        active_ = true;
    }

    bool isActive() const { return active_; }

    void processBlock(float* buf, size_t n) {
        if (!active_ || !buf || n == 0) return;
        float z1 = z1_;
        float z2 = z2_;
        const float b0 = b0_;
        const float b1 = b1_;
        const float b2 = b2_;
        const float a1 = a1_;
        const float a2 = a2_;
        for (size_t i = 0; i < n; ++i) {
            const float x = buf[i];
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            buf[i] = y;
        }
        z1_ = z1;
        z2_ = z2;
    }

private:
    float b0_ = 1.0f;
    float b1_ = 0.0f;
    float b2_ = 0.0f;
    float a1_ = 0.0f;
    float a2_ = 0.0f;
    float z1_ = 0.0f;
    float z2_ = 0.0f;
    bool active_ = false;
};

/**
 * 4-band desk acoustic room EQ filter bank.
 * Runs in-place on float audio buffers with zero heap allocations.
 */
class RoomEqBank {
public:
    static constexpr size_t kNumBands = 4;
    static constexpr float kMinGainDb = -6.0f;
    static constexpr float kMaxGainDb = 6.0f;
    static constexpr double kBandCenterHz[kNumBands] = {350.0, 1000.0, 2800.0, 6500.0};
    static constexpr double kBandQ = 1.4;

    void setEnabled(bool enabled) { eqEnabled_ = enabled; }
    bool isEnabled() const { return eqEnabled_; }

    void setGainsDb(const std::array<float, kNumBands>& gains) {
        for (size_t i = 0; i < kNumBands; ++i) {
            gainsDb_[i] = std::clamp(gains[i], kMinGainDb, kMaxGainDb);
        }
        if (sampleRate_ > 0) {
            rebuildEq();
        }
    }

    const std::array<float, kNumBands>& gainsDb() const { return gainsDb_; }

    void configureSampleRate(uint32_t sampleRate) {
        if (sampleRate == 0 || sampleRate == sampleRate_) {
            return;
        }
        sampleRate_ = sampleRate;
        rebuildEq();
        resetState();
    }

    void resetState() {
        for (auto& b : bands_) b.reset();
    }

    void processInPlace(float* buf, size_t n, uint32_t sampleRate) {
        if (!buf || n == 0 || !eqEnabled_) return;
        if (sampleRate != sampleRate_) {
            configureSampleRate(sampleRate);
        }
        for (auto& band : bands_) {
            band.processBlock(buf, n);
        }
        for (size_t i = 0; i < n; ++i) {
            buf[i] = std::clamp(buf[i], -1.0f, 1.0f);
        }
    }

    static std::wstring serializeGains(const std::array<float, kNumBands>& gains) {
        wchar_t buf[64]{};
        std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%.2f,%.2f,%.2f,%.2f",
                      std::clamp(gains[0], kMinGainDb, kMaxGainDb), std::clamp(gains[1], kMinGainDb, kMaxGainDb),
                      std::clamp(gains[2], kMinGainDb, kMaxGainDb), std::clamp(gains[3], kMinGainDb, kMaxGainDb));
        return std::wstring(buf);
    }

    static std::array<float, kNumBands> parseGains(const std::wstring& raw) {
        std::array<float, kNumBands> out{0.0f, 0.0f, 0.0f, 0.0f};
        size_t pos = 0;
        for (size_t i = 0; i < kNumBands && pos < raw.size(); ++i) {
            size_t comma = raw.find(L',', pos);
            std::wstring tok = (comma == std::wstring::npos) ? raw.substr(pos) : raw.substr(pos, comma - pos);
            wchar_t* endPtr = nullptr;
            float v = std::wcstof(tok.c_str(), &endPtr);
            if (endPtr != tok.c_str() && std::isfinite(v)) {
                out[i] = std::clamp(v, kMinGainDb, kMaxGainDb);
            }
            if (comma == std::wstring::npos) break;
            pos = comma + 1;
        }
        return out;
    }

private:
    void rebuildEq() {
        for (size_t i = 0; i < kNumBands; ++i) {
            bands_[i].setPeakingEq(static_cast<double>(sampleRate_), kBandCenterHz[i], kBandQ,
                                   static_cast<double>(gainsDb_[i]));
        }
    }

    uint32_t sampleRate_ = 0;
    bool eqEnabled_ = false;
    std::array<float, kNumBands> gainsDb_{0.0f, 0.0f, 0.0f, 0.0f};
    std::array<BiquadFilter, kNumBands> bands_{};
};

enum class RoomCalibrationFailure : uint8_t {
    None = 0,
    NotUsb = 1,
    WatchMuted = 2,
    WatchSpeakerMuted = 3,
    Timeout = 4,
    LowSnr = 5,
    Canceled = 6,
    SendFailed = 7,
    AlreadyRunning = 8
};

inline RoomCalibrationFailure evaluateRoomCalibrationPreflight(bool usbConnected, bool watchMuted,
                                                               bool alreadyRunning) noexcept {
    if (alreadyRunning) {
        return RoomCalibrationFailure::AlreadyRunning;
    }
    if (!usbConnected) {
        return RoomCalibrationFailure::NotUsb;
    }
    if (watchMuted) {
        return RoomCalibrationFailure::WatchMuted;
    }
    return RoomCalibrationFailure::None;
}

struct RoomCalibrationResult {
    bool completed = false;
    bool ok = false;
    RoomCalibrationFailure failure = RoomCalibrationFailure::None;
    std::array<float, RoomEqBank::kNumBands> gainsDb{0.0f, 0.0f, 0.0f, 0.0f};
    float snrDb = 0.0f;
};

/**
 * Captures the watch's acoustic log-sine calibration sweep (4 kHz 60 ms marker +
 * 40 ms gap + 600 ms log sweep 250 Hz -> 12,000 Hz) and synthesizes a damped,
 * zero-mean 4-band inverse parametric EQ to flatten desk/wall reflections.
 */
class RoomSweepCalibrator {
public:
    static constexpr double kMarkerHz = 4000.0;
    static constexpr double kMarkerSec = 0.060;
    static constexpr double kGapSec = 0.040;
    static constexpr double kSweepSec = 0.600;
    static constexpr double kSweepStartHz = 250.0;
    static constexpr double kSweepEndHz = 12000.0;
    static constexpr double kWaitTimeoutSec = 2.8;
    static constexpr uint64_t kWaitTimeoutMs = 2800ULL;
    static constexpr float kMinValidSnrDb = 8.0f;

    // Band boundaries matching RoomEqBank centers (350, 1000, 2800, 6500 Hz)
    static constexpr double kBandEdgesHz[RoomEqBank::kNumBands + 1] = {250.0, 600.0, 1700.0, 4400.0, 11500.0};

    enum class State : uint8_t { Idle = 0, WaitingMarker = 1, InMarkerAndGap = 2, CapturingSweep = 3 };

    static uint64_t monotonicNowMs() noexcept {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count());
    }

    void start(uint32_t sampleRate, uint64_t nowMs = monotonicNowMs()) {
        sampleRate_ = (sampleRate > 0) ? sampleRate : 48000u;
        state_ = State::WaitingMarker;
        startTimeMs_ = nowMs;
        waitSamples_ = 0;
        skipSamplesRemaining_ = 0;
        sweepSampleIdx_ = 0;
        sweepTotalSamples_ = static_cast<size_t>(std::llround(kSweepSec * static_cast<double>(sampleRate_)));
        noiseEnergySum_ = 0.0;
        noiseSampleCount_ = 0;
        bandEnergySum_.fill(0.0);
        bandSampleCount_.fill(0);
    }

    bool cancel() noexcept {
        if (state_ == State::Idle) {
            return false;
        }
        state_ = State::Idle;
        startTimeMs_ = 0;
        waitSamples_ = 0;
        skipSamplesRemaining_ = 0;
        sweepSampleIdx_ = 0;
        return true;
    }

    bool isActive() const noexcept { return state_ != State::Idle; }

    /**
     * Enforces monotonic wall-clock timeout even when zero PCM frames arrive.
     * Returns completed=true, ok=false, failure=Timeout once kWaitTimeoutMs elapses.
     */
    RoomCalibrationResult checkTimeout(uint64_t nowMs = monotonicNowMs()) noexcept {
        RoomCalibrationResult res{};
        if (state_ == State::Idle) {
            return res;
        }
        if (nowMs >= startTimeMs_ && (nowMs - startTimeMs_) >= kWaitTimeoutMs) {
            state_ = State::Idle;
            res.completed = true;
            res.ok = false;
            res.failure = RoomCalibrationFailure::Timeout;
        }
        return res;
    }

    /**
     * Feeds raw incoming PCM16 samples during calibration.
     * Returns a result with completed == true once calibration succeeds or times out.
     */
    RoomCalibrationResult feedPcm16(const int16_t* pcm, size_t count, uint32_t sampleRate,
                                    uint64_t nowMs = monotonicNowMs()) {
        RoomCalibrationResult res = checkTimeout(nowMs);
        if (res.completed) {
            return res;
        }
        if (state_ == State::Idle || !pcm || count == 0) {
            return res;
        }
        if (sampleRate != sampleRate_ && sampleRate > 0) {
            // Sample rate changed mid-sweep; restart cleanly while preserving wall-clock start
            const uint64_t prevStart = startTimeMs_;
            start(sampleRate, prevStart);
        }

        const double sr = static_cast<double>(sampleRate_);
        constexpr double inv32768 = 1.0 / 32768.0;

        if (state_ == State::WaitingMarker) {
            // Check 4 kHz Goertzel power in this chunk
            const double omega = 2.0 * kPi * kMarkerHz / sr;
            const double coeff = 2.0 * std::cos(omega);
            double s1 = 0.0;
            double s2 = 0.0;
            double chunkSumSq = 0.0;
            for (size_t i = 0; i < count; ++i) {
                double x = static_cast<double>(pcm[i]) * inv32768;
                chunkSumSq += x * x;
                const double s0 = x + coeff * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            const double nD = static_cast<double>(count);
            const double goertzelMag2 = (s1 * s1 + s2 * s2 - coeff * s1 * s2) / (nD * nD);
            const double goertzelRms = std::sqrt(std::max(0.0, 2.0 * goertzelMag2));
            const double chunkRms = std::sqrt(chunkSumSq / nD);
            const double noiseRms =
                (noiseSampleCount_ > 0) ? std::sqrt(noiseEnergySum_ / static_cast<double>(noiseSampleCount_)) : 1e-4;

            // Marker detected if 4 kHz tone dominates the chunk and clears ambient noise floor
            const bool markerTonePure = (chunkRms > 1e-5) && (goertzelRms >= chunkRms * 0.45);
            const bool markerLoudEnough = (goertzelRms > std::max(0.004, noiseRms * 3.5));

            if (markerTonePure && markerLoudEnough && waitSamples_ >= sampleRate_ / 40u) {
                state_ = State::InMarkerAndGap;
                // We caught the marker during its first chunk; skip remainder of marker + gap
                const size_t totalSkip = static_cast<size_t>(std::llround((kMarkerSec + kGapSec) * sr));
                skipSamplesRemaining_ = (totalSkip > count) ? (totalSkip - count) : 0u;
                if (skipSamplesRemaining_ == 0u) {
                    state_ = State::CapturingSweep;
                }
                return res;
            }

            // Still waiting: accumulate ambient room noise baseline
            noiseEnergySum_ += chunkSumSq;
            noiseSampleCount_ += count;
            waitSamples_ += count;
            return checkTimeout(nowMs);
        }

        size_t offset = 0;
        if (state_ == State::InMarkerAndGap) {
            if (count <= skipSamplesRemaining_) {
                skipSamplesRemaining_ -= count;
                if (skipSamplesRemaining_ == 0u) {
                    state_ = State::CapturingSweep;
                }
                return res;
            }
            offset = skipSamplesRemaining_;
            skipSamplesRemaining_ = 0u;
            state_ = State::CapturingSweep;
        }

        if (state_ == State::CapturingSweep) {
            const double logRatio = std::log(kSweepEndHz / kSweepStartHz);
            const double totalD = static_cast<double>(sweepTotalSamples_);

            for (size_t i = offset; i < count && sweepSampleIdx_ < sweepTotalSamples_; ++i) {
                const double frac = static_cast<double>(sweepSampleIdx_) / totalD;
                const double instFreq = kSweepStartHz * std::exp(logRatio * frac);
                const double x = static_cast<double>(pcm[i]) * inv32768;
                const double x2 = x * x;

                for (size_t b = 0; b < RoomEqBank::kNumBands; ++b) {
                    if (instFreq >= kBandEdgesHz[b] && instFreq < kBandEdgesHz[b + 1]) {
                        bandEnergySum_[b] += x2;
                        bandSampleCount_[b] += 1;
                        break;
                    }
                }
                ++sweepSampleIdx_;
            }

            if (sweepSampleIdx_ >= sweepTotalSamples_) {
                res = finalizeCalibration();
                state_ = State::Idle;
                return res;
            }
        }
        return res;
    }

private:
    RoomCalibrationResult finalizeCalibration() const {
        RoomCalibrationResult res{};
        res.completed = true;

        const double noiseRms =
            (noiseSampleCount_ > 0)
                ? std::max(1e-6, std::sqrt(noiseEnergySum_ / static_cast<double>(noiseSampleCount_)))
                : 1e-4;

        std::array<double, RoomEqBank::kNumBands> bandDb{};
        double sumDb = 0.0;
        double totalSweepEnergy = 0.0;
        size_t totalSweepCount = 0;

        for (size_t b = 0; b < RoomEqBank::kNumBands; ++b) {
            if (bandSampleCount_[b] == 0) {
                res.ok = false;
                res.failure = RoomCalibrationFailure::LowSnr;
                return res;
            }
            totalSweepEnergy += bandEnergySum_[b];
            totalSweepCount += bandSampleCount_[b];
            double bandRms = std::max(1e-6, std::sqrt(bandEnergySum_[b] / static_cast<double>(bandSampleCount_[b])));
            bandDb[b] = 20.0 * std::log10(bandRms);
            sumDb += bandDb[b];
        }

        const double overallSweepRms =
            std::max(1e-6, std::sqrt(totalSweepEnergy / static_cast<double>(totalSweepCount)));
        res.snrDb = static_cast<float>(20.0 * std::log10(overallSweepRms / noiseRms));
        if (res.snrDb < kMinValidSnrDb) {
            res.ok = false;
            res.failure = RoomCalibrationFailure::LowSnr;
            return res;
        }

        const double meanDb = sumDb / static_cast<double>(RoomEqBank::kNumBands);
        // Inverse-deviation damped parametric correction (0.75 damping avoids sharp null over-boost)
        for (size_t b = 0; b < RoomEqBank::kNumBands; ++b) {
            double deviationDb = bandDb[b] - meanDb;
            double correction = -0.75 * deviationDb;
            res.gainsDb[b] = std::clamp(static_cast<float>(correction), RoomEqBank::kMinGainDb, RoomEqBank::kMaxGainDb);
        }
        res.ok = true;
        res.failure = RoomCalibrationFailure::None;
        return res;
    }

    uint32_t sampleRate_ = 48000u;
    State state_ = State::Idle;
    uint64_t startTimeMs_ = 0;
    size_t waitSamples_ = 0;
    size_t skipSamplesRemaining_ = 0;
    size_t sweepSampleIdx_ = 0;
    size_t sweepTotalSamples_ = 0;
    double noiseEnergySum_ = 0.0;
    size_t noiseSampleCount_ = 0;
    std::array<double, RoomEqBank::kNumBands> bandEnergySum_{};
    std::array<size_t, RoomEqBank::kNumBands> bandSampleCount_{};
};

} // namespace nomi
