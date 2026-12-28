#pragma once

#include <cstdint>
#include <mutex>

#include "protocol.hpp"

namespace nomi {

/**
 * Platform-independent bidirectional control & telemetry state machine.
 * Tracks pending PC->watch control commands (mute, Wi-Fi duplex, watch mic gain),
 * schedules Wi-Fi UDP retransmissions (120ms interval, up to 5 retries),
 * and matches watch uplink acknowledgements and heartbeat telemetry.
 */
class ControlSyncManager {
public:
    static constexpr uint64_t kWifiRetryIntervalMs = 120;
    static constexpr int kWifiMaxRetries = 5;            // 1 initial send + 5 retries = 6 total sends
    static constexpr uint64_t kStreamAckTimeoutMs = 1500;

    struct OutgoingCtrl {
        bool shouldSend = false;
        bool isWifi = false;
        uint8_t seq = 0;
        uint8_t flags = 0;
        bool hasPayload = false;
        uint8_t payloadByte = 0;
    };

    struct UplinkOutcome {
        bool hasMuteState = false;
        bool effectiveMuted = false;
        bool mutePending = false;
        bool watchGainUpdated = false;
        float watchMicGain = -1.0f;
        bool watchSpkVolUpdated = false;
        int watchSpkVolPct = -1;
    };

    void reset() {
        std::lock_guard<std::mutex> lk(mtx_);
        pending_ = PendingState{};
        confirmedMuted_ = false;
    }

    bool isMutePending() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return pending_.active && pending_.hasMute;
    }

    bool getConfirmedMuted() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return confirmedMuted_;
    }

    /**
     * Queue a mute toggle command. Returns OutgoingCtrl with shouldSend=false if disconnected.
     * Does NOT flip confirmedMuted_ until the watch acknowledges the target state.
     */
    OutgoingCtrl requestToggleMute(bool connected, bool isWifi, uint64_t nowMs) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!connected) {
            return OutgoingCtrl{};
        }
        bool nextTarget = (pending_.active && pending_.hasMute)
            ? !pending_.targetMute
            : !confirmedMuted_;
        pending_.hasMute = true;
        pending_.targetMute = nextTarget;
        return armAndBuildLocked(isWifi, nowMs);
    }

    /**
     * Queue a Wi-Fi duplex mode switch (FLAG_DUPLEX set or cleared).
     */
    OutgoingCtrl requestWifiDuplex(bool connected, bool enableDuplex, uint64_t nowMs) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!connected) {
            return OutgoingCtrl{};
        }
        pending_.hasDuplex = true;
        pending_.targetDuplex = enableDuplex;
        return armAndBuildLocked(true, nowMs);
    }

    /**
     * Queue an optional watch microphone gain sync command (6.0x..50.0x).
     */
    OutgoingCtrl requestWatchMicGain(bool connected, bool isWifi, float gain, uint64_t nowMs) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!connected) {
            return OutgoingCtrl{};
        }
        pending_.hasMicGain = true;
        pending_.targetMicGainEnc = encodeWatchMicGain(gain);
        return armAndBuildLocked(isWifi, nowMs);
    }

    /**
     * Poll for Wi-Fi UDP retransmission (every 120ms, up to 5 retries) or stream timeout.
     * Safe to call frequently from the transport loop (never blocks).
     */
    OutgoingCtrl pollRetry(uint64_t nowMs) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!pending_.active) {
            return OutgoingCtrl{};
        }
        if (pending_.isWifi) {
            if (nowMs < pending_.lastSendMs || (nowMs - pending_.lastSendMs) < kWifiRetryIntervalMs) {
                return OutgoingCtrl{};
            }
            if (pending_.retriesSent >= kWifiMaxRetries) {
                // Exhausted retries; clear pending state so UI doesn't stay stuck
                pending_ = PendingState{};
                return OutgoingCtrl{};
            }
            ++pending_.retriesSent;
            pending_.lastSendMs = nowMs;
            return buildCurrentLocked();
        } else {
            if (nowMs >= pending_.lastSendMs && (nowMs - pending_.lastSendMs) >= kStreamAckTimeoutMs) {
                pending_ = PendingState{};
            }
            return OutgoingCtrl{};
        }
    }

    /**
     * Process an uplink packet header (and optional heartbeat telemetry payload) from the watch.
     */
    UplinkOutcome onUplinkPacket(
        uint8_t type,
        uint8_t flags,
        bool hasHeaderAck,
        uint8_t headerAckSeq,
        const uint8_t* payload,
        size_t payloadLen,
        uint64_t nowMs) {
        std::lock_guard<std::mutex> lk(mtx_);
        UplinkOutcome out;

        bool watchMuted = (flags & FLAG_MUTED) != 0;
        bool watchDuplex = (flags & FLAG_DUPLEX) != 0;
        bool hasAck = hasHeaderAck || ((flags & FLAG_CTRL_ACK) != 0);
        uint8_t ackSeq = headerAckSeq;

        if (type == TYPE_HEARTBEAT && (flags & FLAG_TELEMETRY) != 0
            && payload != nullptr && payloadLen >= TELEMETRY_PAYLOAD_LEN) {
            if (payload[0] != 0) {
                hasAck = true;
                ackSeq = payload[0];
            }
            float g = decodeWatchMicGain(payload[1]);
            if (g > 0.0f) {
                out.watchGainUpdated = true;
                out.watchMicGain = g;
            }
            if (payload[2] <= 100) {
                out.watchSpkVolUpdated = true;
                out.watchSpkVolPct = static_cast<int>(payload[2]);
            }
        }

        if (pending_.active) {
            bool seqMatched = hasAck && (ackSeq == pending_.seq);
            bool muteMatched = !pending_.hasMute || (watchMuted == pending_.targetMute);
            bool duplexMatched = !pending_.hasDuplex || (watchDuplex == pending_.targetDuplex);

            if (seqMatched && muteMatched && duplexMatched) {
                // Watch explicitly acknowledged our control sequence and echoed matching state
                pending_ = PendingState{};
                confirmedMuted_ = watchMuted;
            } else if (!hasAck && pending_.hasMute && !pending_.hasDuplex && !pending_.hasMicGain
                       && watchMuted == pending_.targetMute) {
                // Backward compatibility: older watch APK without FLAG_CTRL_ACK echoed target mute bit
                pending_ = PendingState{};
                confirmedMuted_ = watchMuted;
            } else if (!pending_.isWifi && nowMs >= pending_.lastSendMs
                       && (nowMs - pending_.lastSendMs) >= kStreamAckTimeoutMs) {
                pending_ = PendingState{};
                confirmedMuted_ = watchMuted;
            }
        } else {
            confirmedMuted_ = watchMuted;
        }

        out.hasMuteState = true;
        out.effectiveMuted = confirmedMuted_;
        out.mutePending = pending_.active && pending_.hasMute;
        return out;
    }

private:
    struct PendingState {
        bool active = false;
        bool isWifi = false;
        uint8_t seq = 0;
        bool hasMute = false;
        bool targetMute = false;
        bool hasDuplex = false;
        bool targetDuplex = false;
        bool hasMicGain = false;
        uint8_t targetMicGainEnc = 0;
        int retriesSent = 0;
        uint64_t lastSendMs = 0;
    };

    uint8_t allocSeqLocked() {
        uint8_t s = nextSeq_++;
        if (nextSeq_ == 0) nextSeq_ = 1;
        return s;
    }

    OutgoingCtrl armAndBuildLocked(bool isWifi, uint64_t nowMs) {
        pending_.active = true;
        pending_.isWifi = isWifi;
        pending_.seq = allocSeqLocked();
        pending_.retriesSent = 0;
        pending_.lastSendMs = nowMs;
        return buildCurrentLocked();
    }

    OutgoingCtrl buildCurrentLocked() const {
        OutgoingCtrl cmd;
        cmd.shouldSend = pending_.active;
        cmd.isWifi = pending_.isWifi;
        cmd.seq = pending_.seq;
        uint8_t flags = 0;
        if (pending_.hasMute) {
            flags |= FLAG_SET_MUTE;
            if (pending_.targetMute) flags |= FLAG_MUTED;
        }
        if (pending_.hasDuplex) {
            flags |= FLAG_SET_DUPLEX;
            if (pending_.targetDuplex) flags |= FLAG_DUPLEX;
        }
        if (pending_.hasMicGain) {
            flags |= FLAG_SET_MIC_GAIN;
            cmd.hasPayload = true;
            cmd.payloadByte = pending_.targetMicGainEnc;
        }
        cmd.flags = flags;
        return cmd;
    }

    mutable std::mutex mtx_;
    uint8_t nextSeq_ = 1;
    bool confirmedMuted_ = false;
    PendingState pending_;
};

/**
 * Pure helper for Bluetooth Auto-mode eligibility and SDP polling throttle.
 */
constexpr bool shouldAllowBluetoothTransport(ModePref mode, bool usbConnected, bool wifiConnected) {
    if (mode == ModePref::Bluetooth) return true;
    if (mode == ModePref::Auto) return !usbConnected && !wifiConnected;
    return false;
}

constexpr bool shouldAllowWifiTransport(ModePref mode, bool usbConnected, bool btConnected) {
    if (mode == ModePref::Wifi || mode == ModePref::WifiMic) return true;
    if (mode == ModePref::Auto) return !usbConnected && !btConnected;
    return false;
}

} // namespace nomi
