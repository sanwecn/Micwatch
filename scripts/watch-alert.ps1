<#
.SYNOPSIS
    Send an instant desk-companion alert (expression + banner + linear-motor haptic) to the
    connected Mi Watch via Micwatch's local Named Pipe (\\.\pipe\NomiWatchMic_Alert_v1).
    Exit code 0 ("OK") confirms the companion dispatched the alert packet to the active PC->Watch
    transport socket (USB/Wi-Fi/BT); TYPE_DESK_ALERT has no watch-side delivery ACK.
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

    [int]$TimeoutMs = 1500,

    [string]$PipeName = "NomiWatchMic_Alert_v1"
)

$ErrorActionPreference = "Stop"

if ($TimeoutMs -lt 1) {
    $TimeoutMs = 1
}

$cleanMsg = ($Message -replace "[\r\n\t]+", " ").Trim()
if ([string]::IsNullOrEmpty($cleanMsg)) {
    $cleanMsg = $Kind
}
$payload = "$Kind|$cleanMsg`n"
$bytes = [System.Text.Encoding]::UTF8.GetBytes($payload)

$sw = [System.Diagnostics.Stopwatch]::StartNew()
$cts = New-Object System.Threading.CancellationTokenSource($TimeoutMs)
$pipe = New-Object System.IO.Pipes.NamedPipeClientStream(
    ".",
    $PipeName,
    [System.IO.Pipes.PipeDirection]::InOut,
    [System.IO.Pipes.PipeOptions]::Asynchronous
)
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

    $remainingMs = $TimeoutMs - [int]$sw.ElapsedMilliseconds
    if ($remainingMs -le 0) {
        [Console]::Error.WriteLine("Micwatch alert failed: timed out before writing alert (timeout=${TimeoutMs}ms).")
        exit 1
    }

    try {
        $writeTask = $pipe.WriteAsync($bytes, 0, $bytes.Length, $cts.Token)
        if (-not $writeTask.Wait($remainingMs)) {
            [Console]::Error.WriteLine("Micwatch alert failed: timed out writing alert to companion pipe (timeout=${TimeoutMs}ms).")
            exit 1
        }
        $writeTask.GetAwaiter().GetResult()
    } catch [System.OperationCanceledException] {
        [Console]::Error.WriteLine("Micwatch alert failed: timed out writing alert to companion pipe (timeout=${TimeoutMs}ms).")
        exit 1
    }

    $remainingMs = $TimeoutMs - [int]$sw.ElapsedMilliseconds
    if ($remainingMs -le 0) {
        [Console]::Error.WriteLine("Micwatch alert failed: timed out waiting for receipt (timeout=${TimeoutMs}ms).")
        exit 1
    }

    $reader = New-Object System.IO.StreamReader($pipe, [System.Text.Encoding]::UTF8, $false, 256, $true)
    try {
        $readTask = $reader.ReadLineAsync()
        if (-not $readTask.Wait($remainingMs)) {
            [Console]::Error.WriteLine("Micwatch alert failed: timed out waiting for receipt (timeout=${TimeoutMs}ms).")
            exit 1
        }
        $reply = $readTask.GetAwaiter().GetResult()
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
    $cts.Cancel()
    $pipe.Dispose()
    $cts.Dispose()
}
