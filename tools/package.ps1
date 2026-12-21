[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$stageRoot = $null
Push-Location -LiteralPath $projectRoot
try {
    $dirty = & git status --porcelain
    if ($LASTEXITCODE -ne 0 -or $dirty) { throw 'Commit the verified source before packaging.' }
    $revision = (& git rev-parse HEAD).Trim()
    $short = $revision.Substring(0, 8)
    $buildRoot = Join-Path $projectRoot 'build'
    $receipt = Get-Content -LiteralPath (Join-Path $buildRoot 'build-receipt.json') -Raw | ConvertFrom-Json
    if (!$receipt.clean_source -or $receipt.revision -ne $revision -or $receipt.idf -ne 'v5.5.5') {
        throw 'Rebuild this clean revision with ESP-IDF v5.5.5 before packaging.'
    }
    $flash = Get-Content -LiteralPath (Join-Path $buildRoot 'flasher_args.json') -Raw | ConvertFrom-Json
    $sdkconfig = Get-Content -LiteralPath (Join-Path $buildRoot 'config\sdkconfig.json') -Raw | ConvertFrom-Json
    $is35 = $sdkconfig.WARHOG_BOARD_WS_C5_35 -eq $true
    $board = if ($is35) { 'Waveshare ESP32-C5-Touch-LCD-3.5' } else { 'Waveshare ESP32-C5-Touch-LCD-2.8' }
    $outputRoot = Join-Path $projectRoot 'output'
    $packageName = if ($is35) { "sgtwarhog-ws35-$short" } else { "sgtwarhog-$short" }
    $releaseDir = Join-Path $outputRoot $packageName
    $zip = "$releaseDir.zip"
    foreach ($path in @($releaseDir, $zip)) {
        if (Test-Path -LiteralPath $path) { throw "Package already exists: $path" }
    }
    $stageRoot = Join-Path $outputRoot ('.package-' + [guid]::NewGuid().ToString('N'))
    $destination = Join-Path $stageRoot $packageName
    New-Item -ItemType Directory -Path $destination | Out-Null
    $files = @()
    foreach ($entry in $flash.flash_files.PSObject.Properties) {
        $source = [IO.Path]::GetFullPath((Join-Path $buildRoot $entry.Value))
        if (!$source.StartsWith($buildRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) { throw 'Invalid build artifact path' }
        $name = Split-Path -Leaf $source
        $artifact = Join-Path $destination $name
        Copy-Item -LiteralPath $source -Destination $artifact
        $files += [ordered]@{ offset = $entry.Name; file = $name; bytes = (Get-Item -LiteralPath $artifact).Length; sha256 = (Get-FileHash -LiteralPath $artifact -Algorithm SHA256).Hash.ToLowerInvariant() }
    }
    foreach ($name in @('sgtwarhog.elf', 'merged-binary.bin')) {
        $source = Join-Path $buildRoot $name
        $artifact = Join-Path $destination $name
        Copy-Item -LiteralPath $source -Destination $artifact
        $files += [ordered]@{ file = $name; bytes = (Get-Item -LiteralPath $artifact).Length; sha256 = (Get-FileHash -LiteralPath $artifact -Algorithm SHA256).Hash.ToLowerInvariant() }
    }
    New-Item -ItemType Directory -Path (Join-Path $destination 'docs'), (Join-Path $destination 'config'), (Join-Path $destination 'licenses') | Out-Null
    Copy-Item -LiteralPath 'README.md', 'MANUAL.md', 'THIRD_PARTY.md', 'LICENSE' -Destination $destination
    Copy-Item -LiteralPath 'config\warhog.example.json' -Destination (Join-Path $destination 'config')
    Copy-Item -LiteralPath 'docs\media' -Destination (Join-Path $destination 'docs') -Recurse
    Copy-Item -LiteralPath 'components\warhog_board\LICENSE' -Destination (Join-Path $destination 'licenses\Apache-2.0.txt')
    Copy-Item -LiteralPath 'components\warhog_board\LICENSE-WS-C5-35' -Destination (Join-Path $destination 'licenses\WS-C5-35-MIT.txt')
    Copy-Item -LiteralPath 'components\warhog_ui\donor\LICENSE-M5PORKCHOP' -Destination (Join-Path $destination 'licenses\M5PORKCHOP-MIT.txt')
    Copy-Item -LiteralPath 'components\warhog_ui\donor\glcdfont.h' -Destination (Join-Path $destination 'licenses\Adafruit-font.h')
    Copy-Item -LiteralPath 'tests\vendor\cjson\LICENSE' -Destination (Join-Path $destination 'licenses\cJSON-MIT.txt')
    Copy-Item -LiteralPath 'components\warhog_ui\donor\qr\LICENSE' -Destination (Join-Path $destination 'licenses\Nayuki-QR-MIT.txt')
    $fpvNotices = Join-Path $destination 'fpv'
    New-Item -ItemType Directory -Path $fpvNotices | Out-Null
    Copy-Item -LiteralPath 'fpv\LICENSE', 'fpv\NOTICE.md' -Destination $fpvNotices
    $provenanceRoot = Join-Path $destination 'components\warhog_ui'
    New-Item -ItemType Directory -Path (Join-Path $provenanceRoot 'donor') -Force | Out-Null
    Copy-Item -LiteralPath 'components\warhog_ui\PROVENANCE.md', 'components\warhog_ui\KEYBOARD_PROVENANCE.md', 'components\warhog_ui\QR_PROVENANCE.md' -Destination $provenanceRoot
    Copy-Item -LiteralPath 'components\warhog_ui\donor\provenance.json' -Destination (Join-Path $provenanceRoot 'donor')
    & git -c core.autocrlf=false -c core.eol=lf archive --format=zip "--output=$(Join-Path $destination 'source.zip')" $revision
    if ($LASTEXITCODE -ne 0) { throw 'Source archive failed' }
    $flashImages = ($files | Where-Object { $_.offset } | ForEach-Object { "$($_.offset) $($_.file)" }) -join ' '
    @"
SGT WARHOG / $board ONLY

Install esptool with ESP32-C5 support (the build used esptool 4.12.0).
Replace PORT with the confirmed device port; close serial monitors first.
Run from this extracted directory:

python -m esptool --chip esp32c5 --port PORT --no-stub write_flash --flash_mode dio --flash_freq 80m --flash_size 32MB $flashImages

This installs Recon, the spectrum analyser and the FPV viewer. Recon starts
at the next boot. Copy config/warhog.example.json to SD:/warhog.json and configure
your GPS transport and optional WiGLE credentials. Insert FAT32 SD before boot.
The manifest records SHA-256 checksums of all binary artifacts.
MANUAL.md is the field manual. Read it before the pig asks you to.
"@ | Set-Content -LiteralPath (Join-Path $destination 'FLASH.txt') -Encoding utf8
    $manifest = [ordered]@{
        project = 'SGT WARHOG'; version = '0.1.0'; revision = $revision
        board = $board; chip = 'esp32c5'
        idf = $receipt.idf; flash_size = '32MB'; psram = '8MB'; files = $files
        hardware_verified = $false; wigle_upload_verified = $false
    }
    $manifest | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $destination 'manifest.json') -Encoding utf8
    $stagedZip = "$destination.zip"
    Compress-Archive -LiteralPath $destination -DestinationPath $stagedZip
    [IO.File]::Move($stagedZip, $zip)
    try {
        [IO.Directory]::Move($destination, $releaseDir)
    } catch {
        [IO.File]::Move($zip, $stagedZip)
        throw
    }
    Get-FileHash -LiteralPath $zip -Algorithm SHA256 | Format-List Path,Hash
} finally {
    try {
        if ($stageRoot -and (Test-Path -LiteralPath $stageRoot)) {
            $resolvedStage = (Resolve-Path -LiteralPath $stageRoot).ProviderPath
            if ([IO.Path]::GetDirectoryName($resolvedStage) -ne $outputRoot) { throw 'Invalid package staging path' }
            Remove-Item -LiteralPath $resolvedStage -Recurse -Force
        }
    } finally { Pop-Location }
}
