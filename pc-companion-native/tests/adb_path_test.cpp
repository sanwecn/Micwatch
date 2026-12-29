// Portable C++20 unit tests for adb_path.hpp PATH candidate filtering.
// Build & run on Linux:
//   clang++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/adb_path_test.cpp -o /tmp/adb_path_test && /tmp/adb_path_test
//   g++ -std=c++20 -O2 -Wall -Wextra -Werror pc-companion-native/tests/adb_path_test.cpp -o /tmp/adb_path_test && /tmp/adb_path_test

#include "../src/adb_path.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {

void testNormalizePathEntry() {
    assert(nomi::normalizePathEntry(L"").empty());
    assert(nomi::normalizePathEntry(L"   \t  ").empty());
    assert(nomi::normalizePathEntry(L"\"\"").empty());
    assert(nomi::normalizePathEntry(L"\"   \"").empty());
    assert(nomi::normalizePathEntry(L"\"C:\\Users\\alice\\Sdk").empty());
    assert(nomi::normalizePathEntry(L"C:\\Users\\\"alice\"\\Sdk").empty());
    assert(nomi::normalizePathEntry(L"\\\\server\\share\\platform-tools").empty());
    assert(nomi::normalizePathEntry(L"//server/share/platform-tools").empty());
    assert(nomi::normalizePathEntry(L"\\\\?\\C:\\Users\\alice\\platform-tools").empty());
    assert(nomi::normalizePathEntry(L"\\\\.\\C:\\Users\\alice\\platform-tools").empty());

    assert(nomi::normalizePathEntry(L"  \"C:\\Program Files\\Android\\platform-tools\\\"  ") ==
           L"C:\\Program Files\\Android\\platform-tools");
    assert(nomi::normalizePathEntry(L"C:/Users/alice//AppData/Local/Android/Sdk/platform-tools///") ==
           L"C:\\Users\\alice\\AppData\\Local\\Android\\Sdk\\platform-tools");
    assert(nomi::normalizePathEntry(L"C:\\\\\\") == L"C:\\");
    std::printf("[PASS] normalizePathEntry\n");
}

void testRejectsUntrustedDirectories() {
    // Empty and whitespace
    assert(!nomi::isTrustedAdbPathDirectory(L""));
    assert(!nomi::isTrustedAdbPathDirectory(L"   "));

    // Current working directory and relative paths
    assert(!nomi::isTrustedAdbPathDirectory(L"."));
    assert(!nomi::isTrustedAdbPathDirectory(L".."));
    assert(!nomi::isTrustedAdbPathDirectory(L".\\platform-tools"));
    assert(!nomi::isTrustedAdbPathDirectory(L"..\\platform-tools"));
    assert(!nomi::isTrustedAdbPathDirectory(L"platform-tools"));
    assert(!nomi::isTrustedAdbPathDirectory(L"Android\\Sdk\\platform-tools"));
    assert(!nomi::isTrustedAdbPathDirectory(L"C:platform-tools"));
    assert(!nomi::isTrustedAdbPathDirectory(L"\\Android\\Sdk\\platform-tools"));

    // UNC and device paths
    assert(!nomi::isTrustedAdbPathDirectory(L"\\\\fileserver\\share\\platform-tools"));
    assert(!nomi::isTrustedAdbPathDirectory(L"\\\\?\\C:\\Users\\alice\\platform-tools"));

    // Path traversal components
    assert(!nomi::isTrustedAdbPathDirectory(L"C:\\Users\\alice\\..\\platform-tools"));
    assert(!nomi::isTrustedAdbPathDirectory(L"C:\\Android\\Sdk\\."));
    assert(!nomi::isTrustedAdbPathDirectory(L"C:\\Android\\Sdk\\platform-tools\\.."));

    // Drive roots and single-level root-drive directories (creatable by any local user on Windows)
    assert(!nomi::isTrustedAdbPathDirectory(L"C:\\"));
    assert(!nomi::isTrustedAdbPathDirectory(L"C:\\platform-tools"));
    assert(!nomi::isTrustedAdbPathDirectory(L"C:\\platform-tools\\"));
    assert(!nomi::isTrustedAdbPathDirectory(L"\"C:\\platform-tools\""));
    assert(!nomi::isTrustedAdbPathDirectory(L"\"C:\\platform-tools\\\""));
    assert(!nomi::isTrustedAdbPathDirectory(L"c:/platform-tools/"));
    assert(!nomi::isTrustedAdbPathDirectory(L"D:\\adb"));

    std::printf("[PASS] rejectsUntrustedDirectories\n");
}

void testAcceptsTrustedDirectories() {
    assert(nomi::isTrustedAdbPathDirectory(L"C:\\Users\\alice\\AppData\\Local\\Android\\Sdk\\platform-tools"));
    assert(nomi::isTrustedAdbPathDirectory(L"\"C:\\Program Files\\Android\\platform-tools\\\""));
    assert(nomi::isTrustedAdbPathDirectory(L"C:\\Program Files (x86)\\Android\\android-sdk\\platform-tools"));
    assert(nomi::isTrustedAdbPathDirectory(L"D:\\Android\\Sdk\\platform-tools\\"));
    assert(nomi::isTrustedAdbPathDirectory(L"C:/ProgramData/chocolatey/bin/"));
    std::printf("[PASS] acceptsTrustedDirectories\n");
}

void testExtractTrustedPathDirectories() {
    const std::wstring pathEnv = L";.;..;;   ;C:\\platform-tools;\"C:\\platform-tools\\\";"
                                 L".\\local-bin;C:relative;\\\\attacker\\share\\bin;"
                                 L"C:\\Users\\alice\\..\\platform-tools;"
                                 L"\"C:\\Program Files\\Android\\platform-tools\\\";"
                                 L"C:/Users/alice/AppData/Local/Android/Sdk/platform-tools/;"
                                 L"c:\\program files\\android\\platform-tools;"
                                 L"D:\\Android\\Sdk\\platform-tools;;";

    const std::vector<std::wstring> dirs = nomi::extractTrustedPathDirectories(pathEnv);
    assert(dirs.size() == 3);
    assert(dirs[0] == L"C:\\Program Files\\Android\\platform-tools");
    assert(dirs[1] == L"C:\\Users\\alice\\AppData\\Local\\Android\\Sdk\\platform-tools");
    assert(dirs[2] == L"D:\\Android\\Sdk\\platform-tools");

    assert(nomi::extractTrustedPathDirectories(L"").empty());
    assert(nomi::extractTrustedPathDirectories(L";;;.;..;C:\\platform-tools").empty());
    std::printf("[PASS] extractTrustedPathDirectories\n");
}

} // namespace

int main() {
    testNormalizePathEntry();
    testRejectsUntrustedDirectories();
    testAcceptsTrustedDirectories();
    testExtractTrustedPathDirectories();
    std::printf("ALL ADB PATH TESTS PASSED\n");
    return 0;
}
