$ErrorActionPreference = "Stop"

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$VenvPy = Join-Path $Root ".venv\Scripts\python.exe"
$PyInstaller = Join-Path $Root ".venv\Scripts\pyinstaller.exe"

Write-Host "[1/2] Generating monochrome NOMI app icon..."
& $VenvPy -c "import sys; sys.path.insert(0, r'$Root'); from app import create_nomi_icon_image; img = create_nomi_icon_image(256, True); img.save(r'$Root\nomi.ico', sizes=[(256,256),(128,128),(64,64),(32,32),(16,16)])"
if ($LASTEXITCODE -ne 0) { throw "Icon generation failed" }

Write-Host "[2/2] Packaging standalone NomiWatchMic.exe..."
Push-Location $Root
& $PyInstaller `
    --noconfirm `
    --clean `
    --onefile `
    --windowed `
    --name "NomiWatchMic" `
    --icon (Join-Path $Root "nomi.ico") `
    --hidden-import "pystray._win32" `
    --hidden-import "pyaudiowpatch" `
    (Join-Path $Root "app.py")
$code = $LASTEXITCODE
Pop-Location
if ($code -ne 0) { throw "PyInstaller failed" }

$Exe = Join-Path $Root "dist\NomiWatchMic.exe"
Write-Host "SUCCESS! Built EXE: $Exe ($([math]::Round((Get-Item $Exe).Length / 1MB, 1)) MB)"
