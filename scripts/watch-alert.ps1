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

$sw = [System.Diagnostics.Stopwatch]::StartNew()
$pipe = New-Object System.IO.Pipes.NamedPipeClientStream(".", "NomiWatchMic_Alert_v1", [System.IO.Pipes.PipeDirection]::InOut)
try {
    try {
        $pipe.Connect($TimeoutMs)
    } catch [System.TimeoutException] {
        [Console]::Error.WriteLine("Micwatch alert failed: timed out connecting to Micwatch companion pipe (timeout=${TimeoutMs}ms).")
        exit 1
    } catch {
        [Console]::Error.WriteLine("Micwatch alert failed: unable to connect to Micwatch companion ($($_.Exception.Message)).")
        exit 1
    }

    $pipe.Write($bytes, 0, $bytes.Length)
    $pipe.Flush()

    $reader = New-Object System.IO.StreamReader($pipe, [System.Text.Encoding]::UTF8, $false, 256, $true)
    try {
        $remainingMs = [Math]::Max(1, $TimeoutMs - [int]$sw.ElapsedMilliseconds)
        $readTask = $reader.ReadLineAsync()
        if (-not $readTask.Wait($remainingMs)) {
            [Console]::Error.WriteLine("Micwatch alert failed: timed out waiting for receipt (timeout=${TimeoutMs}ms).")
            exit 1
        }
        $reply = $readTask.Result
    } finally {
        $reader.Dispose()
    }

    if ($null -eq $reply) {
        [Console]::Error.WriteLine("Micwatch alert failed: companion closed pipe without receipt.")
        exit 1
    }

    $trimmed = $reply.Trim()
    if ($trimmed -eq "OK") {
        exit 0
    }

    [Console]::Error.WriteLine("Micwatch alert failed: $trimmed")
    exit 1
} finally {
    $pipe.Dispose()
}
