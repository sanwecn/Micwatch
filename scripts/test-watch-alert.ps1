<#
.SYNOPSIS
    Offline Windows regression tests for scripts/watch-alert.ps1 (no real watch required).
.DESCRIPTION
    Compiles a temporary stub executable and exercises watch-alert.ps1 under the current
    PowerShell host (Windows PowerShell 5.1 or PowerShell 7+), covering zero timeout
    (immediate success, immediate failure, and hung-process guard), short timeout,
    long timeout forwarding, negative timeout rejection, non-zero exit code, legacy
    two-argument forms, empty-message fallback, double quotes, and trailing backslashes.
#>
$ErrorActionPreference = "Stop"

$ScriptsDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = Split-Path -Parent $ScriptsDir
$WatchAlertScript = Join-Path $ScriptsDir "watch-alert.ps1"

if (-not (Test-Path -LiteralPath $WatchAlertScript -PathType Leaf)) {
    throw "watch-alert.ps1 not found at: $WatchAlertScript"
}

function ConvertFrom-HexUtf8 {
    param(
        [AllowEmptyString()]
        [string]$Hex
    )
    if ([string]::IsNullOrEmpty($Hex)) {
        return ""
    }
    $byteCount = [int]($Hex.Length / 2)
    $bytes = New-Object byte[] $byteCount
    for ($i = 0; $i -lt $byteCount; $i++) {
        $bytes[$i] = [Convert]::ToByte($Hex.Substring($i * 2, 2), 16)
    }
    return [System.Text.Encoding]::UTF8.GetString($bytes)
}

function Read-StubArgList {
    param(
        [string]$ArgsFile
    )
    if (-not (Test-Path -LiteralPath $ArgsFile -PathType Leaf)) {
        throw "Expected stub args file was not created: $ArgsFile"
    }
    $lines = [System.IO.File]::ReadAllLines($ArgsFile)
    $result = @()
    foreach ($line in $lines) {
        $result += (ConvertFrom-HexUtf8 -Hex $line)
    }
    return ,$result
}

function Confirm-ArgListEqual {
    param(
        [string[]]$Actual,
        [string[]]$Expected,
        [string]$CaseName
    )
    if ($Actual.Count -ne $Expected.Count) {
        throw "[$CaseName] Arg count mismatch: expected $($Expected.Count) ($($Expected -join ' | ')), got $($Actual.Count) ($($Actual -join ' | '))"
    }
    for ($i = 0; $i -lt $Expected.Count; $i++) {
        if ($Actual[$i] -cne $Expected[$i]) {
            throw "[$CaseName] Arg[$i] mismatch: expected '$($Expected[$i])', got '$($Actual[$i])'"
        }
    }
}

function Build-StubExecutable {
    param(
        [string]$OutDir,
        [string]$RepoRootPath
    )

    $stubExe = Join-Path $OutDir "NomiWatchMicStub.exe"
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)

    $clangExe = $null
    $commonPs1 = Join-Path $RepoRootPath "pc-companion-native\common.ps1"
    if (Test-Path -LiteralPath $commonPs1 -PathType Leaf) {
        try {
            . $commonPs1
            $toolchain = Resolve-LlvmMingwToolchain
            $clangExe = $toolchain.Clang
        } catch {
            $clangExe = $null
        }
    }

    if (-not [string]::IsNullOrWhiteSpace($clangExe)) {
        $stubCpp = Join-Path $OutDir "stub.cpp"
        $cppSource = @'
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include <cstdlib>
#include <string>

static std::wstring readEnvVar(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) {
        return L"";
    }
    std::wstring buf(needed, L'\0');
    DWORD written = GetEnvironmentVariableW(name, buf.data(), needed);
    buf.resize(written);
    return buf;
}

static std::string wideToUtf8(const wchar_t* text) {
    if (!text || !text[0]) {
        return "";
    }
    int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return "";
    }
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), needed - 1, nullptr, nullptr);
    return out;
}

int wmain() {
    std::wstring argsFile = readEnvVar(L"MICWATCH_STUB_ARGS_FILE");
    if (!argsFile.empty()) {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            std::string payload;
            static const char kHex[] = "0123456789abcdef";
            for (int i = 1; i < argc; ++i) {
                std::string utf8 = wideToUtf8(argv[i]);
                for (unsigned char b : utf8) {
                    payload.push_back(kHex[(b >> 4) & 0x0F]);
                    payload.push_back(kHex[b & 0x0F]);
                }
                payload.push_back('\n');
            }
            HANDLE hFile = CreateFileW(argsFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                       FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hFile != INVALID_HANDLE_VALUE) {
                DWORD written = 0;
                WriteFile(hFile, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr);
                CloseHandle(hFile);
            }
            LocalFree(argv);
        }
    }

    std::wstring sleepVar = readEnvVar(L"MICWATCH_STUB_SLEEP_MS");
    if (!sleepVar.empty()) {
        unsigned long ms = wcstoul(sleepVar.c_str(), nullptr, 10);
        if (ms > 0) {
            Sleep(static_cast<DWORD>(ms));
        }
    }

    std::wstring exitVar = readEnvVar(L"MICWATCH_STUB_EXIT_CODE");
    if (!exitVar.empty()) {
        return static_cast<int>(wcstol(exitVar.c_str(), nullptr, 10));
    }
    return 0;
}
'@
        [System.IO.File]::WriteAllText($stubCpp, $cppSource, $utf8NoBom)
        & $clangExe -std=c++20 -O2 -Wall -Wextra -Werror -municode $stubCpp -o $stubExe -lshell32
        if ($LASTEXITCODE -ne 0) {
            throw "Failed to compile C++ stub executable with exit code $LASTEXITCODE"
        }
        return $stubExe
    }

    $cscExe = Join-Path $env:WINDIR "Microsoft.NET\Framework64\v4.0.30319\csc.exe"
    if (-not (Test-Path -LiteralPath $cscExe -PathType Leaf)) {
        throw "Neither LLVM-MinGW clang++ nor .NET Framework csc.exe was found to build the test stub."
    }

    $stubCs = Join-Path $OutDir "stub.cs"
    $csSource = @'
using System;
using System.IO;
using System.Text;
using System.Threading;

public static class Program {
    public static int Main(string[] args) {
        string argsFile = Environment.GetEnvironmentVariable("MICWATCH_STUB_ARGS_FILE");
        if (!string.IsNullOrEmpty(argsFile)) {
            using (var writer = new StreamWriter(argsFile, false, new UTF8Encoding(false))) {
                foreach (string arg in args) {
                    byte[] utf8 = Encoding.UTF8.GetBytes(arg);
                    var sb = new StringBuilder(utf8.Length * 2);
                    foreach (byte b in utf8) {
                        sb.Append(b.ToString("x2"));
                    }
                    writer.Write(sb.ToString());
                    writer.Write('\n');
                }
            }
        }
        int sleepMs;
        if (int.TryParse(Environment.GetEnvironmentVariable("MICWATCH_STUB_SLEEP_MS"), out sleepMs) && sleepMs > 0) {
            Thread.Sleep(sleepMs);
        }
        int exitCode;
        if (int.TryParse(Environment.GetEnvironmentVariable("MICWATCH_STUB_EXIT_CODE"), out exitCode)) {
            return exitCode;
        }
        return 0;
    }
}
'@
    [System.IO.File]::WriteAllText($stubCs, $csSource, $utf8NoBom)
    & $cscExe /nologo /optimize+ /target:exe ("/out:" + $stubExe) $stubCs | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to compile C# stub executable with exit code $LASTEXITCODE"
    }
    return $stubExe
}

function Initialize-StubEnv {
    param(
        [string]$ArgsFile,
        [int]$SleepMs = 0,
        [int]$ExitCode = 0
    )
    if (Test-Path -LiteralPath $ArgsFile) {
        Remove-Item -LiteralPath $ArgsFile -Force
    }
    $env:MICWATCH_STUB_ARGS_FILE = $ArgsFile
    $env:MICWATCH_STUB_SLEEP_MS = $SleepMs.ToString([System.Globalization.CultureInfo]::InvariantCulture)
    $env:MICWATCH_STUB_EXIT_CODE = $ExitCode.ToString([System.Globalization.CultureInfo]::InvariantCulture)
}

$TempBase = if (-not [string]::IsNullOrWhiteSpace($env:RUNNER_TEMP)) {
    $env:RUNNER_TEMP
} else {
    [System.IO.Path]::GetTempPath()
}
$TempDir = Join-Path $TempBase ("micwatch-watch-alert-tests-" + [System.Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $TempDir | Out-Null

$prevArgsFile = $env:MICWATCH_STUB_ARGS_FILE
$prevSleepMs = $env:MICWATCH_STUB_SLEEP_MS
$prevExitCode = $env:MICWATCH_STUB_EXIT_CODE

try {
    Write-Host "=== Running watch-alert.ps1 regression tests on $($PSVersionTable.PSEdition) $($PSVersionTable.PSVersion) ==="
    $StubExe = Build-StubExecutable -OutDir $TempDir -RepoRootPath $RepoRoot
    $ArgsFile = Join-Path $TempDir "received-args.txt"

    # 1. Default invocation & default 1500 ms timeout forwarding
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    & $WatchAlertScript "Hello watch" -CompanionPath $StubExe
    Confirm-ArgListEqual -Actual (Read-StubArgList -ArgsFile $ArgsFile) -Expected @("--alert-timeout-ms", "1500", "--alert", "strong", "Hello watch") -CaseName "default-timeout"

    # 2. Explicit long timeout forwarding (5000 ms)
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    & $WatchAlertScript "Long wait" -TimeoutMs 5000 -CompanionPath $StubExe
    Confirm-ArgListEqual -Actual (Read-StubArgList -ArgsFile $ArgsFile) -Expected @("--alert-timeout-ms", "5000", "--alert", "strong", "Long wait") -CaseName "long-timeout"

    # 3. Zero timeout (-TimeoutMs 0) with immediate-success stub must forward 0 and succeed
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    & $WatchAlertScript "Zero timeout ok" -TimeoutMs 0 -CompanionPath $StubExe
    Confirm-ArgListEqual -Actual (Read-StubArgList -ArgsFile $ArgsFile) -Expected @("--alert-timeout-ms", "0", "--alert", "strong", "Zero timeout ok") -CaseName "zero-timeout-success"

    # 4. Zero timeout (-TimeoutMs 0) with immediate-failure stub must forward 0 and report exit code (not timeout)
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 1
    $zeroTimeoutFailError = $null
    try {
        & $WatchAlertScript "Zero timeout fail" -TimeoutMs 0 -CompanionPath $StubExe
    } catch {
        $zeroTimeoutFailError = $_.Exception.Message
    }
    if ([string]::IsNullOrEmpty($zeroTimeoutFailError) -or $zeroTimeoutFailError -notmatch "exit code 1" -or $zeroTimeoutFailError -match "Timed out") {
        throw "[zero-timeout-failure] Expected non-timeout exit code 1 error, got: '$zeroTimeoutFailError'"
    }
    Confirm-ArgListEqual -Actual (Read-StubArgList -ArgsFile $ArgsFile) -Expected @("--alert-timeout-ms", "0", "--alert", "strong", "Zero timeout fail") -CaseName "zero-timeout-failure"

    # 5. Zero timeout (-TimeoutMs 0) with hung stub must still be protected by the outer process guard
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 1000 -ExitCode 0
    $zeroTimeoutHungError = $null
    $zeroHungSw = [System.Diagnostics.Stopwatch]::StartNew()
    try {
        & $WatchAlertScript "Zero timeout hung" -TimeoutMs 0 -CompanionPath $StubExe
    } catch {
        $zeroTimeoutHungError = $_.Exception.Message
    }
    $zeroHungSw.Stop()
    if ([string]::IsNullOrEmpty($zeroTimeoutHungError)) {
        throw "[zero-timeout-hung] Expected outer process guard timeout for -TimeoutMs 0 against 1000 ms stub, but script succeeded."
    }
    if ($zeroTimeoutHungError -notmatch "Timed out after 0 ms") {
        throw "[zero-timeout-hung] Unexpected error message: $zeroTimeoutHungError"
    }
    if ($zeroHungSw.ElapsedMilliseconds -ge 2000) {
        throw "[zero-timeout-hung] Expected prompt outer guard timeout well under 2000 ms, took $($zeroHungSw.ElapsedMilliseconds) ms"
    }

    # 6. Short timeout (-TimeoutMs 50) must fail against 500 ms sleeping stub returning 0
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 500 -ExitCode 0
    $shortTimeoutError = $null
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    try {
        & $WatchAlertScript "Slow stub" -TimeoutMs 50 -CompanionPath $StubExe
    } catch {
        $shortTimeoutError = $_.Exception.Message
    }
    $sw.Stop()
    if ([string]::IsNullOrEmpty($shortTimeoutError)) {
        throw "[short-timeout] Expected timeout error for -TimeoutMs 50 against 500 ms stub, but script succeeded."
    }
    if ($shortTimeoutError -notmatch "Timed out after 50 ms") {
        throw "[short-timeout] Unexpected error message: $shortTimeoutError"
    }
    if ($sw.ElapsedMilliseconds -ge 2000) {
        throw "[short-timeout] Expected prompt timeout well under 2000 ms, took $($sw.ElapsedMilliseconds) ms"
    }

    # 7. Negative timeout must be rejected explicitly (no silent rewrite)
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    $negTimeoutError = $null
    try {
        & $WatchAlertScript "Negative timeout" -TimeoutMs -1 -CompanionPath $StubExe
    } catch {
        $negTimeoutError = $_.Exception.Message
    }
    if ([string]::IsNullOrEmpty($negTimeoutError) -or $negTimeoutError -notmatch "-TimeoutMs") {
        throw "[negative-timeout] Expected explicit -TimeoutMs validation error, got: '$negTimeoutError'"
    }
    if (Test-Path -LiteralPath $ArgsFile) {
        throw "[negative-timeout] Stub executable should not have been started for negative -TimeoutMs."
    }

    # 8. Non-zero exit code propagation
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 7
    $nonZeroError = $null
    try {
        & $WatchAlertScript "Pipe closed" -CompanionPath $StubExe
    } catch {
        $nonZeroError = $_.Exception.Message
    }
    if ([string]::IsNullOrEmpty($nonZeroError) -or $nonZeroError -notmatch "exit code 7") {
        throw "[non-zero-exit] Expected error reporting exit code 7, got: '$nonZeroError'"
    }

    # 9. Legacy two-argument form (valid kind) & -Kind parameter
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    & $WatchAlertScript "success" "Build OK" -CompanionPath $StubExe
    Confirm-ArgListEqual -Actual (Read-StubArgList -ArgsFile $ArgsFile) -Expected @("--alert-timeout-ms", "1500", "--alert", "strong", "Build OK") -CaseName "legacy-two-arg"

    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    & $WatchAlertScript -Kind info -Message "Info msg" -CompanionPath $StubExe
    Confirm-ArgListEqual -Actual (Read-StubArgList -ArgsFile $ArgsFile) -Expected @("--alert-timeout-ms", "1500", "--alert", "strong", "Info msg") -CaseName "legacy-kind-param"

    # 10. Invalid two-argument form must fail fast without launching stub
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    $invalidTwoArgError = $null
    try {
        & $WatchAlertScript "Build" "OK" -CompanionPath $StubExe
    } catch {
        $invalidTwoArgError = $_.Exception.Message
    }
    if ([string]::IsNullOrEmpty($invalidTwoArgError) -or $invalidTwoArgError -notmatch "Pass the alert message as one quoted string") {
        throw "[invalid-two-arg] Expected two-argument error, got: '$invalidTwoArgError'"
    }
    if (Test-Path -LiteralPath $ArgsFile) {
        throw "[invalid-two-arg] Stub executable should not have been started for invalid two-arg call."
    }

    # 11. Empty / whitespace message fallback to "Alert"
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    & $WatchAlertScript "   " -CompanionPath $StubExe
    Confirm-ArgListEqual -Actual (Read-StubArgList -ArgsFile $ArgsFile) -Expected @("--alert-timeout-ms", "1500", "--alert", "strong", "Alert") -CaseName "whitespace-fallback"

    # 12. Embedded double quotes
    $quotedMsg = 'Say "hello world" now'
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    & $WatchAlertScript $quotedMsg -CompanionPath $StubExe
    Confirm-ArgListEqual -Actual (Read-StubArgList -ArgsFile $ArgsFile) -Expected @("--alert-timeout-ms", "1500", "--alert", "strong", $quotedMsg) -CaseName "embedded-quotes"

    # 13. Trailing backslashes (with spaces, with quotes, and standalone)
    $trailingSpacePath = 'C:\Program Files\Micwatch\'
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    & $WatchAlertScript $trailingSpacePath -CompanionPath $StubExe
    Confirm-ArgListEqual -Actual (Read-StubArgList -ArgsFile $ArgsFile) -Expected @("--alert-timeout-ms", "1500", "--alert", "strong", $trailingSpacePath) -CaseName "trailing-backslash-spaces"

    $trailingQuotePath = 'path\"quoted\'
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    & $WatchAlertScript $trailingQuotePath -CompanionPath $StubExe
    Confirm-ArgListEqual -Actual (Read-StubArgList -ArgsFile $ArgsFile) -Expected @("--alert-timeout-ms", "1500", "--alert", "strong", $trailingQuotePath) -CaseName "trailing-backslash-quotes"

    $trailingBare = 'trailing\'
    Initialize-StubEnv -ArgsFile $ArgsFile -SleepMs 0 -ExitCode 0
    & $WatchAlertScript $trailingBare -CompanionPath $StubExe
    Confirm-ArgListEqual -Actual (Read-StubArgList -ArgsFile $ArgsFile) -Expected @("--alert-timeout-ms", "1500", "--alert", "strong", $trailingBare) -CaseName "trailing-backslash-bare"

    # 14. Missing explicit -CompanionPath fails with actionable error
    $missingExeError = $null
    try {
        & $WatchAlertScript "Missing" -CompanionPath (Join-Path $TempDir "does-not-exist.exe")
    } catch {
        $missingExeError = $_.Exception.Message
    }
    if ([string]::IsNullOrEmpty($missingExeError) -or $missingExeError -notmatch "-CompanionPath") {
        throw "[missing-companion-path] Expected -CompanionPath error, got: '$missingExeError'"
    }

    Write-Host "ALL watch-alert.ps1 REGRESSION TESTS PASSED on $($PSVersionTable.PSEdition) $($PSVersionTable.PSVersion)!"
} finally {
    $env:MICWATCH_STUB_ARGS_FILE = $prevArgsFile
    $env:MICWATCH_STUB_SLEEP_MS = $prevSleepMs
    $env:MICWATCH_STUB_EXIT_CODE = $prevExitCode
    if (Test-Path -LiteralPath $TempDir) {
        Remove-Item -LiteralPath $TempDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
