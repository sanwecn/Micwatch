$ErrorActionPreference = "Stop"

$ProjectDir = Split-Path -Parent $MyInvocation.MyCommand.Path
. (Join-Path $ProjectDir "common.ps1")

$ManifestPath = Join-Path $ProjectDir "rnnoise-sources.txt"
$RnnoiseFiles = @(Read-RnnoiseSourceList -ManifestPath $ManifestPath)

$Toolchain = Resolve-LlvmMingwToolchain
$Clang = $Toolchain.Clang
$ClangC = $Toolchain.ClangC

$RnnoiseDir = Join-Path $ProjectDir "third_party\rnnoise"
$RnnoiseInc = Join-Path $RnnoiseDir "include"
$RnnoiseSrc = Join-Path $RnnoiseDir "src"
$TestsDir = Join-Path $ProjectDir "tests"

$TempBase = if (-not [string]::IsNullOrWhiteSpace($env:RUNNER_TEMP)) {
    $env:RUNNER_TEMP
} else {
    [System.IO.Path]::GetTempPath()
}
$TempDir = Join-Path $TempBase ("micwatch-native-tests-" + [System.Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $TempDir | Out-Null

try {
    $RnnoiseBuildArgs = @{
        ClangC       = $ClangC
        RnnoiseFiles = $RnnoiseFiles
        RnnoiseInc   = $RnnoiseInc
        RnnoiseSrc   = $RnnoiseSrc
        OutDir       = $TempDir
        ExtraFlags   = @("-O2")
    }
    $RnnoiseObjs = @(Build-RnnoiseObjects @RnnoiseBuildArgs)

    $Tests = @(Get-ChildItem -Path $TestsDir -Filter "*_test.cpp" | Sort-Object Name)
    if ($Tests.Count -eq 0) {
        throw "No native C++20 unit tests found in: $TestsDir"
    }

    foreach ($TestFile in $Tests) {
        $TestExe = Join-Path $TempDir "$($TestFile.BaseName).exe"
        Write-Host "=== Compiling & running $($TestFile.Name) ==="
        $Flags = @(
            "-std=c++20",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-I", $RnnoiseInc,
            $TestFile.FullName
        ) + $RnnoiseObjs + @(
            "-o", $TestExe,
            "-lws2_32",
            "-ladvapi32",
            "-lbcrypt",
            "-lcrypt32"
        )
        & $Clang @Flags
        if ($LASTEXITCODE -ne 0) {
            throw "Compilation failed for $($TestFile.Name) with exit code $LASTEXITCODE"
        }
        & $TestExe
        if ($LASTEXITCODE -ne 0) {
            throw "Test failed: $($TestFile.Name) (exit code $LASTEXITCODE)"
        }
    }

    Write-Host "ALL $($Tests.Count) NATIVE C++20 UNIT TEST SUITES PASSED!"
} finally {
    if (Test-Path -LiteralPath $TempDir) {
        Remove-Item -LiteralPath $TempDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
