#include "../src/adb_discovery.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void expect(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++g_failures;
    }
}

bool containsPath(const std::vector<nomi::AdbCandidate>& cands, const std::wstring& target) {
    for (const auto& c : cands) {
        if (nomi::detail::pathsEqualInsensitive(c.path, target)) return true;
    }
    return false;
}

nomi::AdbDiscoveryContext makeBaseContext() {
    nomi::AdbDiscoveryContext ctx;
    ctx.localAppData = L"C:\\Users\\Alice\\AppData\\Local";
    ctx.programFiles = L"C:\\Program Files";
    ctx.programFilesX86 = L"C:\\Program Files (x86)";
    ctx.currentDir = L"C:\\Users\\Alice\\Downloads";
    ctx.exeDir = L"C:\\Users\\Alice\\Desktop\\NomiWatchMic";
    ctx.tempDir = L"C:\\Users\\Alice\\AppData\\Local\\Temp";
    ctx.tmpDir = L"C:\\Temp";
    return ctx;
}

void testRejectsUntrustedPaths() {
    auto ctx = makeBaseContext();
    ctx.pathEnv =
        L";.;..\\tools\\android-sdk\\platform-tools;"
        L"C:\\Users\\Alice\\Downloads;"
        L"C:\\Users\\Alice\\Desktop\\NomiWatchMic;"
        L"C:\\platform-tools;"
        L"C:\\Users\\Alice\\AppData\\Local\\Temp;"
        L"C:\\Users\\Public;"
        L"C:\\;"
        L"\\\\evil-host\\share";

    auto cands = nomi::collectAdbCandidates(ctx);

    expect(!containsPath(cands, L"C:\\Users\\Alice\\Desktop\\NomiWatchMic\\adb.exe"),
           "app directory adb.exe must be rejected");
    expect(!containsPath(cands, L"C:\\Users\\Alice\\Downloads\\adb.exe"),
           "current working directory adb.exe must be rejected");
    expect(!containsPath(cands, L"C:\\platform-tools\\adb.exe"),
           "C:\\platform-tools\\adb.exe must be rejected");
    expect(!containsPath(cands, L"C:\\Users\\Alice\\AppData\\Local\\Temp\\adb.exe"),
           "TEMP directory adb.exe must be rejected");
    expect(!containsPath(cands, L"C:\\Users\\Public\\adb.exe"),
           "Public directory adb.exe must be rejected");
    expect(!containsPath(cands, L"C:\\adb.exe"),
           "drive root adb.exe must be rejected");
    expect(!containsPath(cands, L"adb.exe"),
           "bare adb.exe must never be included");
    expect(!containsPath(cands, L"\\\\evil-host\\share\\adb.exe"),
           "UNC path adb.exe must be rejected");

    // Only the default LOCALAPPDATA SDK candidate should be present
    expect(cands.size() == 1, "only trusted LOCALAPPDATA Android SDK candidate should remain");
    expect(containsPath(cands, L"C:\\Users\\Alice\\AppData\\Local\\Android\\Sdk\\platform-tools\\adb.exe"),
           "LOCALAPPDATA Android SDK path should be included");
}

void testAcceptsTrustedSdkWingetAndProgramFiles() {
    auto ctx = makeBaseContext();
    ctx.wingetPlatformToolDirs.push_back(
        L"C:\\Users\\Alice\\AppData\\Local\\Microsoft\\WinGet\\Packages\\Google.PlatformTools_8wekyb3d8bbwe\\platform-tools");
    ctx.pathEnv =
        L"C:\\platform-tools;"
        L"C:\\Program Files\\Android\\platform-tools;"
        L"C:\\Program Files (x86)\\Android\\platform-tools";

    auto cands = nomi::collectAdbCandidates(ctx);

    expect(containsPath(cands, L"C:\\Users\\Alice\\AppData\\Local\\Android\\Sdk\\platform-tools\\adb.exe"),
           "Android SDK candidate should be accepted");
    expect(containsPath(cands, L"C:\\Users\\Alice\\AppData\\Local\\Microsoft\\WinGet\\Packages\\Google.PlatformTools_8wekyb3d8bbwe\\platform-tools\\adb.exe"),
           "WinGet Google.PlatformTools candidate should be accepted");
    expect(containsPath(cands, L"C:\\Program Files\\Android\\platform-tools\\adb.exe"),
           "Program Files PATH candidate should be accepted");
    expect(containsPath(cands, L"C:\\Program Files (x86)\\Android\\platform-tools\\adb.exe"),
           "Program Files (x86) PATH candidate should be accepted");
    expect(!containsPath(cands, L"C:\\platform-tools\\adb.exe"),
           "C:\\platform-tools in PATH must still be rejected");
}

void testExplicitConfiguredPath() {
    auto ctx = makeBaseContext();
    ctx.configuredAdbPath = L"  \"D:\\Tools\\Android\\platform-tools\\adb.exe\"  ";

    auto cands = nomi::collectAdbCandidates(ctx);
    expect(!cands.empty(), "candidates must not be empty");
    expect(cands[0].explicitlyConfigured, "configured path should be first and marked explicitlyConfigured");
    expect(nomi::detail::pathsEqualInsensitive(cands[0].path, L"D:\\Tools\\Android\\platform-tools\\adb.exe"),
           "configured path should be normalized");

    // Invalid configured paths must be rejected
    expect(!nomi::isValidConfiguredAdbPath(L"adb.exe"), "bare adb.exe invalid as configured path");
    expect(!nomi::isValidConfiguredAdbPath(L".\\adb.exe"), "relative adb.exe invalid as configured path");
    expect(!nomi::isValidConfiguredAdbPath(L"C:\\Users\\Alice\\..\\platform-tools\\adb.exe"),
           "traversal path invalid as configured path");
    expect(!nomi::isValidConfiguredAdbPath(L"\\\\server\\share\\adb.exe"),
           "UNC path invalid as configured path");
    expect(!nomi::isValidConfiguredAdbPath(L"C:\\adb.exe"),
           "drive root adb.exe invalid as configured path");
    expect(!nomi::isValidConfiguredAdbPath(L"D:\\Tools\\evil.exe"),
           "non-adb filename invalid as configured path");
}

void testDirectTrustChecks() {
    auto ctx = makeBaseContext();
    expect(nomi::isTrustedAutomaticAdbPath(
               L"C:\\Users\\Alice\\AppData\\Local\\Android\\Sdk\\platform-tools\\adb.exe", ctx),
           "SDK path is trusted");
    expect(!nomi::isTrustedAutomaticAdbPath(
               L"C:\\Users\\Alice\\Desktop\\NomiWatchMic\\adb.exe", ctx),
           "exe dir is untrusted");
    expect(!nomi::isTrustedAutomaticAdbPath(
               L"C:\\Users\\Alice\\Downloads\\adb.exe", ctx),
           "cwd is untrusted");
    expect(!nomi::isTrustedAutomaticAdbPath(
               L"C:\\platform-tools\\adb.exe", ctx),
           "C:\\platform-tools is untrusted");
    expect(!nomi::isTrustedAutomaticAdbPath(
               L"C:\\Users\\Alice\\AppData\\Local\\Android\\Sdk\\platform-tools\\..\\..\\evil\\adb.exe", ctx),
           "path traversal out of SDK dir is untrusted");
}

} // namespace

int main() {
    testRejectsUntrustedPaths();
    testAcceptsTrustedSdkWingetAndProgramFiles();
    testExplicitConfiguredPath();
    testDirectTrustChecks();

    if (g_failures > 0) {
        std::cerr << g_failures << " test assertion(s) failed.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All C++ ADB discovery tests passed!\n";
    return EXIT_SUCCESS;
}
