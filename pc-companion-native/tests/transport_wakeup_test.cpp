#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#define NOMI_TEST_MOCK_AUDIO
#include "wasapi_audio.hpp"
#include "transports.hpp"

namespace {

using Clock = std::chrono::steady_clock;

template <typename Pred>
bool waitForCondition(Pred pred, int timeoutMs) {
    auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    while (Clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        if (!(cond)) {                                                                     \
            std::cerr << "FAIL at line " << __LINE__ << ": " << #cond << std::endl;        \
            std::exit(1);                                                                  \
        }                                                                                  \
    } while (0)

void test_no_fixed_short_sleep_polling_in_source() {
    std::ifstream f("pc-companion-native/src/transports.hpp");
    if (!f.is_open()) {
        f.open("../src/transports.hpp");
    }
    CHECK(f.is_open());
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string src = ss.str();

    // Ensure no fixed short-sleep polling remains in transports.hpp
    CHECK(src.find("Sleep(50)") == std::string::npos);
    CHECK(src.find("Sleep(100)") == std::string::npos);
    CHECK(src.find("Sleep(200)") == std::string::npos);
    CHECK(src.find("Sleep(250)") == std::string::npos);
    CHECK(src.find("Sleep(300)") == std::string::npos);
    CHECK(src.find("Sleep(500)") == std::string::npos);
    std::cout << "[PASS] test_no_fixed_short_sleep_polling_in_source\n";
}

void test_idle_zero_wakeups_and_zero_setupdi() {
    auto& st = mock_win32::state();
    st.reset();
    st.adbServerReachable = true;
    st.presentAdbUsbDevice = false;

    nomi::NomiEngine engine;
    engine.setMode(nomi::ModePref::Usb);
    engine.start(L"", L"");

    // Wait for adbTrackerLoop to connect and settle
    CHECK(waitForCondition([&] { return st.hasActiveAdbTrackSocket(); }, 500));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    uint64_t sleepBefore = st.sleepCalls.load();
    uint64_t setupDiBefore = st.setupDiCalls.load();
    uint64_t adaptersBefore = st.getAdaptersCalls.load();
    uint64_t discWakeBefore = st.wifiDiscRecvWakeups.load();
    uint64_t uplinkWakeBefore = st.wifiUplinkRecvWakeups.load();
    uint64_t btLookupBefore = st.btSdpLookupCalls.load();

    // Observe idle window in USB mode with no watch connected
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    CHECK(st.sleepCalls.load() == sleepBefore);
    CHECK(st.setupDiCalls.load() == 0);
    CHECK(st.setupDiCalls.load() == setupDiBefore);
    CHECK(st.getAdaptersCalls.load() == adaptersBefore);
    CHECK(st.wifiDiscRecvWakeups.load() == discWakeBefore);
    CHECK(st.wifiUplinkRecvWakeups.load() == uplinkWakeBefore);
    CHECK(st.btSdpLookupCalls.load() == btLookupBefore);

    // Switch to Bluetooth mode with no BT target configured -> still 0 wakeups
    engine.setMode(nomi::ModePref::Bluetooth);
    std::this_thread::sleep_for(std::chrono::milliseconds(350));

    CHECK(st.sleepCalls.load() == sleepBefore);
    CHECK(st.setupDiCalls.load() == 0);
    CHECK(st.btSdpLookupCalls.load() == 0);
    CHECK(st.wifiDiscRecvWakeups.load() == discWakeBefore);
    CHECK(st.wifiUplinkRecvWakeups.load() == uplinkWakeBefore);

    auto t0 = Clock::now();
    engine.stop();
    auto stopMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
    CHECK(stopMs < 500);
    CHECK(st.notifyIpRegisterCalls.load() >= 1);
    CHECK(st.notifyIpCancelCalls.load() >= 1);
    std::cout << "[PASS] test_idle_zero_wakeups_and_zero_setupdi (stop=" << stopMs << "ms)\n";
}

void test_mode_switching_wakes_within_100ms_and_disconnects_cleanly() {
    auto& st = mock_win32::state();
    st.reset();
    st.adbServerReachable = true;

    nomi::NomiEngine engine;
    engine.setMode(nomi::ModePref::Usb);
    engine.start(L"", L"");
    CHECK(waitForCondition([&] { return st.hasActiveAdbTrackSocket(); }, 500));

    // Switch USB -> Wi-Fi: discovery & uplink should wake within 100ms
    auto t0 = Clock::now();
    engine.setMode(nomi::ModePref::Wifi);
    CHECK(waitForCondition([&] {
        return st.wifiDiscSendtoCalls.load() > 0 && st.hasBoundSocket(nomi::UDP_UPLINK_PORT);
    }, 100));
    auto wifiWakeMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
    CHECK(wifiWakeMs < 100);

    // Simulate watch Wi-Fi duplex heartbeat packet -> connects Wi-Fi and parks discovery
    std::vector<uint8_t> hb = {nomi::TYPE_HEARTBEAT, nomi::FLAG_DUPLEX, 85, 16, 0, 1};
    st.pushWifiUplinkPacket(hb, "192.168.1.55");
    CHECK(waitForCondition([&] { return engine.getStatus().connected; }, 200));
    CHECK(waitForCondition([&] { return !st.hasBoundSocket(nomi::UDP_DISCOVERY_PORT); }, 200));

    // Switch Wi-Fi -> Wi-Fi Mic: stays connected, switches off duplex
    engine.setMode(nomi::ModePref::WifiMic);
    CHECK(engine.getStatus().connected);

    // Switch Wi-Fi Mic -> Bluetooth (with valid target): disconnects Wi-Fi and wakes BT within 100ms
    engine.setBluetoothTarget(0x112233445566ULL, L"11:22:33:44:55:66");
    auto tBt = Clock::now();
    engine.setMode(nomi::ModePref::Bluetooth);
    CHECK(!engine.getStatus().connected);
    CHECK(waitForCondition([&] { return st.btSdpLookupCalls.load() > 0; }, 100));
    auto btWakeMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - tBt).count();
    CHECK(btWakeMs < 100);
    CHECK(waitForCondition([&] { return !st.hasBoundSocket(nomi::UDP_UPLINK_PORT); }, 200));

    // Switch Bluetooth -> Auto: Wi-Fi resumes within 100ms
    uint64_t discBefore = st.wifiDiscSendtoCalls.load();
    auto tAuto = Clock::now();
    engine.setMode(nomi::ModePref::Auto);
    CHECK(waitForCondition([&] {
        return st.wifiDiscSendtoCalls.load() > discBefore && st.hasBoundSocket(nomi::UDP_UPLINK_PORT);
    }, 100));
    auto autoWakeMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - tAuto).count();
    CHECK(autoWakeMs < 100);

    engine.stop();
    std::cout << "[PASS] test_mode_switching_wakes_within_100ms_and_disconnects_cleanly"
              << " (wifi=" << wifiWakeMs << "ms, bt=" << btWakeMs << "ms, auto=" << autoWakeMs << "ms)\n";
}

void test_wifi_discovery_timeout_and_30s_adapter_cache() {
    auto& st = mock_win32::state();
    st.reset();
    st.adbServerReachable = true;

    nomi::NomiEngine engine;
    engine.setMode(nomi::ModePref::Wifi);
    engine.start(L"", L"");

    // First discovery broadcast triggers 1 GetAdaptersAddresses call and sets ~1200ms timeout
    CHECK(waitForCondition([&] { return st.getAdaptersCalls.load() == 1; }, 300));
    CHECK(waitForCondition([&] {
        std::lock_guard<std::mutex> lk(st.mtx);
        return !st.wifiDiscTimeouts.empty();
    }, 300));

    {
        std::lock_guard<std::mutex> lk(st.mtx);
        for (DWORD to : st.wifiDiscTimeouts) {
            CHECK(to != 400);
            CHECK(to >= 1000 && to <= 1200);
        }
    }

    // Wait 1.35s so a second broadcast fires inside the 30s cache window -> still 1 GetAdaptersAddresses call!
    uint64_t sendtoBefore = st.wifiDiscSendtoCalls.load();
    CHECK(waitForCondition([&] { return st.wifiDiscSendtoCalls.load() > sendtoBefore; }, 1600));
    CHECK(st.getAdaptersCalls.load() == 1);

    // Advance virtual clock by 31s (beyond 30s TTL) and force a new discovery cycle via mode toggle
    st.clockOffsetMs.fetch_add(31000);
    engine.setMode(nomi::ModePref::Usb);
    CHECK(waitForCondition([&] { return !st.hasBoundSocket(nomi::UDP_DISCOVERY_PORT); }, 200));
    engine.setMode(nomi::ModePref::Wifi);
    CHECK(waitForCondition([&] { return st.getAdaptersCalls.load() == 2; }, 300));

    // Invalidate via IP interface change notification
    st.triggerIpInterfaceChange();
    engine.setMode(nomi::ModePref::Usb);
    CHECK(waitForCondition([&] { return !st.hasBoundSocket(nomi::UDP_DISCOVERY_PORT); }, 200));
    engine.setMode(nomi::ModePref::Wifi);
    CHECK(waitForCondition([&] { return st.getAdaptersCalls.load() == 3; }, 300));

    // Invalidate via WM_POWERBROADCAST (onSystemUsbOrPowerEvent)
    engine.onSystemUsbOrPowerEvent();
    engine.setMode(nomi::ModePref::Usb);
    CHECK(waitForCondition([&] { return !st.hasBoundSocket(nomi::UDP_DISCOVERY_PORT); }, 200));
    engine.setMode(nomi::ModePref::Wifi);
    CHECK(waitForCondition([&] { return st.getAdaptersCalls.load() == 4; }, 300));

    // Invalidate via manual device refresh (refreshDevices)
    std::vector<nomi::AudioDeviceInfo> outs, loops;
    std::vector<nomi::BtDeviceInfo> bts;
    bool vb = false;
    engine.refreshDevices(outs, loops, bts, vb);
    engine.setMode(nomi::ModePref::Usb);
    CHECK(waitForCondition([&] { return !st.hasBoundSocket(nomi::UDP_DISCOVERY_PORT); }, 200));
    engine.setMode(nomi::ModePref::Wifi);
    CHECK(waitForCondition([&] { return st.getAdaptersCalls.load() == 5; }, 300));

    engine.stop();
    std::cout << "[PASS] test_wifi_discovery_timeout_and_30s_adapter_cache\n";
}

void test_wifi_uplink_infinite_wait_and_6_5s_timeout_only_when_connected() {
    auto& st = mock_win32::state();
    st.reset();
    st.adbServerReachable = true;

    nomi::NomiEngine engine;
    engine.setMode(nomi::ModePref::Wifi);
    engine.start(L"", L"");

    CHECK(waitForCondition([&] { return st.hasBoundSocket(nomi::UDP_UPLINK_PORT); }, 300));
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    // While listening for a new peer: SO_RCVTIMEO == 0 and 0 recvfrom wakeups!
    CHECK(st.wifiUplinkRecvWakeups.load() == 0);
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        CHECK(!st.wifiUplinkTimeouts.empty());
        CHECK(st.wifiUplinkTimeouts.back() == 0);
        for (DWORD to : st.wifiUplinkTimeouts) {
            CHECK(to != 400);
        }
    }

    // Receive valid Wi-Fi packet -> connected, and timeout becomes ~6510ms (not 400ms)
    std::vector<uint8_t> hb = {nomi::TYPE_HEARTBEAT, 0, 90, 16, 0, 1};
    st.pushWifiUplinkPacket(hb, "192.168.1.60");
    CHECK(waitForCondition([&] { return engine.getStatus().connected; }, 200));
    CHECK(waitForCondition([&] {
        std::lock_guard<std::mutex> lk(st.mtx);
        return st.wifiUplinkTimeouts.size() >= 2 && st.wifiUplinkTimeouts.back() >= 6000;
    }, 200));

    // Advance clock past 6.5s and trigger a short packet / timeout check -> disconnects and resets timeout to 0
    st.clockOffsetMs.fetch_add(6600);
    st.pushWifiUplinkPacket({0x00}, "192.168.1.60");
    CHECK(waitForCondition([&] { return !engine.getStatus().connected; }, 200));
    CHECK(waitForCondition([&] {
        std::lock_guard<std::mutex> lk(st.mtx);
        return st.wifiUplinkTimeouts.back() == 0;
    }, 200));

    engine.stop();
    std::cout << "[PASS] test_wifi_uplink_infinite_wait_and_6_5s_timeout_only_when_connected\n";
}

void test_usb_power_event_and_refresh_triggers_adb_watchdog() {
    auto& st = mock_win32::state();
    st.reset();
    st.adbServerReachable = true;
    st.presentAdbUsbDevice = true;

    nomi::NomiEngine engine;
    engine.setMode(nomi::ModePref::Usb);
    engine.start(L"", L"");

    CHECK(waitForCondition([&] { return st.hasActiveAdbTrackSocket(); }, 500));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    // No USB event yet -> 0 SetupDi calls
    CHECK(st.setupDiCalls.load() == 0);

    // WM_DEVICECHANGE / WM_POWERBROADCAST -> immediate SetupDi probe within 100ms
    auto t0 = Clock::now();
    engine.onSystemUsbOrPowerEvent();
    CHECK(waitForCondition([&] { return st.setupDiCalls.load() >= 1; }, 100));
    auto probeMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
    CHECK(probeMs < 100);

    // Manual Refresh (reconnectUsb) -> triggers ADB kill/restart immediately
    engine.reconnectUsb();
    CHECK(waitForCondition([&] { return st.adbKillCommands.load() >= 1; }, 300));

    auto tStop = Clock::now();
    engine.stop();
    auto stopMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - tStop).count();
    CHECK(stopMs < 500);
    std::cout << "[PASS] test_usb_power_event_and_refresh_triggers_adb_watchdog"
              << " (probe=" << probeMs << "ms, stop=" << stopMs << "ms)\n";
}

} // namespace

int main() {
    test_no_fixed_short_sleep_polling_in_source();
    test_idle_zero_wakeups_and_zero_setupdi();
    test_mode_switching_wakes_within_100ms_and_disconnects_cleanly();
    test_wifi_discovery_timeout_and_30s_adapter_cache();
    test_wifi_uplink_infinite_wait_and_6_5s_timeout_only_when_connected();
    test_usb_power_event_and_refresh_triggers_adb_watchdog();
    std::cout << "ALL TESTS PASSED!\n";
    return 0;
}
