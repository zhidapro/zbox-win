#Requires -Version 7.2
using namespace System.Security.Cryptography
param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [string]$SigningKey = $env:ZBOX_MARKET_SIGNING_KEY,
    [switch]$RequireSigning,
    [long]$Serial = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds(),
    [string]$BaseCatalog = $env:ZBOX_MARKET_BASE_CATALOG
)
$ErrorActionPreference = 'Stop'
if ($RequireSigning -and !$SigningKey) { throw 'A production market requires ZBOX_MARKET_SIGNING_KEY.' }
if ($Serial -le 0) { throw 'Invalid market serial.' }
$root = Split-Path $PSScriptRoot -Parent
$build = [IO.Path]::GetFullPath($BuildDirectory)
$generated = Join-Path $build 'generated'
$market = Join-Path $build 'Market'
$origin = 'https://zbox-1311786908.cos.ap-guangzhou.myqcloud.com/apps/windows'
$catalog = Get-Content -Raw -LiteralPath (Join-Path $root 'resources/catalog.json') | ConvertFrom-Json
$recommended = @('screenshot','recording','clipboard','translator','pin','colorpicker','json','image-workbench','daily-reminder')
$screens = @{
    screenshot='屏幕截图选区和标注工具栏'; 'capture-pin'='截屏贴图悬浮窗口'; pin='贴图展示和透明度工具栏'
    recording='任意录屏选区'; recorder='录音机'; colorpicker='屏幕取色放大镜和色值'
    switch='应用快切设置'; layout='桌面排列设置'; clipboard='多剪切板历史面板'
    reply='快捷回复调用窗口和正文预览'; 'daily-reminder'='习惯提醒'; 'input-source'='输入法切换设置'
    json='JSON助手格式化结果'; sql='SQL助手原文与美化结果'; diff='文本比对差异高亮'
    calendar='中华日历'; translator='外语翻译输入界面'; 'wechat-editor'='公众号排版编辑与预览'
    'image-workbench'='图像处理工作台'
    'computer-info'='电脑信息配置概览'
}
function Export-MarketPreview([string]$Name,[string]$Relative) {
    if (!$Name) { return $null }
    $target = Join-Path $market $Relative
    [IO.Directory]::CreateDirectory((Split-Path $target)) | Out-Null
    $path = Join-Path $root "assets/readme/Windows $Name.jpeg"
    $source = [Drawing.Image]::FromFile($path)
    try {
        $scale = [Math]::Min(1.0,1280.0/[Math]::Max($source.Width,$source.Height))
        $width = [int]($source.Width*$scale)
        $height = [int]($source.Height*$scale)
        if ($scale -lt 1 -or $source.RawFormat.Guid -ne [Drawing.Imaging.ImageFormat]::Png.Guid) {
            $bitmap = [Drawing.Bitmap]::new($width,$height)
            try {
                $graphics = [Drawing.Graphics]::FromImage($bitmap)
                try {
                    $graphics.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                    $graphics.DrawImage($source,0,0,$width,$height)
                } finally { $graphics.Dispose() }
                $bitmap.Save($target,[Drawing.Imaging.ImageFormat]::Png)
            } finally { $bitmap.Dispose() }
        } else { [IO.File]::Copy($path,$target,$true) }
        $size = (Get-Item -LiteralPath $target).Length
        if (!$size -or $size -gt 2MB) { throw "Invalid screenshot: $Name" }
        return [ordered]@{url="$origin/$Relative"; width=$width; height=$height; bytes=$size;
            sha256=(Get-FileHash -LiteralPath $target).Hash.ToLowerInvariant()}
    } finally { $source.Dispose() }
}
Add-Type -AssemblyName System.Drawing
$permissions = @{
    screenshot = '读取屏幕进行截图，翻译时向所选服务发送文字。', 'Captures the screen. Sends selected text to the translation service on request.'
    'capture-pin' = '读取屏幕并在桌面显示选区。', 'Captures a screen region and pins it to the desktop.'
    pin = '按操作读取剪贴板图片或所选文件。', 'Reads clipboard images or selected files on request.'
    recording = '按选定的录制来源读取屏幕、系统音频、麦克风或摄像头。开启按键显示时读取键盘输入。', 'Captures the selected screen, system audio, microphone or camera. Reads keystrokes when key display is on.'
    recorder = '按选定音源录制麦克风或系统音频。', 'Records the selected microphone or system audio.'
    colorpicker = '读取屏幕像素，复制色值时写入剪贴板。', 'Reads screen pixels and copies colors to the clipboard.'
    switch = '读取应用窗口并切换前台窗口。', 'Lists app windows and brings selected windows to the foreground.'
    layout = '读取并调整窗口位置和大小。', 'Reads and changes window positions and sizes.'
    clipboard = '开启采集后记录剪贴板历史，回填时向目标窗口粘贴。', 'Records clipboard history only when enabled. Pastes into the selected window on request.'
    reply = '复制快捷语或回填到目标窗口。', 'Copies replies or pastes them into the selected window.'
    'prompt-library' = '本地保存提示词，复制时写入剪贴板，可打开外部链接。', 'Saves prompts locally, copies text and opens external links on request.'
    'daily-reminder' = '本地保存习惯记录，开启提醒后在后台显示提醒。', 'Stores habits locally and runs in the background when reminders are enabled.'
    'input-source' = '开启自动切换后读取前台应用并调整输入源。', 'Reads the foreground application and changes input sources when automatic switching is enabled.'
    json = '在本机处理文本，可复制或导出结果。', 'Processes text locally and can copy or export results.'
    sql = '在本机处理文本，可复制或导出结果。', 'Processes text locally and can copy or export results.'
    timestamp = '在本机转换时间，复制时写入剪贴板。', 'Converts time locally and can copy results to the clipboard.'
    'network-assistant' = '检查公网 IP 和连通性时访问远程站点。', 'Contacts remote sites to check public IP and connectivity.'
    'computer-info' = '仅在打开或刷新时读取本机系统、硬件、磁盘和网络配置，点击复制时写入剪贴板。', 'Reads system, hardware, storage and local network details on open or refresh. Writes to the clipboard when you choose Copy.'
    diff = '在本机比对文本，可复制或导出结果。', 'Compares text locally and can copy or export results.'
    calendar = '在本机保存节假日数据，更新时需要联网。', 'Stores holidays locally and downloads updates online.'
    'hot-news' = '联网获取热榜并在本机缓存，可打开新闻链接。', 'Downloads news lists, caches them locally and can open news links.'
    translator = '翻译时向所选服务发送原文，可在设置中启用读取剪贴板。', 'Sends text to your translation provider. Clipboard reading is optional.'
    'wechat-editor' = '读写所选文章，按需下载外链图片，可复制富文本。', 'Reads and writes selected articles, downloads linked images and copies formatted text.'
    'image-workbench' = '读取所选图片，在本机处理和导出。', 'Reads selected images and processes and exports them locally.'
}
[IO.Directory]::CreateDirectory($generated) | Out-Null
$ffmpeg = Join-Path $root '.tools/recording-build/ffmpeg.tar.gz'
$media = Get-Content -Raw -LiteralPath (Join-Path $build 'recording-media/source.json') | ConvertFrom-Json
if ($media.revision -cnotmatch '^[0-9a-f]{7,40}$' -or (Get-FileHash -LiteralPath $ffmpeg).Hash -ine $media.sha256) {
    throw 'FFmpeg source revision or checksum mismatch.'
}
$sourceDir = [IO.Directory]::CreateDirectory((Join-Path $market 'licenses/ffmpeg-source')).FullName
Copy-Item -LiteralPath $ffmpeg -Destination (Join-Path $sourceDir "ffmpeg-$($media.revision).tar.gz") -Force
$signer = [ECDsa]::Create([ECCurve+NamedCurves]::nistP256)
$hash = [HashAlgorithmName]::SHA256
$format = [DSASignatureFormat]::IeeeP1363FixedFieldConcatenation
$now = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
try {
    if ($SigningKey) { $signer.ImportFromPem([IO.File]::ReadAllText([IO.Path]::GetFullPath($SigningKey))) }
    $key = $signer.ExportParameters($false)
    if ($key.Curve.Oid.Value -ne '1.2.840.10045.3.1.7') { throw 'Expected a NIST P-256 ECDSA key.' }
    # Relinking an unchanged native binary can change its hash. Preserve published bytes.
    $previous = @{}
    if ($BaseCatalog) {
        $base = [IO.Path]::GetFullPath($BaseCatalog)
        $old = Get-Content -Raw -LiteralPath $base | ConvertFrom-Json
        $bytes = [Convert]::FromBase64String($old.payload)
        if (!$signer.VerifyData($bytes,[Convert]::FromBase64String($old.signature),$hash,$format)) { throw 'Invalid base signature.' }
        $prior = [Text.Encoding]::UTF8.GetString($bytes) | ConvertFrom-Json
        if ($prior.schemaVersion -ne 1 -or $prior.serial -ge $Serial) { throw 'Expected a newer catalog serial.' }
        foreach ($item in $prior.releases) { $previous.Add($item.manifest.id,$item) }
    }
    $entries = @(foreach ($app in $catalog.apps) {
        $id = $app.id
        if ($id -cnotmatch '^official\.([a-z0-9-]+)$') { throw "Invalid ID: $id" }
        $slug = $Matches[1]
        if (!$permissions[$slug]) { throw "Add a permission description for $id." }
        $source = Join-Path $build "Bundled/$id.zbox"
        $zip = [IO.Compression.ZipFile]::OpenRead($source)
        try {
            $reader = [IO.StreamReader]::new($zip.GetEntry('manifest.json').Open())
            try { $manifest = $reader.ReadToEnd() | ConvertFrom-Json -AsHashtable } finally { $reader.Dispose() }
            if ($manifest.id -cne $id -or $manifest.runtime -cne $app.runtime -or
                'windows-x86_64' -cnotin $manifest.platforms -or !$zip.GetEntry($manifest.entry) -or
                $manifest.version -cnotmatch '^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)$') {
                throw "Invalid Windows package: $id"
            }
        } finally { $zip.Dispose() }
        $relative = "packages/$id/$($manifest.version).zbox"
        $preview = "screenshots/$id/$($manifest.version).png"
        $target = Join-Path $market $relative
        [IO.Directory]::CreateDirectory((Split-Path $target)) | Out-Null
        $priorItem = $previous[$id]
        if ($priorItem -and [version]$priorItem.manifest.version -gt [version]$manifest.version) { throw "Version rollback: $id" }
        if ($priorItem -and $priorItem.manifest.version -ceq $manifest.version) {
            $original = Join-Path (Split-Path $base) $relative
            if ($priorItem.downloadURL -cne "$origin/$relative" -or
                (Get-FileHash -LiteralPath $original).Hash -ne $priorItem.sha256 -or
                (Get-Item -LiteralPath $original).Length -ne $priorItem.bytes) { throw "Invalid previous release: $id" }
            if ($original -ne $target) { [IO.File]::Copy($original,$target,$true) }
            if ($priorItem.screenshot) {
                $sourceImage = Join-Path (Split-Path $base) $preview
                $destImage = Join-Path $market $preview
                if ($priorItem.screenshot.url -cne "$origin/$preview" -or
                    (Get-FileHash -LiteralPath $sourceImage).Hash -ne $priorItem.screenshot.sha256) {
                    throw "Invalid previous preview: $id"
                }
                [IO.Directory]::CreateDirectory((Split-Path $destImage)) | Out-Null
                if ($sourceImage -ne $destImage) { [IO.File]::Copy($sourceImage,$destImage,$true) }
            }
            $priorItem.order = [int]$app.discoveryOrder
            $priorItem
            continue
        }
        $digest = (Get-FileHash -LiteralPath $source).Hash.ToLowerInvariant()
        if ($SigningKey -and [IO.File]::Exists($target) -and (Get-FileHash -LiteralPath $target).Hash -ne $digest) {
            throw "Published versions are immutable. Supply the previous catalog or increment $id."
        }
        [IO.File]::Copy($source,$target,$true)
        $length = (Get-Item -LiteralPath $target).Length
        if ($length -le 0 -or $length -gt 128MB -or (Get-FileHash -LiteralPath $target).Hash -ne $digest) {
            throw "Invalid market copy: $id"
        }
        [ordered]@{
            manifest=$manifest; downloadURL="$origin/$relative"; bytes=$length; sha256=$digest
            recommended=$slug -in $recommended; preselected=$slug -in $recommended[0..2]
            order=[int]$app.discoveryOrder; publishedAt=$now
            screenshot=Export-MarketPreview $screens[$slug] $preview
            permissions=@($permissions[$slug][0]); englishPermissions=@($permissions[$slug][1])
            notes='精简轻应用资源，支持按需安装与独立更新。'
            englishNotes='Smaller app resources, on-demand installation and independent updates.'
        }
    })
    $payload = [ordered]@{ schemaVersion=1; serial=$Serial; publishedAt=$now; expiresAt=$now+90*86400; releases=$entries }
    $data = [Text.Encoding]::UTF8.GetBytes(($payload | ConvertTo-Json -Depth 24 -Compress))
    $signature = $signer.SignData($data,$hash,$format)
    if (!$signer.VerifyData($data,$signature,$hash,$format)) { throw 'Invalid market signature.' }
    $signed = [ordered]@{ payload=[Convert]::ToBase64String($data); signature=[Convert]::ToBase64String($signature) } | ConvertTo-Json -Compress
    if ($signed.Length -gt 2MB) { throw 'Catalog too large.' }
    $header = [Text.StringBuilder]::new()
    [void]$header.AppendLine('#pragma once')
    [void]$header.AppendLine('namespace zbox::market::embedded {')
    [void]$header.AppendLine('inline constexpr unsigned char PublicPoint[] = {' + (($key.Q.X + $key.Q.Y) -join ',') + '};')
    [void]$header.AppendLine('inline constexpr bool Development = ' + (!$SigningKey).ToString().ToLowerInvariant() + ';')
    [void]$header.AppendLine('inline constexpr const char* Parts[] = {')
    # Avoid MSVC's limit for a single concatenated string literal.
    for ($i=0; $i -lt $signed.Length; $i+=8000) {
        [void]$header.AppendLine('R"zbox(' + $signed.Substring($i,[Math]::Min(8000,$signed.Length-$i)) + ')zbox",')
    }
    [void]$header.AppendLine('}; }')
    [IO.File]::WriteAllText((Join-Path $generated 'market_public.pem'),$signer.ExportSubjectPublicKeyInfoPem())
    [IO.File]::WriteAllText((Join-Path $generated 'market_public.hpp'),$header.ToString())
    [IO.File]::WriteAllText((Join-Path $market 'catalog.json'),$signed)
    Write-Host "Windows market $Serial, $($entries.Count) packages, development key: $(!$SigningKey)"
} finally {
    if ($signer) { $signer.Dispose() }
}
