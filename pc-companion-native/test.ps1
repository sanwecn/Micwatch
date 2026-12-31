$ErrorActionPreference = "Stop"

$ProjectDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ManifestPath = Join-Path $ProjectDir "rnnoise-sources.txt"

if (-not (Test-Path -LiteralPath $ManifestPath)) {
    throw "RNNoise source manifest not found: $ManifestPath"
}

$RnnoiseFiles = @(
    Get-Content -LiteralPath $ManifestPath -Encoding UTF8 |
        ForEach-Object { if ($null -ne $_) { $_.TrimEnd("`r").Trim() } } |
        Where-Object { -not [string]::IsNullOrWhiteSpace($_) -and -not $_.StartsWith("#") }
)

if ($RnnoiseFiles.Count -eq 0) {
    throw "RNNoise source manifest is empty: $ManifestPath"
}

# Locate clang++ (check PATH first, then WinGet LLVM-MinGW UCRT installation)
$Clang = Get-Command clang++ -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
if (!$Clang) {
    $Found = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\MartinStorsjo.LLVM-MinGW*" -Recurse -Filter "clang++.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($Found) {
        $Clang = $Found.FullName
    }
}
if (!$Clang) {
    throw "clang++ not found. Install LLVM-MinGW UCRT (winget install MartinStorsjo.LLVM-MinGW.UCRT)."
}

# Locate clang C compiler alongside clang++ first, then fall back to PATH
$ClangDir = Split-Path -Parent $Clang
$ClangC = $null
foreach ($Candidate in @("clang.exe", "clang")) {
    $PathCandidate = Join-Path $ClangDir $Candidate
    if (Test-Path $PathCandidate) {
        $ClangC = $PathCandidate
        break
    }
}
if (!$ClangC) {
    $ClangC = Get-Command clang -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
}
if (!$ClangC) {
    throw "clang C compiler not found alongside clang++. Install LLVM-MinGW UCRT."
}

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
    $RnnoiseObjs = @()
    foreach ($FileName in $RnnoiseFiles) {
        $CPath = Join-Path $RnnoiseSrc $FileName
        if (-not (Test-Path -LiteralPath $CPath)) {
            throw "RNNoise source file not found: $CPath"
        }
        $ObjPath = Join-Path $TempDir ("rnnoise_" + [System.IO.Path]::GetFileNameWithoutExtension($FileName) + ".o")
        $RnnoiseObjs += $ObjPath
        $CFlags = @(
            "-std=gnu99",
            "-O2",
            "-D_USE_MATH_DEFINES",
            "-I", $RnnoiseInc,
            "-I", $RnnoiseSrc,
            "-c", $CPath,
            "-o", $ObjPath
        )
        & $ClangC @CFlags
        if ($LASTEXITCODE -ne 0) {
            throw "RNNoise C compilation failed for $FileName with exit code $LASTEXITCODE"
        }
    }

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
