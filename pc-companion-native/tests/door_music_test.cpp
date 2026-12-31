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
    std::cout << "door_music_test PASSED\n";
}
