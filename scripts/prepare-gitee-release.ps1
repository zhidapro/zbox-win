#Requires -Version 7.4
param(
    [string]$PackageDirectory,
    [string]$OutputDirectory
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
if (!$PackageDirectory) { $PackageDirectory = Join-Path $repo 'dist' }
$source = (Resolve-Path -LiteralPath $PackageDirectory).Path
$meta = Get-Content -LiteralPath "$source/build-metadata.json" -Raw | ConvertFrom-Json
$version = $meta.version
if ($version -cnotmatch '^\d+\.\d+\.\d+$') { throw 'Invalid package version.' }
if (!$OutputDirectory) { $OutputDirectory = Join-Path $repo ".artifacts/windows-release-$version/gitee" }

$sums = 'SHA256SUMS.txt'
$full = "zbox-$version-full.nupkg"
$publishedFull = "zBox-$version-full.nupkg"
$updateNames = [Collections.Generic.Dictionary[string,string]]::new([StringComparer]::Ordinal)
$updateNames.Add($full, $publishedFull)
if ($meta.signed) { $updateNames.Add("$full.cat", "$publishedFull.cat") }
$installers = [ordered]@{
    "zbox-$version-windows-x64-setup.exe" = "zBox-$version-windows-x64-setup.exe"
    "zbox-$version-windows-x64.msi" = "zBox-$version-windows-x64.msi"
}
$names = @('build-metadata.json','release-notes.md','assets.win.json','releases.win.json',
    $full,"zbox-$version-windows-x64-portable.zip") + @($installers.Keys)
if ($meta.signed) { $names += "$full.cat" }
$items = @(Get-ChildItem -LiteralPath $source -Force)
if (($items | Where-Object { $_.PSIsContainer -or ($_.Attributes -band [IO.FileAttributes]::ReparsePoint) }) -or
    (Compare-Object -CaseSensitive ($names + $sums) $items.Name)) {
    throw 'Unexpected package files or filename casing.'
}

$hashes = [Collections.Generic.Dictionary[string,string]]::new([StringComparer]::Ordinal)
foreach ($line in Get-Content -LiteralPath "$source/$sums") {
    if ($line -cnotmatch '^([0-9a-f]{64})  ([^/\\]+)$') { throw "Invalid checksum line: $line" }
    $hashes.Add($Matches[2], $Matches[1])
}
if ($hashes.Count -ne $names.Count) { throw 'Unexpected checksum coverage.' }
foreach ($name in $names) {
    if (!$hashes.ContainsKey($name) -or (Get-FileHash -LiteralPath "$source/$name").Hash -ine $hashes[$name]) {
        throw "Package checksum mismatch: $name"
    }
}

$out = New-Item -ItemType Directory -Path $OutputDirectory
$attachments = New-Item -ItemType Directory -Path (Join-Path $out.FullName 'attachments')
# The legacy and lowercase spellings need separate Windows directories.
$compatibility = New-Item -ItemType Directory -Path (Join-Path $out.FullName 'update-compatibility')
foreach ($name in $names) {
    $publishedName = if ($updateNames.ContainsKey($name)) { $updateNames[$name] } else { $name }
    $destination = Join-Path $attachments.FullName $publishedName
    Copy-Item -LiteralPath "$source/$name" -Destination $destination
    if ((Get-FileHash -LiteralPath $destination).Hash -ine $hashes[$name]) { throw "Staged attachment checksum mismatch: $publishedName" }
}

$feedPath = Join-Path $attachments.FullName 'releases.win.json'
$feed = Get-Content -LiteralPath $feedPath -Raw | ConvertFrom-Json
foreach ($asset in $feed.Assets) {
    if (!$updateNames.ContainsKey($asset.FileName)) { throw "Unexpected update asset: $($asset.FileName)" }
    $asset.FileName = $updateNames[$asset.FileName]
}
$feed | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $feedPath -Encoding utf8NoBOM

$indexPath = Join-Path $attachments.FullName 'assets.win.json'
$index = @(Get-Content -LiteralPath $indexPath -Raw | ConvertFrom-Json)
foreach ($asset in $index) {
    if ($updateNames.ContainsKey($asset.RelativeFileName)) { $asset.RelativeFileName = $updateNames[$asset.RelativeFileName] }
}
ConvertTo-Json -InputObject $index -Depth 10 | Set-Content -LiteralPath $indexPath -Encoding utf8NoBOM

foreach ($name in $installers.Keys) {
    $legacyName = $installers[$name]
    $destination = Join-Path $compatibility.FullName $legacyName
    Copy-Item -LiteralPath (Join-Path $attachments.FullName $name) -Destination $destination
    if ((Get-FileHash -LiteralPath $destination).Hash -ine $hashes[$name]) { throw "Compatibility attachment checksum mismatch: $legacyName" }
}

$lines = Get-ChildItem -File -LiteralPath $attachments.FullName,$compatibility.FullName | ForEach-Object {
    '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName).Hash.ToLowerInvariant(), $_.Name
}
$lines | Set-Content -LiteralPath (Join-Path $attachments.FullName $sums) -Encoding ascii
$out.FullName
