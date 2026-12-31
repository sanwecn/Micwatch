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

$TestDir = (Resolve-Path -LiteralPath (Join-Path $Root "test")).Path
$TestDirPrefix = $TestDir.TrimEnd('\', '/') + [System.IO.Path]::DirectorySeparatorChar
$StubsDir = (Join-Path $TestDir "stubs").TrimEnd('\', '/') + [System.IO.Path]::DirectorySeparatorChar
$StubsUiDir = (Join-Path $TestDir "stubs_ui").TrimEnd('\', '/') + [System.IO.Path]::DirectorySeparatorChar

$DiscoveredTestSet = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::Ordinal)
foreach ($File in @(Get-ChildItem -LiteralPath $TestDir -Filter "*Test.java" -File -Recurse | Sort-Object FullName)) {
    if ($null -eq $File) {
        continue
    }
    $FullPath = $File.FullName
    if ($FullPath.StartsWith($StubsDir, [System.StringComparison]::OrdinalIgnoreCase) -or
        $FullPath.StartsWith($StubsUiDir, [System.StringComparison]::OrdinalIgnoreCase)) {
        continue
    }
    $RelPath = $FullPath.Substring($TestDirPrefix.Length).Replace('\', '/')
    [void]$DiscoveredTestSet.Add($RelPath)
}

$ManifestTestSet = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::Ordinal)
$DuplicateTests = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::Ordinal)
$MissingTests = New-Object 'System.Collections.Generic.HashSet[string]' ([System.StringComparer]::Ordinal)

foreach ($TestName in @($ServiceTestNames + $UiTestNames)) {
    $NormalizedName = $TestName.Replace('\', '/')
    $RelPath = "com/nomi/watchmic/$NormalizedName.java"
    if (-not $ManifestTestSet.Add($RelPath)) {
        [void]$DuplicateTests.Add($RelPath)
    }
    $DiskPath = Join-Path $TestDir ($RelPath.Replace([char]'/', [System.IO.Path]::DirectorySeparatorChar))
    if (-not (Test-Path -LiteralPath $DiskPath -PathType Leaf)) {
        [void]$MissingTests.Add($RelPath)
    }
}

$UnregisteredTests = New-Object 'System.Collections.Generic.List[string]'
foreach ($RelPath in $DiscoveredTestSet) {
    if (-not $ManifestTestSet.Contains($RelPath)) {
        $UnregisteredTests.Add($RelPath)
    }
}

$ManifestErrors = New-Object 'System.Collections.Generic.List[string]'
if ($UnregisteredTests.Count -gt 0) {
    $Sorted = @($UnregisteredTests | Sort-Object)
    $ManifestErrors.Add("  Unregistered *Test.java file(s) not listed in test-manifest.txt:`n    - " + (($Sorted | ForEach-Object { "test/$_" }) -join "`n    - "))
}
if ($DuplicateTests.Count -gt 0) {
    $Sorted = @($DuplicateTests | Sort-Object)
    $ManifestErrors.Add("  Duplicate test entries in test-manifest.txt:`n    - " + (($Sorted | ForEach-Object { "test/$_" }) -join "`n    - "))
}
if ($MissingTests.Count -gt 0) {
    $Sorted = @($MissingTests | Sort-Object)
    $ManifestErrors.Add("  Missing test file(s) listed in test-manifest.txt:`n    - " + (($Sorted | ForEach-Object { "test/$_" }) -join "`n    - "))
}
if ($ManifestErrors.Count -gt 0) {
    throw ("Watch-app test manifest completeness check failed ($ManifestPath):`n" + ($ManifestErrors -join "`n"))
}

$TotalSuites = $ServiceTestNames.Count + $UiTestNames.Count
$TotalSteps = $TotalSuites + 2

$TestSupportFile = Join-Path $Root "test\com\nomi\watchmic\TestSupport.java"

function Invoke-TestPhase {
    param(
        [string]$StubFolder,
        [string]$OutDir,
        [string]$PhaseLabel,
        [string]$ErrorPrefix,
        [string[]]$SrcFiles,
        [string[]]$TestNames,
        [int]$Step
    )

    $StubFiles = @(Get-ChildItem -Path (Join-Path $Root $StubFolder) -Filter "*.java" -Recurse | Sort-Object FullName | ForEach-Object { $_.FullName })
    $TestFiles = @($TestNames | ForEach-Object { Join-Path $Root "test\com\nomi\watchmic\$_.java" })
    $JavaFiles = @($StubFiles + $SrcFiles + $TestSupportFile + $TestFiles)

    Write-Host "[$Step/$TotalSteps] Compiling $PhaseLabel (JDK --release 8)..."
    & javac --release 8 -encoding UTF-8 $JavacXlint -Werror -d $OutDir @JavaFiles | Out-Host
    if ($LASTEXITCODE -ne 0) {
        throw "$ErrorPrefix javac failed with exit code $LASTEXITCODE"
    }
    $Step++

    foreach ($TestName in $TestNames) {
        Write-Host "[$Step/$TotalSteps] Running $TestName..."
        & java -cp $OutDir "com.nomi.watchmic.$TestName" | Out-Host
        if ($LASTEXITCODE -ne 0) {
            throw "$TestName failed with exit code $LASTEXITCODE"
        }
        $Step++
    }

    return $Step
}

$Step = 1

# ==================== PHASE 1: Service & Policy JVM Tests ====================
$Step = Invoke-TestPhase `
    -StubFolder "test\stubs" `
    -OutDir $ServiceOutDir `
    -PhaseLabel "watch-app service & policy JVM tests" `
    -ErrorPrefix "Service test" `
    -SrcFiles $ServiceSrcFiles `
    -TestNames $ServiceTestNames `
    -Step $Step

# ==================== PHASE 2: UI, Renderer & Geometry JVM Tests ====================
$Step = Invoke-TestPhase `
    -StubFolder "test\stubs_ui" `
    -OutDir $UiOutDir `
    -PhaseLabel "watch-app UI & geometry JVM tests" `
    -ErrorPrefix "UI test" `
    -SrcFiles $UiSrcFiles `
    -TestNames $UiTestNames `
    -Step $Step

Write-Host "ALL $TotalSuites WATCH-APP JVM TEST SUITES PASSED!"
