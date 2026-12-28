#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "protocol.hpp"

namespace nomi {

class WasapiAudioSystem {
public:
    std::atomic<float> speakerGain{1.0f};
    std::atomic<int> loopbackStarts{0};
    std::atomic<int> loopbackStops{0};

    void enumerateDevices(std::vector<AudioDeviceInfo>&,
                          std::vector<AudioDeviceInfo>&,
                          bool& vbCableFound) {
        vbCableFound = true;
    }

    void start(const std::wstring&) {}
    void stop() {}
    void setOutputDevice(const std::wstring&) {}
    void setLoopbackDevice(const std::wstring&) {}
    void clearMicBuffer() {}
    float getBufferMs() const { return 10.0f; }

    void startLoopback(const std::wstring&,
                       std::function<void(const int16_t*, size_t, float)>) {
        loopbackStarts.fetch_add(1);
    }

    void stopLoopback() {
        loopbackStops.fetch_add(1);
    }

    void pushWatchMicPcm(const int16_t*, size_t, uint32_t, bool, float, bool, float& lvl) {
        lvl = 0.0f;
    }
};

} // namespace nomi
