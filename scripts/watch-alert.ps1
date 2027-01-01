<#
.SYNOPSIS
    Send an instant desk-companion alert (expression + banner + linear-motor haptic) to the
    connected Mi Watch via Micwatch's local Named Pipe (\\.\pipe\NomiWatchMic_Alert_v1).
.EXAMPLE
    .\scripts\watch-alert.ps1 success "Build OK"
    .\scripts\watch-alert.ps1 error "Unit tests failed"
    .\scripts\watch-alert.ps1 info "AI Agent Done"
#>
param(
    [Parameter(Position = 0)]
    [ValidateSet("success", "error", "info", "door")]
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

$pipe = New-Object System.IO.Pipes.NamedPipeClientStream(".", "NomiWatchMic_Alert_v1", [System.IO.Pipes.PipeDirection]::Out)
try {
    $pipe.Connect($TimeoutMs)
    $pipe.Write($bytes, 0, $bytes.Length)
    $pipe.Flush()
} finally {
    $pipe.Dispose()
}
