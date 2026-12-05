param([ValidateSet('Release','Debug')][string]$Configuration = 'Release', [string[]]$Target = @('all'), [string]$BuildDirectory = '', [string]$TestFilter = '', [string]$FileVersion = '', [string]$Publisher = 'zBox', [switch]$RequireSigning, [switch]$Portable, [switch]$Run, [switch]$SkipTests)
$ErrorActionPreference = 'Stop'
if ($PSVersionTable.PSVersion -lt [version]'7.2') {
    if ($PSVersionTable.PSEdition -eq 'Core') {
        throw '构建需要 PowerShell 7.2 或更新版本，请升级 PowerShell。'
    }
    $pwsh = (Get-Command pwsh.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
    if (!$pwsh) {
        $pwsh = @(
            Join-Path $env:ProgramFiles 'PowerShell/7/pwsh.exe'
            Join-Path $env:USERPROFILE '.dotnet/tools/pwsh.exe'
        ) | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
        if (!$pwsh) {
            throw '找不到 pwsh.exe。请安装 PowerShell 7.2 或更新版本，并将 pwsh.exe 所在目录加入 PATH。'
        }
    }
    # 保留数组、开关和字符串参数，避免跨进程传递时被展平或重新解析。
    $invocation = [Management.Automation.PSSerializer]::Serialize(@($PSCommandPath, $PSBoundParameters)).Replace("'", "''")
    $command = @"
`$script, `$parameters = [Management.Automation.PSSerializer]::Deserialize('$invocation')
& `$script @parameters
"@
    & $pwsh -NoProfile -OutputFormat Text -EncodedCommand ([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($command)))
    if ($LASTEXITCODE) { throw "PowerShell 7 构建失败（退出码 $LASTEXITCODE）。" }
    return
}
if ($SkipTests -and $TestFilter) { throw '-SkipTests cannot be used with -TestFilter.' }
if ($Run -and !$PSBoundParameters.ContainsKey('Target')) {
    $Target = @('zbox-host', 'zbox-updater')
}
if ($Run -and $Target -notcontains 'all' -and $Target -notcontains 'zbox-host') {
    throw '-Run requires the all or zbox-host build target.'
}
$projectRoot = Split-Path $PSScriptRoot -Parent
& (Join-Path $PSScriptRoot 'restore-dependencies.ps1')
$vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
$vsPath = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vsPath) { throw '需要 Visual Studio C++ x64 Build Tools 和 Windows SDK。' }
$devCmd = Join-Path $vsPath 'Common7/Tools/VsDevCmd.bat'
$buildDir = if ($BuildDirectory) { [IO.Path]::GetFullPath($BuildDirectory) } else { Join-Path $projectRoot "build-$($Configuration.ToLowerInvariant())" }
New-Item -ItemType Directory -Path $buildDir -Force | Out-Null
$hostExecutable = Join-Path $buildDir 'ZBox.exe'
function Request-BuildHostExit {
    param([Diagnostics.Process]$Process)
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class ZboxBuildWindow {
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string className, string title);
    [DllImport("user32.dll")]
    static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32.dll")]
    static extern bool IsWindowEnabled(IntPtr window);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern bool PostMessage(IntPtr window, uint message, UIntPtr command, IntPtr data);

    public static bool RequestExit(int processId) {
        foreach (string name in new[] { "ZhidaHost", "ZboxHostPreview", "ZhidaHostCommunityPortable" }) {
            IntPtr window = IntPtr.Zero;
            while ((window = FindWindowEx(IntPtr.Zero, window, name, null)) != IntPtr.Zero) {
                GetWindowThreadProcessId(window, out uint owner);
                if (owner == processId && IsWindowEnabled(window))
                    // WM_COMMAND with the Quit menu ID from host_tray.hpp.
                    return PostMessage(window, 0x0111, (UIntPtr)299u, IntPtr.Zero);
            }
        }
        return false;
    }
}
'@
    Write-Host "正在请求当前构建的 zbox 退出（PID $($Process.Id)）。如有保存提示，请在应用中处理。"
    if (![ZboxBuildWindow]::RequestExit($Process.Id) -and !$Process.HasExited) {
        throw "无法请求当前构建的 zbox 退出。请处理打开的对话框，或从系统托盘退出后重试。"
    }
    if (!$Process.WaitForExit(30000)) {
        throw "当前构建的 zbox 仍在运行。请完成或保存当前操作，从系统托盘退出后重试。"
    }
}
$envFile = Join-Path $buildDir 'dev-environment.cmd'
# VsDevCmd 在 cmd 中展开 PATH，先用 Windows 系统目录初始化工具链。
Set-Content -LiteralPath $envFile -Encoding ascii -Value @(
    '@set "PATH=%SystemRoot%\System32;%SystemRoot%;%SystemRoot%\System32\WindowsPowerShell\v1.0"'
    '@set "__VSCMD_PREINIT_PATH="'
    "@call `"$devCmd`" -no_logo -arch=x64 -host_arch=x64 >nul"
    '@if errorlevel 1 exit /b 1'
    '@set'
)
$envLines = & $env:ComSpec /d /c $envFile
if ($LASTEXITCODE) { throw 'Visual Studio environment failed' }
$buildEnvironment = @{}
foreach ($line in $envLines) {
    if ($line -match '^([^=]+)=(.*)$') { $buildEnvironment[$matches[1]] = $matches[2] }
}
$pathEntries = ($buildEnvironment['PATH'] + ';' + $env:Path) -split ';' | Where-Object { $_ } | Select-Object -Unique
$buildPath = $pathEntries -join ';'
if ($buildPath.Length -gt 7000) {
    # Ninja 也会使用 cmd。长 PATH 时保留项目会通过 PATH 查找的工具。
    $toolDirectories = foreach ($tool in 'pwsh.exe', 'cmake.exe', 'node.exe', 'python.exe') {
        $command = Get-Command $tool -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($command) { Split-Path $command.Source -Parent }
    }
    $buildPath = (($buildEnvironment['PATH'] -split ';') + $toolDirectories | Select-Object -Unique) -join ';'
}
$buildEnvironment['PATH'] = $buildPath
$buildEnvironment['VSLANG'] = '1033'
$originalEnvironment = @{ ZBOX_MSVC_INCLUDE_PREFIX = $env:ZBOX_MSVC_INCLUDE_PREFIX }
try {
    foreach ($name in $buildEnvironment.Keys) {
        $originalValue = [Environment]::GetEnvironmentVariable($name, 'Process')
        if ($originalValue -cne $buildEnvironment[$name]) {
            $originalEnvironment[$name] = $originalValue
            [Environment]::SetEnvironmentVariable($name, $buildEnvironment[$name], 'Process')
        }
    }
    $probe = Join-Path $buildDir 'include-probe.cpp'
    Set-Content -LiteralPath $probe -Value '#include <stddef.h>' -Encoding ascii
    $probeLines = & cl.exe /nologo /showIncludes /c $probe "/Fo$buildDir/include-probe.obj" 2>&1
    if ($LASTEXITCODE) { throw 'MSVC include probe failed' }
    $includeLine = $probeLines | Where-Object { $_ -match '^(.*?: +)[A-Za-z]:[\\/]' } | Select-Object -First 1
    if (!$includeLine) { throw 'Could not detect MSVC dependency prefix' }
    [void]($includeLine -match '^(.*?: +)[A-Za-z]:[\\/]')
    $env:ZBOX_MSVC_INCLUDE_PREFIX = $matches[1]
    $cmake = Join-Path $vsPath 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
    if (!(Test-Path -LiteralPath $cmake)) { $cmake = (Get-Command cmake -ErrorAction Stop).Source }
    $ninja = Join-Path $vsPath 'Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe'
    if (!$FileVersion) { $FileVersion = (Get-Content "$projectRoot/VERSION" -Raw).Trim()+'.0' }
    $powerShell = (Get-Process -Id $PID).Path
    if ((Split-Path $powerShell -Leaf) -ieq 'dotnet.exe') {
        # .NET 全局工具由 dotnet.exe 托管，交给 CMake 查找实际的 pwsh.exe 启动器。
        $powerShell = 'ZBOX_PWSH-NOTFOUND'
    }
    & $cmake "-DZBOX_PWSH=$powerShell" -S $projectRoot -B $buildDir -G Ninja "-DCMAKE_BUILD_TYPE=$Configuration" "-DCMAKE_MAKE_PROGRAM=$ninja" "-DZBOX_FILE_VERSION=$FileVersion" "-DZBOX_PUBLISHER=$Publisher" "-DZBOX_REQUIRE_SIGNING=$($RequireSigning.IsPresent)" "-DZBOX_PORTABLE_BUILD=$($Portable.IsPresent)"
    if ($LASTEXITCODE) { throw 'CMake configure failed' }
    if ($Run) {
        Get-Process -Name ZBox,zbox-host -ErrorAction SilentlyContinue |
            Where-Object { $_.Path -in @($hostExecutable, (Join-Path $buildDir 'zbox-host.exe')) } |
            ForEach-Object { Request-BuildHostExit $_ }
    }
    & $cmake --build $buildDir --target $Target --parallel 4 2>&1 | Where-Object { $_ -notmatch '^(注意: 包含文件:|Note: including file:)' }
    if ($LASTEXITCODE) { throw 'Build failed' }
    if (!$SkipTests -and (!$Run -or $Target -contains 'all' -or $TestFilter)) {
        $testOptions=@();if($TestFilter){$testOptions+=@('-R',$TestFilter)}
        & (Join-Path (Split-Path $cmake) 'ctest.exe') --test-dir $buildDir --output-on-failure @testOptions
        if ($LASTEXITCODE) { throw 'Tests failed' }
    }
} finally {
    foreach ($name in $originalEnvironment.Keys) {
        $originalValue = $originalEnvironment[$name]
        if ($null -eq $originalValue) { $originalValue = [NullString]::Value }
        [Environment]::SetEnvironmentVariable($name, $originalValue, 'Process')
    }
}
if ($Run) {
    Start-Process -FilePath $hostExecutable -WorkingDirectory $buildDir
}
