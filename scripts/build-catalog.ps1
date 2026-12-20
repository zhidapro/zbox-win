param(
    [Parameter(Mandatory=$true)][string]$OutputDirectory,
    [Parameter(Mandatory=$true)][string]$BundleDirectory
)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression
$root=Split-Path $PSScriptRoot -Parent
$catalog = Get-Content -Raw -LiteralPath (Join-Path $root 'resources/catalog.json') | ConvertFrom-Json -AsHashtable
$englishSummaries=@{
    'official.sql'='Format, minify and clean standard SQL and locate syntax errors.'
    'official.layout'='Arrange windows in halves or quarters and move them between displays.'
    'official.colorpicker'='Inspect magnified screen pixels and copy HEX, RGB or HSL.'
    'official.input-source'='Select input sources automatically for each app, preserving temporary manual choices.'
    'official.recorder'='Record microphone and system audio, pause, resume and save automatically.'
    'official.wechat-editor'='Edit, save and format articles for WeChat.'
    'official.image-workbench'='Compress, crop, combine and batch-process images locally.'
}
$rows=@($catalog.apps)
$order=@($catalog.order)
$ids=@($rows.id | Sort-Object -Unique)
if($rows.Count -ne $ids.Count -or $order.Count -ne $ids.Count -or
    @($order | Sort-Object -Unique).Count -ne $ids.Count -or @($order | Where-Object {$_ -notin $ids}).Count){
    throw 'Invalid Windows light app catalog or display order.'
}
$count=$rows.Count
$header="#pragma once`n#include <array>`n#include <span>`nnamespace zbox {`nstruct CatalogAction {const char* id;const wchar_t* title;bool requiresUI;};`nstruct CatalogApp {const char* id;const wchar_t* name;const char* runtime;const char* bundledVersion;const char* minimumHostVersion;const char* maximumHostVersion;unsigned hostProtocol;const char* homeEntry;bool available;int category;const wchar_t* summary;const wchar_t* englishSummary;const wchar_t* detailSummary;const wchar_t* englishDetailSummary;const wchar_t* introduction;const wchar_t* englishIntroduction;const wchar_t* platforms;std::span<const CatalogAction> actions;const wchar_t* englishName;const wchar_t* keywords;};`n"
$catalogRows=''
$escape={param([string]$value) $value.Replace('\','\\').Replace('"','\"').Replace("`r",'\r').Replace("`n",'\n').Replace("`t",'\t')}
foreach($row in $rows){
    $zip=[IO.Compression.ZipFile]::OpenRead((Join-Path $BundleDirectory "$($row.id).zhplugin"))
    try {
        $reader=[IO.StreamReader]::new($zip.GetEntry('manifest.json').Open())
        try {$manifest=$reader.ReadToEnd()|ConvertFrom-Json} finally {$reader.Dispose()}
    } finally {$zip.Dispose()}
    if($manifest.id -ne $row.id -or $manifest.runtime -ne $row.runtime -or 'windows-x86_64' -notin $manifest.platforms){
        throw "Unexpected Windows bundle manifest: $($row.id)"
    }
    $row.version=$manifest.version
    $row.minimumHostVersion=[string]$manifest.minimumHostVersion
    $row.maximumHostVersion=[string]$manifest.maximumHostVersion
    $row.hostProtocol=$manifest.hostProtocol
    $row.available=$true
    $row.englishSummary=if($englishSummaries.ContainsKey($row.id)){$englishSummaries[$row.id]}elseif($row.englishDetailSummary){$row.englishDetailSummary}else{$row.summary}
    $row.detailSummary=if($manifest.summary){[string]$manifest.summary}else{$row.summary}
    $row.platforms=@($manifest.platforms)
    $row.actions=@(if($null -eq $manifest.actions){@{id='open';title='打开';requiresUI=$true}}else{$manifest.actions})
    $actionArray='CatalogActions'+$row.id.Substring(9).Replace('-','_')
    $actions=@($row.actions | ForEach-Object {
        '{"'+(&$escape $_.id)+'",L"'+(&$escape $_.title)+'",'+([bool]$_.requiresUI).ToString().ToLowerInvariant()+'}'
    })
    $header+="inline constexpr std::array<CatalogAction,$($actions.Count)> $actionArray={{"+($actions -join ',')+"}};`n"
    $catalogRows+='    {"'+$row.id+'",L"'+$row.name+'","'+$row.runtime+'","'+$row.version+'","'+$row.minimumHostVersion+'","'+$row.maximumHostVersion+'",'+$row.hostProtocol+',"'+$row.homeEntry+'",'+$row.available.ToString().ToLowerInvariant()+','+$row.category+',L"'+(&$escape $row.summary)+'",L"'+(&$escape $row.englishSummary)+'",L"'+(&$escape $row.detailSummary)+'",L"'+(&$escape $row.englishDetailSummary)+'",L"'+(&$escape $row.introduction)+'",L"'+(&$escape $row.englishIntroduction)+'",L"'+(&$escape ($row.platforms -join ', '))+'",'+$actionArray+',L"'+(&$escape $row.englishName)+'",L"'+(&$escape $row.keywords)+'"},'+"`n"
}
$header+="inline constexpr std::array<CatalogApp,$count> Catalog={{`n"+$catalogRows
$header+='}};'+"`ninline constexpr std::array<const char*,$count> CatalogOrder={"+(($order|ForEach-Object {'"'+$_+'"'}) -join ',')+"};`n}`n"
$header=$header.Replace("`n}`n","`ninline constexpr std::array<const char*,$count> DiscoveryOrder={"+(($rows|Sort-Object { [int]$_.discoveryOrder }|ForEach-Object {'"'+$_.id+'"'}) -join ',')+"};`n}`n")
[IO.Directory]::CreateDirectory($OutputDirectory)|Out-Null
$catalogIcons=Join-Path $OutputDirectory 'CatalogIcons'
[IO.Directory]::CreateDirectory($catalogIcons)|Out-Null
$skins=@('classic','clear-sky','rose-white','lavender','minimal','minimal-dark')
foreach($directory in @($catalogIcons)+@($skins|ForEach-Object {Join-Path $catalogIcons $_})){
    [IO.Directory]::CreateDirectory($directory)|Out-Null
}
foreach($row in $rows){$name=switch($row.id){'official.screenshot' {'capture'} 'official.pin' {'pin-display'} 'official.capture-pin' {'pin'} default {$row.id.Substring(9)}};$source=Join-Path $root ('assets/visual-identity/tools/png/'+$name+'-120.png');$target=Join-Path $OutputDirectory ('CatalogIcons/'+$row.id+'.png');if(!(Test-Path -LiteralPath $source)){throw "Missing source icon: $source"};Copy-Item -LiteralPath $source -Destination $target -Force}
foreach($row in $rows){
    $name=switch($row.id){'official.screenshot' {'capture'} 'official.pin' {'pin-display'} 'official.capture-pin' {'pin'} default {$row.id.Substring(9)}}
    foreach($skin in $skins){foreach($suffix in @('','-hover')){$source=Join-Path $root $(if($skin -eq 'classic'){'assets/visual-identity/tools/png/'+$name+$suffix+'-120.png'}else{'assets/visual-identity/tools/'+$skin+'/'+$name+$suffix+'-1024.png'});Copy-Item -LiteralPath $source -Destination (Join-Path $OutputDirectory ('CatalogIcons/'+$skin+'/'+$row.id+$suffix+'.png')) -Force}}
}
[IO.Directory]::CreateDirectory((Join-Path $OutputDirectory 'Brand'))|Out-Null
foreach($skin in @('classic','clear-sky','warm-workbench','rose-white','lavender','minimal','minimal-dark')){$name=switch($skin){'warm-workbench' {'warm-white-128.png'} 'rose-white' {'rose-white-128.png'} 'lavender' {'lavender-128.png'} 'minimal' {'minimal-128.png'} 'minimal-dark' {'minimal-dark-128.png'} default {'logo-128.png'}};Copy-Item -LiteralPath (Join-Path $root ('assets/visual-identity/brand/'+$name)) -Destination (Join-Path $OutputDirectory ('Brand/'+$skin+'.png')) -Force}
Copy-Item -LiteralPath (Join-Path $root 'assets/visual-identity/brand/about-wechat.png') -Destination (Join-Path $OutputDirectory 'Brand/about-wechat.png') -Force
foreach($output in @(@('product_catalog.hpp',$header),@('product-catalog.json',($rows|ConvertTo-Json -Depth 8)))){
    $path=Join-Path $OutputDirectory $output[0]
    if(!(Test-Path -LiteralPath $path) -or [IO.File]::ReadAllText($path) -cne $output[1]){[IO.File]::WriteAllText($path,$output[1],[Text.UTF8Encoding]::new($false))}
}
