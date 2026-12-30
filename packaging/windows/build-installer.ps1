param(
    [string]$BuildDir = "build\Release",
    [string]$Version = "2.1.1",
    [string]$Output = ""
)

$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$appExe = Join-Path $root (Join-Path $BuildDir "NSU-NetLogin.exe")
$cliExe = Join-Path $root (Join-Path $BuildDir "nsu.exe")
if (-not (Test-Path $appExe)) { throw "GUI executable not found: $appExe" }
if (-not (Test-Path $cliExe)) { throw "CLI executable not found: $cliExe" }

if (-not $Output) { $Output = "dist\NSU-NetLogin-v$Version-windows-x64-setup.exe" }
$outFile = Join-Path $root $Output
New-Item -ItemType Directory -Force (Split-Path $outFile -Parent) | Out-Null

$icon = Join-Path $root "packaging\assets\nsu.ico"
if (-not (Test-Path $icon)) { throw "Icon not found: $icon" }

$makensis = (Get-Command makensis -ErrorAction SilentlyContinue).Source
if (-not $makensis) {
    $candidates = @()
    if (${env:ProgramFiles(x86)}) { $candidates += (Join-Path ${env:ProgramFiles(x86)} "NSIS\makensis.exe") }
    if ($env:ProgramFiles) { $candidates += (Join-Path $env:ProgramFiles "NSIS\makensis.exe") }
    $makensis = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $makensis) { throw "makensis.exe not found; install NSIS first." }

& $makensis /V2 "/DAPP_VERSION=$Version" "/DAPP_EXE=$appExe" "/DCLI_EXE=$cliExe" "/DOUT_FILE=$outFile" "/DICON=$icon" (Join-Path $PSScriptRoot "installer.nsi")
if ($LASTEXITCODE -ne 0) { throw "makensis failed with exit code $LASTEXITCODE" }
if (-not (Test-Path $outFile)) { throw "Installer was not produced: $outFile" }
Write-Host "Built $outFile"