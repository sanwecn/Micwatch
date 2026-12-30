#include "../src/config.hpp"
#include "../src/diagnostics.hpp"
#include "../src/setup_logic.hpp"
#include "../src/ui_layout.hpp"
#include "../src/update_checker.hpp"
#include "../src/version.hpp"

#include <cassert>
#include <iostream>
#include <string>
#include <vector>

using namespace nomi;

namespace {

void testSemVerParsingAndComparison() {
    SemVer v160 = parseSemVer("v1.6.0");
    assert(v160.valid);
    assert(v160.major == 1 && v160.minor == 6 && v160.patch == 0 && !v160.hasPrerelease);

    SemVer v161 = parseSemVer("1.6.1");
    assert(v161.valid);
    assert(compareSemVer(v161, v160) > 0);
    assert(compareSemVer(v160, v161) < 0);
    assert(compareSemVer(v160, parseSemVer("1.6.0")) == 0);

    SemVer v200Pre = parseSemVer("v2.0.0-rc1");
    SemVer v200 = parseSemVer("v2.0.0");
    assert(v200Pre.valid && v200Pre.hasPrerelease);
    assert(compareSemVer(v200Pre, v200) < 0);
    assert(compareSemVer(v200Pre, v161) > 0);

    SemVer v16 = parseSemVer("1.6");
    assert(v16.valid && v16.patch == 0);
    assert(compareSemVer(v16, v160) == 0);

    assert(!parseSemVer("").valid);
    assert(!parseSemVer("v1").valid);
    assert(!parseSemVer("abc").valid);
    assert(!parseSemVer("1.2.3.4").valid);

    std::cout << "[PASS] SemVer parsing and comparison" << std::endl;
}

void testGitHubUrlValidationAndMinWatchNotes() {
    assert(isVerifiedGitHubReleaseUrl("https://github.com/sanwecn/Micwatch/releases/tag/v1.7.0"));
    assert(!isVerifiedGitHubReleaseUrl("http://github.com/sanwecn/Micwatch/releases/tag/v1.7.0"));
    assert(!isVerifiedGitHubReleaseUrl("https://evil.example/sanwecn/Micwatch/releases/tag/v1.7.0"));
    assert(!isVerifiedGitHubReleaseUrl("https://github.com/"));
    assert(!isVerifiedGitHubReleaseUrl("https://github.com/sanwecn/Micwatch/releases/tag/v1.7.0\r\n"));

    assert(extractMinWatchVersionFromNotes("Changes:\n- Faster Wi-Fi\nmin_watch_version: v1.6.0\n") == "1.6.0");
    assert(extractMinWatchVersionFromNotes("Minimum Watch Version: 1.7.2\n") == "1.7.2");
    assert(extractMinWatchVersionFromNotes("min-watch-version = `1.8.0`") == "1.8.0");
    assert(extractMinWatchVersionFromNotes("Regular changelog without compatibility metadata").empty());

    std::cout << "[PASS] GitHub URL verification and min_watch_version extraction" << std::endl;
}

void testParseGithubLatestReleaseJson() {
    const std::string newerJson = R"({
        "tag_name": "v1.7.0",
        "draft": false,
        "prerelease": false,
        "html_url": "https://github.com/sanwecn/Micwatch/releases/tag/v1.7.0",
        "body": "Highlights:\n- Better audio\nmin_watch_version: 1.6.0\n"
    })";
    ReleaseCheckResult newer = parseGithubLatestReleaseJson(newerJson, "1.6.0");
    assert(newer.success);
    assert(newer.updateAvailable);
    assert(newer.latestTag == L"v1.7.0");
    assert(newer.latestVersion == L"1.7.0");
    assert(newer.releaseUrl == L"https://github.com/sanwecn/Micwatch/releases/tag/v1.7.0");
    assert(newer.minWatchVersion == L"1.6.0");

    // Equal version -> no update
    ReleaseCheckResult same = parseGithubLatestReleaseJson(newerJson, "1.7.0");
    assert(same.success);
    assert(!same.updateAvailable);

    // Untrusted html_url falls back to canonical releases URL
    const std::string untrustedUrlJson = R"({
        "tag_name": "v1.8.0",
        "draft": false,
        "prerelease": false,
        "html_url": "https://malicious.invalid/download.exe",
        "body": ""
    })";
    ReleaseCheckResult untrusted = parseGithubLatestReleaseJson(untrustedUrlJson, "1.6.0");
    assert(untrusted.success);
    assert(untrusted.updateAvailable);
    assert(untrusted.releaseUrl == NOMI_RELEASES_URL);

    // Draft / prerelease ignored cleanly
    const std::string preJson = R"({
        "tag_name": "v2.0.0-beta1",
        "draft": false,
        "prerelease": true,
        "html_url": "https://github.com/sanwecn/Micwatch/releases/tag/v2.0.0-beta1"
    })";
    ReleaseCheckResult pre = parseGithubLatestReleaseJson(preJson, "1.6.0");
    assert(pre.success);
    assert(!pre.updateAvailable);

    // Empty / invalid JSON fails cleanly
    assert(!parseGithubLatestReleaseJson("", "1.6.0").success);
    assert(!parseGithubLatestReleaseJson("{}", "1.6.0").success);

    std::cout << "[PASS] GitHub Releases JSON parsing" << std::endl;
}

void testAutoUpdateThrottlePolicy() {
    constexpr int64_t kNow = 1'700'000'000LL;
    assert(!shouldRunAutoUpdateCheck(false, 0, kNow));
    assert(shouldRunAutoUpdateCheck(true, 0, kNow));
    assert(!shouldRunAutoUpdateCheck(true, kNow - 3600, kNow));
    assert(!shouldRunAutoUpdateCheck(true, kNow - (kUpdateCheckThrottleSeconds - 1), kNow));
    assert(shouldRunAutoUpdateCheck(true, kNow - kUpdateCheckThrottleSeconds, kNow));
    // Clock rollback should not permanently wedge auto-checks
    assert(shouldRunAutoUpdateCheck(true, kNow + 1000, kNow));

    std::cout << "[PASS] Auto-update 24h throttle and opt-out policy" << std::endl;
}

void testNoticeBannerAndLayoutSpacing() {
    NoticeBannerState none = computeNoticeBannerState(false, false);
    assert(!none.visible && none.bannerHeight == 0 && none.rowCount == 0);

    NoticeBannerState mismatchOnly = computeNoticeBannerState(true, false);
    assert(mismatchOnly.visible && mismatchOnly.rowCount == 1 && mismatchOnly.showProtocolMismatch &&
           !mismatchOnly.showUpdateAvailable);

    NoticeBannerState updateOnly = computeNoticeBannerState(false, true);
    assert(updateOnly.visible && updateOnly.rowCount == 1 && !updateOnly.showProtocolMismatch &&
           updateOnly.showUpdateAvailable);

    NoticeBannerState both = computeNoticeBannerState(true, true);
    assert(both.visible && both.rowCount == 2 && both.bannerHeight > mismatchOnly.bannerHeight);

    WindowLayout loBase = computeWindowLayout(ModePref::Auto, false);
    WindowLayout loBoth = computeWindowLayout(ModePref::Auto, false, SetupBannerState{}, false, true, false, both);
    assert(loBoth.showNoticeBanner && loBoth.showProtocolMismatchBanner && loBoth.showUpdateBanner);
    assert(loBoth.clientHeight > loBase.clientHeight);
    assert(loBoth.btnProtocolMismatchUpdate.w > 0 && loBoth.btnUpdateOpen.w > 0 && loBoth.btnUpdateDismiss.w > 0);
    assert(loBoth.chkCheckUpdates.w > 0 && loBoth.btnCheckUpdates.w > 0);
    assert(loBoth.btnCheckUpdates.x > loBoth.chkCheckUpdates.x + loBoth.chkCheckUpdates.w);

    std::cout << "[PASS] Notice banner state and adaptive window layout" << std::endl;
}

void testConfigSerializationAndDiagnosticsVersionReport() {
    AppConfig cfg;
    cfg.checkUpdates = false;
    cfg.lastUpdateCheckEpochSec = 1712345678LL;
    std::wstring ini = serializeAppConfigIni(cfg);
    AppConfig parsed = parseAppConfigIni(ini);
    assert(parsed.checkUpdates == false);
    assert(parsed.lastUpdateCheckEpochSec == 1712345678LL);

    // Defaults remain enabled when keys are absent
    AppConfig defaults = parseAppConfigIni(L"mode=auto\n");
    assert(defaults.checkUpdates == true);
    assert(defaults.lastUpdateCheckEpochSec == 0);

    DiagReportContext ctx;
    ctx.appVersion = NOMI_VERSION_WSTR;
    ctx.peerAppVersion = L"1.6.0";
    ctx.peerProtocolVersion = L"v2";
    ctx.connected = true;
    ctx.transport = L"USB";
    std::wstring report = formatDiagnosticReport(ctx, {});
    assert(report.find(L"App Version: 1.6.0") != std::wstring::npos);
    assert(report.find(L"Peer Version: 1.6.0 (v2)") != std::wstring::npos);

    std::cout << "[PASS] Config INI check_updates roundtrip and diagnostic version reporting" << std::endl;
}

} // namespace

int main() {
    testSemVerParsingAndComparison();
    testGitHubUrlValidationAndMinWatchNotes();
    testParseGithubLatestReleaseJson();
    testAutoUpdateThrottlePolicy();
    testNoticeBannerAndLayoutSpacing();
    testConfigSerializationAndDiagnosticsVersionReport();
    std::cout << "ALL UPDATE CHECKER & VERSIONING TESTS PASSED" << std::endl;
    return 0;
}
