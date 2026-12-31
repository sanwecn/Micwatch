param(
    [string]$SdkDir = "",
    [string]$BuildToolsVersion = $env:ANDROID_BUILD_TOOLS_VERSION,
    [switch]$Release
)

$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjRoot = Split-Path -Parent $Root

# Resolve SOURCE_DATE_EPOCH: environment variable -> git commit timestamp -> fixed UTC fallback (2024-01-01T00:00:00Z)
$DefaultSourceDateEpoch = [int64]1704067200
$MinZipEpoch = [int64]315532800 # 1980-01-01T00:00:00Z (minimum DOS ZIP timestamp)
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
        $GitEpochOut = & git -C $ProjRoot log -1 --format=%ct 2>$null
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
$ZipTimestampEpoch = if ($SourceDateEpoch -lt $MinZipEpoch) { $MinZipEpoch } else { $SourceDateEpoch }
$SourceDateUtc = [DateTimeOffset]::FromUnixTimeSeconds($ZipTimestampEpoch).UtcDateTime
Write-Host "Using SOURCE_DATE_EPOCH: $SourceDateEpoch ($($SourceDateUtc.ToString('yyyy-MM-ddTHH:mm:ssZ')), source: $SourceDateOrigin)"

$ReleaseEnvVars = @(
    "ANDROID_KEYSTORE_PATH",
    "ANDROID_KEYSTORE_PASSWORD",
    "ANDROID_KEY_ALIAS",
    "ANDROID_KEY_PASSWORD"
)
$ProvidedReleaseEnvVars = @($ReleaseEnvVars | Where-Object { -not [string]::IsNullOrWhiteSpace([Environment]::GetEnvironmentVariable($_)) })
$UseReleaseSigning = $Release.IsPresent -or ($ProvidedReleaseEnvVars.Count -gt 0)

if ($UseReleaseSigning) {
    $MissingVars = @($ReleaseEnvVars | Where-Object { [string]::IsNullOrWhiteSpace([Environment]::GetEnvironmentVariable($_)) })
    if ($MissingVars.Count -gt 0) {
        throw "Release signing requires environment variables: $($MissingVars -join ', ')"
    }
    if (-not (Test-Path -LiteralPath $env:ANDROID_KEYSTORE_PATH -PathType Leaf)) {
        throw "Release keystore file not found at ANDROID_KEYSTORE_PATH: $($env:ANDROID_KEYSTORE_PATH)"
    }
}

$ManifestPath = Join-Path $Root "AndroidManifest.xml"
if (-not (Test-Path -LiteralPath $ManifestPath -PathType Leaf)) {
    throw "AndroidManifest.xml not found at $ManifestPath"
}
[xml]$ManifestXml = Get-Content -LiteralPath $ManifestPath -Raw -Encoding UTF8
$AndroidNs = "http://schemas.android.com/apk/res/android"
$VersionCode = $ManifestXml.manifest.GetAttribute("versionCode", $AndroidNs)
$VersionName = $ManifestXml.manifest.GetAttribute("versionName", $AndroidNs)
if ([string]::IsNullOrWhiteSpace($VersionCode) -or ($VersionCode -notmatch '^\d+$')) {
    throw "Invalid or missing android:versionCode in $ManifestPath"
}
if ([string]::IsNullOrWhiteSpace($VersionName)) {
    throw "Missing android:versionName in $ManifestPath"
}
Write-Host "Building watch-app version $VersionName (versionCode $VersionCode)..."

if (-not $SdkDir) {
    $Candidates = @(
        (Join-Path $ProjRoot "tools\android-sdk"),
        $env:ANDROID_SDK_ROOT,
        $env:ANDROID_HOME,
        (Join-Path $env:LOCALAPPDATA "Android\Sdk")
    )
    foreach ($c in $Candidates) {
        if ($c -and (Test-Path (Join-Path $c "platforms")) -and (Test-Path (Join-Path $c "build-tools"))) {
            $SdkDir = $c
            break
        }
    }
}
if (-not $SdkDir) {
    $SdkDir = Join-Path $ProjRoot "tools\android-sdk"
}

$ApiLevel = if (-not [string]::IsNullOrWhiteSpace($env:ANDROID_API_LEVEL)) { $env:ANDROID_API_LEVEL.Trim() } else { "28" }
$PreferredJar = Join-Path $SdkDir "platforms\android-$ApiLevel\android.jar"
if (Test-Path -LiteralPath $PreferredJar -PathType Leaf) {
    $AndroidJar = $PreferredJar
} else {
    $AndroidJar = (Get-ChildItem -Path (Join-Path $SdkDir "platforms") -Filter "android.jar" -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1).FullName
}

$BuildToolsRoot = Join-Path $SdkDir "build-tools"
$BuildToolsVersion = if ($null -ne $BuildToolsVersion) { $BuildToolsVersion.Trim() } else { "" }

if (-not [string]::IsNullOrWhiteSpace($BuildToolsVersion)) {
    $Aapt2 = Join-Path (Join-Path $BuildToolsRoot $BuildToolsVersion) "aapt2.exe"
    if (-not (Test-Path -LiteralPath $Aapt2 -PathType Leaf)) {
        throw "Requested Android build-tools version '$BuildToolsVersion' not found (missing $Aapt2)."
    }
} else {
    $PreferredBuildToolsVersion = "34.0.0"
    $PreferredAapt2 = Join-Path (Join-Path $BuildToolsRoot $PreferredBuildToolsVersion) "aapt2.exe"
    if (Test-Path -LiteralPath $PreferredAapt2 -PathType Leaf) {
        $Aapt2 = $PreferredAapt2
    } elseif (Test-Path -LiteralPath $BuildToolsRoot -PathType Container) {
        $BuildToolsCandidates = @(
            Get-ChildItem -LiteralPath $BuildToolsRoot -Directory -ErrorAction SilentlyContinue |
                Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName "aapt2.exe") -PathType Leaf } |
                Sort-Object -Descending -Property `
                    @{
                        Expression = {
                            $v = $null
                            if ([System.Version]::TryParse(($_.Name -replace '-.*$', ''), [ref]$v)) { $v } else { New-Object System.Version 0, 0 }
                        }
                    }, `
                    @{ Expression = { $_.Name -notmatch '-' } }, `
                    @{ Expression = { $_.Name } }
        )
        if ($BuildToolsCandidates.Count -gt 0) {
            $Aapt2 = Join-Path $BuildToolsCandidates[0].FullName "aapt2.exe"
        } else {
            $Aapt2 = $null
        }
    } else {
        $Aapt2 = $null
    }
}

if (-not $AndroidJar -or -not $Aapt2) {
    throw "Android SDK tools not found under $SdkDir"
}

$BtDir = Split-Path -Parent $Aapt2
$D8 = Join-Path $BtDir "d8.bat"
$ZipAlign = Join-Path $BtDir "zipalign.exe"
$ApkSigner = Join-Path $BtDir "apksigner.bat"

Write-Host "Using Android SDK: $SdkDir"
Write-Host "Using Android platform: $AndroidJar"
Write-Host "Using Android build-tools: $BtDir"

$BuildDir = Join-Path $Root "build"
$ResCompiled = Join-Path $BuildDir "res_compiled"
$GenDir = Join-Path $BuildDir "gen"
$ClassesDir = Join-Path $BuildDir "classes"
$DexDir = Join-Path $BuildDir "dex"

if (Test-Path $BuildDir) { Remove-Item -Recurse -Force $BuildDir }
New-Item -ItemType Directory -Force -Path $ResCompiled, $GenDir, $ClassesDir, $DexDir | Out-Null

Write-Host "[1/6] Compiling resources with aapt2..."
& $Aapt2 compile --dir (Join-Path $Root "res") -o (Join-Path $ResCompiled "res.zip")
if ($LASTEXITCODE -ne 0) { throw "aapt2 compile failed" }

Write-Host "[2/6] Linking resources & generating R.java..."
$UnalignedApk = Join-Path $BuildDir "app-unaligned.apk"
& $Aapt2 link `
    -o $UnalignedApk `
    -I $AndroidJar `
    --manifest $ManifestPath `
    --java $GenDir `
    --min-sdk-version 26 `
    --target-sdk-version 28 `
    --version-code $VersionCode `
    --version-name $VersionName `
    (Join-Path $ResCompiled "res.zip")
if ($LASTEXITCODE -ne 0) { throw "aapt2 link failed" }

Write-Host "[3/6] Compiling Java sources (JDK --release 8)..."
$JavacXlint = "-Xlint:all,-options"
$JavacLintHelp = (& javac --help-lint) -join "`n"
if ($LASTEXITCODE -eq 0 -and $JavacLintHelp -match '\bthis-escape\b') {
    $JavacXlint = "$JavacXlint,-this-escape"
}
$JavaFiles = [string[]]@(Get-ChildItem -Path (Join-Path $Root "src"), $GenDir -Filter "*.java" -Recurse | ForEach-Object { $_.FullName })
[Array]::Sort($JavaFiles, [System.StringComparer]::Ordinal)
& javac --release 8 -encoding UTF-8 $JavacXlint -Werror -classpath $AndroidJar -d $ClassesDir $JavaFiles
if ($LASTEXITCODE -ne 0) { throw "javac failed" }

Write-Host "[4/6] Converting bytecode to DEX with d8..."
# d8.bat expands its arguments through cmd.exe, which limits the command line to 8191 characters.
$ClassesJar = Join-Path $BuildDir "classes.jar"
$ClassesDirFull = (Resolve-Path -LiteralPath $ClassesDir).ProviderPath.TrimEnd('\', '/')
$ClassFileItems = @(Get-ChildItem -LiteralPath $ClassesDirFull -File -Recurse)
foreach ($Item in $ClassFileItems) {
    $Item.LastWriteTimeUtc = $SourceDateUtc
}
$ClassRelPaths = [string[]]@(
    $ClassFileItems | ForEach-Object {
        $_.FullName.Substring($ClassesDirFull.Length + 1) -replace '\\', '/'
    }
)
[Array]::Sort($ClassRelPaths, [System.StringComparer]::Ordinal)
$ClassesListPath = Join-Path $BuildDir "classes.list"
[System.IO.File]::WriteAllLines($ClassesListPath, $ClassRelPaths, (New-Object System.Text.UTF8Encoding($false)))

Push-Location $ClassesDirFull
try {
    & jar "-J-Duser.timezone=UTC" cfM $ClassesJar "@$ClassesListPath"
    if ($LASTEXITCODE -ne 0) { throw "jar cf classes.jar failed" }
} finally {
    Pop-Location
}
& $D8 --min-api 26 --lib $AndroidJar --output $DexDir $ClassesJar
if ($LASTEXITCODE -ne 0) { throw "d8 failed" }

Write-Host "[5/6] Packaging classes.dex into APK & zipalign..."
$ClassesDexPath = Join-Path $DexDir "classes.dex"
(Get-Item -LiteralPath $ClassesDexPath).LastWriteTimeUtc = $SourceDateUtc
(Get-Item -LiteralPath $UnalignedApk).LastWriteTimeUtc = $SourceDateUtc
Push-Location $DexDir
try {
    & jar "-J-Duser.timezone=UTC" uf $UnalignedApk "classes.dex"
    if ($LASTEXITCODE -ne 0) { throw "jar uf failed" }
} finally {
    Pop-Location
}

$AlignedApk = Join-Path $BuildDir "app-aligned.apk"
& $ZipAlign -f 4 $UnalignedApk $AlignedApk
if ($LASTEXITCODE -ne 0) { throw "zipalign failed" }

$FinalApk = Join-Path $BuildDir "NomiWatchMic.apk"
if ($UseReleaseSigning) {
    Write-Host "[6/6] Signing APK (release keystore)..."
    & $ApkSigner sign `
        --ks $env:ANDROID_KEYSTORE_PATH `
        --ks-key-alias $env:ANDROID_KEY_ALIAS `
        --ks-pass env:ANDROID_KEYSTORE_PASSWORD `
        --key-pass env:ANDROID_KEY_PASSWORD `
        --out $FinalApk `
        $AlignedApk
    if ($LASTEXITCODE -ne 0) { throw "apksigner failed" }
} else {
    Write-Host "[6/6] Signing APK (local debug keystore)..."
    $Keystore = Join-Path $Root "debug.keystore"
    if (-not (Test-Path $Keystore)) {
        & keytool -genkeypair -v -keystore $Keystore -storepass android -alias nomi -keypass android -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=NomiWatchMic,O=Local,C=CN"
        if ($LASTEXITCODE -ne 0) { throw "keytool failed" }
    }
    & $ApkSigner sign --ks $Keystore --ks-pass pass:android --key-pass pass:android --out $FinalApk $AlignedApk
    if ($LASTEXITCODE -ne 0) { throw "apksigner failed" }
}

Write-Host "SUCCESS! Built APK: $FinalApk ($((Get-Item $FinalApk).Length) bytes)"
