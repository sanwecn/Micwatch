#pragma once

#include "version.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace nomi {

inline constexpr int64_t kUpdateCheckThrottleSeconds = 24LL * 3600LL;
inline constexpr size_t kMaxUpdateResponseBytes = 256u * 1024u;

struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;
    bool hasPrerelease = false;
    bool valid = false;
};

namespace update_detail {

inline std::string trimAscii(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

inline std::string toLowerAscii(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        if (c >= 'A' && c <= 'Z') return static_cast<char>(c - 'A' + 'a');
        return static_cast<char>(c);
    });
    return out;
}

inline std::wstring asciiOrUtf8ToWideSimple(const std::string& s) {
    std::wstring out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c >= 0x20u && c <= 0x7Eu) {
            out.push_back(static_cast<wchar_t>(c));
        }
    }
    return out;
}

inline bool extractJsonStringField(const std::string& json, const std::string& key, std::string& outVal) {
    outVal.clear();
    const std::string needle = "\"" + key + "\"";
    size_t pos = 0;
    while (pos < json.size()) {
        size_t found = json.find(needle, pos);
        if (found == std::string::npos) return false;
        size_t i = found + needle.size();
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) {
            ++i;
        }
        if (i >= json.size() || json[i] != ':') {
            pos = found + needle.size();
            continue;
        }
        ++i;
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) {
            ++i;
        }
        if (i >= json.size() || json[i] != '"') {
            return false;
        }
        ++i;
        std::string result;
        while (i < json.size()) {
            char c = json[i++];
            if (c == '"') {
                outVal = std::move(result);
                return true;
            }
            if (c == '\\' && i < json.size()) {
                char esc = json[i++];
                switch (esc) {
                case '"':
                    result.push_back('"');
                    break;
                case '\\':
                    result.push_back('\\');
                    break;
                case '/':
                    result.push_back('/');
                    break;
                case 'n':
                    result.push_back('\n');
                    break;
                case 'r':
                    result.push_back('\r');
                    break;
                case 't':
                    result.push_back('\t');
                    break;
                case 'u':
                    if (i + 4 <= json.size()) {
                        i += 4;
                    }
                    break;
                default:
                    result.push_back(esc);
                    break;
                }
            } else {
                result.push_back(c);
            }
        }
        return false;
    }
    return false;
}

inline bool extractJsonBoolField(const std::string& json, const std::string& key, bool defaultVal) {
    const std::string needle = "\"" + key + "\"";
    size_t pos = 0;
    while (pos < json.size()) {
        size_t found = json.find(needle, pos);
        if (found == std::string::npos) return defaultVal;
        size_t i = found + needle.size();
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) {
            ++i;
        }
        if (i >= json.size() || json[i] != ':') {
            pos = found + needle.size();
            continue;
        }
        ++i;
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) {
            ++i;
        }
        if (json.compare(i, 4, "true") == 0) return true;
        if (json.compare(i, 5, "false") == 0) return false;
        return defaultVal;
    }
    return defaultVal;
}

} // namespace update_detail

inline SemVer parseSemVer(const std::string& raw) {
    SemVer out;
    std::string s = update_detail::trimAscii(raw);
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) {
        s.erase(s.begin());
    }
    if (s.empty()) return out;

    size_t buildPos = s.find('+');
    if (buildPos != std::string::npos) {
        s.resize(buildPos);
    }
    size_t prePos = s.find('-');
    if (prePos != std::string::npos) {
        out.hasPrerelease = true;
        s.resize(prePos);
    }

    int parts[3] = {0, 0, 0};
    int partIdx = 0;
    size_t pos = 0;
    while (pos <= s.size() && partIdx < 3) {
        size_t dot = s.find('.', pos);
        std::string tok = (dot == std::string::npos) ? s.substr(pos) : s.substr(pos, dot - pos);
        if (tok.empty() || tok.size() > 6) return out;
        int val = 0;
        for (unsigned char c : tok) {
            if (c < '0' || c > '9') return out;
            val = val * 10 + (c - '0');
        }
        parts[partIdx++] = val;
        if (dot == std::string::npos) {
            pos = s.size() + 1;
        } else {
            pos = dot + 1;
        }
    }
    if (partIdx < 2 || pos <= s.size()) {
        return out;
    }
    out.major = parts[0];
    out.minor = parts[1];
    out.patch = (partIdx >= 3) ? parts[2] : 0;
    out.valid = true;
    return out;
}

inline int compareSemVer(const SemVer& a, const SemVer& b) {
    if (a.major != b.major) return (a.major < b.major) ? -1 : 1;
    if (a.minor != b.minor) return (a.minor < b.minor) ? -1 : 1;
    if (a.patch != b.patch) return (a.patch < b.patch) ? -1 : 1;
    if (a.hasPrerelease != b.hasPrerelease) return a.hasPrerelease ? -1 : 1;
    return 0;
}

inline bool isVerifiedGitHubReleaseUrl(const std::string& url) {
    static constexpr char kPrefix[] = "https://github.com/";
    if (url.size() <= sizeof(kPrefix) - 1 || url.compare(0, sizeof(kPrefix) - 1, kPrefix) != 0) {
        return false;
    }
    return std::all_of(url.begin(), url.end(), [](unsigned char c) { return c > 0x20u && c <= 0x7Eu; });
}

inline std::string extractMinWatchVersionFromNotes(const std::string& body) {
    if (body.empty()) return "";
    static const char* const kPrefixes[] = {
        "min_watch_version", "min-watch-version", "minimum watch version", "min watch version", "minimum_watch_version",
    };

    size_t pos = 0;
    while (pos < body.size()) {
        size_t eol = body.find('\n', pos);
        size_t nextPos = (eol == std::string::npos) ? body.size() : (eol + 1);
        std::string line = body.substr(pos, (eol == std::string::npos ? body.size() : eol) - pos);
        pos = nextPos;

        std::string lower = update_detail::toLowerAscii(line);
        for (const char* prefix : kPrefixes) {
            size_t found = lower.find(prefix);
            if (found == std::string::npos) continue;
            size_t sep = found + std::char_traits<char>::length(prefix);
            while (sep < line.size() && (line[sep] == ' ' || line[sep] == '\t' || line[sep] == ':' ||
                                         line[sep] == '=' || line[sep] == '>' || line[sep] == '`')) {
                ++sep;
            }
            size_t tokEnd = sep;
            while (tokEnd < line.size()) {
                unsigned char c = static_cast<unsigned char>(line[tokEnd]);
                if ((c >= '0' && c <= '9') || c == '.' || c == 'v' || c == 'V' || c == '-') {
                    ++tokEnd;
                } else {
                    break;
                }
            }
            if (tokEnd > sep) {
                std::string candidate = line.substr(sep, tokEnd - sep);
                SemVer parsed = parseSemVer(candidate);
                if (parsed.valid) {
                    return std::to_string(parsed.major) + "." + std::to_string(parsed.minor) + "." +
                           std::to_string(parsed.patch);
                }
            }
        }
    }
    return "";
}

struct ReleaseCheckResult {
    bool success = false;
    bool manual = false;
    bool updateAvailable = false;
    int httpStatus = 0;
    std::wstring latestTag;
    std::wstring latestVersion;
    std::wstring releaseUrl;
    std::wstring minWatchVersion;
    std::wstring errorDetail;
};

inline ReleaseCheckResult parseGithubLatestReleaseJson(const std::string& json,
                                                       const std::string& currentVersion = NOMI_VERSION_STR) {
    ReleaseCheckResult res;
    if (json.empty()) {
        res.errorDetail = L"Empty response body";
        return res;
    }

    bool isDraft = update_detail::extractJsonBoolField(json, "draft", false);
    bool isPrerelease = update_detail::extractJsonBoolField(json, "prerelease", false);
    if (isDraft || isPrerelease) {
        res.success = true;
        res.updateAvailable = false;
        return res;
    }

    std::string tagName;
    if (!update_detail::extractJsonStringField(json, "tag_name", tagName) || tagName.empty()) {
        res.errorDetail = L"Missing tag_name";
        return res;
    }

    SemVer latestSem = parseSemVer(tagName);
    SemVer currentSem = parseSemVer(currentVersion);
    if (!latestSem.valid || !currentSem.valid) {
        res.errorDetail = L"Invalid semantic version";
        return res;
    }

    std::string htmlUrl;
    if (update_detail::extractJsonStringField(json, "html_url", htmlUrl) && isVerifiedGitHubReleaseUrl(htmlUrl)) {
        res.releaseUrl = update_detail::asciiOrUtf8ToWideSimple(htmlUrl);
    } else {
        res.releaseUrl = NOMI_RELEASES_URL;
    }

    std::string body;
    if (update_detail::extractJsonStringField(json, "body", body)) {
        std::string minWatch = extractMinWatchVersionFromNotes(body);
        if (!minWatch.empty()) {
            res.minWatchVersion = update_detail::asciiOrUtf8ToWideSimple(minWatch);
        }
    }

    res.success = true;
    res.latestTag = update_detail::asciiOrUtf8ToWideSimple(tagName);
    res.latestVersion = std::to_wstring(latestSem.major) + L"." + std::to_wstring(latestSem.minor) + L"." +
                        std::to_wstring(latestSem.patch);
    res.updateAvailable = (compareSemVer(latestSem, currentSem) > 0);
    return res;
}

inline bool shouldRunAutoUpdateCheck(bool checkUpdatesEnabled, int64_t lastCheckEpochSec, int64_t nowEpochSec,
                                     int64_t throttleSeconds = kUpdateCheckThrottleSeconds) {
    if (!checkUpdatesEnabled) return false;
    if (nowEpochSec <= 0) return false;
    if (lastCheckEpochSec <= 0) return true;
    if (nowEpochSec < lastCheckEpochSec) return true;
    return (nowEpochSec - lastCheckEpochSec) >= throttleSeconds;
}

inline int64_t currentUnixEpochSeconds() {
    using namespace std::chrono;
    return static_cast<int64_t>(duration_cast<seconds>(system_clock::now().time_since_epoch()).count());
}

#ifdef _WIN32

class UpdateChecker {
public:
    UpdateChecker() = default;
    ~UpdateChecker() { cancelAndJoin(); }

    UpdateChecker(const UpdateChecker&) = delete;
    UpdateChecker& operator=(const UpdateChecker&) = delete;

    bool isInFlight() const { return inFlight_.load(std::memory_order_acquire); }

    bool startCheckAsync(HWND targetHwnd, UINT resultMsg, bool manual, const std::wstring& host = NOMI_UPDATE_API_HOST,
                         const std::wstring& path = NOMI_UPDATE_API_PATH,
                         const std::string& currentVersion = NOMI_VERSION_STR) {
        if (!targetHwnd || resultMsg == 0) return false;
        bool expected = false;
        if (!inFlight_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
            return false;
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        cancelled_.store(false, std::memory_order_release);
        worker_ = std::thread([this, targetHwnd, resultMsg, manual, host, path, currentVersion]() {
            ReleaseCheckResult res = fetchLatestRelease(host, path, currentVersion);
            res.manual = manual;
            if (!cancelled_.load(std::memory_order_acquire)) {
                {
                    std::lock_guard<std::mutex> lk(resultMtx_);
                    latestResult_ = std::move(res);
                    hasResult_ = true;
                }
                PostMessageW(targetHwnd, resultMsg, 0, 0);
            }
            inFlight_.store(false, std::memory_order_release);
        });
        return true;
    }

    bool takeLatestResult(ReleaseCheckResult& out) {
        std::lock_guard<std::mutex> lk(resultMtx_);
        if (!hasResult_) return false;
        out = std::move(latestResult_);
        hasResult_ = false;
        return true;
    }

    void cancelAndJoin() {
        cancelled_.store(true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(handleMtx_);
            if (activeSession_) {
                WinHttpCloseHandle(activeSession_);
                activeSession_ = nullptr;
            }
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        inFlight_.store(false, std::memory_order_release);
    }

private:
    ReleaseCheckResult fetchLatestRelease(const std::wstring& host, const std::wstring& path,
                                          const std::string& currentVersion) {
        ReleaseCheckResult res;
        HINTERNET hSession = WinHttpOpen(L"Micwatch/" NOMI_VERSION_WSTR, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) {
            res.errorDetail = L"WinHttpOpen failed (" + std::to_wstring(GetLastError()) + L")";
            return res;
        }
        {
            std::lock_guard<std::mutex> lk(handleMtx_);
            if (cancelled_.load(std::memory_order_acquire)) {
                WinHttpCloseHandle(hSession);
                return res;
            }
            activeSession_ = hSession;
        }

        // Enforce short timeouts so offline or rate-limited environments never block
        WinHttpSetTimeouts(hSession, 3000, 3000, 3000, 4000);

        HINTERNET hConnect = nullptr;
        HINTERNET hRequest = nullptr;
        std::string body;

        do {
            hConnect = WinHttpConnect(hSession, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
            if (!hConnect) {
                res.errorDetail = L"WinHttpConnect failed (" + std::to_wstring(GetLastError()) + L")";
                break;
            }

            hRequest = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                          WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
            if (!hRequest) {
                res.errorDetail = L"WinHttpOpenRequest failed (" + std::to_wstring(GetLastError()) + L")";
                break;
            }

            static constexpr wchar_t kHeaders[] =
                L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
            if (!WinHttpSendRequest(hRequest, kHeaders, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
                res.errorDetail = L"WinHttpSendRequest failed (" + std::to_wstring(GetLastError()) + L")";
                break;
            }

            if (!WinHttpReceiveResponse(hRequest, nullptr)) {
                res.errorDetail = L"WinHttpReceiveResponse failed (" + std::to_wstring(GetLastError()) + L")";
                break;
            }

            DWORD statusCode = 0;
            DWORD statusSize = sizeof(statusCode);
            if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
                res.httpStatus = static_cast<int>(statusCode);
            }
            if (statusCode != 200) {
                res.errorDetail = L"HTTP status " + std::to_wstring(statusCode);
                break;
            }

            char chunk[4096];
            while (!cancelled_.load(std::memory_order_acquire) && body.size() < kMaxUpdateResponseBytes) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) {
                    break;
                }
                DWORD toRead = static_cast<DWORD>(std::min<size_t>(
                    {static_cast<size_t>(avail), sizeof(chunk), kMaxUpdateResponseBytes - body.size()}));
                DWORD readNow = 0;
                if (!WinHttpReadData(hRequest, chunk, toRead, &readNow) || readNow == 0) {
                    break;
                }
                body.append(chunk, readNow);
            }

            if (!cancelled_.load(std::memory_order_acquire)) {
                res = parseGithubLatestReleaseJson(body, currentVersion);
                res.httpStatus = static_cast<int>(statusCode);
            }
        } while (false);

        if (hRequest) WinHttpCloseHandle(hRequest);
        if (hConnect) WinHttpCloseHandle(hConnect);
        {
            std::lock_guard<std::mutex> lk(handleMtx_);
            if (activeSession_ == hSession) {
                WinHttpCloseHandle(hSession);
                activeSession_ = nullptr;
            }
        }
        return res;
    }

    std::atomic<bool> inFlight_{false};
    std::atomic<bool> cancelled_{false};
    std::mutex handleMtx_;
    HINTERNET activeSession_ = nullptr;
    std::mutex resultMtx_;
    ReleaseCheckResult latestResult_;
    bool hasResult_ = false;
    std::thread worker_;
};

#endif // _WIN32

} // namespace nomi
