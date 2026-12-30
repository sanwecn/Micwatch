param(
    [string]$SdkDir = "",
    [switch]$Release
)

$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjRoot = Split-Path -Parent $Root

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

$PreferredJar = Join-Path $SdkDir "platforms\android-28\android.jar"
if (Test-Path -LiteralPath $PreferredJar -PathType Leaf) {
    $AndroidJar = $PreferredJar
} else {
    $AndroidJar = (Get-ChildItem -Path (Join-Path $SdkDir "platforms") -Filter "android.jar" -Recurse | Select-Object -First 1).FullName
}
$Aapt2 = (Get-ChildItem -Path (Join-Path $SdkDir "build-tools") -Filter "aapt2.exe" -Recurse | Select-Object -First 1).FullName
$BtDir = Split-Path -Parent $Aapt2
$D8 = Join-Path $BtDir "d8.bat"
$ZipAlign = Join-Path $BtDir "zipalign.exe"
$ApkSigner = Join-Path $BtDir "apksigner.bat"

if (-not $AndroidJar -or -not $Aapt2) {
    throw "Android SDK tools not found under $SdkDir"
}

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
$JavaFiles = @(Get-ChildItem -Path (Join-Path $Root "src"), $GenDir -Filter "*.java" -Recurse | ForEach-Object { $_.FullName })
& javac --release 8 -encoding UTF-8 $JavacXlint -Werror -classpath $AndroidJar -d $ClassesDir $JavaFiles
if ($LASTEXITCODE -ne 0) { throw "javac failed" }

Write-Host "[4/6] Converting bytecode to DEX with d8..."
$ClassFiles = @(Get-ChildItem -Path $ClassesDir -Filter "*.class" -Recurse | ForEach-Object { $_.FullName })
& $D8 --min-api 26 --lib $AndroidJar --output $DexDir $ClassFiles
if ($LASTEXITCODE -ne 0) { throw "d8 failed" }

Write-Host "[5/6] Packaging classes.dex into APK & zipalign..."
Push-Location $DexDir
& jar uf $UnalignedApk "classes.dex"
if ($LASTEXITCODE -ne 0) { Pop-Location; throw "jar uf failed" }
Pop-Location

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
