<#
.SYNOPSIS
    Send a full-screen alert to the connected watch.
.EXAMPLE
    .\scripts\watch-alert.ps1 "Meeting starts in 5 minutes"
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

    [int]$TimeoutMs = 1500
)

$ErrorActionPreference = "Stop"

if ($PSBoundParameters.ContainsKey("LegacyMessage")) {
    if ($Message -notin @("success", "error", "info", "door", "strong")) {
        throw "Pass the alert message as one quoted string."
    }
    $Message = $LegacyMessage
}
$cleanMsg = ($Message -replace "[\r\n\t]+", " ").Trim()
if ([string]::IsNullOrEmpty($cleanMsg)) {
    $cleanMsg = "Alert"
}
$payload = "strong|$cleanMsg`n"
$bytes = [System.Text.Encoding]::UTF8.GetBytes($payload)

$identity = [System.Security.Principal.WindowsIdentity]::GetCurrent()
try {
    $userSid = if ($null -ne $identity -and $null -ne $identity.User) { $identity.User.Value } else { "" }
} finally {
    if ($null -ne $identity) {
        $identity.Dispose()
    }
}
if ([string]::IsNullOrWhiteSpace($userSid) -or $userSid -notmatch '^S-\d+-(?:\d+|0x[0-9a-fA-F]+)(?:-\d+)*$') {
    throw "Failed to resolve a valid current Windows user SID for the watch alert pipe."
}

$pipeName = "NomiWatchMic_Alert_v1_$userSid"
$pipe = New-Object System.IO.Pipes.NamedPipeClientStream(
    ".",
    $pipeName,
    [System.IO.Pipes.PipeDirection]::Out,
    [System.IO.Pipes.PipeOptions]::None,
    [System.Security.Principal.TokenImpersonationLevel]::Anonymous
)
try {
    $pipe.Connect($TimeoutMs)
    $pipe.Write($bytes, 0, $bytes.Length)
    $pipe.Flush()
} finally {
    $pipe.Dispose()
}
