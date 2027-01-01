<#
.SYNOPSIS
    Send an instant desk-companion alert (expression + banner + linear-motor haptic) to the
    connected Mi Watch via Micwatch's per-user local Named Pipe (\\.\pipe\NomiWatchMic_Alert_v1_<USER_SID>).
.EXAMPLE
    .\scripts\watch-alert.ps1 success "Build OK"
    .\scripts\watch-alert.ps1 error "Unit tests failed"
    .\scripts\watch-alert.ps1 info "AI Agent Done"
    .\scripts\watch-alert.ps1 strong "Meeting starts in 5 minutes"
#>
param(
    [Parameter(Position = 0)]
    [ValidateSet("success", "error", "info", "door", "strong")]
    [string]$Kind = "info",

    [Parameter(Position = 1)]
    [string]$Message = "Task Complete",

    [int]$TimeoutMs = 1500
)

$ErrorActionPreference = "Stop"

$cleanMsg = ($Message -replace "[\r\n\t]+", " ").Trim()
if ([string]::IsNullOrEmpty($cleanMsg)) {
    $cleanMsg = $Kind
}
$payload = "$Kind|$cleanMsg`n"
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
    throw "Failed to resolve a valid current Windows user SID for the desk alert pipe."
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
