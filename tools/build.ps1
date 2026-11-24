[CmdletBinding()]
param([string]$IdfPath = "", [switch]$Flash, [string]$Port = "")
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
if (!$IdfPath) { $IdfPath = Join-Path $projectRoot '.tools\esp-idf' }
if (!(Test-Path -LiteralPath (Join-Path $IdfPath 'export.ps1'))) {
    throw 'Install ESP-IDF v5.5.5 for esp32c5; pass -IdfPath to this script.'
}
$systemPython = Join-Path $env:LOCALAPPDATA 'Programs\Python\Python312'
if (Test-Path -LiteralPath (Join-Path $systemPython 'python.exe')) { $env:PATH = "$systemPython;$env:PATH" }
& (Join-Path $IdfPath 'export.ps1')
if ($LASTEXITCODE -ne 0) { throw 'ESP-IDF environment activation failed' }
Push-Location -LiteralPath $projectRoot
try {
    $sourceRevision = (& git log -1 --format=%H 2>$null)
    $sourceDirty = [bool](& git status --porcelain)
    & python (Join-Path $IdfPath 'tools\idf.py') build
    if ($LASTEXITCODE -ne 0) { throw 'ESP32-C5 build failed' }
    & python (Join-Path $IdfPath 'tools\idf.py') merge-bin
    if ($LASTEXITCODE -ne 0) { throw 'Firmware image merge failed' }
    $finalRevision = (& git log -1 --format=%H 2>$null)
    $finalDirty = [bool](& git status --porcelain)
    [ordered]@{
        revision = $finalRevision
        clean_source = (!$sourceDirty -and !$finalDirty -and $sourceRevision -eq $finalRevision -and !!$finalRevision)
        idf = (& git -C $IdfPath describe --tags --always)
    } | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $projectRoot 'build\build-receipt.json') -Encoding utf8
    if ($Flash) {
        if (!$Port) { throw '-Flash requires an explicit -Port for the confirmed C5 board.' }
        & python (Join-Path $IdfPath 'tools\idf.py') -p $Port flash
        if ($LASTEXITCODE -ne 0) { throw 'Flash failed' }
    }
} finally { Pop-Location }
