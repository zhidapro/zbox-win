param([Parameter(Mandatory=$true)][string]$BuildDirectory,[Parameter(Mandatory=$true)][string]$Output)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
Add-Type -AssemblyName System.IO.Compression
$checks=[Collections.Generic.List[object]]::new()
function Same($label,[byte[]]$actual,[byte[]]$expected){
    $hash=[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($actual))
    if($hash -ne [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($expected))){throw "Artwork differs: $label"}
    $checks.Add([ordered]@{check=$label;sha256=$hash})
}
$catalog=Get-Content -LiteralPath (Join-Path $BuildDirectory 'generated/product-catalog.json') -Raw|ConvertFrom-Json
if ($catalog.id -contains 'official.notes-export' -or
    (Get-ChildItem -LiteralPath (Join-Path $BuildDirectory 'generated/CatalogIcons') -Recurse -File -Filter 'official.notes-export*.png') -or
    (Test-Path -LiteralPath (Join-Path $BuildDirectory 'Bundled/official.notes-export.zhplugin'))) {
    throw 'Export Notes must be absent from Windows catalog and assets'
}
foreach($app in $catalog){
    $name=switch($app.id){'official.screenshot'{'capture'} 'official.pin'{'pin-display'} 'official.capture-pin'{'pin'} default{$app.id.Substring(9)}}
    foreach($skin in @('classic','clear-sky','rose-white','lavender','minimal','minimal-dark')){foreach($suffix in @('','-hover')){
        $source=if($skin -eq 'classic'){"tools/png/$name$suffix-120.png"}else{"tools/$skin/$name$suffix-1024.png"}
        Same "catalog/$($app.id)/$skin$suffix" ([IO.File]::ReadAllBytes((Join-Path $BuildDirectory "generated/CatalogIcons/$skin/$($app.id)$suffix.png"))) ([IO.File]::ReadAllBytes((Join-Path $root "assets/visual-identity/$source")))
    }}
    if($app.available){
        $zip=[IO.Compression.ZipFile]::OpenRead((Join-Path $BuildDirectory "Bundled/$($app.id).zhplugin"))
        try{$manifestStream=$zip.GetEntry('manifest.json').Open();$reader=[IO.StreamReader]::new($manifestStream);try{$manifest=$reader.ReadToEnd()|ConvertFrom-Json}finally{$reader.Dispose()};if(!$zip.GetEntry($manifest.entry)){throw "Bundle entry missing: $($app.id)"}
        foreach($key in @('id','runtime','version','minimumHostVersion','maximumHostVersion','hostProtocol')){
            if([string]$app.$key -ne [string]$manifest.$key){throw "Catalog $key differs from bundle: $($app.id)"}
        }
        foreach($skin in @('classic','clear-sky','rose-white','lavender','minimal','minimal-dark')){foreach($suffix in @('','-hover')){
            $path=if($skin -eq 'classic'){"icon$suffix.png"}else{"$skin/icon$suffix.png"}
            $stream=$zip.GetEntry($path).Open();$memory=[IO.MemoryStream]::new()
            try{$stream.CopyTo($memory);Same "bundle/$($app.id)/$skin$suffix" $memory.ToArray() ([IO.File]::ReadAllBytes((Join-Path $BuildDirectory "generated/CatalogIcons/$skin/$($app.id)$suffix.png")))}finally{$stream.Dispose();$memory.Dispose()}
        }}}finally{$zip.Dispose()}
    }
}
foreach($skin in @('classic','clear-sky','warm-workbench','rose-white','lavender','minimal','minimal-dark')){
    $source=switch($skin){'warm-workbench'{'warm-white-128.png'} 'rose-white'{'rose-white-128.png'} 'lavender'{'lavender-128.png'} 'minimal'{'minimal-128.png'} 'minimal-dark'{'minimal-dark-128.png'} default{'logo-128.png'}}
    Same "brand/$skin" ([IO.File]::ReadAllBytes((Join-Path $BuildDirectory "generated/Brand/$skin.png"))) ([IO.File]::ReadAllBytes((Join-Path $root "assets/visual-identity/brand/$source")))
}
Add-Type @'
using System;using System.Runtime.InteropServices;
public static class ArtworkResource {
 [DllImport("kernel32",CharSet=CharSet.Unicode)]static extern IntPtr LoadLibraryEx(string path,IntPtr file,uint flags);
 [DllImport("kernel32")]static extern IntPtr FindResource(IntPtr module,IntPtr name,IntPtr type);
 [DllImport("kernel32")]static extern IntPtr LoadResource(IntPtr module,IntPtr resource);
 [DllImport("kernel32")]static extern IntPtr LockResource(IntPtr resource);
 [DllImport("kernel32")]static extern uint SizeofResource(IntPtr module,IntPtr resource);
 [DllImport("kernel32")]static extern bool FreeLibrary(IntPtr module);
 public static byte[] Read(string path,int id,int type){var m=LoadLibraryEx(path,IntPtr.Zero,2);if(m==IntPtr.Zero)throw new Exception("PE open");try{var r=FindResource(m,(IntPtr)id,(IntPtr)type);if(r==IntPtr.Zero)throw new Exception("PE resource");var data=new byte[SizeofResource(m,r)];Marshal.Copy(LockResource(LoadResource(m,r)),data,0,data.Length);return data;}finally{FreeLibrary(m);}}
}
'@
foreach($app in @('host','host-validation','screenshot','pin','switch','layout')){
    $exe=Join-Path $BuildDirectory $(if($app -eq 'host-validation'){"zbox-$app.exe"}else{"zbox-$app.exe"});$icon=if($app -eq 'host-validation'){'host'}else{$app}
    $ico=[IO.File]::ReadAllBytes((Join-Path $BuildDirectory "generated/app-icons/$icon.ico"));$group=[ArtworkResource]::Read($exe,101,14)
    $count=[BitConverter]::ToUInt16($ico,4);if([BitConverter]::ToUInt16($group,4) -ne $count){throw 'PE icon representation count'}
    for($i=0;$i -lt $count;$i++){
        $entry=6+16*$i;$length=[BitConverter]::ToUInt32($ico,$entry+8);$offset=[BitConverter]::ToUInt32($ico,$entry+12);$payload=[byte[]]::new($length);[Array]::Copy($ico,$offset,$payload,0,$length)
        Same "exe/$app/size-$($ico[$entry])" ([ArtworkResource]::Read($exe,[BitConverter]::ToUInt16($group,6+14*$i+12),3)) $payload
    }
}
$checks|ConvertTo-Json -Depth 4|Set-Content -LiteralPath $Output -Encoding utf8
Write-Output "PASS $($checks.Count) artwork hash checks (catalog, bundles, brand, PE icons)"
