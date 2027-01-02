<#
.SYNOPSIS
    Send a full-screen alert to the connected watch via NomiWatchMic.exe.
.EXAMPLE
    .\scripts\watch-alert.ps1 "Meeting starts in 5 minutes"
.EXAMPLE
    .\scripts\watch-alert.ps1 "Build complete" -CompanionPath "C:\Micwatch\NomiWatchMic.exe"
#>
[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSReviewUnusedParameter',
    'Kind',
    Justification = 'Retained for backward compatibility with legacy -Kind invocations.'
)]
param(
    [Parameter(Position = 0)]
    [string]$Message = "Task Complete",

    # Compatibility with older calls such as "success Build" and "-Kind info -Message Build".
    [Parameter(Position = 1, DontShow = $true)]
    [string]$LegacyMessage,

    [Parameter(DontShow = $true)]
    [ValidateSet("success", "error", "info", "door", "strong")]
    [string]$Kind,

    [int]$TimeoutMs = 1500,

    [string]$CompanionPath
)

$ErrorActionPreference = "Stop"

function Resolve-CompanionExecutable {
    param(
        [string]$ExplicitPath,
        [string]$ScriptDir
    )

    if (-not [string]::IsNullOrWhiteSpace($ExplicitPath)) {
        if (-not (Test-Path -LiteralPath $ExplicitPath -PathType Leaf)) {
            throw "NomiWatchMic.exe was not found at -CompanionPath '$ExplicitPath'. Verify the executable path or build pc-companion-native\dist\NomiWatchMic.exe."
        }
        return (Resolve-Path -LiteralPath $ExplicitPath).ProviderPath
    }

    $repoRoot = if (-not [string]::IsNullOrWhiteSpace($ScriptDir)) { Split-Path -Parent $ScriptDir } else { "" }

    $candidates = @()
    if (-not [string]::IsNullOrWhiteSpace($ScriptDir)) {
        $candidates += (Join-Path $ScriptDir "NomiWatchMic.exe")
    }
    if (-not [string]::IsNullOrWhiteSpace($repoRoot)) {
        $candidates += (Join-Path $repoRoot "NomiWatchMic.exe")
        $candidates += (Join-Path $repoRoot "pc-companion-native\dist\NomiWatchMic.exe")
    }

    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            return (Resolve-Path -LiteralPath $candidate).ProviderPath
        }
    }

    $fromPath = Get-Command -Name "NomiWatchMic.exe" -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($null -ne $fromPath -and -not [string]::IsNullOrWhiteSpace($fromPath.Source) -and (Test-Path -LiteralPath $fromPath.Source -PathType Leaf)) {
        return $fromPath.Source
    }

    $checked = if ($candidates.Count -gt 0) { ($candidates -join ", ") + ", and PATH" } else { "PATH" }
    throw "NomiWatchMic.exe was not found. Checked: $checked. Pass -CompanionPath <path-to-NomiWatchMic.exe> or ensure NomiWatchMic.exe is built or installed."
}

function ConvertTo-WindowsCommandLineArg {
    param(
        [AllowEmptyString()]
        [string]$Value
    )

    if ([string]::IsNullOrEmpty($Value)) {
        return '""'
    }
    if ($Value -notmatch '[\s"]') {
        return $Value
    }

    $sb = New-Object System.Text.StringBuilder
    [void]$sb.Append([char]'"')
    $backslashes = 0
    for ($i = 0; $i -lt $Value.Length; $i++) {
        $ch = $Value[$i]
        if ($ch -eq [char]'\') {
            $backslashes++
        } elseif ($ch -eq [char]'"') {
            [void]$sb.Append([char]'\', ($backslashes * 2) + 1)
            [void]$sb.Append([char]'"')
            $backslashes = 0
        } else {
            if ($backslashes -gt 0) {
                [void]$sb.Append([char]'\', $backslashes)
                $backslashes = 0
            }
            [void]$sb.Append($ch)
        }
    }
    if ($backslashes -gt 0) {
        [void]$sb.Append([char]'\', $backslashes * 2)
    }
    [void]$sb.Append([char]'"')
    return $sb.ToString()
}

if ($TimeoutMs -lt 0) {
    throw "-TimeoutMs must be greater than or equal to 0 (got $TimeoutMs)."
}

if ($PSBoundParameters.ContainsKey("LegacyMessage")) {
    if ($Message -notin @("success", "error", "info", "door", "strong")) {
        throw "Pass the alert message as one quoted string."
    }
    $Message = $LegacyMessage
}

# Preserve empty-message fallback so NomiWatchMic.exe does not default to "strong".
$alertMessage = if ([string]::IsNullOrWhiteSpace($Message)) { "Alert" } else { $Message }

$scriptDir = $PSScriptRoot
if ([string]::IsNullOrEmpty($scriptDir) -and -not [string]::IsNullOrEmpty($MyInvocation.MyCommand.Path)) {
    $scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
}
$resolvedCompanion = Resolve-CompanionExecutable -ExplicitPath $CompanionPath -ScriptDir $scriptDir

$connectTimeoutMs = $TimeoutMs
$processOverheadMs = 300
$processWaitTimeoutMs = [int][Math]::Min([long]$connectTimeoutMs + $processOverheadMs, [long][int]::MaxValue)
$processCleanupTimeoutMs = 1000

$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $resolvedCompanion
$psi.UseShellExecute = $false
$psi.CreateNoWindow = $true

$arguments = @(
    "--alert-timeout-ms",
    $connectTimeoutMs.ToString([System.Globalization.CultureInfo]::InvariantCulture),
    "--alert",
    "strong",
    $alertMessage
)
if ($null -ne $psi.PSObject.Properties["ArgumentList"]) {
    foreach ($arg in $arguments) {
        [void]$psi.ArgumentList.Add($arg)
    }
} else {
    $psi.Arguments = ($arguments | ForEach-Object { ConvertTo-WindowsCommandLineArg $_ }) -join " "
}

$process = New-Object System.Diagnostics.Process
$process.StartInfo = $psi
try {
    if (-not $process.Start()) {
        throw "Failed to start '$resolvedCompanion'."
    }
    if (-not $process.WaitForExit($processWaitTimeoutMs)) {
        $cleanupErrors = New-Object 'System.Collections.Generic.List[string]'
        try {
            if (-not $process.HasExited) {
                $process.Kill()
            }
        } catch {
            $cleanupErrors.Add("Kill failed: $($_.Exception.Message)")
        }
        try {
            [void]$process.WaitForExit($processCleanupTimeoutMs)
        } catch {
            $cleanupErrors.Add("Cleanup wait failed: $($_.Exception.Message)")
        }
        $timeoutMessage = "Timed out after $connectTimeoutMs ms (process wait limit $processWaitTimeoutMs ms) waiting for '$resolvedCompanion' to send the watch alert. Ensure NomiWatchMic.exe is running and responsive."
        if ($cleanupErrors.Count -gt 0) {
            $timeoutMessage = "$timeoutMessage Cleanup errors: $($cleanupErrors -join '; ')."
        }
        throw $timeoutMessage
    }
    $exitCode = $process.ExitCode
} finally {
    $process.Dispose()
}

if ($exitCode -ne 0) {
    throw "'$resolvedCompanion --alert strong' failed with exit code $exitCode. Ensure NomiWatchMic.exe is running and accepting watch alert requests."
}
