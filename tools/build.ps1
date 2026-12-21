[CmdletBinding()]
param([string]$IdfPath = "", [switch]$Flash, [string]$Port = "",
      [ValidateSet('ws28', 'ws35')][string]$Board = 'ws28')
$ErrorActionPreference = 'Stop'
function Get-SourceState {
    $revision = & git rev-parse --verify HEAD 2>$null
    $haveRevision = $LASTEXITCODE -eq 0 -and [bool]$revision
    $changes = & git status --porcelain
    [pscustomobject]@{
        Revision = $revision
        Clean = $haveRevision -and $LASTEXITCODE -eq 0 -and !$changes
    }
}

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
    $receiptPath = Join-Path $projectRoot 'build\build-receipt.json'
    # Either IDF step can replace binaries before it fails.
    if (Test-Path -LiteralPath $receiptPath -PathType Leaf) { Remove-Item -LiteralPath $receiptPath }
    $before = Get-SourceState
    & python (Join-Path $IdfPath 'tools\idf.py') "-DWARHOG_BOARD=$Board" build
    if ($LASTEXITCODE -ne 0) { throw 'ESP32-C5 build failed' }
    & python (Join-Path $IdfPath 'tools\idf.py') merge-bin
    if ($LASTEXITCODE -ne 0) { throw 'Firmware image merge failed' }
    $after = Get-SourceState
    [ordered]@{
        revision = $after.Revision
        clean_source = $before.Clean -and $after.Clean -and $before.Revision -eq $after.Revision
        idf = (& git -C $IdfPath describe --tags --always)
    } | ConvertTo-Json | Set-Content -LiteralPath $receiptPath -Encoding utf8
    if ($Flash) {
        if (!$Port) { throw '-Flash requires an explicit -Port for the confirmed C5 board.' }
        & python (Join-Path $IdfPath 'tools\idf.py') -p $Port flash
        if ($LASTEXITCODE -ne 0) { throw 'Flash failed' }
    }
} finally { Pop-Location }
