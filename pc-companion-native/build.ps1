$ErrorActionPreference = "Stop"

$ProjectDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = [System.IO.Path]::GetFullPath((Split-Path -Parent $ProjectDir)).TrimEnd('\', '/')
$DistDir = Join-Path $ProjectDir "dist"
$OutExe = Join-Path $DistDir "NomiWatchMic.exe"
$SrcDir = Join-Path $ProjectDir "src"
$SrcMain = Join-Path $SrcDir "main.cpp"
$SrcRc = Join-Path $SrcDir "app.rc"
$ResObj = Join-Path $DistDir "app.res.o"

# Resolve SOURCE_DATE_EPOCH: environment variable -> git commit timestamp -> fixed UTC fallback (2024-01-01T00:00:00Z)
$DefaultSourceDateEpoch = [int64]1704067200
[int64]$SourceDateEpoch = $DefaultSourceDateEpoch
$SourceDateOrigin = "fallback"

if (-not [string]::IsNullOrWhiteSpace($env:SOURCE_DATE_EPOCH)) {
    $RawEpoch = $env:SOURCE_DATE_EPOCH.Trim()
    [int64]$ParsedEpoch = 0
    if (-not [int64]::TryParse($RawEpoch, [ref]$ParsedEpoch) -or $ParsedEpoch -lt 0) {
        throw "Invalid SOURCE_DATE_EPOCH value '$RawEpoch'. Expected a non-negative integer Unix timestamp."
    }
    $SourceDateEpoch = $ParsedEpoch
    $SourceDateOrigin = "env"
} elseif (Get-Command git -ErrorAction SilentlyContinue) {
    $PrevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try {
        $GitEpochOut = & git -C $RepoRoot log -1 --format=%ct 2>$null
        if ($LASTEXITCODE -eq 0 -and $GitEpochOut) {
            $GitEpochText = (($GitEpochOut | Select-Object -First 1).ToString()).Trim()
            [int64]$ParsedEpoch = 0
            if ([int64]::TryParse($GitEpochText, [ref]$ParsedEpoch) -and $ParsedEpoch -ge 0) {
                $SourceDateEpoch = $ParsedEpoch
                $SourceDateOrigin = "git"
            }
        }
    } finally {
        $ErrorActionPreference = $PrevEap
    }
}

$env:SOURCE_DATE_EPOCH = $SourceDateEpoch.ToString()
$SourceDateUtc = [DateTimeOffset]::FromUnixTimeSeconds($SourceDateEpoch).UtcDateTime
Write-Host "Using SOURCE_DATE_EPOCH: $SourceDateEpoch ($($SourceDateUtc.ToString('yyyy-MM-ddTHH:mm:ssZ')), source: $SourceDateOrigin)"

$PrefixMapFlags = @("-ffile-prefix-map=$RepoRoot=.")
$RepoRootFwd = $RepoRoot -replace '\\', '/'
if ($RepoRootFwd -ne $RepoRoot) {
    $PrefixMapFlags += "-ffile-prefix-map=$RepoRootFwd=."
}

if (!(Test-Path $DistDir)) {
    New-Item -ItemType Directory -Path $DistDir | Out-Null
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

# Locate windres / llvm-windres and clang C compiler alongside clang++ first, then fall back to PATH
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

$Windres = $null
foreach ($Candidate in @("llvm-windres.exe", "windres.exe", "x86_64-w64-mingw32-windres.exe")) {
    $PathCandidate = Join-Path $ClangDir $Candidate
    if (Test-Path $PathCandidate) {
        $Windres = $PathCandidate
        break
    }
}
if (!$Windres) {
    foreach ($Cmd in @("llvm-windres", "windres", "x86_64-w64-mingw32-windres")) {
        $FoundCmd = Get-Command $Cmd -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
        if ($FoundCmd) {
            $Windres = $FoundCmd
            break
        }
    }
}
if (!$Windres) {
    throw "windres/llvm-windres not found. Install LLVM-MinGW UCRT (winget install MartinStorsjo.LLVM-MinGW.UCRT)."
}

Write-Host "Using C++ compiler: $Clang"
Write-Host "Using C compiler: $ClangC"
Write-Host "Using resource compiler: $Windres"

$RnnoiseDir = Join-Path $ProjectDir "third_party\rnnoise"
$RnnoiseInc = Join-Path $RnnoiseDir "include"
$RnnoiseSrc = Join-Path $RnnoiseDir "src"
$RnnoiseManifest = Join-Path $ProjectDir "rnnoise-sources.txt"
if (-not (Test-Path -LiteralPath $RnnoiseManifest)) {
    throw "RNNoise source manifest not found: $RnnoiseManifest"
}
$RnnoiseFiles = @(
    Get-Content -LiteralPath $RnnoiseManifest -Encoding UTF8 |
        ForEach-Object { if ($null -ne $_) { $_.TrimEnd("`r").Trim() } } |
        Where-Object { -not [string]::IsNullOrWhiteSpace($_) -and -not $_.StartsWith("#") }
)
if ($RnnoiseFiles.Count -eq 0) {
    throw "RNNoise source manifest is empty: $RnnoiseManifest"
}
$RnnoiseObjs = @()

try {
    & $Windres "-I" $SrcDir "-i" $SrcRc "-o" $ResObj "-O" "coff"
    if ($LASTEXITCODE -ne 0) {
        throw "Resource compilation failed with exit code $LASTEXITCODE"
    }
    # Zero the 4-byte COFF header TimeDateStamp (offsets 4..7) so resource objects are bit-deterministic.
    $ResBytes = [System.IO.File]::ReadAllBytes($ResObj)
    if ($ResBytes.Length -ge 20) {
        $ResBytes[4] = 0
        $ResBytes[5] = 0
        $ResBytes[6] = 0
        $ResBytes[7] = 0
        [System.IO.File]::WriteAllBytes($ResObj, $ResBytes)
    }

    foreach ($FileName in $RnnoiseFiles) {
        $CPath = Join-Path $RnnoiseSrc $FileName
        if (-not (Test-Path -LiteralPath $CPath)) {
            throw "RNNoise source file not found: $CPath"
        }
        $ObjPath = Join-Path $DistDir ("rnnoise_" + [System.IO.Path]::GetFileNameWithoutExtension($FileName) + ".o")
        $RnnoiseObjs += $ObjPath
        $CFlags = @(
            "-std=gnu99",
            "-O3",
            "-DNDEBUG",
            "-flto",
            "-ffunction-sections",
            "-fdata-sections",
            "-D_USE_MATH_DEFINES"
        ) + $PrefixMapFlags + @(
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

    $Flags = @(
        "-std=c++20",
        "-D_WIN32_WINNT=0x0A00",
        "-DWINVER=0x0A00",
        "-O3",
        "-DNDEBUG",
        "-flto",
        "-ffunction-sections",
        "-fdata-sections",
        "-fno-rtti",
        "-mwindows",
        "-municode",
        "-s",
        "-static",
        "-static-libgcc",
        "-static-libstdc++",
        "-Wl,--gc-sections",
        "-Wl,--no-insert-timestamp",
        "-Wall",
        "-Wextra",
        "-Wno-unused-parameter",
        "-Werror"
    ) + $PrefixMapFlags + @(
        "-I", $RnnoiseInc,
        $SrcMain
    ) + $RnnoiseObjs + @(
        $ResObj,
        "-o", $OutExe,
        "-lole32",
        "-luuid",
        "-lavrt",
        "-lws2_32",
        "-liphlpapi",
        "-lsetupapi",
        "-ldwmapi",
        "-luxtheme",
        "-lshell32",
        "-lcomctl32",
        "-lgdiplus",
        "-lgdi32",
        "-luser32",
        "-ladvapi32",
        "-lbcrypt",
        "-lcrypt32"
    )

    & $Clang @Flags
    if ($LASTEXITCODE -ne 0) {
        throw "Compilation failed with exit code $LASTEXITCODE"
    }
} finally {
    if (Test-Path $ResObj) {
        Remove-Item -Force $ResObj -ErrorAction SilentlyContinue
    }
    foreach ($ObjPath in $RnnoiseObjs) {
        if (Test-Path $ObjPath) {
            Remove-Item -Force $ObjPath -ErrorAction SilentlyContinue
        }
    }
}

$SizeKB = [math]::Round((Get-Item $OutExe).Length / 1KB, 1)
Write-Host "SUCCESS: Built $OutExe ($SizeKB KB)"
