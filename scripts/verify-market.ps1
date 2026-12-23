#Requires -Version 7.2
using namespace System.Security.Cryptography
param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [string]$PublicKey,
    [switch]$RequireSigning
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$build = [IO.Path]::GetFullPath($BuildDirectory)
$market = Join-Path $build 'Market'
$origin = 'https://zbox-1311786908.cos.ap-guangzhou.myqcloud.com/apps/windows'
if (!$PublicKey) { $PublicKey = Join-Path $build 'generated/market_public.pem' }
if ($RequireSigning -and !(Select-String -Quiet -SimpleMatch -LiteralPath (Join-Path $build 'generated/market_public.hpp') -Pattern 'bool Development = false;')) {
    throw 'An ephemeral development key must not be published.'
}
$file = Join-Path $market 'catalog.json'
if ((Get-Item -LiteralPath $file).Length -gt 2MB) { throw 'Oversized catalog.' }
$envelope = Get-Content -Raw -LiteralPath $file | ConvertFrom-Json -AsHashtable
$data = [Convert]::FromBase64String($envelope.payload)
$signature = [Convert]::FromBase64String($envelope.signature)
$key = [ECDsa]::Create()
try {
    $key.ImportFromPem([IO.File]::ReadAllText([IO.Path]::GetFullPath($PublicKey)))
    if ($key.ExportParameters($false).Curve.Oid.Value -ne '1.2.840.10045.3.1.7' -or
        !$key.VerifyData($data,$signature,[HashAlgorithmName]::SHA256,[DSASignatureFormat]::IeeeP1363FixedFieldConcatenation)) {
        throw 'Windows market signature invalid.'
    }
} finally { $key.Dispose() }
$catalog = [Text.Encoding]::UTF8.GetString($data) | ConvertFrom-Json -AsHashtable
$now = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
if ($catalog.schemaVersion -ne 1 -or $catalog.serial -le 0 -or
    $catalog.publishedAt -le 0 -or $catalog.publishedAt -gt $now -or $catalog.expiresAt -le $now) {
    throw 'Catalog is invalid, expired or scheduled for later.'
}
$apps = (Get-Content -Raw -LiteralPath (Join-Path (Split-Path $PSScriptRoot) 'resources/catalog.json') | ConvertFrom-Json).apps
$expected = @{}
foreach ($app in $apps) { $expected.Add($app.id,$app.runtime) }
$total = $selected = $expanded = $previews = 0L
foreach ($item in $catalog.releases) {
    $manifest = $item.manifest
    $id = $manifest.id
    if ($id -cnotmatch '^official\.[a-z0-9-]+$' -or $expected[$id] -cne $manifest.runtime -or
        $manifest.version -cnotmatch '^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)$' -or
        'windows-x86_64' -cnotin $manifest.platforms -or $manifest.hostProtocol -ne 1) {
        throw "Unexpected, duplicate or invalid item: $id"
    }
    $expected.Remove($id)
    if ($item.screenshot) {
        $preview = "screenshots/$id/$($manifest.version).png"
        $path = Join-Path $market $preview
        $shot = $item.screenshot
        if ($shot.url -cne "$origin/$preview" -or $shot.bytes -le 0 -or $shot.bytes -gt 2MB -or
            (Get-Item -LiteralPath $path).Length -ne $shot.bytes -or
            (Get-FileHash -LiteralPath $path).Hash.ToLowerInvariant() -cne $shot.sha256) { throw "Invalid preview: $id" }
        $image = [Drawing.Image]::FromFile($path)
        try {
            if ($image.RawFormat.Guid -ne [Drawing.Imaging.ImageFormat]::Png.Guid -or
                $image.Width -ne $shot.width -or $image.Height -ne $shot.height -or
                $image.Width -gt 1280 -or $image.Height -gt 1280) { throw "Invalid preview dimensions: $id" }
        } finally { $image.Dispose() }
        ++$previews
    }
    $relative = "packages/$id/$($manifest.version).zbox"
    $archive = Join-Path $market $relative
    if ($item.downloadURL -cne "$origin/$relative" -or $item.bytes -le 0 -or $item.bytes -gt 128MB -or
        (Get-Item -LiteralPath $archive).Length -ne $item.bytes -or
        (Get-FileHash -LiteralPath $archive).Hash.ToLowerInvariant() -cne $item.sha256) {
        throw "Market object mismatch: $id"
    }
    $zip = [IO.Compression.ZipFile]::OpenRead($archive)
    try {
        $reader = [IO.StreamReader]::new($zip.GetEntry('manifest.json').Open())
        try { $actual = $reader.ReadToEnd() | ConvertFrom-Json -AsHashtable } finally { $reader.Dispose() }
        if (($actual | ConvertTo-Json -Compress -Depth 24) -cne ($manifest | ConvertTo-Json -Compress -Depth 24) -or
            !$zip.GetEntry($manifest.entry) -or $zip.Entries.Count -gt 4096) { throw "Manifest mismatch: $id" }
        $size = ($zip.Entries | Measure-Object -Property Length -Sum).Sum
        if ($size -gt 256MB) { throw "Expanded limit exceeded: $id" }
        $expanded += $size
        if ($id -ceq 'official.recording') {
            $reader = [IO.StreamReader]::new($zip.GetEntry('recording-media/source.json').Open())
            try { $media = $reader.ReadToEnd() | ConvertFrom-Json } finally { $reader.Dispose() }
            if ($media.revision -cnotmatch '^[0-9a-f]{7,40}$') { throw 'Invalid FFmpeg revision.' }
            $source = Join-Path $market "licenses/ffmpeg-source/ffmpeg-$($media.revision).tar.gz"
            if ((Get-FileHash -LiteralPath $source).Hash -ine $media.sha256) { throw 'FFmpeg source mismatch.' }
        }
    } finally { $zip.Dispose() }
    $total += $item.bytes
    if ($item.preselected) { $selected += $item.bytes }
}
if ($expected.Count) { throw "Missing releases: $($expected.Keys -join ', ')" }
[PSCustomObject]@{
    Serial = $catalog.serial
    ExpiresAt = [DateTimeOffset]::FromUnixTimeSeconds($catalog.expiresAt)
    Apps = $catalog.releases.Count
    Screenshots = $previews
    DefaultSelectionBytes = $selected
    PackageBytes = $total
    ExpandedBytes = $expanded
}
