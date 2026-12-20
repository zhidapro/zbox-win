param([Parameter(Mandatory=$true)][string]$BuildDirectory)
$ErrorActionPreference='Stop'
# Ordered nested maps keep identical inputs byte-stable across PowerShell processes.
# Internal build inputs for the unified installer, not a release/distribution package.
$root=Split-Path $PSScriptRoot -Parent
$out=Join-Path $BuildDirectory 'Bundled'
[IO.Directory]::CreateDirectory($out) | Out-Null
Add-Type -AssemblyName System.IO.Compression
function Action($id,$inputFields,$outputFields,$requiresUI=$true){
    [ordered]@{id=$id;title=$id;input=$inputFields;output=$outputFields;requiresUI=$requiresUI;agentCallable=$false}
}

# Windows Web light apps use independently versioned manifests.
$webApps = @(
    @('json','JSON助手','1.9.18'), @('sql','SQL助手','1.0.3'), @('diff','文本比对','1.8.18'),
    @('wechat-editor','公众号排版','2.0.4'), @('calendar','中华日历','1.0.13'),
    @('image-workbench','图像处理','1.0.17'), @('translator','外语翻译','1.0.14'),
    @('hot-news','热点新闻','1.2.0'), @('prompt-library','提示词库','1.0.0'),
    @('network-assistant','网络助手','1.1.0'), @('timestamp','Unix时间戳','1.0.2')
)
$catalog=Get-Content -Raw -LiteralPath (Join-Path $root 'resources/catalog.json') | ConvertFrom-Json
foreach($webApp in $webApps){
$slug=$webApp[0];$id='official.'+$slug
$manifest=[ordered]@{schemaVersion=2;id=$id;name=$webApp[1];version=$webApp[2];hostProtocol=1;minimumHostVersion='0.1.0';platforms=@('windows-x86_64');runtime='web';entry='index.html';icon='icon.png';hoverIcon='icon-hover.png';appearanceIcons=[ordered]@{};capabilities=@('clipboard.writeText');preparesClose=($slug -eq 'diff');actions=@((Action 'open' ([ordered]@{}) ([ordered]@{status='Window status'})))}
if($slug -eq 'translator'){$manifest.actions[0].agentCallable=$true;$manifest.capabilities=@('clipboard.writeText','clipboard.readText','network.request','settings.read','settings.open');$manifest.preparesClose=$false;$manifest.web=Get-Content -Raw -LiteralPath (Join-Path $root 'plugins/translator-web.json')|ConvertFrom-Json -AsHashtable}
if($slug -eq 'wechat-editor'){$manifest.capabilities=@('archive.manage','clipboard.writeRichText','network.image','storage.readText','storage.writeText');$manifest.preparesClose=$true;$manifest.web=[ordered]@{storageDirectories=@('preferences');window=[ordered]@{width=1360;height=820;minimumWidth=760;minimumHeight=620;englishTitle='WeChat Formatter';initialHeightFraction=0.8}}}
if($slug -eq 'image-workbench'){$manifest.capabilities=@('file.export','settings.open');$manifest.preparesClose=$true;$manifest.web=[ordered]@{window=[ordered]@{width=1200;height=800;minimumWidth=760;minimumHeight=600;englishTitle='Image Studio'}}}
if($slug -eq 'calendar'){$manifest.capabilities=@('network.fetch','storage.readText','storage.writeText');$manifest.preparesClose=$false;$manifest.web=[ordered]@{networkResources=@('https://raw.githubusercontent.com/NateScarlet/holiday-cn/master/{year}.json');storageDirectories=@('calendar-data');storageRoot='business';window=[ordered]@{width=640;height=800;minimumWidth=640;minimumHeight=780;englishTitle='Zhonghua Calendar';readOnly=$true}}}
$items=@()
if($slug -in @('timestamp','network-assistant','hot-news','prompt-library')){
    $app=$catalog.apps | Where-Object { $_.id -eq $id }
    $manifest.minimumHostVersion='1.1.2'
    $manifest.summary=$app.summary
    $manifest.actions[0].title='打开'+$app.name
    $manifest.preparesClose=($slug -ne 'timestamp')
    $manifest.capabilities=@('settings.read')
    $manifest.web=[ordered]@{}
    switch($slug){
        'timestamp' {
            $manifest.capabilities+='clipboard.writeText'
            $size=880,616,720,500
        }
        'network-assistant' {
            $manifest.capabilities+=@('settings.open','clipboard.writeText','assistant.request')
            $size=1000,731,780,600
        }
        'hot-news' {
            $manifest.capabilities+=@('settings.open','news.fetch','links.open','storage.readText','storage.writeText')
            $manifest.web.storageRoot='business'
            $manifest.web.storageDirectories=@('cache')
            $size=1152,700,740,478
        }
        'prompt-library' {
            $manifest.capabilities+=@('settings.open','clipboard.writeText','links.open','storage.readText','storage.writeText')
            $manifest.web.storageRoot='business'
            $manifest.web.storageDirectories=@('prompts')
            $size=1152,702,900,556
        }
    }
    $manifest.web.window=[ordered]@{width=$size[0];height=$size[1];minimumWidth=$size[2];minimumHeight=$size[3];englishTitle=$app.englishName}
}
if($slug -in @('json','sql')){
    $manifest.capabilities+='file.export'
    $items+=,@('export-text.js',[IO.File]::ReadAllBytes((Join-Path $root 'resources/web/export-text.js')))
}
if($slug -eq 'sql'){
    $manifest.capabilities+=@('storage.readText','storage.writeText')
    $manifest.preparesClose=$true
    $manifest.web=[ordered]@{storageDirectories=@('preferences');window=[ordered]@{width=1080;height=680;minimumWidth=720;minimumHeight=480;englishTitle='SQL Assistant'}}
}
if($slug -eq 'calendar'){$years=@(2024..2026|ForEach-Object {Get-Content -Raw -LiteralPath (Join-Path $root "resources/calendar-data/$_.json")|ConvertFrom-Json});$items+=,@('data.js',[Text.UTF8Encoding]::new($false).GetBytes(('window.CalendarSchedules='+($years|ConvertTo-Json -Depth 12 -Compress)+';')));$items+=,@('holiday-cn-LICENSE.txt',[IO.File]::ReadAllBytes((Join-Path $root 'resources/calendar-data/holiday-cn-LICENSE.txt')))}
foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){$manifest.appearanceIcons[$skin]=[ordered]@{icon=$skin+'/icon.png';hoverIcon=$skin+'/icon-hover.png'};foreach($suffix in @('','-hover')){$items+=,@(($skin+'/icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/'+$skin+'/'+$slug+$suffix+'-1024.png'))))}}
foreach($suffix in @('','-hover')){$items+=,@(('icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/png/'+$slug+$suffix+'-120.png'))))}
foreach($shared in @('scrollbar.js','feedback.js','feedback.css')){
    $items+=,@($shared,[IO.File]::ReadAllBytes((Join-Path $root ('resources/web/'+$shared))))
}
$appRoot=Join-Path $root ('resources/web/'+$slug)
$resources=@(Get-ChildItem -LiteralPath $appRoot -File -Recurse)
if(!(Test-Path -LiteralPath (Join-Path $appRoot 'skin.css'))){
    $resources+=Get-Item -LiteralPath (Join-Path $root 'resources/web/skin.css')
}
foreach($resource in $resources){
    $relative=if($resource.Name -eq 'skin.css'){'skin.css'}else{[IO.Path]::GetRelativePath($appRoot,$resource.FullName).Replace('\','/')}
    $bytes=[IO.File]::ReadAllBytes($resource.FullName)
    if($relative -eq 'skin.css'){
        $skin=[IO.File]::ReadAllText($resource.FullName)
        $skin+="`n"+[IO.File]::ReadAllText((Join-Path $root 'resources/web/scrollbar.css'))
        $controls=[IO.File]::ReadAllText((Join-Path $root 'resources/web/controls.css'))
        $bytes=[Text.UTF8Encoding]::new($false).GetBytes(($skin+"`n"+$controls))
    }
    if($relative -eq 'index.html'){
        $index=[IO.File]::ReadAllText($resource.FullName)
        $bytes=[Text.UTF8Encoding]::new($false).GetBytes($index.Replace('</head>','<script defer src="scrollbar.js"></script></head>'))
    }
    $items+=,@($relative,$bytes)
}
$items+=,@('manifest.json',[Text.UTF8Encoding]::new($false).GetBytes(($manifest|ConvertTo-Json -Depth 12 -Compress)))
$file=[IO.File]::Open((Join-Path $out ($id+'.zhplugin')),[IO.FileMode]::Create)
$zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
try{foreach($item in $items){$entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::Optimal);$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero);$stream=$entry.Open();try{$stream.Write($item[1],0,$item[1].Length)}finally{$stream.Dispose()}}}finally{$zip.Dispose();$file.Dispose()}
}
foreach($id in @('official.screenshot','official.pin','official.capture-pin')){
    $pin=$id -eq 'official.pin'
    $version=switch($id){'official.screenshot'{'1.16.1'} 'official.pin'{'1.8.30'} 'official.capture-pin'{'3.5.31'}}
    if(!$version){throw "Missing version source for $id"}
    $outputs=if($pin){[ordered]@{status='Window status'}}else{[ordered]@{status='Capture result';handle='Owned shared image handle';width='Pixel width';height='Pixel height'}}
    $actions=@((Action 'open' ([ordered]@{}) $outputs))
    if($pin){
        foreach($action in @('pin.clipboard','pin.file','pin.toggle')){$actions+=Action $action ([ordered]@{}) $outputs}
        $actions+=Action 'pin.open' ([ordered]@{path=[ordered]@{description='User-selected image path';required=$true}}) $outputs
        $fields=[ordered]@{};foreach($key in @('handle','width','height')){$fields[$key]=[ordered]@{description=$key;required=$true}}
        $actions+=Action 'pin.receive' $fields $outputs
    }else{
        $actions+=Action 'capture' ([ordered]@{mode=[ordered]@{description='region, window or monitor';required=$false}}) $outputs
        $actions+=Action 'image.ack' ([ordered]@{}) ([ordered]@{}) $false
    }
    $manifest=[ordered]@{schemaVersion=2;id=$id;name=$(if($pin){'贴图展示'}elseif($id -eq 'official.capture-pin'){'截屏贴图'}else{'屏幕截图'});version=$version;hostProtocol=1;minimumHostVersion='0.1.0';platforms=@('windows-x86_64');runtime='native';entry=('zbox-'+$id.Substring(9)+'.exe');icon='icon.png';hoverIcon='icon-hover.png';appearanceIcons=[ordered]@{};capabilities=@(if($pin){'clipboard.readImage'}else{'screen.capture';'clipboard.writeImage';if($id -eq 'official.screenshot'){'clipboard.writeText';'network.request'}});preparesClose=$true;actions=$actions}
    $target=Join-Path $out ($id+'.zhplugin')
    $file=[IO.File]::Open($target,[IO.FileMode]::Create)
    $zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
    try{
        foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){$manifest.appearanceIcons[$skin]=[ordered]@{icon=$skin+'/icon.png';hoverIcon=$skin+'/icon-hover.png'}}
        $content=[Text.UTF8Encoding]::new($false).GetBytes(($manifest|ConvertTo-Json -Depth 12 -Compress))
        $exe=Join-Path $BuildDirectory $(if($pin){'zbox-pin.exe'}else{'zbox-screenshot.exe'})
        $iconName=if($pin){'pin-display'}elseif($id -eq 'official.capture-pin'){'pin'}else{'capture'}
        $icon=Join-Path $root ('assets/visual-identity/tools/png/'+$iconName+'-120.png')
        $items=@(@('manifest.json',$content),@($manifest.entry,[IO.File]::ReadAllBytes($exe)),@('icon.png',[IO.File]::ReadAllBytes($icon)),@('icon-hover.png',[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/png/'+$iconName+'-hover-120.png')))))
        foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){foreach($suffix in @('','-hover')){$entryName=$skin+'/icon'+$suffix+'.png';$iconBytes=[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/'+$skin+'/'+$iconName+$suffix+'-1024.png')));$items+=,@($entryName,$iconBytes)}}
        foreach($item in $items){
            $entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::Optimal);$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero)
            $stream=$entry.Open();try{$stream.Write($item[1],0,$item[1].Length)}finally{$stream.Dispose()}
        }
    }finally{$zip.Dispose();$file.Dispose()}
}
# Application switch has an independent Windows manifest and the same native protocol.
$id='official.switch'
$manifest=[ordered]@{schemaVersion=2;id=$id;name='应用快切';version='1.0.14';hostProtocol=1;minimumHostVersion='0.1.0';platforms=@('windows-x86_64');runtime='native';entry='zbox-switch.exe';icon='icon.png';hoverIcon='icon-hover.png';appearanceIcons=[ordered]@{};capabilities=@('app.activate');preparesClose=$false;actions=@((Action 'open' ([ordered]@{}) ([ordered]@{status='Settings entry'})),(Action 'activate' ([ordered]@{path=[ordered]@{description='Selected application target';required=$true}}) ([ordered]@{status='Activation result'}) $false))}
$items=@();$items+=,@($manifest.entry,[IO.File]::ReadAllBytes((Join-Path $BuildDirectory $manifest.entry)))
foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){$manifest.appearanceIcons[$skin]=[ordered]@{icon=$skin+'/icon.png';hoverIcon=$skin+'/icon-hover.png'};foreach($suffix in @('','-hover')){$items+=,@(($skin+'/icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/'+$skin+'/switch'+$suffix+'-1024.png'))))}}
foreach($suffix in @('','-hover')){$items+=,@(('icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/png/switch'+$suffix+'-120.png'))))}
$items+=,@('manifest.json',[Text.UTF8Encoding]::new($false).GetBytes(($manifest|ConvertTo-Json -Depth 12 -Compress)))
$file=[IO.File]::Open((Join-Path $out ($id+'.zhplugin')),[IO.FileMode]::Create);$zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
try{foreach($item in $items){$entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::Optimal);$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero);$stream=$entry.Open();try{$stream.Write($item[1],0,$item[1].Length)}finally{$stream.Dispose()}}}finally{$zip.Dispose();$file.Dispose()}

# Desktop layout uses the same installer, endpoint and independently versioned manifest.
$id='official.layout'
$manifest=[ordered]@{schemaVersion=2;id=$id;name='桌面排列';version='1.0.24';hostProtocol=1;minimumHostVersion='0.1.0';platforms=@('windows-x86_64');runtime='native';entry='zbox-layout.exe';icon='icon.png';hoverIcon='icon-hover.png';appearanceIcons=[ordered]@{};capabilities=@('window.arrange');preparesClose=$false;background=[ordered]@{action='listen';enabledSetting='hoverEnabled'};actions=@((Action 'open' ([ordered]@{}) ([ordered]@{status='Window status'})),(Action 'select-target' ([ordered]@{window=[ordered]@{description='Target HWND';required=$true};pid=[ordered]@{description='Target process';required=$true}}) ([ordered]@{status='Selection status'}) $false),(Action 'layout' ([ordered]@{action=[ordered]@{description='Declared layout action';required=$true};window=[ordered]@{description='Target HWND';required=$true};pid=[ordered]@{description='Target process';required=$true}}) ([ordered]@{status='Layout result'}) $false),(Action 'listen' ([ordered]@{}) ([ordered]@{status='Listener status'}) $false),(Action 'settings' ([ordered]@{}) ([ordered]@{status='Listener status'}) $false))}
$items=@();$items+=,@($manifest.entry,[IO.File]::ReadAllBytes((Join-Path $BuildDirectory $manifest.entry)))
foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){$manifest.appearanceIcons[$skin]=[ordered]@{icon=$skin+'/icon.png';hoverIcon=$skin+'/icon-hover.png'};foreach($suffix in @('','-hover')){$items+=,@(($skin+'/icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/'+$skin+'/layout'+$suffix+'-1024.png'))))}}
foreach($suffix in @('','-hover')){$items+=,@(('icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/png/layout'+$suffix+'-120.png'))))}
$items+=,@('manifest.json',[Text.UTF8Encoding]::new($false).GetBytes(($manifest|ConvertTo-Json -Depth 12 -Compress)))
$file=[IO.File]::Open((Join-Path $out ($id+'.zhplugin')),[IO.FileMode]::Create);$zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
try{foreach($item in $items){$entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::Optimal);$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero);$stream=$entry.Open();try{$stream.Write($item[1],0,$item[1].Length)}finally{$stream.Dispose()}}}finally{$zip.Dispose();$file.Dispose()}

# Clipboard history: collection starts only after explicit host enablement.
$id='official.clipboard'
$manifest=[ordered]@{schemaVersion=2;id=$id;name='多剪切板';version='1.0.24';hostProtocol=1;minimumHostVersion='0.1.0';platforms=@('windows-x86_64');runtime='native';entry='zbox-clipboard.exe';icon='icon.png';hoverIcon='icon-hover.png';appearanceIcons=[ordered]@{};capabilities=@('clipboard.history','clipboard.write','target.paste');preparesClose=$false;background=[ordered]@{action='listen';enabledSetting='collectionEnabled'};actions=@((Action 'open' ([ordered]@{}) ([ordered]@{status='Panel status'})),(Action 'listen' ([ordered]@{}) ([ordered]@{status='Collection status'}) $false),(Action 'settings' ([ordered]@{}) ([ordered]@{status='Settings status'}) $false),(Action 'paste.result' ([ordered]@{failed=[ordered]@{description='Paste failed';required=$true};message=[ordered]@{description='User feedback';required=$true}}) ([ordered]@{status='Feedback status'}) $false))}
$items=@();$items+=,@($manifest.entry,[IO.File]::ReadAllBytes((Join-Path $BuildDirectory $manifest.entry)))
foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){$manifest.appearanceIcons[$skin]=[ordered]@{icon=$skin+'/icon.png';hoverIcon=$skin+'/icon-hover.png'};foreach($suffix in @('','-hover')){$items+=,@(($skin+'/icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/'+$skin+'/clipboard'+$suffix+'-1024.png'))))}}
foreach($suffix in @('','-hover')){$items+=,@(('icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/png/clipboard'+$suffix+'-120.png'))))}
$items+=,@('manifest.json',[Text.UTF8Encoding]::new($false).GetBytes(($manifest|ConvertTo-Json -Depth 12 -Compress)))
$file=[IO.File]::Open((Join-Path $out ($id+'.zhplugin')),[IO.FileMode]::Create);$zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
try{foreach($item in $items){$entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::Optimal);$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero);$stream=$entry.Open();try{$stream.Write($item[1],0,$item[1].Length)}finally{$stream.Dispose()}}}finally{$zip.Dispose();$file.Dispose()}
# Quick replies settings own phrase data; the native endpoint only reads the shared library.
$id='official.reply'
$manifest=[ordered]@{schemaVersion=2;id=$id;name='快捷回复';version='1.1.13';hostProtocol=1;minimumHostVersion='0.1.5';platforms=@('windows-x86_64');runtime='native';entry='zbox-reply.exe';icon='icon.png';hoverIcon='icon-hover.png';appearanceIcons=[ordered]@{};capabilities=@('clipboard.writeText','target.paste');preparesClose=$false;actions=@((Action 'open' ([ordered]@{}) ([ordered]@{status='Panel status'})),(Action 'settings' ([ordered]@{}) ([ordered]@{status='Reload status'}) $false),(Action 'paste.result' ([ordered]@{failed=[ordered]@{description='Paste failed';required=$true};message=[ordered]@{description='User feedback';required=$true}}) ([ordered]@{status='Feedback status'}) $false))}
$items=@();$items+=,@($manifest.entry,[IO.File]::ReadAllBytes((Join-Path $BuildDirectory $manifest.entry)))
foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){$manifest.appearanceIcons[$skin]=[ordered]@{icon=$skin+'/icon.png';hoverIcon=$skin+'/icon-hover.png'};foreach($suffix in @('','-hover')){$items+=,@(($skin+'/icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/'+$skin+'/reply'+$suffix+'-1024.png'))))}}
foreach($suffix in @('','-hover')){$items+=,@(('icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/png/reply'+$suffix+'-120.png'))))}
$items+=,@('manifest.json',[Text.UTF8Encoding]::new($false).GetBytes(($manifest|ConvertTo-Json -Depth 12 -Compress)))
$file=[IO.File]::Open((Join-Path $out ($id+'.zhplugin')),[IO.FileMode]::Create);$zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
try{foreach($item in $items){$entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::Optimal);$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero);$stream=$entry.Open();try{$stream.Write($item[1],0,$item[1].Length)}finally{$stream.Dispose()}}}finally{$zip.Dispose();$file.Dispose()}

# Habit reminders: one native process, shared endpoint and host-owned preferences.
$id='official.daily-reminder'
$actions=@((Action 'open' ([ordered]@{}) ([ordered]@{state='Reminder state'})))
foreach($action in @('reminders.start','reminders.pauseToday','reminders.resume','settings')){$actions+=Action $action ([ordered]@{}) ([ordered]@{state='Reminder state'}) $false}
$actions+=Action 'settings.result' ([ordered]@{error=[ordered]@{description='Settings error, empty on success';required=$true}}) ([ordered]@{state='Settings state'}) $false
$manifest=[ordered]@{schemaVersion=2;id=$id;name='习惯提醒';version='1.0.27';hostProtocol=1;minimumHostVersion='0.1.0';platforms=@('windows-x86_64');runtime='native';entry='zbox-habit.exe';icon='icon.png';hoverIcon='icon-hover.png';appearanceIcons=[ordered]@{};capabilities=@('settings.write');preparesClose=$true;background=[ordered]@{action='reminders.start';enabledSetting='backgroundReminders'};actions=$actions}
$items=@();$items+=,@($manifest.entry,[IO.File]::ReadAllBytes((Join-Path $BuildDirectory $manifest.entry)))
foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){$manifest.appearanceIcons[$skin]=[ordered]@{icon=$skin+'/icon.png';hoverIcon=$skin+'/icon-hover.png'};foreach($suffix in @('','-hover')){$items+=,@(($skin+'/icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/'+$skin+'/daily-reminder'+$suffix+'-1024.png'))))}}
foreach($suffix in @('','-hover')){$items+=,@(('icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/png/daily-reminder'+$suffix+'-120.png'))))}
foreach($kind in @('water','stand','run','meditate','book','words')){$items+=,@(('glyphs/'+$kind+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('resources/habit-reminder/'+$kind+'.png'))))}
$items+=,@('manifest.json',[Text.UTF8Encoding]::new($false).GetBytes(($manifest|ConvertTo-Json -Depth 12 -Compress)))
$file=[IO.File]::Open((Join-Path $out ($id+'.zhplugin')),[IO.FileMode]::Create);$zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
try{foreach($item in $items){$entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::Optimal);$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero);$stream=$entry.Open();try{$stream.Write($item[1],0,$item[1].Length)}finally{$stream.Dispose()}}}finally{$zip.Dispose();$file.Dispose()}

# Input Switch is a settings-entry native app; installing never starts its business.
$id='official.input-source'
$actions=@((Action 'open' ([ordered]@{}) ([ordered]@{state='State';sourceID='Input source';lastError='Last error'})))
foreach($action in @('input-source.start','input-source.status','settings')){$actions+=Action $action ([ordered]@{}) ([ordered]@{state='State';sourceID='Input source';lastError='Last error'}) $false}
$manifest=[ordered]@{schemaVersion=2;id=$id;name='输入法切换';version='1.0.14';hostProtocol=1;minimumHostVersion='0.1.0';platforms=@('windows-x86_64');runtime='native';entry='zbox-input-source.exe';icon='icon.png';hoverIcon='icon-hover.png';appearanceIcons=[ordered]@{};capabilities=@();preparesClose=$true;background=[ordered]@{action='input-source.start';enabledSetting='automaticSwitching'};actions=$actions}
$items=@();$items+=,@($manifest.entry,[IO.File]::ReadAllBytes((Join-Path $BuildDirectory $manifest.entry)))
$items+=,@('input-source-thread.dll',[IO.File]::ReadAllBytes((Join-Path $BuildDirectory 'input-source-thread.dll')))
foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){$manifest.appearanceIcons[$skin]=[ordered]@{icon=$skin+'/icon.png';hoverIcon=$skin+'/icon-hover.png'};foreach($suffix in @('','-hover')){$items+=,@(($skin+'/icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/'+$skin+'/input-source'+$suffix+'-1024.png'))))}}
foreach($suffix in @('','-hover')){$items+=,@(('icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/png/input-source'+$suffix+'-120.png'))))}
$items+=,@('manifest.json',[Text.UTF8Encoding]::new($false).GetBytes(($manifest|ConvertTo-Json -Depth 12 -Compress)))
$file=[IO.File]::Open((Join-Path $out ($id+'.zhplugin')),[IO.FileMode]::Create);$zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
try{foreach($item in $items){$entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::Optimal);$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero);$stream=$entry.Open();try{$stream.Write($item[1],0,$item[1].Length)}finally{$stream.Dispose()}}}finally{$zip.Dispose();$file.Dispose()}

# Voice Recorder is audio-only and has no external media payload.
$id='official.recorder'
$actions=@(foreach($action in @('open','recorder.start','recorder.pause-toggle','recorder.stop')){
    Action $action ([ordered]@{}) ([ordered]@{state='Recorder state'})
})
$manifest=[ordered]@{schemaVersion=2;id=$id;name='录音机';version='1.0.14';hostProtocol=1;minimumHostVersion='0.1.0';platforms=@('windows-x86_64');runtime='native';entry='zbox-recorder.exe';icon='icon.png';hoverIcon='icon-hover.png';appearanceIcons=[ordered]@{};capabilities=@('audio.capture');preparesClose=$true;actions=$actions}
$items=@();$items+=,@($manifest.entry,[IO.File]::ReadAllBytes((Join-Path $BuildDirectory $manifest.entry)))
foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){
    $manifest.appearanceIcons[$skin]=[ordered]@{icon=$skin+'/icon.png';hoverIcon=$skin+'/icon-hover.png'}
    foreach($suffix in @('','-hover')){$items+=,@(($skin+'/icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/'+$skin+'/recorder'+$suffix+'-1024.png'))))}
}
foreach($suffix in @('','-hover')){$items+=,@(('icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/png/recorder'+$suffix+'-120.png'))))}
$items+=,@('manifest.json',[Text.UTF8Encoding]::new($false).GetBytes(($manifest|ConvertTo-Json -Depth 12 -Compress)))
$file=[IO.File]::Open((Join-Path $out ($id+'.zhplugin')),[IO.FileMode]::Create);$zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
try{foreach($item in $items){$entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::Optimal);$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero);$stream=$entry.Open();try{$stream.Write($item[1],0,$item[1].Length)}finally{$stream.Dispose()}}}finally{$zip.Dispose();$file.Dispose()}

# Screen color picker uses the same installer and independent native endpoint.
$id='official.colorpicker'
$manifest=[ordered]@{schemaVersion=2;id=$id;name='屏幕取色';version='1.0.10';hostProtocol=1;minimumHostVersion='0.1.5';platforms=@('windows-x86_64');runtime='native';entry='zbox-colorpicker.exe';icon='icon.png';hoverIcon='icon-hover.png';appearanceIcons=[ordered]@{};capabilities=@('screen.capture','clipboard.writeText');preparesClose=$true;actions=@(Action 'open' ([ordered]@{}) ([ordered]@{state='Picker state'}))}
$items=@();$items+=,@($manifest.entry,[IO.File]::ReadAllBytes((Join-Path $BuildDirectory $manifest.entry)))
foreach($skin in @('clear-sky','rose-white','lavender','minimal','minimal-dark')){$manifest.appearanceIcons[$skin]=[ordered]@{icon=$skin+'/icon.png';hoverIcon=$skin+'/icon-hover.png'};foreach($suffix in @('','-hover')){$items+=,@(($skin+'/icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/'+$skin+'/colorpicker'+$suffix+'-1024.png'))))}}
foreach($suffix in @('','-hover')){$items+=,@(('icon'+$suffix+'.png'),[IO.File]::ReadAllBytes((Join-Path $root ('assets/visual-identity/tools/png/colorpicker'+$suffix+'-120.png'))))}
$items+=,@('manifest.json',[Text.UTF8Encoding]::new($false).GetBytes(($manifest|ConvertTo-Json -Depth 12 -Compress)))
$file=[IO.File]::Open((Join-Path $out ($id+'.zhplugin')),[IO.FileMode]::Create);$zip=[IO.Compression.ZipArchive]::new($file,[IO.Compression.ZipArchiveMode]::Create)
try{foreach($item in $items){$entry=$zip.CreateEntry($item[0],[IO.Compression.CompressionLevel]::Optimal);$entry.LastWriteTime=[DateTimeOffset]::new(2020,1,1,0,0,0,[TimeSpan]::Zero);$stream=$entry.Open();try{$stream.Write($item[1],0,$item[1].Length)}finally{$stream.Dispose()}}}finally{$zip.Dispose();$file.Dispose()}

& (Join-Path $PSScriptRoot 'build-recording-bundle.ps1') -BuildDirectory $BuildDirectory
