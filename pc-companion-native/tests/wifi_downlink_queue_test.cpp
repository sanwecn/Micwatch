// Unit tests and microbenchmark for lock-free Wi-Fi downlink SPSC queue,
// atomic IPv4 target resolution, frame processing cadence, and non-blocking onLoopbackFrame.

#include "../src/idle_wait_policy.hpp"
#include "../src/protocol.hpp"
#include "../src/wifi_downlink.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

nomi::WifiDownlinkFrame makeTaggedFrame(uint32_t seq, nomi::WifiDownlinkFrameKind kind, float rms, uint64_t tsMs) {
    nomi::WifiDownlinkFrame f{};
    f.kind = kind;
    f.rms = rms;
    f.timestampMs = tsMs;
    const int16_t base = static_cast<int16_t>(seq & 0x7FFF);
    for (size_t i = 0; i < nomi::WifiDownlinkFrame::kPcmSamples; ++i) {
        f.pcm[i] = static_cast<int16_t>((base + static_cast<int16_t>(i)) & 0x7FFF);
    }
    return f;
}

void verifyTaggedFrame(const nomi::WifiDownlinkFrame& f, uint32_t expectedSeq) {
    const int16_t base = static_cast<int16_t>(expectedSeq & 0x7FFF);
    for (size_t i = 0; i < nomi::WifiDownlinkFrame::kPcmSamples; ++i) {
        const int16_t expected = static_cast<int16_t>((base + static_cast<int16_t>(i)) & 0x7FFF);
        assert(f.pcm[i] == expected);
    }
}

void testSpscFifoAndWrapAround() {
    nomi::WifiDownlinkQueue<8> q;
    assert(q.empty());
    assert(q.size() == 0);
    assert(q.overflowDrops() == 0);

    nomi::WifiDownlinkFrame out{};
    assert(!q.pop(out));

    // Push and pop across multiple wrap-arounds of the internal ring
    for (uint32_t round = 0; round < 5; ++round) {
        for (uint32_t i = 0; i < 8; ++i) {
            uint32_t seq = round * 8 + i;
            q.push(makeTaggedFrame(seq, nomi::WifiDownlinkFrameKind::Audio, 0.25f, 1000ULL + seq * 20ULL));
        }
        assert(q.size() == 8);
        assert(q.overflowDrops() == 0);

        for (uint32_t i = 0; i < 8; ++i) {
            uint32_t seq = round * 8 + i;
            assert(q.pop(out));
            assert(out.kind == nomi::WifiDownlinkFrameKind::Audio);
            assert(std::fabs(out.rms - 0.25f) < 1e-6f);
            assert(out.timestampMs == 1000ULL + seq * 20ULL);
            verifyTaggedFrame(out, seq);
        }
        assert(q.empty());
        assert(!q.pop(out));
    }
    std::printf("[PASS] SPSC queue FIFO ordering and wrap-around\n");
}

void testSpscBoundedOverflowDropsOldest() {
    nomi::WifiDownlinkQueue<16> q;

    // Push 25 frames into a capacity-16 queue -> oldest 9 frames (0..8) must be dropped
    for (uint32_t seq = 0; seq < 25; ++seq) {
        q.push(makeTaggedFrame(seq, nomi::WifiDownlinkFrameKind::Audio, 0.5f, 2000ULL + seq * 20ULL));
    }
    assert(q.size() == 16);
    assert(q.overflowDrops() == 9);

    nomi::WifiDownlinkFrame out{};
    for (uint32_t expected = 9; expected < 25; ++expected) {
        assert(q.pop(out));
        assert(out.timestampMs == 2000ULL + expected * 20ULL);
        verifyTaggedFrame(out, expected);
    }
    assert(q.empty());
    assert(!q.pop(out));

    // Verify clear() drops queued items cleanly and leaves queue usable
    for (uint32_t seq = 100; seq < 105; ++seq) {
        q.push(makeTaggedFrame(seq, nomi::WifiDownlinkFrameKind::Audio, 0.1f, seq));
    }
    assert(q.size() == 5);
    q.clear();
    assert(q.empty());
    assert(!q.pop(out));

    q.push(makeTaggedFrame(200, nomi::WifiDownlinkFrameKind::HeartbeatCheck, 0.0f, 9999ULL));
    assert(q.size() == 1);
    assert(q.pop(out));
    assert(out.kind == nomi::WifiDownlinkFrameKind::HeartbeatCheck);
    assert(out.timestampMs == 9999ULL);
    assert(q.empty());
    std::printf("[PASS] SPSC queue bounded overflow drop-oldest and clear()\n");
}

void testSpscConcurrentIntegrity() {
    nomi::WifiDownlinkQueue<16> q;
    std::atomic<bool> producerDone{false};
    constexpr uint32_t kTotalFrames = 10000;

    uint32_t poppedCount = 0;
    std::thread consumer([&]() {
        uint64_t lastTs = 0;
        nomi::WifiDownlinkFrame out{};
        while (!producerDone.load(std::memory_order_acquire) || !q.empty()) {
            if (q.pop(out)) {
                assert(out.timestampMs > lastTs);
                lastTs = out.timestampMs;
                verifyTaggedFrame(out, static_cast<uint32_t>(out.timestampMs - 1));
                ++poppedCount;
            } else {
                std::this_thread::yield();
            }
        }
    });

    for (uint32_t seq = 0; seq < kTotalFrames; ++seq) {
        q.push(makeTaggedFrame(seq, nomi::WifiDownlinkFrameKind::Audio, 0.3f, static_cast<uint64_t>(seq) + 1ULL));
    }
    producerDone.store(true, std::memory_order_release);
    consumer.join();

    assert(poppedCount > 0);
    assert(poppedCount + q.overflowDrops() == kTotalFrames);
    std::printf("[PASS] SPSC concurrent integrity (popped=%u, dropped=%u, total=%u)\n", poppedCount, q.overflowDrops(),
                kTotalFrames);
}

void testFillIpv4Sockaddr() {
    sockaddr_in dst{};

    // Unset (0) and broadcast/invalid (INADDR_NONE) addresses are rejected
    assert(!nomi::fillIpv4Sockaddr(0u, nomi::UDP_DOWNLINK_PORT, dst));
    assert(!nomi::fillIpv4Sockaddr(static_cast<uint32_t>(INADDR_NONE), nomi::UDP_DOWNLINK_PORT, dst));

    auto toNetOrder = [](const char* ip) -> uint32_t {
        in_addr addr{};
        assert(inet_pton(AF_INET, ip, &addr) == 1);
        uint32_t netOrder = 0;
        std::memcpy(&netOrder, &addr, sizeof(netOrder));
        return netOrder;
    };

    assert(nomi::fillIpv4Sockaddr(toNetOrder("192.168.1.42"), nomi::UDP_DOWNLINK_PORT, dst));
    assert(dst.sin_family == AF_INET);
    assert(ntohs(dst.sin_port) == nomi::UDP_DOWNLINK_PORT);

    char ipStr[64]{};
    assert(inet_ntop(AF_INET, &dst.sin_addr, ipStr, sizeof(ipStr)) != nullptr);
    assert(std::string(ipStr) == "192.168.1.42");

    // Reconnect with a new IPv4 address
    assert(nomi::fillIpv4Sockaddr(toNetOrder("10.24.0.99"), nomi::UDP_DOWNLINK_PORT, dst));
    assert(dst.sin_family == AF_INET);
    assert(ntohs(dst.sin_port) == nomi::UDP_DOWNLINK_PORT);
    assert(inet_ntop(AF_INET, &dst.sin_addr, ipStr, sizeof(ipStr)) != nullptr);
    assert(std::string(ipStr) == "10.24.0.99");

    std::printf("[PASS] Direct IPv4 sockaddr population and validation\n");
}

void testDownlinkFrameProcessingCadence() {
    struct SentPkt {
        uint8_t type = 0;
        uint8_t flags = 0;
        size_t payloadLen = 0;
        int16_t firstSample = 0;
    };
    std::vector<SentPkt> sent;
    auto sendFn = [&](uint8_t type, uint8_t flags, const uint8_t* payload, size_t payloadLen) {
        SentPkt pkt{};
        pkt.type = type;
        pkt.flags = flags;
        pkt.payloadLen = payloadLen;
        if (payload && payloadLen >= sizeof(int16_t)) {
            std::memcpy(&pkt.firstSample, payload, sizeof(int16_t));
        }
        sent.push_back(pkt);
    };

    std::atomic<uint64_t> lastActiveMs{0};
    std::atomic<uint64_t> lastSentMs{0};
    std::atomic<float> spkLevel{0.0f};

    // 1. Active audio above 0.0045 RMS -> sends TYPE_SPK_AUDIO (640 bytes)
    auto audioFrame = makeTaggedFrame(77, nomi::WifiDownlinkFrameKind::Audio, 0.10f, 1000ULL);
    nomi::processWifiDownlinkFrame(audioFrame, lastActiveMs, lastSentMs, spkLevel, sendFn);
    assert(sent.size() == 1);
    assert(sent[0].type == nomi::TYPE_SPK_AUDIO);
    assert(sent[0].payloadLen == 640);
    assert(sent[0].firstSample == 77);
    assert(lastActiveMs.load() == 1000ULL);
    assert(lastSentMs.load() == 1000ULL);
    assert(std::fabs(spkLevel.load() - 0.42f) < 1e-5f);

    // 2. Quiet audio at/below 0.0045 RMS within 220 ms -> no packet, meter holds
    auto quietFrame = makeTaggedFrame(78, nomi::WifiDownlinkFrameKind::Audio, 0.0045f, 1200ULL);
    nomi::processWifiDownlinkFrame(quietFrame, lastActiveMs, lastSentMs, spkLevel, sendFn);
    assert(sent.size() == 1);
    assert(spkLevel.load() > 0.4f);

    // 3. Silence past 220 ms (1221 ms) -> meter decays to 0, still < 350 ms so no heartbeat yet
    auto decayFrame = makeTaggedFrame(0, nomi::WifiDownlinkFrameKind::HeartbeatCheck, 0.0f, 1221ULL);
    nomi::processWifiDownlinkFrame(decayFrame, lastActiveMs, lastSentMs, spkLevel, sendFn);
    assert(sent.size() == 1);
    assert(spkLevel.load() == 0.0f);

    // 4. Silence at 350 ms since last send (1350 ms) -> sends TYPE_HEARTBEAT (0 bytes)
    auto hbFrame = makeTaggedFrame(0, nomi::WifiDownlinkFrameKind::HeartbeatCheck, 0.0f, 1350ULL);
    nomi::processWifiDownlinkFrame(hbFrame, lastActiveMs, lastSentMs, spkLevel, sendFn);
    assert(sent.size() == 2);
    assert(sent[1].type == nomi::TYPE_HEARTBEAT);
    assert(sent[1].payloadLen == 0);
    assert(lastSentMs.load() == 1350ULL);

    // 5. Heartbeat check 100 ms later (1450 ms) -> suppressed until 1700 ms
    auto hbEarly = makeTaggedFrame(0, nomi::WifiDownlinkFrameKind::HeartbeatCheck, 0.0f, 1450ULL);
    nomi::processWifiDownlinkFrame(hbEarly, lastActiveMs, lastSentMs, spkLevel, sendFn);
    assert(sent.size() == 2);

    std::printf("[PASS] Downlink RMS threshold (0.0045), meter decay (220 ms), and heartbeat (350 ms)\n");
}

void testOnLoopbackFrameNonBlockingMicrobenchmark() {
    // Regression check & microbenchmark:
    // Hold statusMtx_ continuously on another thread and simulate slow sendto() (2 ms delay)
    // on the sender thread while invoking the decoupled onLoopbackFrame enqueue path.
    std::mutex statusMtx;
    std::atomic<bool> statusLocked{false};
    std::atomic<bool> stopAll{false};

    std::thread statusContender([&]() {
        std::lock_guard<std::mutex> lk(statusMtx);
        statusLocked.store(true, std::memory_order_release);
        while (!stopAll.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    while (!statusLocked.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }

    nomi::WifiDownlinkQueue<16> queue;
    const uint32_t loopbackIpv4 = htonl(INADDR_LOOPBACK);

    std::atomic<bool> wifiConnected{true};
    std::atomic<bool> wifiDuplexActive{true};
    std::atomic<bool> localMonitorEnabled{false};
    std::atomic<uint64_t> lastActiveMs{0};
    std::atomic<uint64_t> lastSentMs{0};
    std::atomic<float> spkLevel{0.0f};
    std::atomic<uint32_t> simulatedSends{0};

    // Portable wake signal for the benchmark consumer
    std::atomic<bool> wakeFlag{false};
    std::thread senderThread([&]() {
        nomi::WifiDownlinkFrame frame{};
        while (!stopAll.load(std::memory_order_acquire)) {
            if (queue.pop(frame)) {
                sockaddr_in dst{};
                if (nomi::fillIpv4Sockaddr(loopbackIpv4, nomi::UDP_DOWNLINK_PORT, dst)) {
                    nomi::processWifiDownlinkFrame(frame, lastActiveMs, lastSentMs, spkLevel,
                                                   [&](uint8_t, uint8_t, const uint8_t*, size_t) {
                                                       // Simulate slow Wi-Fi driver UDP sendto() stall
                                                       std::this_thread::sleep_for(std::chrono::milliseconds(2));
                                                       simulatedSends.fetch_add(1, std::memory_order_relaxed);
                                                   });
                }
            } else {
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        }
    });

    int16_t pcm[320]{};
    for (size_t i = 0; i < 320; ++i) {
        pcm[i] = static_cast<int16_t>((i % 2 == 0) ? 4000 : -4000);
    }

    constexpr size_t kIterations = 1000;
    std::vector<double> latenciesUs;
    latenciesUs.reserve(kIterations);

    for (size_t i = 0; i < kIterations; ++i) {
        auto t0 = std::chrono::steady_clock::now();
        if (wifiConnected.load(std::memory_order_acquire) && wifiDuplexActive.load(std::memory_order_acquire) &&
            !localMonitorEnabled.load(std::memory_order_acquire)) {
            const uint64_t ts = 5000ULL + static_cast<uint64_t>(i) * 20ULL;
            const bool enqueued = nomi::enqueueWifiDownlinkAudioIfAboveThreshold(
                queue, pcm, nomi::WifiDownlinkFrame::kPcmSamples, 0.12f, [ts]() { return ts; },
                [&]() { wakeFlag.store(true, std::memory_order_release); });
            assert(enqueued);
        }
        auto t1 = std::chrono::steady_clock::now();
        double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
        latenciesUs.push_back(us);
    }

    stopAll.store(true, std::memory_order_release);
    senderThread.join();
    statusContender.join();

    std::sort(latenciesUs.begin(), latenciesUs.end());
    const double p50 = latenciesUs[kIterations / 2];
    const double p99 = latenciesUs[(kIterations * 99) / 100];
    const double maxUs = latenciesUs.back();

    // Verify bounded sub-millisecond p99 under held statusMtx_ and simulated socket stall
    assert(p99 < 1000.0);
    assert(queue.overflowDrops() > 0);
    std::printf("[PASS] onLoopbackFrame microbenchmark under statusMtx_ lock + 2ms socket stall: "
                "p50=%.2f us, p99=%.2f us, max=%.2f us (drops=%u, sends=%u)\n",
                p50, p99, maxUs, queue.overflowDrops(), simulatedSends.load());
}

void testProducerPreFilteringAndTimeoutMaintenance() {
    nomi::WifiDownlinkQueue<16> q;
    uint32_t wakeCount = 0;
    uint32_t nowCallCount = 0;
    uint64_t fakeNowMs = 1000ULL;

    auto nowFn = [&]() -> uint64_t {
        ++nowCallCount;
        return fakeNowMs;
    };
    auto wakeFn = [&]() { ++wakeCount; };

    int16_t quietPcm[nomi::WifiDownlinkFrame::kPcmSamples]{};
    int16_t activePcm[nomi::WifiDownlinkFrame::kPcmSamples]{};
    for (size_t i = 0; i < nomi::WifiDownlinkFrame::kPcmSamples; ++i) {
        quietPcm[i] = static_cast<int16_t>((i % 2 == 0) ? 10 : -10);
        activePcm[i] = static_cast<int16_t>((i % 2 == 0) ? 3000 : -3000);
    }

    // 1. Empty callback and invalid sample counts are dropped before timestamp/push/wake
    assert(!nomi::shouldEnqueueWifiDownlinkAudio(nullptr, 0, 0.0f));
    assert(!nomi::enqueueWifiDownlinkAudioIfAboveThreshold(q, nullptr, 0, 0.0f, nowFn, wakeFn));
    assert(!nomi::enqueueWifiDownlinkAudioIfAboveThreshold(q, activePcm, 160, 0.5f, nowFn, wakeFn));
    assert(!nomi::enqueueWifiDownlinkAudioIfAboveThreshold(q, activePcm, 319, 0.5f, nowFn, wakeFn));
    assert(q.empty());
    assert(wakeCount == 0);
    assert(nowCallCount == 0);

    // 2. Low-volume 50 Hz stream (500 frames = 10 seconds at rms <= 0.0045f) produces 0 pushes, 0 wakes, 0 copies
    constexpr uint32_t kLowVolFrames = 500;
    uint32_t afterPushes = 0;
    for (uint32_t i = 0; i < kLowVolFrames; ++i) {
        const float rms = (i % 3 == 0) ? 0.0f : ((i % 3 == 1) ? 0.002f : nomi::kWifiDownlinkRmsThreshold);
        if (nomi::enqueueWifiDownlinkAudioIfAboveThreshold(q, quietPcm, nomi::WifiDownlinkFrame::kPcmSamples, rms,
                                                           nowFn, wakeFn)) {
            ++afterPushes;
        }
        fakeNowMs += 20ULL;
    }
    assert(afterPushes == 0);
    assert(q.empty());
    assert(wakeCount == 0);
    assert(nowCallCount == 0);

    // 3. Active audio above 0.0045f enqueues intact PCM, RMS, and timestamp and signals wake
    fakeNowMs = 1000ULL;
    assert(nomi::enqueueWifiDownlinkAudioIfAboveThreshold(q, activePcm, nomi::WifiDownlinkFrame::kPcmSamples, 0.10f,
                                                          nowFn, wakeFn));
    assert(q.size() == 1);
    assert(wakeCount == 1);
    assert(nowCallCount == 1);

    nomi::WifiDownlinkFrame popped{};
    assert(q.pop(popped));
    assert(popped.kind == nomi::WifiDownlinkFrameKind::Audio);
    assert(std::fabs(popped.rms - 0.10f) < 1e-6f);
    assert(popped.timestampMs == 1000ULL);
    assert(std::memcmp(popped.pcm, activePcm, nomi::WifiDownlinkFrame::kPcmBytes) == 0);
    assert(q.empty());

    // 4. End-to-end timeout-driven decay & heartbeat maintenance with zero further loopback frames
    std::atomic<uint64_t> lastActiveMs{0};
    std::atomic<uint64_t> lastSentMs{0};
    std::atomic<float> spkLevel{0.0f};
    uint32_t audioPackets = 0;
    uint32_t heartbeatPackets = 0;
    auto sendFn = [&](uint8_t type, uint8_t, const uint8_t*, size_t) {
        if (type == nomi::TYPE_SPK_AUDIO) ++audioPackets;
        if (type == nomi::TYPE_HEARTBEAT) ++heartbeatPackets;
    };

    nomi::processWifiDownlinkFrame(popped, lastActiveMs, lastSentMs, spkLevel, sendFn);
    assert(audioPackets == 1);
    assert(heartbeatPackets == 0);
    assert(spkLevel.load() > 0.4f);

    uint64_t simNow = 1000ULL;
    // First wait expires at 221 ms for meter decay
    uint32_t waitMs =
        nomi::computeWifiDownlinkWaitMs(true, simNow, lastActiveMs.load(), lastSentMs.load(), spkLevel.load(),
                                        nomi::kWifiDownlinkMeterDecayMs, nomi::kWifiDownlinkHeartbeatIntervalMs);
    assert(waitMs == 221u);
    simNow += waitMs;
    assert(simNow == 1221ULL);
    assert(nomi::computeWifiDownlinkWaitMs(true, simNow, lastActiveMs.load(), lastSentMs.load(), spkLevel.load(),
                                           nomi::kWifiDownlinkMeterDecayMs,
                                           nomi::kWifiDownlinkHeartbeatIntervalMs) == 0u);

    nomi::WifiDownlinkFrame maint{};
    maint.kind = nomi::WifiDownlinkFrameKind::HeartbeatCheck;
    maint.rms = 0.0f;
    maint.timestampMs = simNow;
    nomi::processWifiDownlinkFrame(maint, lastActiveMs, lastSentMs, spkLevel, sendFn);
    assert(spkLevel.load() == 0.0f);
    assert(heartbeatPackets == 0);

    // Next wait expires at 129 ms (simNow = 1350 ms) for first heartbeat
    waitMs = nomi::computeWifiDownlinkWaitMs(true, simNow, lastActiveMs.load(), lastSentMs.load(), spkLevel.load(),
                                             nomi::kWifiDownlinkMeterDecayMs, nomi::kWifiDownlinkHeartbeatIntervalMs);
    assert(waitMs == 129u);
    simNow += waitMs;
    assert(simNow == 1350ULL);
    maint.timestampMs = simNow;
    nomi::processWifiDownlinkFrame(maint, lastActiveMs, lastSentMs, spkLevel, sendFn);
    assert(heartbeatPackets == 1);
    assert(lastSentMs.load() == 1350ULL);

    // Subsequent 5 silent heartbeats wake strictly every 350 ms with 0 wasted wakeups
    for (uint32_t i = 0; i < 5; ++i) {
        waitMs =
            nomi::computeWifiDownlinkWaitMs(true, simNow, lastActiveMs.load(), lastSentMs.load(), spkLevel.load(),
                                            nomi::kWifiDownlinkMeterDecayMs, nomi::kWifiDownlinkHeartbeatIntervalMs);
        assert(waitMs == 350u);
        simNow += waitMs;
        maint.timestampMs = simNow;
        nomi::processWifiDownlinkFrame(maint, lastActiveMs, lastSentMs, spkLevel, sendFn);
    }
    assert(heartbeatPackets == 6);

    // Model estimate of per-frame copies avoided: producer memcpy (kPcmBytes) + queue push/pop (2 * sizeof(frame))
    const size_t modeledBeforeCopiedBytes = static_cast<size_t>(kLowVolFrames) *
                                            (nomi::WifiDownlinkFrame::kPcmBytes + 2u * sizeof(nomi::WifiDownlinkFrame));
    std::printf("[PASS] Producer RMS pre-filtering & timeout maintenance "
                "(10s low-vol 50Hz model estimate: before=%u wakes / ~%zu B copied -> after=%u wakes / 0 B copied)\n",
                kLowVolFrames, modeledBeforeCopiedBytes, afterPushes);
}

} // namespace

int main() {
    testSpscFifoAndWrapAround();
    testSpscBoundedOverflowDropsOldest();
    testSpscConcurrentIntegrity();
    testFillIpv4Sockaddr();
    testDownlinkFrameProcessingCadence();
    testOnLoopbackFrameNonBlockingMicrobenchmark();
    testProducerPreFilteringAndTimeoutMaintenance();
    std::printf("ALL WIFI DOWNLINK QUEUE TESTS PASSED\n");
    return 0;
}
