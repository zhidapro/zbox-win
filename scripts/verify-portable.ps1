#Requires -Version 7.2
param([Parameter(Mandatory)][string]$PackagePath, [string]$MarketDirectory)
$ErrorActionPreference = 'Stop'

function Get-ZipEntries([IO.Compression.ZipArchive]$Zip, [string]$Prefix = '') {
    $entries = [Collections.Generic.Dictionary[string,IO.Compression.ZipArchiveEntry]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($entry in $Zip.Entries) {
        if (!$entry.FullName.StartsWith($Prefix, [StringComparison]::Ordinal)) { throw "Unexpected archive root: $($entry.FullName)" }
        $name = $entry.FullName.Substring($Prefix.Length)
        if (!$name -or $name -match '[\x00-\x1f\\:<>|?*"]|(^|/)(\.{1,2}|\s*)(/|$)|[. ](/|$)') {
            throw "Invalid ZIP entry: $name"
        }
        if (!$entries.TryAdd($name, $entry)) { throw "Duplicate ZIP entry: $name" }
    }
    return $entries
}

function Read-ZipJson([IO.Compression.ZipArchiveEntry]$Entry) {
    if (!$Entry -or $Entry.Length -gt 1MB) { throw 'Missing or oversized JSON metadata.' }
    $reader = [IO.StreamReader]::new($Entry.Open())
    try { return ($reader.ReadToEnd() | ConvertFrom-Json -AsHashtable) } finally { $reader.Dispose() }
}

function Assert-X64([IO.Compression.ZipArchiveEntry]$Entry) {
    $reader = [IO.BinaryReader]::new($Entry.Open())
    try {
        $header = $reader.ReadBytes(64)
        if ($header.Length -ne 64 -or [BitConverter]::ToUInt16($header, 0) -ne 0x5A4D) {
            throw "Invalid PE file: $($Entry.FullName)"
        }
        $offset = [BitConverter]::ToInt32($header, 60)
        if ($offset -lt 64 -or $offset -gt 1MB -or $offset + 6 -gt $Entry.Length) {
            throw "Invalid PE header offset: $($Entry.FullName)"
        }
        [void]$reader.ReadBytes($offset - 64)
        if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne 0x8664) {
            throw "Expected x64 PE: $($Entry.FullName)"
        }
    } finally {
        $reader.Dispose()
    }
}

$package = Get-Item -LiteralPath $PackagePath
if ($package.PSIsContainer -or $package.Name -cnotmatch '^zbox-((?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2})-windows-x64-portable\.zip$') {
    throw 'Expected zbox-<version>-windows-x64-portable.zip.'
}
$version = $Matches[1]
$checksum = (Get-Content -Raw -LiteralPath ($package.FullName + '.sha256')).Trim()
if ($checksum -cnotmatch ('^([a-fA-F0-9]{64})  ' + [regex]::Escape($package.Name) + '$')) {
    throw 'Invalid SHA-256 sidecar or filename.'
}
$expectedHash = $Matches[1]
$hash = (Get-FileHash -LiteralPath $package.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
if ($hash -ine $expectedHash) { throw 'ZIP checksum mismatch.' }

$catalog = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot '../resources/catalog.json') | ConvertFrom-Json
$rootFiles = @(
    'ZBox.exe', 'zbox-web-container.exe', 'velopack_libc.dll', 'README-PORTABLE.txt',
    'generated/Brand/classic.png', 'licenses/zbox-MIT.txt', 'licenses/THIRD_PARTY_NOTICES.md',
    'licenses/yyjson-LICENSE.txt', 'licenses/miniz-LICENSE.txt', 'licenses/Velopack-LICENSE.txt',
    'licenses/WebView2-SDK-LICENSE.txt', 'licenses/WebView2-SDK-NOTICE.txt'
)
$webNotices = @{
    'official.sql' = @('vendor/sqlparser-LICENSE.txt')
    'official.wechat-editor' = @('vendor/huasheng-LICENSE.txt','vendor/markdown-it-LICENSE.txt','vendor/turndown-LICENSE.txt','vendor/highlight-LICENSE.txt')
    'official.calendar' = @('vendor/lunar-LICENSE.txt','holiday-cn-LICENSE.txt')
    'official.image-workbench' = @('vendor/J-SQUASH-LICENSE.txt','vendor/LIBWEBP-LICENSE.txt','vendor/LIBWEBP-PATENTS.txt')
}
$archive = [IO.Compression.ZipFile]::OpenRead($package.FullName)
try {
    $entries = Get-ZipEntries $archive "$($package.BaseName)/"
    if ($entries.Keys -cnotcontains 'ZBox.exe') { throw 'Expected ZBox.exe in the portable package.' }
    foreach ($name in $rootFiles) {
        if (!$entries.ContainsKey($name) -or $entries[$name].Length -eq 0) { throw "Missing or empty ZIP entry: $name" }
    }
    foreach ($name in $entries.Keys) {
        if ($name -notin $rootFiles -and $name -cnotmatch '^generated/(Brand/about-wechat|CatalogIcons/classic/official\.[a-z0-9-]+)\.png$') {
            throw "Unexpected ZIP payload: $name"
        }
        if ($name -match '\.(exe|dll)$') { Assert-X64 $entries[$name] }
    }

    $versionProbe = [IO.Path]::GetTempFileName()
    try {
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entries['ZBox.exe'], $versionProbe, $true)
        $hostVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo($versionProbe).ProductVersion
        if ($hostVersion -cne $version) { throw "Host version $hostVersion differs from package version $version." }
    } finally {
        [IO.File]::Delete($versionProbe)
    }

    foreach ($id in $catalog.apps.id) {
        foreach ($suffix in '', '-hover') {
            if (!$entries.ContainsKey("generated/CatalogIcons/classic/$id$suffix.png")) { throw "Missing catalog artwork for $id" }
        }
    }
} finally {
    $archive.Dispose()
}
Write-Output "Verified zbox $version x64, zero preinstalled light apps, offline icons, and host licenses."
Write-Output "SHA-256 $hash"

# When building both deliverables verify that relocated packages still include their licenses.
if ($MarketDirectory) {
    $payload = (Get-Content -Raw -LiteralPath (Join-Path $MarketDirectory 'catalog.json') | ConvertFrom-Json).payload
    $releases = ([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($payload)) | ConvertFrom-Json).releases
    if (Compare-Object -ReferenceObject @($catalog.apps.id) -DifferenceObject @($releases.manifest.id) -CaseSensitive) {
        throw 'Windows market inventory differs from the Windows catalog.'
    }
    $recordingSource = $null
    foreach ($app in $catalog.apps) {
        $release = $releases | Where-Object { $_.manifest.id -ceq $app.id }
        $bundlePath = Join-Path $MarketDirectory "packages/$($app.id)/$($release.manifest.version).zbox"
        if ((Get-FileHash -LiteralPath $bundlePath).Hash -ine $release.sha256) { throw "Incorrect market package digest: $($app.id)" }
        $bundleStream = [IO.File]::OpenRead($bundlePath)
        try {
            $bundle = [IO.Compression.ZipArchive]::new($bundleStream, [IO.Compression.ZipArchiveMode]::Read)
            try {
                $files = Get-ZipEntries $bundle
                $manifest = Read-ZipJson $files['manifest.json']
                if ($manifest.id -cne $app.id -or $manifest.runtime -cne $app.runtime -or
                    $manifest.version -cnotmatch '^(0|[1-9][0-9]*)(\.(0|[1-9][0-9]*)){2}$' -or
                    'windows-x86_64' -cnotin $manifest.platforms -or !$manifest.entry -or !$manifest.icon -or !$manifest.hoverIcon -or
                    !$files.ContainsKey($manifest.entry) -or $files[$manifest.entry].Length -eq 0) {
                    throw "Invalid manifest or entry point: $($app.id)"
                }
                foreach ($name in $files.Keys) {
                    if ($name -match '(?i)(^|/)(Data|business|WebView2|webview2-profile|\.git|\.tools|\.artifacts|__pycache__|node_modules)(/|$)|\.(db|sqlite3?|log|pfx|p12|key|msi|nupkg|zip|zbox|zhplugin)$') {
                        throw "Unexpected light-app payload: $($app.id)/$name"
                    }
                    if ($name -match '\.(exe|dll)$') { Assert-X64 $files[$name] }
                }
                foreach ($name in @($manifest.icon, $manifest.hoverIcon) + $webNotices[$app.id]) {
                    if ($null -ne $name -and (!$files.ContainsKey($name) -or !$files[$name].Length)) {
                        throw "Missing light-app resource: $($app.id)/$name"
                    }
                }
                if ($app.id -ceq 'official.recording') {
                    foreach ($name in 'ffmpeg.exe','ffprobe.exe','COPYING.LGPLv3','LICENSE.md',
                        'build-recording-media.sh','winpthreads-LICENSE.txt','libgcc-COPYING3.txt','libgcc-COPYING.RUNTIME.txt') {
                        if (!$files.ContainsKey("recording-media/$name") -or !$files["recording-media/$name"].Length) { throw "Missing FFmpeg component: $name" }
                    }
                    foreach ($library in 'avcodec','avfilter','avformat','avutil','swresample','swscale','libwinpthread') {
                        $pattern = '^recording-media/' + $library + '-[0-9]+\.dll$'
                        if (@($files.Keys | Where-Object { $_ -cmatch $pattern }).Count -ne 1) {
                            throw "Missing or ambiguous FFmpeg library: $library"
                        }
                    }
                    $recordingSource = Read-ZipJson $files['recording-media/source.json']
                }
            } finally {
                $bundle.Dispose()
            }
        } finally {
            $bundleStream.Dispose()
        }
    }

    if (!$recordingSource -or $recordingSource.revision -cnotmatch '^[0-9a-f]{7,40}$' -or
        $recordingSource.sha256 -notmatch '^[a-f0-9]{64}$' -or $recordingSource.license -cne 'LGPL-3.0-or-later') {
        throw 'Invalid FFmpeg source manifest.'
    }
    $sourceName = "licenses/ffmpeg-source/ffmpeg-$($recordingSource.revision).tar.gz"
    $sourcePath = Join-Path $MarketDirectory $sourceName
    if ((Get-FileHash -LiteralPath $sourcePath).Hash -ine $recordingSource.sha256) {
        throw 'FFmpeg corresponding source checksum mismatch.'
    }
    Write-Output "Verified $($releases.Count) separate market packages, licenses, and FFmpeg corresponding source."
}
