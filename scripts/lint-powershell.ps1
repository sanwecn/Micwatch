<#
.SYNOPSIS
    Run PowerShell AST syntax parsing and PSScriptAnalyzer checks across repository *.ps1 files.
.DESCRIPTION
    Validates passed PowerShell script paths (or all repository *.ps1 scripts when no paths are given)
    using [System.Management.Automation.Language.Parser]::ParseFile and Invoke-ScriptAnalyzer with
    the repository's PSScriptAnalyzerSettings.psd1 configuration.
#>
param(
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$Paths
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$PinnedVersion = '1.25.0'
$RequiredVersion = [version]$PinnedVersion
$RepoRoot = Split-Path -Parent $PSScriptRoot
$SettingsPath = Join-Path $RepoRoot 'PSScriptAnalyzerSettings.psd1'

if (-not (Test-Path -LiteralPath $SettingsPath -PathType Leaf)) {
    [Console]::Error.WriteLine("ERROR: PSScriptAnalyzer settings file not found: $SettingsPath")
    exit 1
}

$InstalledModules = @(Get-Module -ListAvailable -Name PSScriptAnalyzer)
$AnalyzerModule = $InstalledModules | Where-Object { $_.Version -eq $RequiredVersion } | Select-Object -First 1
if ($null -eq $AnalyzerModule) {
    if ($InstalledModules.Count -gt 0) {
        $FoundVersions = ($InstalledModules | Sort-Object Version -Descending | ForEach-Object { $_.Version.ToString() } | Select-Object -Unique) -join ', '
        [Console]::Error.WriteLine("ERROR: Required PowerShell module `"PSScriptAnalyzer`" version $PinnedVersion is not installed (found: $FoundVersions).")
    } else {
        [Console]::Error.WriteLine("ERROR: Required PowerShell module `"PSScriptAnalyzer`" version $PinnedVersion is not installed.")
    }
    [Console]::Error.WriteLine("Install it with: Install-Module -Name PSScriptAnalyzer -RequiredVersion $PinnedVersion -Scope CurrentUser -Repository PSGallery")
    exit 1
}

Remove-Module -Name PSScriptAnalyzer -Force -ErrorAction SilentlyContinue
Import-Module -Name PSScriptAnalyzer -RequiredVersion $PinnedVersion -Force -ErrorAction Stop

$ExcludedDirs = @('.git', 'tools', 'build', 'dist')
$TargetFiles = New-Object 'System.Collections.Generic.List[string]'

if ($null -ne $Paths -and $Paths.Count -gt 0) {
    foreach ($RawPath in $Paths) {
        if ([string]::IsNullOrWhiteSpace($RawPath)) {
            continue
        }
        $ResolvedPath = if ([System.IO.Path]::IsPathRooted($RawPath)) {
            [System.IO.Path]::GetFullPath($RawPath)
        } else {
            [System.IO.Path]::GetFullPath((Join-Path (Get-Location).ProviderPath $RawPath))
        }
        if (-not (Test-Path -LiteralPath $ResolvedPath -PathType Leaf)) {
            [Console]::Error.WriteLine("ERROR: PowerShell script not found: $RawPath")
            exit 1
        }
        $TargetFiles.Add($ResolvedPath)
    }
} else {
    $Discovered = @(Get-ChildItem -LiteralPath $RepoRoot -Filter '*.ps1' -File -Recurse | Sort-Object FullName)
    foreach ($File in $Discovered) {
        $RelPath = [System.IO.Path]::GetRelativePath($RepoRoot, $File.FullName).Replace('\', '/')
        $Segments = $RelPath.Split('/')
        $Skip = $false
        foreach ($Segment in $Segments) {
            if ($ExcludedDirs -contains $Segment) {
                $Skip = $true
                break
            }
        }
        if (-not $Skip) {
            $TargetFiles.Add($File.FullName)
        }
    }
}

if ($TargetFiles.Count -eq 0) {
    Write-Host 'PowerShell lint: no .ps1 files to check.'
    exit 0
}

$IssueCount = 0

foreach ($FilePath in $TargetFiles) {
    $DisplayPath = [System.IO.Path]::GetRelativePath($RepoRoot, $FilePath).Replace('\', '/')
    $Tokens = $null
    $ParseErrors = $null
    $null = [System.Management.Automation.Language.Parser]::ParseFile($FilePath, [ref]$Tokens, [ref]$ParseErrors)

    if ($null -ne $ParseErrors -and $ParseErrors.Count -gt 0) {
        foreach ($ParseError in $ParseErrors) {
            $Line = $ParseError.Extent.StartLineNumber
            $Col = $ParseError.Extent.StartColumnNumber
            [Console]::Error.WriteLine("[ParseError] ${DisplayPath}:${Line}:${Col}: $($ParseError.Message)")
            $IssueCount++
        }
        continue
    }

    $Findings = @(Invoke-ScriptAnalyzer -Path $FilePath -Settings $SettingsPath)
    foreach ($Finding in $Findings) {
        [Console]::Error.WriteLine("[$($Finding.Severity)] ${DisplayPath}:$($Finding.Line) ($($Finding.RuleName)): $($Finding.Message)")
        $IssueCount++
    }
}

if ($IssueCount -gt 0) {
    [Console]::Error.WriteLine("PowerShell lint failed with $IssueCount issue(s) across $($TargetFiles.Count) file(s).")
    exit 1
}

Write-Host "PowerShell lint passed ($($TargetFiles.Count) file(s) checked)."
exit 0
