$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression
foreach($id in @('official.screenshot','official.pin','official.capture-pin')) {
    $path=Join-Path $PSScriptRoot ($id+'.zbox')
    $file=[IO.File]::Open($path,[IO.FileMode]::Create)
    $zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
    try {
        $manifest=[ordered]@{schemaVersion=1;id=$id;name='Initialization test';version='1.0.0';hostProtocol=1;minimumHostVersion='0.1.0';maximumHostVersion='0.2.0';platforms=@('windows-x86_64');runtime='native';entry='tool.exe';capabilities=@()} | ConvertTo-Json -Compress
        foreach($item in @(@('manifest.json',$manifest),@('tool.exe','Synthetic fixture, never executable'))) {
            $entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::Optimal)
            $entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero)
            $stream=$entry.Open()
            try {$bytes=[Text.UTF8Encoding]::new($false).GetBytes($item[1]);$stream.Write($bytes,0,$bytes.Length)} finally {$stream.Dispose()}
        }
    } finally {$zip.Dispose();$file.Dispose()}
}
