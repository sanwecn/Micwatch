$ErrorActionPreference = "Stop"

$ProjectDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$DistDir = Join-Path $ProjectDir "dist"
$OutExe = Join-Path $DistDir "NomiWatchMic.exe"
$SrcDir = Join-Path $ProjectDir "src"
$SrcMain = Join-Path $SrcDir "main.cpp"
$SrcRc = Join-Path $SrcDir "app.rc"
$ObjRes = Join-Path $DistDir "app.res.o"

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

# Locate llvm-windres (prefer sibling of clang++, then PATH, then WinGet LLVM-MinGW)
$ClangDir = Split-Path -Parent $Clang
$Windres = Join-Path $ClangDir "llvm-windres.exe"
if (!(Test-Path $Windres)) {
    $Windres = Get-Command llvm-windres -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
}
if (!$Windres) {
    $Windres = Get-Command windres -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
}
if (!$Windres) {
    $FoundWr = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\MartinStorsjo.LLVM-MinGW*" -Recurse -Filter "llvm-windres.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($FoundWr) {
        $Windres = $FoundWr.FullName
    }
}
if (!$Windres) {
    throw "llvm-windres not found. Install LLVM-MinGW UCRT (winget install MartinStorsjo.LLVM-MinGW.UCRT)."
}

Write-Host "Using compiler: $Clang"
Write-Host "Using resource compiler: $Windres"

& $Windres "-I" $SrcDir "-i" $SrcRc "-o" $ObjRes "-O" "coff"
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
    $ObjRes,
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
$CompileExit = $LASTEXITCODE
if (Test-Path $ObjRes) {
    Remove-Item $ObjRes -Force -ErrorAction SilentlyContinue
}
if ($CompileExit -ne 0) {
    throw "Compilation failed with exit code $CompileExit"
}

$SizeKB = [math]::Round((Get-Item $OutExe).Length / 1KB, 1)
Write-Host "SUCCESS: Built $OutExe ($SizeKB KB)"
