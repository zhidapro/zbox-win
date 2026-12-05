param([Parameter(Mandatory)][string]$HostExecutable)
$ErrorActionPreference = 'Stop'
$directory = Split-Path -Parent $HostExecutable
$shortcutPath = [IO.Path]::ChangeExtension($HostExecutable, '.lnk')

# NTFS preserves the old spelling when the linker overwrites an existing file.
foreach ($path in @($HostExecutable, $shortcutPath)) {
    $name = [IO.Path]::GetFileName($path)
    $existing = Get-ChildItem -LiteralPath $directory -Filter $name -File
    if ($existing -and $existing.Name -cne $name) {
        [IO.File]::Move($existing.FullName, $path)
    }
}
$shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut($shortcutPath)
$shortcut.TargetPath = $HostExecutable
$shortcut.WorkingDirectory = $directory
$shortcut.Save()
