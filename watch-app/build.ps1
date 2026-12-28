param(
    [string]$SdkDir = ""
)

$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjRoot = Split-Path -Parent $Root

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

$AndroidJar = (Get-ChildItem -Path (Join-Path $SdkDir "platforms") -Filter "android.jar" -Recurse | Select-Object -First 1).FullName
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
    --manifest (Join-Path $Root "AndroidManifest.xml") `
    --java $GenDir `
    --min-sdk-version 26 `
    --target-sdk-version 28 `
    --version-code 3 `
    --version-name "1.3.0" `
    (Join-Path $ResCompiled "res.zip")
if ($LASTEXITCODE -ne 0) { throw "aapt2 link failed" }

Write-Host "[3/6] Compiling Java sources (JDK --release 8)..."
$LibsDir = Join-Path $Root "libs"
$LibJars = @()
if (Test-Path $LibsDir) {
    $LibJars = @(Get-ChildItem -Path $LibsDir -Filter "*.jar" | ForEach-Object { $_.FullName })
}
$RequiredBc = @("bcprov", "bctls", "bcutil")
foreach ($prefix in $RequiredBc) {
    if (-not ($LibJars | Where-Object { (Split-Path -Leaf $_) -like "$prefix-*.jar" })) {
        throw "Missing BouncyCastle DTLS dependency ($prefix-*.jar) in $LibsDir. Place bcprov-jdk15to18, bctls-jdk15to18, and bcutil-jdk15to18 JARs in watch-app/libs/."
    }
}
$ClassPath = (@($AndroidJar) + $LibJars) -join ";"
$JavaFiles = @(Get-ChildItem -Path (Join-Path $Root "src"), $GenDir -Filter "*.java" -Recurse | ForEach-Object { $_.FullName })
& javac --release 8 -encoding UTF-8 -classpath $ClassPath -d $ClassesDir $JavaFiles
if ($LASTEXITCODE -ne 0) { throw "javac failed" }

Write-Host "[4/6] Converting bytecode & BouncyCastle DTLS libraries to DEX with d8..."
$ClassFiles = @(Get-ChildItem -Path $ClassesDir -Filter "*.class" -Recurse | ForEach-Object { $_.FullName })
$D8Inputs = @($ClassFiles) + @($LibJars)
& $D8 --min-api 26 --lib $AndroidJar --output $DexDir $D8Inputs
if ($LASTEXITCODE -ne 0) { throw "d8 failed" }

Write-Host "[5/6] Packaging DEX file(s) into APK & zipalign..."
Push-Location $DexDir
$DexFiles = @(Get-ChildItem -Filter "classes*.dex" | ForEach-Object { $_.Name })
if ($DexFiles.Count -eq 0) { Pop-Location; throw "No classes*.dex produced by d8" }
& jar uf $UnalignedApk $DexFiles
if ($LASTEXITCODE -ne 0) { Pop-Location; throw "jar uf failed" }
Pop-Location

$AlignedApk = Join-Path $BuildDir "app-aligned.apk"
& $ZipAlign -f 4 $UnalignedApk $AlignedApk
if ($LASTEXITCODE -ne 0) { throw "zipalign failed" }

Write-Host "[6/6] Signing APK..."
$Keystore = Join-Path $Root "debug.keystore"
if (-not (Test-Path $Keystore)) {
    & keytool -genkeypair -v -keystore $Keystore -storepass android -alias nomi -keypass android -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=NomiWatchMic,O=Local,C=CN"
    if ($LASTEXITCODE -ne 0) { throw "keytool failed" }
}
$FinalApk = Join-Path $BuildDir "NomiWatchMic.apk"
& $ApkSigner sign --ks $Keystore --ks-pass pass:android --key-pass pass:android --out $FinalApk $AlignedApk
if ($LASTEXITCODE -ne 0) { throw "apksigner failed" }

Write-Host "SUCCESS! Built APK: $FinalApk ($((Get-Item $FinalApk).Length) bytes)"
