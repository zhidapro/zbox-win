#Requires -Version 7.2
param(
    [string]$BuildDirectory = '',
    [string]$OutputDirectory = ''
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
$version = (Get-Content -Raw -LiteralPath (Join-Path $projectRoot 'VERSION')).Trim()
if ($version -cnotmatch '^(0|[1-9][0-9]*)(\.(0|[1-9][0-9]*)){2}$') { throw 'Invalid VERSION.' }
$minimum = (Get-Content -Raw -LiteralPath (Join-Path $projectRoot 'installer/minimum-windows-version.txt')).Trim()
$here = (Get-Location).ProviderPath
$build = if ($BuildDirectory) { [IO.Path]::GetFullPath($BuildDirectory, $here) } else { Join-Path $projectRoot 'build-portable' }
$output = if ($OutputDirectory) { [IO.Path]::GetFullPath($OutputDirectory, $here) } else { Join-Path $projectRoot 'dist' }
$output = [IO.Path]::TrimEndingDirectorySeparator($output)
$baseName = "zbox-$version-windows-x64-portable"
$destination = Join-Path $output "$baseName.zip"
if ((Test-Path -LiteralPath $destination) -or (Test-Path -LiteralPath "$destination.sha256")) {
    throw "An output for $version already exists. Choose a different output directory."
}

& (Join-Path $PSScriptRoot 'build.ps1') -Portable -SkipTests -BuildDirectory $build -Target @('zbox-host','zbox-updater')
$cmakeLine = Select-String -LiteralPath (Join-Path $build 'CMakeCache.txt') -Pattern '^CMAKE_COMMAND:INTERNAL=(.+)$'
if (!$cmakeLine) { throw 'CMake executable is missing from the build cache.' }
$cmake = $cmakeLine.Matches[0].Groups[1].Value
[IO.Directory]::CreateDirectory($output) | Out-Null
$workName = '.portable-' + [Guid]::NewGuid().ToString('N')
$work = [IO.Directory]::CreateDirectory((Join-Path $output $workName)).FullName
try {
    $stage = Join-Path $work 'stage'
    & $cmake --install $build --prefix $stage
    if ($LASTEXITCODE) { throw 'CMake install failed.' }

    $source = Get-Content -Raw -LiteralPath (Join-Path $build 'recording-media/source.json') | ConvertFrom-Json
    if ($source.revision -cnotmatch '^[0-9a-f]{7,40}$') { throw 'Invalid FFmpeg source revision.' }
    $ffmpeg = Join-Path $projectRoot '.tools/recording-build/ffmpeg.tar.gz'
    if ((Get-FileHash -LiteralPath $ffmpeg -Algorithm SHA256).Hash -ine $source.sha256) { throw 'FFmpeg source checksum mismatch.' }
    $sourceDir = [IO.Directory]::CreateDirectory((Join-Path $stage 'licenses/ffmpeg-source')).FullName
    Copy-Item -LiteralPath $ffmpeg -Destination (Join-Path $sourceDir "ffmpeg-$($source.revision).tar.gz")

    @"
zbox $version - Windows x64 portable

Extract to a writable directory on a fixed NTFS volume. Start ZBox.exe.
Minimum Windows version: $minimum. Web light apps use the installed
Microsoft Edge WebView2 Evergreen Runtime.

Preferences and light-app data are stored in Data/Local/zBox. Keep the
initialized directory in place to reuse its data. Login startup is disabled.
This is an unsigned local build.

License texts are in licenses/. FFmpeg corresponding source is in
licenses/ffmpeg-source/. Its build recipe and notices are in
Bundled/official.recording.zhplugin.
"@ | Set-Content -LiteralPath (Join-Path $stage 'README-PORTABLE.txt') -Encoding utf8

    $temporaryZip = Join-Path $work "$baseName.zip"
    $zip = [IO.Compression.ZipFile]::Open($temporaryZip, [IO.Compression.ZipArchiveMode]::Create)
    try {
        $files = Get-ChildItem -LiteralPath $stage -File -Recurse | Sort-Object FullName
        foreach ($file in $files) {
            $relative = [IO.Path]::GetRelativePath($stage, $file.FullName).Replace('\', '/')
            if ($relative -in @('zbox-host.exe','zbox-updater.exe')) { continue }
            $compression = if ($relative -match '\.(zhplugin|tar\.gz)$') { 'NoCompression' } else { 'Optimal' }
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $zip, $file.FullName, "$baseName/$relative", $compression
            ) | Out-Null
        }
    } finally {
        $zip.Dispose()
    }

    $hash = (Get-FileHash -LiteralPath $temporaryZip -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $baseName.zip" | Set-Content -LiteralPath "$temporaryZip.sha256" -Encoding ascii
    & (Join-Path $PSScriptRoot 'verify-portable.ps1') -PackagePath $temporaryZip
    [IO.File]::Move($temporaryZip, $destination)
    try {
        [IO.File]::Move("$temporaryZip.sha256", "$destination.sha256")
    } catch {
        [IO.File]::Delete($destination)
        throw
    }
    Get-Item -LiteralPath $destination, "$destination.sha256"
} finally {
    $temporaryDirectory = Get-Item -LiteralPath $work -Force
    if ($temporaryDirectory.Parent.FullName -ieq $output -and $temporaryDirectory.Name -ceq $workName -and
        !($temporaryDirectory.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $temporaryDirectory.FullName -Recurse -Force
    }
}
