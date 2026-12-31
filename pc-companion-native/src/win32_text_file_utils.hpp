#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace nomi {

inline std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
#ifdef _WIN32
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len), L'\0');
    int written = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    if (written <= 0) return L"";
    out.resize(static_cast<size_t>(written));
    return out;
#else
    std::wstring out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        if (c < 0x80u) {
            cp = c;
            ++i;
        } else if (c >= 0xC2u && c <= 0xDFu && i + 1 < s.size() &&
                   (static_cast<unsigned char>(s[i + 1]) & 0xC0u) == 0x80u) {
            cp = (static_cast<uint32_t>(c & 0x1Fu) << 6) |
                 static_cast<uint32_t>(static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
            i += 2;
        } else if ((c & 0xF0u) == 0xE0u && i + 2 < s.size() &&
                   (static_cast<unsigned char>(s[i + 1]) & 0xC0u) == 0x80u &&
                   (static_cast<unsigned char>(s[i + 2]) & 0xC0u) == 0x80u) {
            cp = (static_cast<uint32_t>(c & 0x0Fu) << 12) |
                 (static_cast<uint32_t>(static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6) |
                 static_cast<uint32_t>(static_cast<unsigned char>(s[i + 2]) & 0x3Fu);
            if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) {
                cp = L'?';
                ++i;
            } else {
                i += 3;
            }
        } else if ((c & 0xF8u) == 0xF0u && i + 3 < s.size() &&
                   (static_cast<unsigned char>(s[i + 1]) & 0xC0u) == 0x80u &&
                   (static_cast<unsigned char>(s[i + 2]) & 0xC0u) == 0x80u &&
                   (static_cast<unsigned char>(s[i + 3]) & 0xC0u) == 0x80u) {
            cp = (static_cast<uint32_t>(c & 0x07u) << 18) |
                 (static_cast<uint32_t>(static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 12) |
                 (static_cast<uint32_t>(static_cast<unsigned char>(s[i + 2]) & 0x3Fu) << 6) |
                 static_cast<uint32_t>(static_cast<unsigned char>(s[i + 3]) & 0x3Fu);
            if (cp < 0x10000u || cp > 0x10FFFFu) {
                cp = L'?';
                ++i;
            } else {
                i += 4;
            }
        } else {
            cp = L'?';
            ++i;
        }
        if (cp <= 0xFFFFu) {
            out.push_back(static_cast<wchar_t>(cp));
        } else if constexpr (sizeof(wchar_t) == 2) {
            cp -= 0x10000u;
            out.push_back(static_cast<wchar_t>(0xD800u + (cp >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00u + (cp & 0x3FFu)));
        } else {
            out.push_back(static_cast<wchar_t>(cp));
        }
    }
    return out;
#endif
}

inline std::string wideToUtf8(const std::wstring& s) {
    if (s.empty()) return "";
#ifdef _WIN32
    int len = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(static_cast<size_t>(len), '\0');
    int written =
        WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len, nullptr, nullptr);
    if (written <= 0) return "";
    out.resize(static_cast<size_t>(written));
    return out;
#else
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        uint32_t cp = static_cast<uint32_t>(s[i]);
        if constexpr (sizeof(wchar_t) == 2) {
            if (cp >= 0xD800u && cp <= 0xDBFFu && i + 1 < s.size()) {
                const uint32_t lo = static_cast<uint32_t>(s[i + 1]);
                if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                    cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                    ++i;
                }
            }
        }
        if ((cp >= 0xD800u && cp <= 0xDFFFu) || cp > 0x10FFFFu) {
            cp = '?';
        }
        if (cp < 0x80u) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800u) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0x10FFFFu) {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }
    return out;
#endif
}

#ifdef _WIN32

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

#endif // _WIN32

} // namespace nomi
