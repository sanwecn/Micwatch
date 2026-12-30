#pragma once

#include "config.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace nomi {

struct HotkeyAction {
    bool hasTargetMute = false;
    bool targetMuted = false;
    bool startHoldTimer = false;
    bool stopHoldTimer = false;
    bool playChime = false;
    bool allowTrayToast = false;
};

/**
 * Platform-independent state machine for Toggle, Push-to-Talk, and Push-to-Mute hotkeys.
 *
 * - Toggle: inverts current mute state on key-down, plays chime, and allows minimized tray notice.
 * - PushToTalk: resting state is muted; key-down unmutes and starts hold polling; release mutes and stops polling.
 * - PushToMute: resting state is unmuted; key-down mutes and starts hold polling; release unmutes and stops polling.
 * - Tray notices are suppressed during PushToTalk / PushToMute holds to avoid flooding Windows notifications.
 */
class HotkeyHoldController {
public:
    HotkeyMode mode() const noexcept { return mode_; }
    bool isHolding() const noexcept { return holding_; }
    uint32_t heldVk() const noexcept { return heldVk_; }

    HotkeyAction onHotkeyPressed(HotkeyMode mode, uint32_t vk, bool connected, bool currentMuted) noexcept {
        HotkeyAction action;
        mode_ = mode;

        if (!connected || vk == 0u) {
            if (holding_) {
                holding_ = false;
                heldVk_ = 0u;
                action.stopHoldTimer = true;
            }
            return action;
        }

        if (mode == HotkeyMode::Toggle) {
            if (holding_) {
                holding_ = false;
                heldVk_ = 0u;
                action.stopHoldTimer = true;
            }
            action.hasTargetMute = true;
            action.targetMuted = !currentMuted;
            action.playChime = true;
            action.allowTrayToast = true;
            return action;
        }

        if (holding_) {
            // Already holding; keep timer running without re-triggering audio feedback.
            heldVk_ = vk;
            return action;
        }

        const bool holdMuted = (mode == HotkeyMode::PushToMute);
        holding_ = true;
        heldVk_ = vk;
        restingMuted_ = !holdMuted;

        action.hasTargetMute = true;
        action.targetMuted = holdMuted;
        action.startHoldTimer = true;
        action.playChime = (currentMuted != holdMuted);
        action.allowTrayToast = false;
        return action;
    }

    HotkeyAction onPollTick(bool keyStillDown, bool connected) noexcept {
        HotkeyAction action;
        if (!holding_) {
            return action;
        }
        if (!connected) {
            holding_ = false;
            heldVk_ = 0u;
            action.stopHoldTimer = true;
            return action;
        }
        if (keyStillDown) {
            return action;
        }

        holding_ = false;
        heldVk_ = 0u;
        action.stopHoldTimer = true;
        action.hasTargetMute = true;
        action.targetMuted = restingMuted_;
        action.playChime = true;
        action.allowTrayToast = false;
        return action;
    }

    HotkeyAction onModeChanged(HotkeyMode nextMode, bool connected) noexcept {
        HotkeyAction action;
        mode_ = nextMode;
        if (!holding_) {
            return action;
        }
        holding_ = false;
        heldVk_ = 0u;
        action.stopHoldTimer = true;
        if (connected) {
            action.hasTargetMute = true;
            action.targetMuted = restingMuted_;
        }
        return action;
    }

    HotkeyAction onBindingChanged(bool connected) noexcept {
        HotkeyAction action;
        if (!holding_) {
            return action;
        }
        holding_ = false;
        heldVk_ = 0u;
        action.stopHoldTimer = true;
        if (connected) {
            action.hasTargetMute = true;
            action.targetMuted = restingMuted_;
        }
        return action;
    }

    HotkeyAction onDisconnected() noexcept {
        HotkeyAction action;
        if (!holding_) {
            return action;
        }
        holding_ = false;
        heldVk_ = 0u;
        action.stopHoldTimer = true;
        return action;
    }

    HotkeyAction onShutdown() noexcept { return onDisconnected(); }

private:
    HotkeyMode mode_ = HotkeyMode::Toggle;
    bool holding_ = false;
    bool restingMuted_ = false;
    uint32_t heldVk_ = 0u;
};

/**
 * Synthesizes a compact 16-bit PCM mono 22050 Hz RIFF/WAVE two-tone chime in memory
 * for PlaySoundW(SND_MEMORY | SND_ASYNC | SND_NODEFAULT).
 *
 * - muted == false (unmute / live): gentle rising fifth (587 Hz -> 880 Hz)
 * - muted == true  (mute):          gentle falling fifth (784 Hz -> 494 Hz)
 */
inline std::vector<uint8_t> buildMuteChimeWav(bool muted) {
    constexpr uint32_t kSampleRate = 22050u;
    constexpr uint16_t kChannels = 1u;
    constexpr uint16_t kBitsPerSample = 16u;
    constexpr uint32_t kToneSamples = (kSampleRate * 55u) / 1000u; // 55 ms per tone
    constexpr uint32_t kTotalSamples = kToneSamples * 2u;          // 110 ms total
    constexpr uint32_t kDataBytes = kTotalSamples * sizeof(int16_t);
    constexpr uint32_t kRiffChunkSize = 36u + kDataBytes;
    constexpr double kTwoPi = 6.28318530717958647692;

    const double freq1 = muted ? 783.99 : 587.33; // G5 -> B4 (mute) / D5 -> A5 (unmute)
    const double freq2 = muted ? 493.88 : 880.00;

    std::vector<uint8_t> wav;
    wav.reserve(44u + kDataBytes);

    auto appendU16 = [&](uint16_t v) {
        wav.push_back(static_cast<uint8_t>(v & 0xFFu));
        wav.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    };
    auto appendU32 = [&](uint32_t v) {
        wav.push_back(static_cast<uint8_t>(v & 0xFFu));
        wav.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        wav.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
        wav.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    };
    auto appendTag = [&](const char tag[4]) {
        wav.push_back(static_cast<uint8_t>(tag[0]));
        wav.push_back(static_cast<uint8_t>(tag[1]));
        wav.push_back(static_cast<uint8_t>(tag[2]));
        wav.push_back(static_cast<uint8_t>(tag[3]));
    };

    appendTag("RIFF");
    appendU32(kRiffChunkSize);
    appendTag("WAVE");

    appendTag("fmt ");
    appendU32(16u);
    appendU16(1u); // PCM
    appendU16(kChannels);
    appendU32(kSampleRate);
    appendU32(kSampleRate * kChannels * (kBitsPerSample / 8u));
    appendU16(static_cast<uint16_t>(kChannels * (kBitsPerSample / 8u)));
    appendU16(kBitsPerSample);

    appendTag("data");
    appendU32(kDataBytes);

    constexpr uint32_t kFadeSamples = (kSampleRate * 8u) / 1000u; // 8 ms anti-click envelope
    constexpr double kAmplitude = 7200.0;                         // Subtle, non-jarring volume (~-13 dBFS)

    for (uint32_t i = 0; i < kTotalSamples; ++i) {
        const bool secondTone = (i >= kToneSamples);
        const uint32_t localIdx = secondTone ? (i - kToneSamples) : i;
        const double freq = secondTone ? freq2 : freq1;

        double env = 1.0;
        if (localIdx < kFadeSamples) {
            env = static_cast<double>(localIdx) / static_cast<double>(kFadeSamples);
        } else if (localIdx + kFadeSamples > kToneSamples) {
            env = static_cast<double>(kToneSamples - localIdx) / static_cast<double>(kFadeSamples);
        }
        env = std::clamp(env, 0.0, 1.0);

        const double t = static_cast<double>(localIdx) / static_cast<double>(kSampleRate);
        const double sample = std::sin(kTwoPi * freq * t) * env * kAmplitude;
        const int16_t pcm = static_cast<int16_t>(std::lround(std::clamp(sample, -32767.0, 32767.0)));
        appendU16(static_cast<uint16_t>(pcm));
    }

    return wav;
}

} // namespace nomi
