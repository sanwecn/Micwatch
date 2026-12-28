$ErrorActionPreference = "Stop"

$ProjectDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$DistDir = Join-Path $ProjectDir "dist"
$OutExe = Join-Path $DistDir "NomiWatchMic.exe"
$SrcMain = Join-Path $ProjectDir "src\main.cpp"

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

Write-Host "Using compiler: $Clang"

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
    "-o", $OutExe,
    "-lole32",
    "-loleacc",
    "-loleaut32",
    "-luuid",
    "-lavrt",
    "-lws2_32",
    "-liphlpapi",
    "-lsetupapi",
    "-ldwmapi",
    "-luxtheme",
    "-lshell32",
    "-lcomctl32",
    "-lgdi32",
    "-luser32",
    "-ladvapi32"
)

& $Clang @Flags
if ($LASTEXITCODE -ne 0) {
    throw "Compilation failed with exit code $LASTEXITCODE"
}

$SizeKB = [math]::Round((Get-Item $OutExe).Length / 1KB, 1)
Write-Host "SUCCESS: Built $OutExe ($SizeKB KB)"
