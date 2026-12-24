#Requires -Version 7.2
param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [switch]$Pin
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path -LiteralPath "$PSScriptRoot/../../../..").Path
$build = (Resolve-Path -LiteralPath $BuildDirectory).Path
$verify = "$repo/scripts/verify-market.ps1"
$pub = "$HOME/.config/zbox-windows-market/windows-market-public.pem"
$fingerprint = 'eb6572b8e5d3f23a2e9c1170fa5929e668ed3277e308dce169330ad976048a5b'
$header = "$build/generated/market_public.hpp"
$catalog = "$build/Market/catalog.json"
$origin = 'zbox-1311786908.cos.ap-guangzhou.myqcloud.com'
$prefix = '/apps/windows/'
$url = "https://$origin$prefix" + 'catalog.json'
foreach ($file in $pub, "$build/generated/market_public.pem") {
    if ((Get-FileHash -LiteralPath $file).Hash -ine $fingerprint) { throw 'Unexpected Windows market public key.' }
}
$key = [Security.Cryptography.ECDsa]::Create()
try {
    $key.ImportFromPem([IO.File]::ReadAllText($pub))
    $q = $key.ExportParameters($false).Q
    $point = [byte[]]($q.X + $q.Y)
} finally { $key.Dispose() }
$source = [IO.File]::ReadAllText($header)
if (!$source.Contains("PublicPoint[] = {$($point -join ',')};") -or !$source.Contains('bool Development = false;')) {
    throw 'The generated header does not trust the production key.'
}
$response = Invoke-WebRequest -Uri $url -MaximumRedirection 0 -TimeoutSec 20 -Headers @{'Cache-Control'='no-cache'}
$bytes = $response.RawContentStream.ToArray()
$digest = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
$text = [Text.Encoding]::UTF8.GetString($bytes)
if ($bytes.Length -gt 2MB -or $text -cnotmatch '\A\{"payload":"[A-Za-z0-9+/=]+","signature":"[A-Za-z0-9+/=]+"\}\z') {
    throw 'Unexpected COS catalog envelope. Check the release format before embedding it.'
}
# CMake generates a new serial locally. Embed the exact published envelope instead.
if ($Pin) {
    if (!$build.StartsWith("$repo\.artifacts\", [StringComparison]::OrdinalIgnoreCase) -or
        !$env:ZBOX_MARKET_BASE_CATALOG -or (Get-FileHash -LiteralPath $env:ZBOX_MARKET_BASE_CATALOG).Hash -ne $digest) {
        throw 'Use a fresh .artifacts build and the current COS snapshot as ZBOX_MARKET_BASE_CATALOG.'
    }
    & $verify -BuildDirectory $build -PublicKey $pub -RequireSigning | Out-Null
    $marker = 'inline constexpr const char* Parts[] = {'
    $start = $source.IndexOf($marker, [StringComparison]::Ordinal)
    if ($start -lt 0) { throw 'Unknown market header format.' }
    $parts = foreach ($chunk in [regex]::Matches($text, '.{1,8000}')) {
        'R"zbox(' + $chunk.Value + ')zbox",'
    }
    [IO.File]::WriteAllBytes($catalog, $bytes)
}
$result = & $verify -BuildDirectory $build -PublicKey $pub -RequireSigning
if ($Pin) {
    $lines = @($source.Substring(0, $start) + $marker) + @($parts) + '}; }'
    $source = ($lines -join [Environment]::NewLine) + [Environment]::NewLine
    [IO.File]::WriteAllText($header, $source)
}
$chunks = @([regex]::Matches($source, 'R"zbox\((.*?)\)zbox"') | ForEach-Object { $_.Groups[1].Value })
if ((Get-FileHash -LiteralPath $catalog).Hash -ne $digest -or ($chunks -join '') -cne $text) {
    throw 'Build and COS catalogs differ. Refresh the snapshot and rebuild before packaging.'
}
if (!$Pin) {
    $exe = [Text.Encoding]::Latin1.GetString([IO.File]::ReadAllBytes("$build/ZBox.exe"))
    foreach ($value in @($origin, $prefix, [Text.Encoding]::Latin1.GetString($point)) + $chunks) {
        if (!$exe.Contains($value)) { throw 'ZBox.exe is missing the production origin, key or signed catalog.' }
    }
    # verify-market.ps1 has authenticated these paths and checked their local copies.
    $payload = [Convert]::FromBase64String(($text | ConvertFrom-Json).payload)
    $items = ([Text.Encoding]::UTF8.GetString($payload) | ConvertFrom-Json).releases
    $paths = foreach ($item in $items) {
        $id = $item.manifest.id
        $version = $item.manifest.version
        $package = "packages/$id/$version.zbox"
        $package
        if ($item.screenshot) { "screenshots/$id/$version.png" }
        if ($id -ceq 'official.recording') {
            $zip = [IO.Compression.ZipFile]::OpenRead("$build/Market/$package")
            try {
                $reader = [IO.StreamReader]::new($zip.GetEntry('recording-media/source.json').Open())
                try { $revision = ($reader.ReadToEnd() | ConvertFrom-Json).revision } finally { $reader.Dispose() }
                "licenses/ffmpeg-source/ffmpeg-$revision.tar.gz"
            } finally { $zip.Dispose() }
        }
    }
    foreach ($path in $paths) {
        $remote = Invoke-WebRequest -Uri "https://$origin$prefix$path" -MaximumRedirection 0 -TimeoutSec 300
        $local = Get-Item -LiteralPath "$build/Market/$path"
        $stream = $remote.RawContentStream
        $stream.Position = 0
        if ($stream.Length -ne $local.Length -or (Get-FileHash -InputStream $stream).Hash -ne (Get-FileHash -LiteralPath $local.FullName).Hash) {
            throw "COS object differs from the verified file: $path"
        }
    }
}
[PSCustomObject]@{
    channel = 'production'; url = $url; serial = $result.Serial; sha256 = $digest.ToLowerInvariant()
    publicKeyPemSha256 = $fingerprint; appCount = $result.Apps; expiresAt = $result.ExpiresAt
}
