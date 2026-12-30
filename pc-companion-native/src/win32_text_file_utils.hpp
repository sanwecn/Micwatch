#pragma once

#include <algorithm>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace nomi {

inline std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len), L'\0');
    int written = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    if (written <= 0) return L"";
    out.resize(static_cast<size_t>(written));
    return out;
}

inline std::string wideToUtf8(const std::wstring& s) {
    if (s.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(static_cast<size_t>(len), '\0');
    int written =
        WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len, nullptr, nullptr);
    if (written <= 0) return "";
    out.resize(static_cast<size_t>(written));
    return out;
}

inline std::wstring resolveCanonicalExistingFileWin32(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return L"";
    }
    DWORD reqLen = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (reqLen == 0) {
        return L"";
    }
    std::wstring full(reqLen, L'\0');
    DWORD written = GetFullPathNameW(path.c_str(), reqLen, full.data(), nullptr);
    if (written == 0 || written >= reqLen) {
        return L"";
    }
    full.resize(written);
    return full;
}

inline bool writeUtf8FileAtomic(const std::wstring& path, const std::string& utf8, int maxMoveAttempts = 1,
                                DWORD retryDelayMs = 10) {
    if (path.empty()) return false;

    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0) {
        CreateDirectoryW(path.substr(0, slash).c_str(), nullptr);
    }

    std::wstring tmpPath = path + L".tmp";
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    size_t total = 0;
    bool ok = true;
    while (total < utf8.size()) {
        DWORD wr = 0;
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(utf8.size() - total, 65536u));
        if (!WriteFile(h, utf8.data() + total, chunk, &wr, nullptr) || wr == 0) {
            ok = false;
            break;
        }
        total += static_cast<size_t>(wr);
    }
    CloseHandle(h);

    if (!ok) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }

    const int attempts = (maxMoveAttempts > 0) ? maxMoveAttempts : 1;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        if (MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            return true;
        }
        if (attempt + 1 >= attempts) {
            break;
        }
        DWORD err = GetLastError();
        if (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED) {
            break;
        }
        Sleep(retryDelayMs);
    }

    DeleteFileW(tmpPath.c_str());
    return false;
}

} // namespace nomi

#endif // _WIN32
