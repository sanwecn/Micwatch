#include "../src/door_music.hpp"

#include <cassert>
#include <iostream>
#include <vector>

int main() {
    using namespace nomi;
    constexpr uint64_t maxBytes = 20u * 1024u * 1024u;
    const std::wstring music = L"C:\\Music\\开门 & bell.MP3";
    assert(validDoorMusicFile(music, maxBytes));
    assert(!validDoorMusicFile(music, maxBytes + 1));
    assert(!validDoorMusicFile(music, 0));
    assert(!validDoorMusicFile(L"bad.mp3.exe", 1));
    assert(!validDoorMusicFile(L"bad\".wav", 1));
    for (auto path : {L"a.m4a", L"a.AAC", L"a.wav", L"a.ogg", L"a.flac"}) assert(validDoorMusicFile(path, 42));

    std::vector<std::wstring> steps;
    size_t failAt = 0;
    auto run = [&](const std::wstring& command) {
        steps.push_back(command);
        return steps.size() != failAt;
    };
    assert(!updateDoorMusic(L"file.exe", 100, run));
    assert(steps.empty());
    assert(updateDoorMusic(music, 1234, run));
    assert(steps.size() == 3);
    const std::wstring dir = L"/sdcard/Android/data/com.nomi.watchmic/files";
    const std::wstring sound = dir + L"/door-alert.audio";
    const std::wstring part = sound + L".part";
    assert(steps[0] == L"shell mkdir -p " + dir);
    assert(steps[1] == L"push \"" + music + L"\" " + part);
    assert(steps[2].find(L"1234 && mv -f " + part + L" " + sound) != std::wstring::npos);
    assert(steps[2].find(music) == std::wstring::npos);
    for (failAt = 1; failAt <= 3; ++failAt) {
        steps.clear();
        assert(!updateDoorMusic(music, 1234, run));
        if (failAt == 1) {
            assert(steps.size() == 1);
        } else {
            assert(steps.size() == failAt + 1);
            assert(steps.back() == L"shell rm -f " + part);
        }
    }
    steps.clear();
    assert(updateDoorMusic(L"", 0, run));
    assert(steps.size() == 1 && steps[0] == L"shell rm -f " + sound + L" " + part);

    // Probe output parsing
    assert(parseDoorMusicProbeOutput("CUSTOM\r\n") == DoorMusicPresence::Custom);
    assert(parseDoorMusicProbeOutput("DEFAULT\n") == DoorMusicPresence::Default);
    assert(parseDoorMusicProbeOutput("") == DoorMusicPresence::Unknown);
    assert(parseDoorMusicProbeOutput("error: closed") == DoorMusicPresence::Unknown);
    assert(std::string(kDoorMusicProbeAdbShellCmd).find(kDoorMusicDevicePath) != std::string::npos);

    // Display name extraction & truncation
    assert(extractDoorMusicDisplayName(L"C:\\Music\\bell.mp3") == L"bell.mp3");
    assert(extractDoorMusicDisplayName(L"/tmp/alert.wav") == L"alert.wav");
    assert(extractDoorMusicDisplayName(L"short.ogg") == L"short.ogg");
    assert(extractDoorMusicDisplayName(L"C:\\a\\012345678901234567890123456789012345.mp3", 12).size() == 12);
    assert(extractDoorMusicDisplayName(L"C:\\a\\012345678901234567890123456789012345.mp3", 12).back() == L'\u2026');

    // Watch Lab tray gating: disconnected, Wi-Fi/BT only, single USB watch, multi-USB watch, busy
    UsbDeviceInfo watch1;
    watch1.serial = "WATCH1";
    watch1.isWatch = true;
    UsbDeviceInfo watch2;
    watch2.serial = "WATCH2";
    watch2.isWatch = true;
    UsbDeviceInfo phone;
    phone.serial = "PHONE1";
    phone.isWatch = false;

    const auto disconnectedGate = computeWatchLabTrayGate({}, "", false, false);
    assert(!disconnectedGate.hasUsbTarget);
    assert(!disconnectedGate.canUploadOrReset);
    assert(!disconnectedGate.canDryRun);
    assert(!disconnectedGate.canTestAlert);

    // Wireless connected (no USB watch): dry run & test alert enabled, upload/reset disabled
    const auto wirelessOnlyGate = computeWatchLabTrayGate({phone}, "", true, false);
    assert(!wirelessOnlyGate.hasUsbTarget);
    assert(!wirelessOnlyGate.hasMultipleUsbWatches);
    assert(!wirelessOnlyGate.canUploadOrReset);
    assert(wirelessOnlyGate.canDryRun);
    assert(wirelessOnlyGate.canTestAlert);

    // Single USB watch online + idle: upload/reset enabled
    const auto singleUsbGate = computeWatchLabTrayGate({watch1, phone}, "", true, false);
    assert(singleUsbGate.hasUsbTarget);
    assert(singleUsbGate.usbTargetSerial == "WATCH1");
    assert(singleUsbGate.canUploadOrReset);
    assert(singleUsbGate.canDryRun);
    assert(singleUsbGate.canTestAlert);

    // Busy upload/reset disables upload/reset even when USB watch is online
    const auto busyUsbGate = computeWatchLabTrayGate({watch1}, "", true, true);
    assert(busyUsbGate.hasUsbTarget);
    assert(!busyUsbGate.canUploadOrReset);

    // Multiple USB watches with none selected: upload/reset disabled, hasMultipleUsbWatches = true
    const auto multiUnselectedGate = computeWatchLabTrayGate({watch1, watch2}, "", true, false);
    assert(!multiUnselectedGate.hasUsbTarget);
    assert(multiUnselectedGate.hasMultipleUsbWatches);
    assert(!multiUnselectedGate.canUploadOrReset);

    // Multiple USB watches with explicit selection: upload/reset enabled for selected serial
    const auto multiSelectedGate = computeWatchLabTrayGate({watch1, watch2}, "WATCH2", true, false);
    assert(multiSelectedGate.hasUsbTarget);
    assert(multiSelectedGate.usbTargetSerial == "WATCH2");
    assert(multiSelectedGate.canUploadOrReset);

    // Per-serial state store & menu status label formatting
    DoorMusicStateStore store;
    assert(store.lookup("WATCH1").presence == DoorMusicPresence::Unknown);
    assert(formatDoorMusicStatusMenuLabel(wirelessOnlyGate, DoorMusicOp::Idle, {}, ResolvedLanguage::English) ==
           tr(StrId::DoorMusicStatusUsbRequired, ResolvedLanguage::English));
    assert(formatDoorMusicStatusMenuLabel(multiUnselectedGate, DoorMusicOp::Idle, {}, ResolvedLanguage::Chinese) ==
           tr(StrId::DoorMusicStatusSelectUsbWatch, ResolvedLanguage::Chinese));
    assert(formatDoorMusicStatusMenuLabel(singleUsbGate, DoorMusicOp::Idle, store.lookup("WATCH1"),
                                          ResolvedLanguage::English) ==
           tr(StrId::DoorMusicStatusUnknown, ResolvedLanguage::English));

    store.recordProbeResult("WATCH1", DoorMusicPresence::Default);
    assert(store.lookup("WATCH1").presence == DoorMusicPresence::Default);
    assert(formatDoorMusicStatusMenuLabel(singleUsbGate, DoorMusicOp::Idle, store.lookup("WATCH1"),
                                          ResolvedLanguage::Chinese) ==
           tr(StrId::DoorMusicStatusDefault, ResolvedLanguage::Chinese));

    store.recordUploadSuccess("WATCH1", music);
    assert(store.lookup("WATCH1").presence == DoorMusicPresence::Custom);
    assert(store.lookup("WATCH1").customFileName == L"开门 & bell.MP3");
    // Re-probing CUSTOM must preserve the known filename
    store.recordProbeResult("WATCH1", DoorMusicPresence::Custom);
    assert(store.lookup("WATCH1").customFileName == L"开门 & bell.MP3");
    const std::wstring namedEn = formatDoorMusicStatusMenuLabel(singleUsbGate, DoorMusicOp::Idle,
                                                                store.lookup("WATCH1"), ResolvedLanguage::English);
    assert(namedEn.find(L"开门 & bell.MP3") != std::wstring::npos);
    assert(namedEn.find(L"%ls") == std::wstring::npos);

    // In-progress labels take precedence while uploading or restoring
    assert(formatDoorMusicStatusMenuLabel(busyUsbGate, DoorMusicOp::Uploading, store.lookup("WATCH1"),
                                          ResolvedLanguage::English) ==
           tr(StrId::DoorMusicStatusUploading, ResolvedLanguage::English));
    assert(formatDoorMusicStatusMenuLabel(busyUsbGate, DoorMusicOp::Restoring, store.lookup("WATCH1"),
                                          ResolvedLanguage::Chinese) ==
           tr(StrId::DoorMusicStatusRestoring, ResolvedLanguage::Chinese));

    store.recordResetSuccess("WATCH1");
    assert(store.lookup("WATCH1").presence == DoorMusicPresence::Default);
    assert(store.lookup("WATCH1").customFileName.empty());

    // Verify DoorMusicDevice copy explicitly requires USB and avoids misleading wireless phrasing
    const std::wstring deviceEn = tr(StrId::DoorMusicDevice, ResolvedLanguage::English);
    const std::wstring deviceZh = tr(StrId::DoorMusicDevice, ResolvedLanguage::Chinese);
    assert(deviceEn.find(L"USB") != std::wstring::npos);
    assert(deviceEn.find(L"select a connected watch") == std::wstring::npos);
    assert(deviceZh.find(L"USB") != std::wstring::npos);
    assert(deviceZh.find(L"或在客户端选中已连接的手表") == std::wstring::npos);

    std::cout << "door_music_test PASSED\n";
}
