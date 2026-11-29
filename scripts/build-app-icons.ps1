param([Parameter(Mandatory=$true)][string]$OutputDirectory)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
Add-Type -AssemblyName System.Drawing
[IO.Directory]::CreateDirectory($OutputDirectory)|Out-Null
# Build Windows ICO files from the checked-in source artwork.
foreach($entry in @(@('host','brand/app-icon-ai.png'),@('tray','brand/app-icon-ai.png'),@('screenshot','tools/png/capture-120.png'),@('pin','tools/png/pin-display-120.png'),@('switch','tools/png/switch-120.png'),@('layout','tools/png/layout-120.png'),@('clipboard','tools/png/clipboard-120.png'),@('reply','tools/png/reply-120.png'),@('habit','tools/png/daily-reminder-120.png'),@('input-source','tools/png/input-source-120.png'),@('colorpicker','tools/png/colorpicker-120.png'),@('recording','tools/png/recording-120.png'),@('recorder','tools/png/recorder-1024.png'))){
    $source=[Drawing.Image]::FromFile((Join-Path $root ('assets/visual-identity/'+$entry[1])))
    try{
        $sizes=@(16,32,48,64,128,256);$images=@()
        $tray=$entry[0] -eq 'tray'
        if($tray){
            # Trim the transparent margin around the zbox artwork for the small tray slot.
            $bounds=[Drawing.Rectangle]::new(100,105,1054,1054)
            $sizes=@(16,20,24,28,32,40,48,64)
        }
        foreach($size in $sizes){
            $bitmap=[Drawing.Bitmap]::new($size,$size);$graphics=[Drawing.Graphics]::FromImage($bitmap);$stream=[IO.MemoryStream]::new()
            try{
                $graphics.CompositingMode=[Drawing.Drawing2D.CompositingMode]::SourceCopy
                $graphics.InterpolationMode=[Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                if($tray){
                    $destination=[Drawing.Rectangle]::new(0,0,$size,$size)
                    $graphics.DrawImage($source,$destination,$bounds,[Drawing.GraphicsUnit]::Pixel)
                }else{
                    $graphics.DrawImage($source,0,0,$size,$size)
                }
                $bitmap.Save($stream,[Drawing.Imaging.ImageFormat]::Png)
                $images+=,$stream.ToArray()
            }
            finally{$stream.Dispose();$graphics.Dispose();$bitmap.Dispose()}
        }
        $file=[IO.File]::Create((Join-Path $OutputDirectory ($entry[0]+'.ico')));$writer=[IO.BinaryWriter]::new($file)
        try{
            $writer.Write([uint16]0);$writer.Write([uint16]1);$writer.Write([uint16]$sizes.Count);$offset=6+16*$sizes.Count
            for($i=0;$i -lt $sizes.Count;$i++){$writer.Write([byte]($sizes[$i]%256));$writer.Write([byte]($sizes[$i]%256));$writer.Write([uint16]0);$writer.Write([uint16]1);$writer.Write([uint16]32);$writer.Write([uint32]$images[$i].Length);$writer.Write([uint32]$offset);$offset+=$images[$i].Length}
            foreach($bytes in $images){$writer.Write([byte[]]$bytes)}
        }finally{$writer.Dispose();$file.Dispose()}
    }finally{$source.Dispose()}
}
# The installer follows the default main-window brand artwork exactly.
$sizes=@(16,32,64,128,256);$images=@();foreach($size in $sizes){$images+=,[IO.File]::ReadAllBytes((Join-Path $root "assets/visual-identity/brand/logo-$size.png"))}
$file=[IO.File]::Create((Join-Path $OutputDirectory 'installer.ico'));$writer=[IO.BinaryWriter]::new($file)
try{
    $writer.Write([uint16]0);$writer.Write([uint16]1);$writer.Write([uint16]$sizes.Count);$offset=6+16*$sizes.Count
    for($i=0;$i -lt $sizes.Count;$i++){$writer.Write([byte]($sizes[$i]%256));$writer.Write([byte]($sizes[$i]%256));$writer.Write([uint16]0);$writer.Write([uint16]1);$writer.Write([uint16]32);$writer.Write([uint32]$images[$i].Length);$writer.Write([uint32]$offset);$offset+=$images[$i].Length}
    foreach($bytes in $images){$writer.Write([byte[]]$bytes)}
}finally{$writer.Dispose();$file.Dispose()}
