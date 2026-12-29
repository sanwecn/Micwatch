#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace nomi {

namespace detail {

inline bool isPathWhitespace(wchar_t ch) {
    return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
}

inline bool isAsciiAlpha(wchar_t ch) {
    return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z');
}

inline wchar_t toLowerAscii(wchar_t ch) {
    if (ch >= L'A' && ch <= L'Z') return static_cast<wchar_t>(ch - L'A' + L'a');
    return ch;
}

inline std::wstring_view trimPathWhitespace(std::wstring_view sv) {
    while (!sv.empty() && isPathWhitespace(sv.front())) sv.remove_prefix(1);
    while (!sv.empty() && isPathWhitespace(sv.back())) sv.remove_suffix(1);
    return sv;
}

inline bool equalsIgnoreCaseAscii(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (toLowerAscii(a[i]) != toLowerAscii(b[i])) return false;
    }
    return true;
}

} // namespace detail

/**
 * Normalizes a single Windows PATH entry:
 * - Trims surrounding whitespace and matching double quotes.
 * - Rejects empty entries, entries with stray/embedded quotes, and UNC/device paths.
 * - Normalizes '/' to '\', collapses duplicate internal backslashes, and strips trailing backslashes.
 * Returns an empty string if the entry is malformed or rejected.
 */
inline std::wstring normalizePathEntry(std::wstring_view raw) {
    std::wstring_view sv = detail::trimPathWhitespace(raw);
    if (sv.empty()) return {};

    if (sv.size() >= 2 && sv.front() == L'"' && sv.back() == L'"') {
        sv.remove_prefix(1);
        sv.remove_suffix(1);
        sv = detail::trimPathWhitespace(sv);
        if (sv.empty()) return {};
    }

    if (sv.find(L'"') != std::wstring_view::npos) return {};

    // Reject UNC and Win32 device/extended paths (e.g. \\server\share, \\?\..., \\.\..., //server/share)
    if (sv.size() >= 2 && (sv[0] == L'\\' || sv[0] == L'/') && (sv[1] == L'\\' || sv[1] == L'/')) {
        return {};
    }

    std::wstring out;
    out.reserve(sv.size());
    bool prevSlash = false;
    for (wchar_t ch : sv) {
        if (ch == L'/' || ch == L'\\') {
            if (!prevSlash) {
                out.push_back(L'\\');
                prevSlash = true;
            }
        } else {
            out.push_back(ch);
            prevSlash = false;
        }
    }

    // Strip trailing backslashes while preserving drive root "X:\"
    while (out.size() > 3 && out.back() == L'\\') {
        out.pop_back();
    }
    return out;
}

/**
 * Returns true if a Windows PATH directory entry is safe to search for adb.exe:
 * - Must be an absolute drive-qualified path (e.g. C:\Users\...\platform-tools).
 * - Rejects empty entries, relative paths (., .., .\foo, C:foo, \foo), UNC/device paths,
 *   any '.' or '..' traversal segment, drive roots (C:\), and single-level root-drive
 *   directories (e.g. C:\platform-tools) that any authenticated local user can create on Windows.
 */
inline bool isTrustedAdbPathDirectory(std::wstring_view rawEntry) {
    std::wstring norm = normalizePathEntry(rawEntry);
    if (norm.size() < 4) return false;

    if (!detail::isAsciiAlpha(norm[0]) || norm[1] != L':' || norm[2] != L'\\') {
        return false;
    }

    size_t segmentCount = 0;
    size_t pos = 3;
    while (pos < norm.size()) {
        size_t next = norm.find(L'\\', pos);
        std::wstring_view seg = (next == std::wstring::npos) ? std::wstring_view(norm).substr(pos)
                                                             : std::wstring_view(norm).substr(pos, next - pos);
        if (seg.empty() || seg == L"." || seg == L"..") {
            return false;
        }
        ++segmentCount;
        if (next == std::wstring::npos) break;
        pos = next + 1;
    }

    // Require at least two directory levels below the drive root (rejects C:\ and C:\platform-tools).
    return segmentCount >= 2;
}

/**
 * Splits a semicolon-delimited Windows PATH environment variable into normalized,
 * deduplicated (case-insensitive, order-preserving) trusted directories suitable for ADB lookup.
 */
inline std::vector<std::wstring> extractTrustedPathDirectories(std::wstring_view pathEnv) {
    std::vector<std::wstring> result;
    size_t pos = 0;
    while (pos <= pathEnv.size()) {
        size_t sep = pathEnv.find(L';', pos);
        std::wstring_view raw = (sep == std::wstring_view::npos) ? pathEnv.substr(pos) : pathEnv.substr(pos, sep - pos);

        std::wstring norm = normalizePathEntry(raw);
        if (!norm.empty() && isTrustedAdbPathDirectory(norm)) {
            const bool duplicate = std::any_of(result.begin(), result.end(), [&norm](const std::wstring& existing) {
                return detail::equalsIgnoreCaseAscii(existing, norm);
            });
            if (!duplicate) {
                result.push_back(std::move(norm));
            }
        }

        if (sep == std::wstring_view::npos) break;
        pos = sep + 1;
    }
    return result;
}

} // namespace nomi
