param([Parameter(Mandatory=$true)][string]$BuildDirectory)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$manifest=[ordered]@{schemaVersion=2;id='official.recording';name='任意录屏';version='1.0.13';hostProtocol=1;minimumHostVersion='0.1.0';platforms=@('windows-x86_64');runtime='native';entry='zbox-recording.exe';icon='icon.png';hoverIcon='icon-hover.png';appearanceIcons=[ordered]@{};capabilities=@('screen.capture','audio.capture','camera.capture','keyboard.observe');preparesClose=$true;actions=@()}
foreach($action in @('open','recording.stop')){$manifest.actions+=,[ordered]@{id=$action;title=$action;input=[ordered]@{};output=[ordered]@{state='Recording state'};requiresUI=$true;agentCallable=$false}}
$files=@();$files+=,@($manifest.entry,(Join-Path $BuildDirectory $manifest.entry))
foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){$manifest.appearanceIcons[$skin]=[ordered]@{icon="$skin/icon.png";hoverIcon="$skin/icon-hover.png"};foreach($suffix in @('','-hover')){$files+=,@(("$skin/icon$suffix.png"),(Join-Path $root "assets/visual-identity/tools/$skin/recording$suffix-1024.png"))}}
foreach($suffix in @('','-hover')){$files+=,@(("icon$suffix.png"),(Join-Path $root "assets/visual-identity/tools/png/recording$suffix-120.png"))}
foreach($file in (Get-ChildItem -LiteralPath (Join-Path $BuildDirectory 'recording-media') -File | Sort-Object Name)){
    if($file.Name -match '^(ffmpeg\.exe|ffprobe\.exe|source\.json|build-recording-media\.sh|LICENSE\.md|COPYING\.LGPLv(2\.1|3)|winpthreads-LICENSE\.txt|libgcc-COPYING(?:3|\.RUNTIME)\.txt|(avcodec|avfilter|avformat|avutil|swresample|swscale|libwinpthread)-\d+\.dll)$'){
        $files+=,@(('recording-media/'+$file.Name),$file.FullName)
    }
}
Add-Type -AssemblyName System.IO.Compression
$out=Join-Path $BuildDirectory 'Bundled';[IO.Directory]::CreateDirectory($out)|Out-Null
$file=[IO.File]::Open((Join-Path $out 'official.recording.zhplugin'),[IO.FileMode]::Create)
$zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
try{
    $entry=$zip.CreateEntry('manifest.json');$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero);$stream=$entry.Open();$bytes=[Text.UTF8Encoding]::new($false).GetBytes(($manifest|ConvertTo-Json -Depth 12 -Compress));$stream.Write($bytes,0,$bytes.Length);$stream.Dispose()
    foreach($item in $files){$entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::SmallestSize);$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero);$stream=$entry.Open();$input=[IO.File]::OpenRead($item[1]);try{$input.CopyTo($stream)}finally{$input.Dispose();$stream.Dispose()}}
}finally{$zip.Dispose();$file.Dispose()}
