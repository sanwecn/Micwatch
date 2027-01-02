function Resolve-LlvmMingwToolchain {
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

    return [pscustomobject]@{
        Clang    = $Clang
        ClangC   = $ClangC
        ClangDir = $ClangDir
    }
}

function Read-RnnoiseSourceList {
    param(
        [Parameter(Mandatory = $true)]
        [string]$ManifestPath
    )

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

    return $RnnoiseFiles
}

function Build-RnnoiseObjects {
    [Diagnostics.CodeAnalysis.SuppressMessageAttribute(
        'PSUseSingularNouns',
        '',
        Justification = 'Builds multiple RNNoise object files; name preserved for compatibility.'
    )]
    param(
        [Parameter(Mandatory = $true)]
        [string]$ClangC,

        [Parameter(Mandatory = $true)]
        [string[]]$RnnoiseFiles,

        [Parameter(Mandatory = $true)]
        [string]$RnnoiseInc,

        [Parameter(Mandatory = $true)]
        [string]$RnnoiseSrc,

        [Parameter(Mandatory = $true)]
        [string]$OutDir,

        [string[]]$ExtraFlags = @()
    )

    $RnnoiseObjs = @()
    try {
        foreach ($FileName in $RnnoiseFiles) {
            $CPath = Join-Path $RnnoiseSrc $FileName
            if (-not (Test-Path -LiteralPath $CPath)) {
                throw "RNNoise source file not found: $CPath"
            }
            $ObjPath = Join-Path $OutDir ("rnnoise_" + [System.IO.Path]::GetFileNameWithoutExtension($FileName) + ".o")
            $RnnoiseObjs += $ObjPath
            $CFlags = @("-std=gnu99")
            if ($ExtraFlags) {
                $CFlags += $ExtraFlags
            }
            $CFlags += @(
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
    } catch {
        foreach ($ObjPath in $RnnoiseObjs) {
            if (Test-Path -LiteralPath $ObjPath) {
                Remove-Item -LiteralPath $ObjPath -Force -ErrorAction SilentlyContinue
            }
        }
        throw
    }

    return $RnnoiseObjs
}
