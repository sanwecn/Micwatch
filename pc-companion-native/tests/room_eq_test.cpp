#include "../src/protocol.hpp"
#include "../src/room_eq.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <vector>

namespace {

double measureToneGainDb(nomi::RoomEqBank& bank, double freqHz, uint32_t sampleRate) {
    bank.resetState();
    const size_t total = sampleRate / 4; // 250 ms
    std::vector<float> buf(total);
    for (size_t i = 0; i < total; ++i) {
        buf[i] = static_cast<float>(0.25 * std::sin(2.0 * nomi::kPi * freqHz * static_cast<double>(i) / sampleRate));
    }
    bank.processInPlace(buf.data(), buf.size(), sampleRate);
    double inSq = 0.0;
    double outSq = 0.0;
    for (size_t i = total / 2; i < total; ++i) {
        double ref = 0.25 * std::sin(2.0 * nomi::kPi * freqHz * static_cast<double>(i) / sampleRate);
        inSq += ref * ref;
        outSq += static_cast<double>(buf[i]) * static_cast<double>(buf[i]);
    }
    return 10.0 * std::log10(std::max(1e-12, outSq / std::max(1e-12, inSq)));
}

} // namespace

int main() {
    using namespace nomi;

    // 1. Verify bypass leaves audio bit-identical when Room EQ is disabled
    {
        RoomEqBank bank;
        bank.setEnabled(false);
        bank.setGainsDb({-5.0f, 4.0f, -3.0f, 5.0f});
        double gain1k = measureToneGainDb(bank, 1000.0, 48000u);
        assert(std::fabs(gain1k) < 0.001);
    }

    // 2. Verify 4-band peaking EQ hits target boosts/cuts within 0.4 dB
    {
        RoomEqBank bank;
        bank.setEnabled(true);
        bank.setGainsDb({-4.5f, 0.0f, 3.5f, 0.0f});
        double g350 = measureToneGainDb(bank, 350.0, 48000u);
        double g2800 = measureToneGainDb(bank, 2800.0, 48000u);
        assert(std::fabs(g350 - (-4.5)) < 0.4);
        assert(std::fabs(g2800 - 3.5) < 0.4);
    }

    // 3. Verify RoomSweepCalibrator detects 4 kHz marker and recovers inverse EQ for a resonant boxy room
    {
        constexpr uint32_t sr = 48000u;
        RoomSweepCalibrator cal;
        cal.start(sr);

        // Synthetic resonant room: +5 dB desk boom at 350 Hz, -4 dB muffled highs at 6500 Hz
        RoomEqBank simulatedRoom;
        simulatedRoom.setEnabled(true);
        simulatedRoom.setGainsDb({5.0f, 0.5f, -0.5f, -4.5f});

        // Build watch test signal: 80ms quiet + 60ms 4kHz marker + 40ms gap + 600ms log sweep (250..12000 Hz)
        std::vector<float> signal;
        const size_t quietN = static_cast<size_t>(0.080 * sr);
        const size_t markerN = static_cast<size_t>(RoomSweepCalibrator::kMarkerSec * sr);
        const size_t gapN = static_cast<size_t>(RoomSweepCalibrator::kGapSec * sr);
        const size_t sweepN = static_cast<size_t>(RoomSweepCalibrator::kSweepSec * sr);
        signal.reserve(quietN + markerN + gapN + sweepN + 960);

        for (size_t i = 0; i < quietN; ++i) {
            signal.push_back(static_cast<float>((static_cast<int>(i % 7) - 3) * 0.0001));
        }
        for (size_t i = 0; i < markerN; ++i) {
            signal.push_back(static_cast<float>(
                0.25 * std::sin(2.0 * kPi * RoomSweepCalibrator::kMarkerHz * static_cast<double>(i) / sr)));
        }
        for (size_t i = 0; i < gapN; ++i) {
            signal.push_back(0.0f);
        }
        const double f0 = RoomSweepCalibrator::kSweepStartHz;
        const double f1 = RoomSweepCalibrator::kSweepEndHz;
        const double T = RoomSweepCalibrator::kSweepSec;
        const double K = T * f0 / std::log(f1 / f0);
        for (size_t i = 0; i < sweepN; ++i) {
            double t = static_cast<double>(i) / static_cast<double>(sr);
            double phase = 2.0 * kPi * K * (std::exp(t * std::log(f1 / f0) / T) - 1.0);
            signal.push_back(static_cast<float>(0.25 * std::sin(phase)));
        }
        // Pass through simulated resonant room
        simulatedRoom.processInPlace(signal.data(), signal.size(), sr);

        std::vector<int16_t> pcm(signal.size());
        for (size_t i = 0; i < signal.size(); ++i) {
            pcm[i] = static_cast<int16_t>(std::clamp(signal[i], -1.0f, 1.0f) * 32000.0f);
        }

        // Feed in 10ms USB chunks (480 samples)
        RoomCalibrationResult result{};
        for (size_t off = 0; off < pcm.size(); off += 480) {
            size_t n = std::min<size_t>(480, pcm.size() - off);
            RoomCalibrationResult r = cal.feedPcm16(pcm.data() + off, n, sr);
            if (r.completed) {
                result = r;
                break;
            }
        }
        assert(result.completed);
        assert(result.ok);
        assert(result.snrDb > 25.0f);
        // Must cut the boomy 350 Hz band and boost the muffled 6500 Hz band!
        assert(result.gainsDb[0] < -1.5f);
        assert(result.gainsDb[3] > 1.5f);
    }

    // 4. Gains INI serialization round-trip
    {
        std::array<float, 4> in{-3.25f, 1.50f, -0.75f, 4.20f};
        auto s = RoomEqBank::serializeGains(in);
        auto out = RoomEqBank::parseGains(s);
        for (size_t i = 0; i < 4; ++i) {
            assert(std::fabs(out[i] - in[i]) < 0.02f);
        }
    }

    // 5. Monotonic wall-clock timeout with ZERO PCM frames (DTX/muted/disconnect stall)
    {
        RoomSweepCalibrator cal;
        cal.start(48000u, 1000);
        assert(cal.isActive());

        auto rBefore = cal.checkTimeout(1000 + RoomSweepCalibrator::kWaitTimeoutMs - 1);
        assert(!rBefore.completed);
        assert(cal.isActive());

        auto rAt = cal.checkTimeout(1000 + RoomSweepCalibrator::kWaitTimeoutMs);
        assert(rAt.completed);
        assert(!rAt.ok);
        assert(rAt.failure == RoomCalibrationFailure::Timeout);
        assert(!cal.isActive());

        // Calling checkTimeout again after expiry must be a safe no-op
        auto rAfter = cal.checkTimeout(1000 + RoomSweepCalibrator::kWaitTimeoutMs + 5000);
        assert(!rAfter.completed);
    }

    // 6. Explicit cancel() clears active state and suppresses subsequent timeouts
    {
        RoomSweepCalibrator cal;
        cal.start(48000u, 2000);
        assert(cal.isActive());
        cal.cancel();
        assert(!cal.isActive());
        auto r = cal.checkTimeout(2000 + RoomSweepCalibrator::kWaitTimeoutMs + 1000);
        assert(!r.completed);
    }

    // 7. Mid-sweep stall times out via wall-clock deadline even after marker detection
    {
        constexpr uint32_t sr = 48000u;
        RoomSweepCalibrator cal;
        cal.start(sr, 5000);

        const size_t markerN = static_cast<size_t>(RoomSweepCalibrator::kMarkerSec * sr);
        std::vector<int16_t> marker(markerN);
        for (size_t i = 0; i < markerN; ++i) {
            marker[i] = static_cast<int16_t>(
                0.25 * std::sin(2.0 * kPi * RoomSweepCalibrator::kMarkerHz * static_cast<double>(i) / sr) * 32000.0);
        }
        auto rMarker = cal.feedPcm16(marker.data(), marker.size(), sr, 5080);
        assert(!rMarker.completed);
        assert(cal.isActive());

        // No more PCM arrives; wall-clock timeout must still fire at deadline
        auto rStall = cal.checkTimeout(5000 + RoomSweepCalibrator::kWaitTimeoutMs);
        assert(rStall.completed);
        assert(!rStall.ok);
        assert(rStall.failure == RoomCalibrationFailure::Timeout);
        assert(!cal.isActive());
    }

    // 8. Low-SNR sweep produces typed RoomCalibrationFailure::LowSnr
    {
        constexpr uint32_t sr = 48000u;
        RoomSweepCalibrator cal;
        cal.start(sr, 10000);

        const size_t quietN = static_cast<size_t>(0.080 * sr);
        const size_t markerN = static_cast<size_t>(RoomSweepCalibrator::kMarkerSec * sr);
        const size_t gapN = static_cast<size_t>(RoomSweepCalibrator::kGapSec * sr);
        const size_t sweepN = static_cast<size_t>(RoomSweepCalibrator::kSweepSec * sr) + 960;
        std::vector<int16_t> pcm(quietN + markerN + gapN + sweepN, 0);
        for (size_t i = 0; i < markerN; ++i) {
            pcm[quietN + i] = static_cast<int16_t>(
                0.25 * std::sin(2.0 * kPi * RoomSweepCalibrator::kMarkerHz * static_cast<double>(i) / sr) * 32000.0);
        }
        // Leave sweep window completely silent -> SNR <= 0 dB -> LowSnr
        RoomCalibrationResult res{};
        int64_t nowMs = 10000;
        for (size_t off = 0; off < pcm.size(); off += 480) {
            size_t n = std::min<size_t>(480, pcm.size() - off);
            nowMs += 10;
            res = cal.feedPcm16(pcm.data() + off, n, sr, nowMs);
            if (res.completed) {
                break;
            }
        }
        assert(res.completed);
        assert(!res.ok);
        assert(res.failure == RoomCalibrationFailure::LowSnr);
    }

    // 9. Typed preflight guard rules (USB 48 kHz + unmuted + not already running)
    {
        assert(evaluateRoomCalibrationPreflight(true, false, true) == RoomCalibrationFailure::AlreadyRunning);
        assert(evaluateRoomCalibrationPreflight(false, false, false) == RoomCalibrationFailure::NotUsb);
        assert(evaluateRoomCalibrationPreflight(true, true, false) == RoomCalibrationFailure::WatchMuted);
        assert(evaluateRoomCalibrationPreflight(true, false, false) == RoomCalibrationFailure::None);
    }

    // 10. ACOUSTIC_CMD_CANCEL_RIR_SWEEP wire packet parsing
    {
        uint8_t payload[ACOUSTIC_CMD_PAYLOAD_LEN] = {};
        assert(encodeAcousticCmdPayload(ACOUSTIC_CMD_CANCEL_RIR_SWEEP, ACOUSTIC_CANCEL_REASON_SPEAKER_MUTED, 0x2Au,
                                        payload, sizeof(payload)) == ACOUSTIC_CMD_PAYLOAD_LEN);
        AcousticCmdPacket parsed{};
        assert(parseAcousticCmdPayload(payload, sizeof(payload), parsed));
        assert(parsed.version == ACOUSTIC_CMD_VERSION);
        assert(parsed.cmd == ACOUSTIC_CMD_CANCEL_RIR_SWEEP);
        assert(parsed.arg0 == ACOUSTIC_CANCEL_REASON_SPEAKER_MUTED);
        assert(parsed.arg1 == 0x2Au);
        assert(!parseAcousticCmdPayload(payload, 3, parsed));
    }

    std::cout << "room_eq_test PASSED\n";
    return 0;
}
