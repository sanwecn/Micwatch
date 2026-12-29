// Portable C++20 unit tests for config.hpp helpers.
// Build & run on Linux:
//   clang++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/config_helpers_test.cpp -o /tmp/config_helpers_test && /tmp/config_helpers_test
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/config_helpers_test.cpp -o /tmp/config_helpers_test && /tmp/config_helpers_test

#include "../src/config.hpp"

#include <cassert>
#include <cstdio>
#include <vector>

namespace {

void testContainsInsensitive() {
    assert(nomi::containsInsensitive(L"CABLE Input (VB-Audio Virtual Cable)", L"cable input"));
    assert(nomi::containsInsensitive(L"CABLE Input (VB-Audio Virtual Cable)", L"VB-AUDIO"));
    assert(nomi::containsInsensitive(L"Xiaomi Watch S3", L"xiaomi"));
    assert(nomi::containsInsensitive(L"Xiaomi Watch S3", L"WATCH"));
    assert(nomi::containsInsensitive(L"Mi Band", L"mi"));
    assert(nomi::containsInsensitive(L"anything", L""));
    assert(nomi::containsInsensitive(L"", L""));
    assert(!nomi::containsInsensitive(L"", L"a"));
    assert(!nomi::containsInsensitive(L"short", L"longer needle"));
    assert(!nomi::containsInsensitive(L"Speakers (Realtek)", L"cable input"));
    std::printf("[PASS] containsInsensitive\n");
}

void testMicGainToSliderPos() {
    assert(nomi::micGainToSliderPos(-1.0f) == nomi::kMicSliderMin);
    assert(nomi::micGainToSliderPos(0.0f) == nomi::kMicSliderMin);
    assert(nomi::micGainToSliderPos(0.49f) == nomi::kMicSliderMin);
    assert(nomi::micGainToSliderPos(0.5f) == 5);
    assert(nomi::micGainToSliderPos(1.0f) == 10);
    assert(nomi::micGainToSliderPos(1.24f) == 12);
    assert(nomi::micGainToSliderPos(1.26f) == 13);
    assert(nomi::micGainToSliderPos(4.0f) == nomi::kMicSliderMax);
    assert(nomi::micGainToSliderPos(5.5f) == nomi::kMicSliderMax);
    std::printf("[PASS] micGainToSliderPos\n");
}

void testSpeakerGainToSliderPos() {
    assert(nomi::speakerGainToSliderPos(-0.5f) == nomi::kSpkSliderMin);
    assert(nomi::speakerGainToSliderPos(0.0f) == nomi::kSpkSliderMin);
    assert(nomi::speakerGainToSliderPos(0.19f) == nomi::kSpkSliderMin);
    assert(nomi::speakerGainToSliderPos(0.2f) == 2);
    assert(nomi::speakerGainToSliderPos(1.0f) == 10);
    assert(nomi::speakerGainToSliderPos(1.44f) == 14);
    assert(nomi::speakerGainToSliderPos(1.46f) == 15);
    assert(nomi::speakerGainToSliderPos(2.0f) == nomi::kSpkSliderMax);
    assert(nomi::speakerGainToSliderPos(3.0f) == nomi::kSpkSliderMax);
    std::printf("[PASS] speakerGainToSliderPos\n");
}

void testResolveOutputSelection() {
    std::vector<nomi::AudioDeviceInfo> empty;
    assert(nomi::resolveOutputSelection(empty, L"id-1") == -1);

    std::vector<nomi::AudioDeviceInfo> devices = {
        {L"id-spk", L"Speakers (Realtek)", true},
        {L"id-vb", L"CABLE Input (VB-Audio Virtual Cable)", false},
        {L"id-hdmi", L"HDMI Audio", false},
    };
    // Exact preferred ID match
    assert(nomi::resolveOutputSelection(devices, L"id-hdmi") == 2);
    assert(nomi::resolveOutputSelection(devices, L"id-spk") == 0);
    // Missing preferred ID falls back to case-insensitive "cable input"
    assert(nomi::resolveOutputSelection(devices, L"id-missing") == 1);
    assert(nomi::resolveOutputSelection(devices, L"") == 1);

    // No VB-Cable present falls back to index 0
    std::vector<nomi::AudioDeviceInfo> noCable = {
        {L"id-spk", L"Speakers (Realtek)", true},
        {L"id-hdmi", L"HDMI Audio", false},
    };
    assert(nomi::resolveOutputSelection(noCable, L"") == 0);
    assert(nomi::resolveOutputSelection(noCable, L"id-missing") == 0);
    std::printf("[PASS] resolveOutputSelection\n");
}

void testResolveBluetoothSelection() {
    std::vector<nomi::BtDeviceInfo> empty;
    assert(nomi::resolveBluetoothSelection(empty, L"AA:BB:CC:DD:EE:FF") == -1);

    std::vector<nomi::BtDeviceInfo> devices = {
        {L"Desk Headphones", L"11:22:33:44:55:66", 0x112233445566ULL},
        {L"Xiaomi S3", L"AA:BB:CC:DD:EE:FF", 0xAABBCCDDEEFFULL},
        {L"Other Speaker", L"22:33:44:55:66:77", 0x223344556677ULL},
    };
    // Case-insensitive preferred MAC match
    assert(nomi::resolveBluetoothSelection(devices, L"22:33:44:55:66:77") == 2);
    assert(nomi::resolveBluetoothSelection(devices, L"aa:bb:cc:dd:ee:ff") == 1);
    // Missing preferred MAC falls back to watch / mi / xiaomi keyword
    assert(nomi::resolveBluetoothSelection(devices, L"FF:FF:FF:FF:FF:FF") == 1);
    assert(nomi::resolveBluetoothSelection(devices, L"") == 1);

    std::vector<nomi::BtDeviceInfo> watchMatch = {
        {L"Generic Audio", L"11:11:11:11:11:11", 0x111111111111ULL},
        {L"Galaxy WATCH 6", L"22:22:22:22:22:22", 0x222222222222ULL},
    };
    assert(nomi::resolveBluetoothSelection(watchMatch, L"") == 1);

    std::vector<nomi::BtDeviceInfo> miMatch = {
        {L"Generic Audio", L"11:11:11:11:11:11", 0x111111111111ULL},
        {L"MI Buds", L"22:22:22:22:22:22", 0x222222222222ULL},
    };
    assert(nomi::resolveBluetoothSelection(miMatch, L"") == 1);

    // No keyword match falls back to index 0
    std::vector<nomi::BtDeviceInfo> noMatch = {
        {L"Desk Headphones", L"11:22:33:44:55:66", 0x112233445566ULL},
        {L"Other Speaker", L"22:33:44:55:66:77", 0x223344556677ULL},
    };
    assert(nomi::resolveBluetoothSelection(noMatch, L"") == 0);
    std::printf("[PASS] resolveBluetoothSelection\n");
}

} // namespace

int main() {
    testContainsInsensitive();
    testMicGainToSliderPos();
    testSpeakerGainToSliderPos();
    testResolveOutputSelection();
    testResolveBluetoothSelection();
    std::printf("ALL CONFIG HELPER TESTS PASSED\n");
    return 0;
}
