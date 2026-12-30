$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$ServiceOutDir = Join-Path $Root "build\test-classes-service"
$UiOutDir = Join-Path $Root "build\test-classes-ui"

foreach ($Dir in @($ServiceOutDir, $UiOutDir)) {
    if (Test-Path $Dir) {
        Remove-Item -Recurse -Force $Dir
    }
    New-Item -ItemType Directory -Force -Path $Dir | Out-Null
}

$JavacXlint = "-Xlint:all,-options"
$JavacLintHelp = (& javac --help-lint) -join "`n"
if ($LASTEXITCODE -eq 0 -and $JavacLintHelp -match '\bthis-escape\b') {
    $JavacXlint = "$JavacXlint,-this-escape"
}

# ==================== PHASE 1: Service & Policy JVM Tests ====================
$ServiceStubFiles = @(Get-ChildItem -Path (Join-Path $Root "test\stubs") -Filter "*.java" -Recurse | Sort-Object FullName | ForEach-Object { $_.FullName })
$ServiceSrcFiles = @(
    (Join-Path $Root "src\com\nomi\watchmic\WatchStrings.java"),
    (Join-Path $Root "src\com\nomi\watchmic\Mode.java"),
    (Join-Path $Root "src\com\nomi\watchmic\Skin.java"),
    (Join-Path $Root "src\com\nomi\watchmic\Protocol.java"),
    (Join-Path $Root "src\com\nomi\watchmic\BridgeError.java"),
    (Join-Path $Root "src\com\nomi\watchmic\WatchPolicy.java"),
    (Join-Path $Root "src\com\nomi\watchmic\MicGainDebouncer.java"),
    (Join-Path $Root "src\com\nomi\watchmic\WifiCrypto.java"),
    (Join-Path $Root "src\com\nomi\watchmic\WifiKeyStore.java"),
    (Join-Path $Root "src\com\nomi\watchmic\PresenceLightDetector.java"),
    (Join-Path $Root "src\com\nomi\watchmic\BarometerDoorDetector.java"),
    (Join-Path $Root "src\com\nomi\watchmic\AudioBridgeService.java")
)
$ServiceTestNames = @(
    "WatchStringsTest",
    "BatteryPercentTest",
    "AudioBridgeServiceTeardownTest",
    "PowerAndUsbGuardTest",
    "AdaptiveTimeoutRegressionTest",
    "AudioBridgeServiceErrorTest",
    "WifiPairingTest",
    "UsbPeerUidAuthTest",
    "WifiCryptoTest",
    "AudioBridgeNotificationTest",
    "WatchTelemetryTest",
    "PresenceLightDetectorTest",
    "BarometerDoorDetectorTest",
    "AudioBridgeDspTest",
    "CrownControllerTest"
)
$TestSupportFile = Join-Path $Root "test\com\nomi\watchmic\TestSupport.java"
$ServiceTestFiles = @($ServiceTestNames | ForEach-Object { Join-Path $Root "test\com\nomi\watchmic\$_.java" })
$ServiceJavaFiles = @($ServiceStubFiles + $ServiceSrcFiles + $TestSupportFile + $ServiceTestFiles)

Write-Host "[1/23] Compiling watch-app service & policy JVM tests (JDK --release 8)..."
& javac --release 8 -encoding UTF-8 $JavacXlint -Werror -d $ServiceOutDir @ServiceJavaFiles
if ($LASTEXITCODE -ne 0) {
    throw "Service test javac failed with exit code $LASTEXITCODE"
}

$Step = 2
foreach ($TestName in $ServiceTestNames) {
    Write-Host "[$Step/23] Running $TestName..."
    & java -cp $ServiceOutDir "com.nomi.watchmic.$TestName"
    if ($LASTEXITCODE -ne 0) {
        throw "$TestName failed with exit code $LASTEXITCODE"
    }
    $Step++
}

# ==================== PHASE 2: UI, Renderer & Geometry JVM Tests ====================
$UiStubFiles = @(Get-ChildItem -Path (Join-Path $Root "test\stubs_ui") -Filter "*.java" -Recurse | Sort-Object FullName | ForEach-Object { $_.FullName })
$UiSrcFiles = @(
    (Join-Path $Root "src\com\nomi\watchmic\WatchStrings.java"),
    (Join-Path $Root "src\com\nomi\watchmic\Mode.java"),
    (Join-Path $Root "src\com\nomi\watchmic\Skin.java"),
    (Join-Path $Root "src\com\nomi\watchmic\Protocol.java"),
    (Join-Path $Root "src\com\nomi\watchmic\BridgeError.java"),
    (Join-Path $Root "src\com\nomi\watchmic\BloubCloudRenderer.java"),
    (Join-Path $Root "src\com\nomi\watchmic\WatchOverlayView.java"),
    (Join-Path $Root "src\com\nomi\watchmic\ModePickerView.java"),
    (Join-Path $Root "src\com\nomi\watchmic\WifiPairingView.java"),
    (Join-Path $Root "src\com\nomi\watchmic\RecoveryOverlayView.java"),
    (Join-Path $Root "src\com\nomi\watchmic\NomiFaceView.java")
)
$UiTestNames = @(
    "WatchLayoutGeometryTest",
    "GestureHintLogicTest",
    "BloubCloudRendererTest",
    "ModePickerViewTest",
    "WifiPairingViewTest",
    "AdaptiveFrameRateTest"
)
$UiTestFiles = @($UiTestNames | ForEach-Object { Join-Path $Root "test\com\nomi\watchmic\$_.java" })
$UiJavaFiles = @($UiStubFiles + $UiSrcFiles + $TestSupportFile + $UiTestFiles)

Write-Host "[$Step/23] Compiling watch-app UI & geometry JVM tests (JDK --release 8)..."
& javac --release 8 -encoding UTF-8 $JavacXlint -Werror -d $UiOutDir @UiJavaFiles
if ($LASTEXITCODE -ne 0) {
    throw "UI test javac failed with exit code $LASTEXITCODE"
}
$Step++

foreach ($TestName in $UiTestNames) {
    Write-Host "[$Step/23] Running $TestName..."
    & java -cp $UiOutDir "com.nomi.watchmic.$TestName"
    if ($LASTEXITCODE -ne 0) {
        throw "$TestName failed with exit code $LASTEXITCODE"
    }
    $Step++
}

Write-Host "ALL 21 WATCH-APP JVM TEST SUITES PASSED!"
