param([Parameter(Mandatory=$true)][string]$BuildDirectory)
$ErrorActionPreference='Stop'
$revision='d7643a0fe3'
$sourceUrl="https://codeload.github.com/FFmpeg/FFmpeg/tar.gz/$revision"
$sourceHash='047065AA20C1CD1F7AFFAA26E463ECF484B8478240EC9530CF5AD8AAAE0FF647'
$msysUrl='https://repo.msys2.org/distrib/x86_64/msys2-base-x86_64-20260927.tar.xz'
$msysHash='EA2F31A0B6ADE63914CE441FFB022F0F6AA96982BFEFA2326460A26D5FB01322'
$cache=Join-Path (Split-Path $PSScriptRoot -Parent) '.tools/recording-build'
$recipe=Join-Path $PSScriptRoot 'build-recording-media.sh'
$recipeHash=(Get-FileHash -LiteralPath $recipe).Hash
$out=Join-Path $BuildDirectory 'recording-media'
[IO.Directory]::CreateDirectory($cache)|Out-Null

function RestoreArchive($Url,$Path,$Hash){
    if(!(Test-Path -LiteralPath $Path)){
        $download="$Path.download"
        Invoke-WebRequest $Url -OutFile $download
        if((Get-FileHash -LiteralPath $download).Hash -ne $Hash){throw "Recording dependency checksum mismatch for $Url"}
        Move-Item -LiteralPath $download -Destination $Path
    }
    if((Get-FileHash -LiteralPath $Path).Hash -ne $Hash){throw "Recording dependency checksum mismatch for $Path"}
}

$source=Join-Path $cache "FFmpeg-$revision"
$stamp=Join-Path $source 'zbox-recipe.sha256'
$tools=Join-Path $cache 'msys64'
$cacheLock=[IO.File]::Open((Join-Path $cache 'build.lock'),[IO.FileMode]::OpenOrCreate,[IO.FileAccess]::ReadWrite,[IO.FileShare]::ReadWrite)
try{
    $deadline=[DateTime]::UtcNow.AddMinutes(10)
    while($true){
        try{$cacheLock.Lock(0,1);break}catch [IO.IOException]{if([DateTime]::UtcNow -ge $deadline){throw};Start-Sleep -Seconds 2}
    }
    if(!(Test-Path -LiteralPath $stamp) -or (Get-Content -LiteralPath $stamp -Raw).Trim() -ne $recipeHash){
        $sourceArchive=Join-Path $cache 'ffmpeg.tar.gz'
        RestoreArchive $sourceUrl $sourceArchive $sourceHash
        $bash=Join-Path $tools 'usr/bin/bash.exe'
        if(!(Test-Path -LiteralPath $bash)){
            $msysArchive=Join-Path $cache 'msys2.tar.xz'
            RestoreArchive $msysUrl $msysArchive $msysHash
            & tar.exe -xf $msysArchive -C $cache
            if($LASTEXITCODE){throw 'Could not unpack the MSYS2 build tools'}
        }
        $env:MSYSTEM='MINGW64'
        $env:CHERE_INVOKING='1'
        if(!(Test-Path "$tools/mingw64/bin/gcc.exe") -or !(Test-Path "$tools/usr/bin/make.exe") -or !(Test-Path "$tools/mingw64/bin/nasm.exe")){
            & $bash -lc 'pacman -Sy --needed --noconfirm make mingw-w64-x86_64-gcc mingw-w64-x86_64-nasm'
            if($LASTEXITCODE){throw 'Could not provision the recording build tools'}
        }
        & tar.exe -xf $sourceArchive -C $cache
        if($LASTEXITCODE){throw 'Could not unpack the FFmpeg source'}
        Push-Location -LiteralPath $source
        try{
            if(Test-Path 'ffbuild/config.mak'){
                & $bash -lc 'make -r distclean'
                if($LASTEXITCODE){throw 'Could not clean the previous FFmpeg build'}
            }
            & $bash -lc 'set -o pipefail; sed "s/\r$//" "$1" | bash' -- ($recipe.Replace('\','/'))
            if($LASTEXITCODE){throw 'FFmpeg build failed'}
            Set-Content -LiteralPath $stamp -Value $recipeHash -Encoding ascii
        }finally{Pop-Location}
    }

    [IO.Directory]::CreateDirectory($out)|Out-Null
    foreach($name in 'ffmpeg.exe','ffprobe.exe','COPYING.LGPLv2.1','COPYING.LGPLv3','LICENSE.md'){
        Copy-Item -LiteralPath (Join-Path $source $name) -Destination $out
    }
    foreach($library in 'avcodec','avfilter','avformat','avutil','swresample','swscale'){
        $dll=Get-ChildItem -LiteralPath (Join-Path $source "lib$library") -Filter "$library-*.dll" -File
        if(@($dll).Count -ne 1){throw "Missing or ambiguous $library DLL"}
        Copy-Item -LiteralPath $dll.FullName -Destination $out
    }
    Copy-Item -LiteralPath (Join-Path $tools 'mingw64/bin/libwinpthread-1.dll') -Destination $out
    Copy-Item -LiteralPath (Join-Path $tools 'mingw64/share/licenses/libwinpthread/COPYING') -Destination (Join-Path $out 'winpthreads-LICENSE.txt')
    Copy-Item -LiteralPath (Join-Path $tools 'mingw64/share/licenses/libgcc/COPYING3') -Destination (Join-Path $out 'libgcc-COPYING3.txt')
    Copy-Item -LiteralPath (Join-Path $tools 'mingw64/share/licenses/libgcc/COPYING.RUNTIME') -Destination (Join-Path $out 'libgcc-COPYING.RUNTIME.txt')
    Copy-Item -LiteralPath $recipe -Destination $out
    [ordered]@{url=$sourceUrl;sha256=$sourceHash.ToLowerInvariant();revision=$revision;license='LGPL-3.0-or-later';buildRecipe='build-recording-media.sh'} |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $out 'source.json') -Encoding utf8
}finally{$cacheLock.Dispose()}
