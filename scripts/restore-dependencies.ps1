#Requires -Version 7.2
param()
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
$tools = Join-Path $projectRoot '.tools'
[IO.Directory]::CreateDirectory($tools) | Out-Null
$velopack = Get-Content -Raw -LiteralPath (Join-Path $projectRoot 'third_party/velopack-sdk.json') | ConvertFrom-Json

function Restore-Sdk {
    param([string]$Name, [string]$Url, [string]$Sha256, [string[]]$Files)
    $archive = Join-Path $tools "$Name.zip"
    if (!(Test-Path -LiteralPath $archive)) {
        $download = "$archive.download"
        try {
            Invoke-WebRequest -Uri $Url -OutFile $download -TimeoutSec 180
            if ((Get-FileHash -LiteralPath $download).Hash -ine $Sha256) { throw "$Name archive checksum mismatch." }
            Move-Item -LiteralPath $download -Destination $archive -Force
        } finally {
            if (Test-Path -LiteralPath $download) { Remove-Item -LiteralPath $download }
        }
    }
    if ((Get-FileHash -LiteralPath $archive).Hash -ine $Sha256) { throw "$Name archive checksum mismatch." }
    $zip = [IO.Compression.ZipFile]::OpenRead($archive)
    try {
        foreach ($file in $Files) {
            $entry = $zip.GetEntry($file)
            if (!$entry) { throw "$Name archive is missing $file." }
            $stream = $entry.Open()
            try { $expected = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($stream)) } finally { $stream.Dispose() }
            $output = Join-Path $tools "$Name/$file"
            if ((Test-Path -LiteralPath $output) -and (Get-FileHash -LiteralPath $output).Hash -ceq $expected) { continue }
            [IO.Directory]::CreateDirectory((Split-Path $output -Parent)) | Out-Null
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $output, $true)
        }
    } finally { $zip.Dispose() }
}

Restore-Sdk 'velopack-sdk' $velopack.sdkUrl $velopack.sdkSha256 @(
    'include/Velopack.hpp', 'include/Velopack.h',
    'lib/velopack_libc_win_x64_msvc.dll', 'lib/velopack_libc_win_x64_msvc.dll.lib'
)
Restore-Sdk 'webview2' 'https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.2903.40/microsoft.web.webview2.1.0.2903.40.nupkg' 'ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74' @(
    'LICENSE.txt', 'NOTICE.txt', 'build/native/include/WebView2.h', 'build/native/include/WebView2EnvironmentOptions.h',
    'build/native/x64/WebView2LoaderStatic.lib'
)
