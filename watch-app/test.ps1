$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$OutDir = Join-Path $Root "build\test-classes"

if (Test-Path $OutDir) {
    Remove-Item -Recurse -Force $OutDir
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$StubFiles = @(Get-ChildItem -Path (Join-Path $Root "test\stubs") -Filter "*.java" -Recurse | Sort-Object FullName | ForEach-Object { $_.FullName })
$SrcFiles = @(
    (Join-Path $Root "src\com\nomi\watchmic\Mode.java"),
    (Join-Path $Root "src\com\nomi\watchmic\Skin.java"),
    (Join-Path $Root "src\com\nomi\watchmic\Protocol.java"),
    (Join-Path $Root "src\com\nomi\watchmic\AudioBridgeService.java"),
    (Join-Path $Root "src\com\nomi\watchmic\BloubCloudRenderer.java"),
    (Join-Path $Root "src\com\nomi\watchmic\ModePickerView.java")
)
$TestFiles = @(Get-ChildItem -Path (Join-Path $Root "test\com") -Filter "*.java" -Recurse | Sort-Object FullName | ForEach-Object { $_.FullName })

$JavaFiles = @($StubFiles + $SrcFiles + $TestFiles)

Write-Host "[1/5] Compiling watch-app JVM tests (JDK --release 8)..."
& javac --release 8 -encoding UTF-8 -d $OutDir @JavaFiles
if ($LASTEXITCODE -ne 0) {
    throw "javac failed with exit code $LASTEXITCODE"
}

Write-Host "[2/5] Running BatteryPercentTest..."
& java -cp $OutDir com.nomi.watchmic.BatteryPercentTest
if ($LASTEXITCODE -ne 0) {
    throw "BatteryPercentTest failed with exit code $LASTEXITCODE"
}

Write-Host "[3/5] Running AudioBridgeServiceTeardownTest..."
& java -cp $OutDir com.nomi.watchmic.AudioBridgeServiceTeardownTest
if ($LASTEXITCODE -ne 0) {
    throw "AudioBridgeServiceTeardownTest failed with exit code $LASTEXITCODE"
}

Write-Host "[4/5] Running BloubCloudRendererTest..."
& java -cp $OutDir com.nomi.watchmic.BloubCloudRendererTest
if ($LASTEXITCODE -ne 0) {
    throw "BloubCloudRendererTest failed with exit code $LASTEXITCODE"
}

Write-Host "[5/5] Running ModePickerViewTest..."
& java -cp $OutDir com.nomi.watchmic.ModePickerViewTest
if ($LASTEXITCODE -ne 0) {
    throw "ModePickerViewTest failed with exit code $LASTEXITCODE"
}
