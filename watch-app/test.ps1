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

$ManifestPath = Join-Path $Root "test\test-manifest.txt"
if (-not (Test-Path -LiteralPath $ManifestPath)) {
    throw "Watch-app test manifest not found: $ManifestPath"
}

$ManifestSections = @{
    service_sources = New-Object 'System.Collections.Generic.List[string]'
    service_tests   = New-Object 'System.Collections.Generic.List[string]'
    ui_sources      = New-Object 'System.Collections.Generic.List[string]'
    ui_tests        = New-Object 'System.Collections.Generic.List[string]'
}

$CurrentSection = $null
foreach ($RawLine in @(Get-Content -LiteralPath $ManifestPath -Encoding UTF8)) {
    if ($null -eq $RawLine) {
        continue
    }
    $Line = $RawLine.TrimEnd("`r").Trim()
    if ([string]::IsNullOrWhiteSpace($Line) -or $Line.StartsWith("#")) {
        continue
    }
    if ($Line -match '^\[([^\]]+)\]$') {
        $SectionName = $Matches[1].Trim()
        if (-not $ManifestSections.ContainsKey($SectionName)) {
            throw "Unknown section '[$SectionName]' in watch-app test manifest: $ManifestPath"
        }
        $CurrentSection = $SectionName
        continue
    }
    if ([string]::IsNullOrEmpty($CurrentSection)) {
        throw "Manifest entry '$Line' appears before any section header in: $ManifestPath"
    }
    $ManifestSections[$CurrentSection].Add($Line)
}

foreach ($RequiredSection in @("service_sources", "service_tests", "ui_sources", "ui_tests")) {
    if ($ManifestSections[$RequiredSection].Count -eq 0) {
        throw "Required section '[$RequiredSection]' is missing or empty in watch-app test manifest: $ManifestPath"
    }
}

$ServiceSrcFiles = @($ManifestSections["service_sources"] | ForEach-Object { Join-Path $Root ($_.Replace([char]'/', [System.IO.Path]::DirectorySeparatorChar)) })
$ServiceTestNames = @($ManifestSections["service_tests"].ToArray())
$UiSrcFiles = @($ManifestSections["ui_sources"] | ForEach-Object { Join-Path $Root ($_.Replace([char]'/', [System.IO.Path]::DirectorySeparatorChar)) })
$UiTestNames = @($ManifestSections["ui_tests"].ToArray())

$TotalSuites = $ServiceTestNames.Count + $UiTestNames.Count
$TotalSteps = $TotalSuites + 2

# ==================== PHASE 1: Service & Policy JVM Tests ====================
$ServiceStubFiles = @(Get-ChildItem -Path (Join-Path $Root "test\stubs") -Filter "*.java" -Recurse | Sort-Object FullName | ForEach-Object { $_.FullName })
$TestSupportFile = Join-Path $Root "test\com\nomi\watchmic\TestSupport.java"
$ServiceTestSupportFile = Join-Path $Root "test\com\nomi\watchmic\ServiceTestSupport.java"
$ServiceTestFiles = @($ServiceTestNames | ForEach-Object { Join-Path $Root "test\com\nomi\watchmic\$_.java" })
$ServiceJavaFiles = @($ServiceStubFiles + $ServiceSrcFiles + $TestSupportFile + $ServiceTestSupportFile + $ServiceTestFiles)

Write-Host "[1/$TotalSteps] Compiling watch-app service & policy JVM tests (JDK --release 8)..."
& javac --release 8 -encoding UTF-8 $JavacXlint -Werror -d $ServiceOutDir @ServiceJavaFiles
if ($LASTEXITCODE -ne 0) {
    throw "Service test javac failed with exit code $LASTEXITCODE"
}

$Step = 2
foreach ($TestName in $ServiceTestNames) {
    Write-Host "[$Step/$TotalSteps] Running $TestName..."
    & java -cp $ServiceOutDir "com.nomi.watchmic.$TestName"
    if ($LASTEXITCODE -ne 0) {
        throw "$TestName failed with exit code $LASTEXITCODE"
    }
    $Step++
}

# ==================== PHASE 2: UI, Renderer & Geometry JVM Tests ====================
$UiStubFiles = @(Get-ChildItem -Path (Join-Path $Root "test\stubs_ui") -Filter "*.java" -Recurse | Sort-Object FullName | ForEach-Object { $_.FullName })
$UiTestFiles = @($UiTestNames | ForEach-Object { Join-Path $Root "test\com\nomi\watchmic\$_.java" })
$UiJavaFiles = @($UiStubFiles + $UiSrcFiles + $TestSupportFile + $UiTestFiles)

Write-Host "[$Step/$TotalSteps] Compiling watch-app UI & geometry JVM tests (JDK --release 8)..."
& javac --release 8 -encoding UTF-8 $JavacXlint -Werror -d $UiOutDir @UiJavaFiles
if ($LASTEXITCODE -ne 0) {
    throw "UI test javac failed with exit code $LASTEXITCODE"
}
$Step++

foreach ($TestName in $UiTestNames) {
    Write-Host "[$Step/$TotalSteps] Running $TestName..."
    & java -cp $UiOutDir "com.nomi.watchmic.$TestName"
    if ($LASTEXITCODE -ne 0) {
        throw "$TestName failed with exit code $LASTEXITCODE"
    }
    $Step++
}

Write-Host "ALL $TotalSuites WATCH-APP JVM TEST SUITES PASSED!"
