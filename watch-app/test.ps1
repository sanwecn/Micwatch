$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$OutDir = Join-Path $Root "build\test-classes"

if (Test-Path $OutDir) {
    Remove-Item -Recurse -Force $OutDir
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$StubFiles = @(Get-ChildItem -Path (Join-Path $Root "test\stubs") -Filter "*.java" -Recurse | Sort-Object FullName | ForEach-Object { $_.FullName })
$SrcFiles = @(
    (Join-Path $Root "src\com\nomi\watchmic\BridgeError.java"),
    (Join-Path $Root "src\com\nomi\watchmic\Mode.java"),
    (Join-Path $Root "src\com\nomi\watchmic\Protocol.java"),
    (Join-Path $Root "src\com\nomi\watchmic\AudioBridgeService.java")
)
$TestFiles = @(Get-ChildItem -Path (Join-Path $Root "test\com") -Filter "*.java" -Recurse | Sort-Object FullName | ForEach-Object { $_.FullName })

$JavaFiles = @($StubFiles + $SrcFiles + $TestFiles)

Write-Host "[1/4] Compiling watch-app JVM tests (JDK --release 8)..."
& javac --release 8 -encoding UTF-8 -d $OutDir @JavaFiles
if ($LASTEXITCODE -ne 0) {
    throw "javac failed with exit code $LASTEXITCODE"
}

Write-Host "[2/4] Running BatteryPercentTest..."
& java -cp $OutDir com.nomi.watchmic.BatteryPercentTest
if ($LASTEXITCODE -ne 0) {
    throw "BatteryPercentTest failed with exit code $LASTEXITCODE"
}

Write-Host "[3/4] Running AudioBridgeServiceTeardownTest..."
& java -cp $OutDir com.nomi.watchmic.AudioBridgeServiceTeardownTest
if ($LASTEXITCODE -ne 0) {
    throw "AudioBridgeServiceTeardownTest failed with exit code $LASTEXITCODE"
}

Write-Host "[4/4] Running AudioBridgeServiceErrorTest..."
& java -cp $OutDir com.nomi.watchmic.AudioBridgeServiceErrorTest
if ($LASTEXITCODE -ne 0) {
    throw "AudioBridgeServiceErrorTest failed with exit code $LASTEXITCODE"
}
