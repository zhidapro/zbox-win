# Synthetic test input only. Never reads or packages product binaries/user data.
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression
$target=Join-Path $PSScriptRoot 'valid-deflate.zbox'
$file=[IO.File]::Open($target,[IO.FileMode]::Create,[IO.FileAccess]::Write)
$zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create,$false,[Text.Encoding]::UTF8)
try {
    $manifest=[IO.File]::ReadAllText((Join-Path $PSScriptRoot '../manifest/legacy.json'))
    $items=[ordered]@{'manifest.json'=$manifest;'bin/tool.exe'='synthetic payload, never executed';'资料.txt'=('abcdef'*200)}
    foreach($name in $items.Keys) {
        $entry=$zip.CreateEntry($name,[IO.Compression.CompressionLevel]::Optimal)
        $entry.LastWriteTime=[DateTimeOffset]::new(2000,1,1,0,0,0,[TimeSpan]::Zero)
        $stream=$entry.Open()
        try {$bytes=[Text.Encoding]::UTF8.GetBytes($items[$name]);$stream.Write($bytes,0,$bytes.Length)} finally {$stream.Dispose()}
    }
} finally {$zip.Dispose();$file.Dispose()}
Get-FileHash -LiteralPath $target
