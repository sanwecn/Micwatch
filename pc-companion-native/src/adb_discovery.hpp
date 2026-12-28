#pragma once

#include <algorithm>
#include <cwctype>
#include <iterator>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <shlobj.h>
#include <softpub.h>
#include <wintrust.h>
#endif

namespace nomi {

struct AdbDiscoveryContext {
    std::wstring configuredAdbPath;
    std::wstring localAppData;
    std::vector<std::wstring> wingetPlatformToolDirs; // e.g. %LOCALAPPDATA%\Microsoft\WinGet\Packages\Google.PlatformTools*\platform-tools
    std::wstring pathEnv;
    std::wstring currentDir;
    std::wstring exeDir;
    std::wstring programFiles;
    std::wstring programFilesX86;
    std::wstring tempDir;
    std::wstring tmpDir;
};

struct AdbCandidate {
    std::wstring path;
    bool explicitlyConfigured = false;
};

namespace detail {

inline std::wstring toLowerWide(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return s;
}

inline std::wstring trimWhitespaceAndQuotes(const std::wstring& raw) {
    size_t start = 0;
    size_t end = raw.size();
    while (start < end && (std::iswspace(raw[start]) || raw[start] == L'"')) ++start;
    while (end > start && (std::iswspace(raw[end - 1]) || raw[end - 1] == L'"')) --end;
    return raw.substr(start, end - start);
}

inline bool isAsciiAlpha(wchar_t ch) {
    return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z');
}

// Normalizes a Windows absolute drive-rooted path (e.g., C:\foo\bar).
// Returns empty string if the path is relative, UNC (\\server\share), device-prefixed,
// or contains "." or ".." path traversal segments.
inline std::wstring normalizeWinAbsPath(const std::wstring& raw) {
    std::wstring s = trimWhitespaceAndQuotes(raw);
    if (s.size() < 3) return L"";

    // Reject UNC paths (\\server\share) and device paths (\\?\ or \\.\)
    if ((s[0] == L'\\' || s[0] == L'/') && (s[1] == L'\\' || s[1] == L'/')) {
        return L"";
    }

    // Require drive-letter absolute path: X:\...
    if (!isAsciiAlpha(s[0]) || s[1] != L':' || (s[2] != L'\\' && s[2] != L'/')) {
        return L"";
    }

    // Convert '/' to '\' and collapse duplicate backslashes
    std::wstring out;
    out.reserve(s.size());
    out.push_back(static_cast<wchar_t>(std::towupper(s[0])));
    out.push_back(L':');
    out.push_back(L'\\');

    size_t i = 3;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == L'\\' || s[i] == L'/')) ++i;
        if (i >= s.size()) break;
        size_t segStart = i;
        while (i < s.size() && s[i] != L'\\' && s[i] != L'/') ++i;
        std::wstring seg = s.substr(segStart, i - segStart);
        // Reject relative traversal segments
        if (seg == L"." || seg == L"..") {
            return L"";
        }
        if (out.size() > 3) out.push_back(L'\\');
        out.append(seg);
    }

    return out;
}

inline std::wstring parentDirOf(const std::wstring& normPath) {
    if (normPath.size() <= 3) return L"";
    size_t pos = normPath.find_last_of(L'\\');
    if (pos == std::wstring::npos) return L"";
    if (pos == 2) return normPath.substr(0, 3); // Drive root X:\ (still rejected as untrusted)
    return normPath.substr(0, pos);
}

inline std::wstring filenameOf(const std::wstring& normPath) {
    size_t pos = normPath.find_last_of(L'\\');
    if (pos == std::wstring::npos) return normPath;
    return normPath.substr(pos + 1);
}

inline bool isExpectedAdbFilename(const std::wstring& normPath) {
    return toLowerWide(filenameOf(normPath)) == L"adb.exe";
}

inline bool isDriveRoot(const std::wstring& normDir) {
    return normDir.size() == 3 && isAsciiAlpha(normDir[0]) && normDir[1] == L':' && normDir[2] == L'\\';
}

inline bool pathsEqualInsensitive(const std::wstring& a, const std::wstring& b) {
    return !a.empty() && !b.empty() && toLowerWide(a) == toLowerWide(b);
}

inline bool isPathEqualOrUnderDir(const std::wstring& normPath, const std::wstring& normDir) {
    if (normPath.empty() || normDir.empty()) return false;
    std::wstring lp = toLowerWide(normPath);
    std::wstring ld = toLowerWide(normDir);
    if (ld.size() > 3 && ld.back() == L'\\') ld.pop_back();
    if (lp == ld) return true;
    if (lp.size() <= ld.size()) return false;
    if (lp.compare(0, ld.size(), ld) != 0) return false;
    if (ld.back() == L'\\') return true;
    return lp[ld.size()] == L'\\';
}

inline bool isWinGetPlatformToolsDir(const std::wstring& normDir, const std::wstring& normLocalAppData) {
    if (normDir.empty() || normLocalAppData.empty()) return false;
    std::wstring prefix = toLowerWide(normLocalAppData) + L"\\microsoft\\winget\\packages\\google.platformtools";
    std::wstring lowerDir = toLowerWide(normDir);
    if (lowerDir.size() <= prefix.size()) return false;
    if (lowerDir.compare(0, prefix.size(), prefix) != 0) return false;
    std::wstring rest = lowerDir.substr(prefix.size());
    size_t slash = rest.find(L'\\');
    if (slash == std::wstring::npos) return false;
    return rest.substr(slash) == L"\\platform-tools";
}

inline bool isUntrustedAutomaticDir(const std::wstring& normDir, const AdbDiscoveryContext& ctx) {
    if (normDir.empty() || isDriveRoot(normDir)) return true;

    std::wstring lowerDir = toLowerWide(normDir);

    // Explicitly block C:\platform-tools and drive-root \platform-tools, \temp, \tmp, and Public user profile
    if (lowerDir.size() >= 3 && lowerDir[1] == L':' && lowerDir[2] == L'\\') {
        std::wstring withoutDrive = lowerDir.substr(2);
        if (withoutDrive == L"\\platform-tools"
            || withoutDrive.rfind(L"\\platform-tools\\", 0) == 0
            || withoutDrive == L"\\temp"
            || withoutDrive.rfind(L"\\temp\\", 0) == 0
            || withoutDrive == L"\\tmp"
            || withoutDrive.rfind(L"\\tmp\\", 0) == 0
            || withoutDrive == L"\\users\\public"
            || withoutDrive.rfind(L"\\users\\public\\", 0) == 0) {
            return true;
        }
    }

    auto normCwd = normalizeWinAbsPath(ctx.currentDir);
    if (!normCwd.empty() && pathsEqualInsensitive(normDir, normCwd)) return true;

    auto normExe = normalizeWinAbsPath(ctx.exeDir);
    if (!normExe.empty() && pathsEqualInsensitive(normDir, normExe)) return true;

    auto normTemp = normalizeWinAbsPath(ctx.tempDir);
    if (!normTemp.empty() && isPathEqualOrUnderDir(normDir, normTemp)) return true;

    auto normTmp = normalizeWinAbsPath(ctx.tmpDir);
    if (!normTmp.empty() && isPathEqualOrUnderDir(normDir, normTmp)) return true;

    return false;
}

} // namespace detail

inline bool isValidConfiguredAdbPath(const std::wstring& rawPath) {
    std::wstring norm = detail::normalizeWinAbsPath(rawPath);
    if (norm.empty()) return false;
    if (!detail::isExpectedAdbFilename(norm)) return false;
    std::wstring parent = detail::parentDirOf(norm);
    if (parent.empty() || detail::isDriveRoot(parent)) return false;
    return true;
}

inline bool isTrustedAutomaticAdbPath(const std::wstring& rawPath, const AdbDiscoveryContext& ctx) {
    std::wstring norm = detail::normalizeWinAbsPath(rawPath);
    if (norm.empty()) return false;
    if (!detail::isExpectedAdbFilename(norm)) return false;

    std::wstring parent = detail::parentDirOf(norm);
    if (detail::isUntrustedAutomaticDir(parent, ctx)) return false;

    std::wstring normLad = detail::normalizeWinAbsPath(ctx.localAppData);
    if (!normLad.empty()) {
        std::wstring sdkDir = normLad + L"\\Android\\Sdk\\platform-tools";
        if (detail::pathsEqualInsensitive(parent, sdkDir)) {
            return true;
        }
        if (detail::isWinGetPlatformToolsDir(parent, normLad)) {
            return true;
        }
    }

    std::wstring normPf = detail::normalizeWinAbsPath(ctx.programFiles);
    if (!normPf.empty() && detail::isPathEqualOrUnderDir(parent, normPf)) {
        return true;
    }

    std::wstring normPf86 = detail::normalizeWinAbsPath(ctx.programFilesX86);
    if (!normPf86.empty() && detail::isPathEqualOrUnderDir(parent, normPf86)) {
        return true;
    }

    return false;
}

inline std::vector<AdbCandidate> collectAdbCandidates(const AdbDiscoveryContext& ctx) {
    std::vector<AdbCandidate> result;
    std::vector<std::wstring> seenLower;

    auto addCandidate = [&](const std::wstring& rawPath, bool configured) {
        std::wstring norm = detail::normalizeWinAbsPath(rawPath);
        if (norm.empty()) return;
        if (configured) {
            if (!isValidConfiguredAdbPath(norm)) return;
        } else {
            if (!isTrustedAutomaticAdbPath(norm, ctx)) return;
        }
        std::wstring key = detail::toLowerWide(norm);
        if (std::find(seenLower.begin(), seenLower.end(), key) != seenLower.end()) return;
        seenLower.push_back(key);
        result.push_back(AdbCandidate{norm, configured});
    };

    // 1. Explicit user-configured ADB path (stored in %APPDATA%\NomiWatchMic\adb_path.txt)
    if (!ctx.configuredAdbPath.empty()) {
        addCandidate(ctx.configuredAdbPath, true);
    }

    // 2. Trusted user-profile SDK locations under %LOCALAPPDATA%
    std::wstring normLad = detail::normalizeWinAbsPath(ctx.localAppData);
    if (!normLad.empty()) {
        addCandidate(normLad + L"\\Android\\Sdk\\platform-tools\\adb.exe", false);
        for (const auto& wgDir : ctx.wingetPlatformToolDirs) {
            std::wstring normWg = detail::normalizeWinAbsPath(wgDir);
            if (!normWg.empty()) {
                addCandidate(normWg + L"\\adb.exe", false);
            }
        }
    }

    // 3. Explicit PATH traversal skipping empty, relative, CWD, app dir, and untrusted roots
    if (!ctx.pathEnv.empty()) {
        size_t pos = 0;
        while (pos <= ctx.pathEnv.size()) {
            size_t sep = ctx.pathEnv.find(L';', pos);
            std::wstring entry = (sep == std::wstring::npos)
                ? ctx.pathEnv.substr(pos)
                : ctx.pathEnv.substr(pos, sep - pos);
            pos = (sep == std::wstring::npos) ? (ctx.pathEnv.size() + 1) : (sep + 1);

            std::wstring normDir = detail::normalizeWinAbsPath(entry);
            if (normDir.empty()) continue;
            if (detail::isUntrustedAutomaticDir(normDir, ctx)) continue;
            addCandidate(normDir + L"\\adb.exe", false);
        }
    }

    return result;
}

#ifdef _WIN32

inline std::wstring getEnvVarWide(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return L"";
    std::wstring val(needed, L'\0');
    DWORD written = GetEnvironmentVariableW(name, val.data(), needed);
    if (written == 0 || written >= needed) return L"";
    val.resize(written);
    return val;
}

inline std::wstring loadConfiguredAdbPath() {
    wchar_t appData[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
        return L"";
    }
    std::wstring cfgFile = std::wstring(appData) + L"\\NomiWatchMic\\adb_path.txt";
    HANDLE h = CreateFileW(cfgFile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";

    char buf[2048]{};
    DWORD rd = 0;
    BOOL ok = ReadFile(h, buf, sizeof(buf) - 1, &rd, nullptr);
    CloseHandle(h);
    if (!ok || rd == 0) return L"";

    std::string utf8(buf, rd);
    // Strip UTF-8 BOM if present
    if (utf8.size() >= 3
        && static_cast<unsigned char>(utf8[0]) == 0xEF
        && static_cast<unsigned char>(utf8[1]) == 0xBB
        && static_cast<unsigned char>(utf8[2]) == 0xBF) {
        utf8.erase(0, 3);
    }
    // Use first non-empty line
    size_t nl = utf8.find_first_of("\r\n");
    if (nl != std::string::npos) utf8.resize(nl);

    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    if (wlen <= 0) return L"";
    std::wstring wide(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), wide.data(), wlen);
    return detail::trimWhitespaceAndQuotes(wide);
}

inline AdbDiscoveryContext buildWindowsAdbDiscoveryContext() {
    AdbDiscoveryContext ctx;
    ctx.configuredAdbPath = loadConfiguredAdbPath();

    wchar_t localAppData[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localAppData))) {
        ctx.localAppData = localAppData;
        WIN32_FIND_DATAW fd{};
        std::wstring wingetGlob = ctx.localAppData + L"\\Microsoft\\WinGet\\Packages\\Google.PlatformTools*";
        HANDLE hFind = FindFirstFileW(wingetGlob.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                    && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                    ctx.wingetPlatformToolDirs.push_back(
                        ctx.localAppData + L"\\Microsoft\\WinGet\\Packages\\" + fd.cFileName + L"\\platform-tools");
                }
            } while (FindNextFileW(hFind, &fd));
            FindClose(hFind);
        }
    }

    ctx.pathEnv = getEnvVarWide(L"PATH");
    ctx.programFiles = getEnvVarWide(L"ProgramFiles");
    ctx.programFilesX86 = getEnvVarWide(L"ProgramFiles(x86)");
    ctx.tempDir = getEnvVarWide(L"TEMP");
    ctx.tmpDir = getEnvVarWide(L"TMP");

    DWORD cwdLen = GetCurrentDirectoryW(0, nullptr);
    if (cwdLen > 1) {
        ctx.currentDir.resize(cwdLen - 1);
        GetCurrentDirectoryW(cwdLen, ctx.currentDir.data());
    }

    wchar_t exePath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
        std::wstring ep(exePath);
        size_t slash = ep.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            ctx.exeDir = ep.substr(0, slash);
        }
    }

    return ctx;
}

inline std::wstring canonicalizeExistingAdbFile(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        return L"";
    }

    HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";

    wchar_t buf[32768]{};
    DWORD len = GetFinalPathNameByHandleW(h, buf, static_cast<DWORD>(std::size(buf) - 1), FILE_NAME_NORMALIZED);
    CloseHandle(h);
    if (len == 0 || len >= std::size(buf)) return L"";

    std::wstring finalPath(buf, len);
    // Strip extended-length prefix \\?\ (reject \\?\UNC\)
    if (finalPath.rfind(L"\\\\?\\UNC\\", 0) == 0) {
        return L"";
    }
    if (finalPath.rfind(L"\\\\?\\", 0) == 0) {
        finalPath.erase(0, 4);
    }
    return detail::normalizeWinAbsPath(finalPath);
}

inline bool isSidNonOwnerStandardGroup(PSID sid) {
    static const WELL_KNOWN_SID_TYPE kBroadSids[] = {
        WinWorldSid,              // Everyone
        WinAuthenticatedUserSid,  // Authenticated Users
        WinBuiltinUsersSid,       // BUILTIN\Users
        WinInteractiveSid,        // INTERACTIVE
    };
    for (WELL_KNOWN_SID_TYPE sidType : kBroadSids) {
        BYTE buf[SECURITY_MAX_SID_SIZE]{};
        DWORD sz = sizeof(buf);
        if (CreateWellKnownSid(sidType, nullptr, buf, &sz)) {
            if (EqualSid(sid, buf)) return true;
        }
    }
    return false;
}

// Rejects files or directories whose DACL grants write/modify/delete permissions
// to broad non-owner standard user groups (Everyone, Users, Authenticated Users, Interactive).
inline bool isPathAclSafe(const std::wstring& path) {
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    DWORD rc = GetNamedSecurityInfoW(
        path.c_str(),
        SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION,
        nullptr,
        nullptr,
        &dacl,
        nullptr,
        &sd);
    if (rc != ERROR_SUCCESS || sd == nullptr) {
        return false;
    }

    // A NULL DACL grants Everyone full access
    if (dacl == nullptr) {
        LocalFree(sd);
        return false;
    }

    constexpr ACCESS_MASK kWriteMask =
        FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES
        | WRITE_DAC | WRITE_OWNER | DELETE | GENERIC_WRITE | GENERIC_ALL;

    ACL_SIZE_INFORMATION aclInfo{};
    bool safe = false;
    if (GetAclInformation(dacl, &aclInfo, sizeof(aclInfo), AclSizeInformation)) {
        safe = true;
        for (DWORD i = 0; i < aclInfo.AceCount; ++i) {
            LPVOID aceRaw = nullptr;
            if (!GetAce(dacl, i, &aceRaw) || !aceRaw) continue;
            auto* hdr = static_cast<PACE_HEADER>(aceRaw);
            if (hdr->AceType == ACCESS_ALLOWED_ACE_TYPE) {
                auto* ace = static_cast<PACCESS_ALLOWED_ACE>(aceRaw);
                PSID sid = reinterpret_cast<PSID>(&ace->SidStart);
                if ((ace->Mask & kWriteMask) != 0 && isSidNonOwnerStandardGroup(sid)) {
                    safe = false;
                    break;
                }
            }
        }
    }

    LocalFree(sd);
    return safe;
}

enum class AdbSignatureStatus {
    Valid,
    Unsigned,
    Invalid
};

inline AdbSignatureStatus verifyAdbAuthenticodeSignature(const std::wstring& canonicalPath) {
    HMODULE hWinTrust = LoadLibraryExW(L"wintrust.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!hWinTrust) {
        return AdbSignatureStatus::Unsigned;
    }

    using FnWinVerifyTrust = LONG(WINAPI*)(HWND, GUID*, LPVOID);
    auto pWinVerifyTrust = reinterpret_cast<FnWinVerifyTrust>(GetProcAddress(hWinTrust, "WinVerifyTrust"));
    if (!pWinVerifyTrust) {
        FreeLibrary(hWinTrust);
        return AdbSignatureStatus::Unsigned;
    }

    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = canonicalPath.c_str();

    WINTRUST_DATA wtData{};
    wtData.cbStruct = sizeof(wtData);
    wtData.dwUIChoice = WTD_UI_NONE;
    wtData.fdwRevocationChecks = WTD_REVOKE_NONE;
    wtData.dwUnionChoice = WTD_CHOICE_FILE;
    wtData.pFile = &fileInfo;
    wtData.dwStateAction = WTD_STATEACTION_VERIFY;
    wtData.dwProvFlags = WTD_SAFER_FLAG | WTD_CACHE_ONLY_URL_RETRIEVAL;

    GUID actionId = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG status = pWinVerifyTrust(INVALID_HANDLE_VALUE, &actionId, &wtData);

    // Clean up state data
    wtData.dwStateAction = WTD_STATEACTION_CLOSE;
    pWinVerifyTrust(INVALID_HANDLE_VALUE, &actionId, &wtData);
    FreeLibrary(hWinTrust);

    if (status == ERROR_SUCCESS) {
        return AdbSignatureStatus::Valid;
    }
    if (status == TRUST_E_NOSIGNATURE) {
        DWORD lastErr = GetLastError();
        if (lastErr == static_cast<DWORD>(TRUST_E_NOSIGNATURE)
            || lastErr == static_cast<DWORD>(TRUST_E_SUBJECT_FORM_UNKNOWN)
            || lastErr == static_cast<DWORD>(TRUST_E_PROVIDER_UNKNOWN)) {
            return AdbSignatureStatus::Unsigned;
        }
    }
    return AdbSignatureStatus::Invalid;
}

inline bool verifyAdbBinaryTrust(const std::wstring& canonicalPath) {
    if (canonicalPath.empty()) return false;
    std::wstring parentDir = detail::parentDirOf(canonicalPath);
    if (parentDir.empty() || detail::isDriveRoot(parentDir)) return false;

    // 1. Reject binaries with invalid/tampered/untrusted Authenticode signatures
    AdbSignatureStatus sig = verifyAdbAuthenticodeSignature(canonicalPath);
    if (sig == AdbSignatureStatus::Invalid) {
        return false;
    }

    // 2. Always verify both binary and parent directory ACLs so companion DLLs cannot be hijacked
    //    and unsigned official platform-tools binaries are only launched from owner/admin-protected dirs.
    if (!isPathAclSafe(canonicalPath) || !isPathAclSafe(parentDir)) {
        return false;
    }

    return true;
}

#endif // _WIN32

} // namespace nomi
