$ErrorActionPreference = "Stop"

$ProjectDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$DistDir = Join-Path $ProjectDir "dist"
$OutExe = Join-Path $DistDir "NomiWatchMic.exe"
$SrcDir = Join-Path $ProjectDir "src"
$SrcMain = Join-Path $SrcDir "main.cpp"
$SrcRc = Join-Path $SrcDir "app.rc"
$ResObj = Join-Path $DistDir "app.res.o"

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

# Locate windres / llvm-windres alongside clang++ first, then fall back to PATH
$ClangDir = Split-Path -Parent $Clang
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

Write-Host "Using compiler: $Clang"
Write-Host "Using resource compiler: $Windres"

try {
    & $Windres "-I" $SrcDir "-i" $SrcRc "-o" $ResObj "-O" "coff"
    if ($LASTEXITCODE -ne 0) {
        throw "Resource compilation failed with exit code $LASTEXITCODE"
    }

    $Flags = @(
        "-std=c++20",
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
        $SrcMain,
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
        "-ladvapi32"
    )

    & $Clang @Flags
    if ($LASTEXITCODE -ne 0) {
        throw "Compilation failed with exit code $LASTEXITCODE"
    }
} finally {
    if (Test-Path $ResObj) {
        Remove-Item -Force $ResObj -ErrorAction SilentlyContinue
    }
}

$SizeKB = [math]::Round((Get-Item $OutExe).Length / 1KB, 1)
Write-Host "SUCCESS: Built $OutExe ($SizeKB KB)"
