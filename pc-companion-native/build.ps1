$ErrorActionPreference = "Stop"

$ProjectDir = Split-Path -Parent $MyInvocation.MyCommand.Path
. (Join-Path $ProjectDir "common.ps1")
$DistDir = Join-Path $ProjectDir "dist"
$OutExe = Join-Path $DistDir "NomiWatchMic.exe"
$SrcDir = Join-Path $ProjectDir "src"
$SrcMain = Join-Path $SrcDir "main.cpp"
$SrcRc = Join-Path $SrcDir "app.rc"
$ResObj = Join-Path $DistDir "app.res.o"

if (!(Test-Path $DistDir)) {
    New-Item -ItemType Directory -Path $DistDir | Out-Null
}

$Toolchain = Resolve-LlvmMingwToolchain
$Clang = $Toolchain.Clang
$ClangC = $Toolchain.ClangC
$ClangDir = $Toolchain.ClangDir

# Locate windres / llvm-windres alongside clang++ first, then fall back to PATH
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
$RnnoiseFiles = @(Read-RnnoiseSourceList -ManifestPath $RnnoiseManifest)
$RnnoiseObjs = @()

try {
    & $Windres "-I" $SrcDir "-i" $SrcRc "-o" $ResObj "-O" "coff"
    if ($LASTEXITCODE -ne 0) {
        throw "Resource compilation failed with exit code $LASTEXITCODE"
    }

    $RnnoiseBuildArgs = @{
        ClangC       = $ClangC
        RnnoiseFiles = $RnnoiseFiles
        RnnoiseInc   = $RnnoiseInc
        RnnoiseSrc   = $RnnoiseSrc
        OutDir       = $DistDir
        ExtraFlags   = @("-O3", "-DNDEBUG", "-flto", "-ffunction-sections", "-fdata-sections")
    }
    $RnnoiseObjs = @(Build-RnnoiseObjects @RnnoiseBuildArgs)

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
        "-Wall",
        "-Wextra",
        "-Wno-unused-parameter",
        "-Werror",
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
