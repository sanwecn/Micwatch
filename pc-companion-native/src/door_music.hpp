#pragma once

#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <string>

namespace nomi {

inline constexpr wchar_t kDoorMusicFilter[] = L"*.mp3;*.m4a;*.aac;*.wav;*.ogg;*.flac";

inline bool validDoorMusicFile(const std::wstring& path, uint64_t bytes) {
    if (!bytes || bytes > 20u * 1024u * 1024u || path.find(L'"') != std::wstring::npos) return false;
    const auto dot = path.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = path.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return ext == L".mp3" || ext == L".m4a" || ext == L".aac" || ext == L".wav" || ext == L".ogg" || ext == L".flac";
}

// Only fixed paths reach the device shell. Keep the previous sound until the push succeeds.
template <typename RunAdb> bool updateDoorMusic(const std::wstring& path, uint64_t bytes, RunAdb run) {
    const std::wstring dir = L"/sdcard/Android/data/com.nomi.watchmic/files";
    const std::wstring sound = dir + L"/door-alert.audio";
    const std::wstring part = sound + L".part";
    if (path.empty()) return run(L"shell rm -f " + sound + L" " + part);
    if (!validDoorMusicFile(path, bytes) || !run(L"shell mkdir -p " + dir)) return false;
    if (run(L"push \"" + path + L"\" " + part) && run(L"shell test $(stat -c %s " + part + L") = " +
                                                      std::to_wstring(bytes) + L" && mv -f " + part + L" " + sound))
        return true;
    run(L"shell rm -f " + part);
    return false;
}

} // namespace nomi
