# Windows x64 便携打包

使用 PowerShell 7.2 或更新版本。编译工具和 Windows SDK 要求见[开发指南](development.md)。便携包最低系统版本由 [minimum-windows-version.txt](../installer/minimum-windows-version.txt) 定义，当前为 Windows 10 22H2 x64（内部版本 19045）。Web 轻应用运行时使用系统已安装的 WebView2 Evergreen Runtime。

## 构建 ZIP

从仓库根目录运行。

```powershell
pwsh -NoProfile -File .\scripts\package-portable.ps1
```

[打包脚本](../scripts/package-portable.ps1)从 `VERSION` 读取宿主版本，调用产品构建入口的 `-Portable` 模式，再用 CMake 暂存运行文件。默认构建目录是 `build-portable/`，输出为 `dist/zbox-<version>-windows-x64-portable.zip` 和同名 `.zip.sha256`。脚本生成本地未签名包，在交付目录落盘前自动执行静态校验。

如需重打相同版本做本地验证，选择另一个输出目录。脚本会保留同名现有 ZIP 和校验文件。

```powershell
$validationOut = Join-Path ([IO.Path]::GetTempPath()) ('zbox-package-' + [Guid]::NewGuid().ToString('N'))
pwsh -NoProfile -File .\scripts\package-portable.ps1 -OutputDirectory $validationOut
```

首次构建会从上游恢复经过校验的 SDK 和 FFmpeg 源码。ZIP 包含应用、随包轻应用、许可告知和录屏组件对应的 FFmpeg 源码归档。录屏构建配方及 LGPL、libwinpthread 和 GCC 运行库许可位于 `Bundled/official.recording.zhplugin` 的 `recording-media/` 中。宿主与原生依赖的许可位于 `licenses/`。更多信息见[第三方许可](../THIRD_PARTY_NOTICES.md)。

## 校验最终文件

选择与待验包目录清单一致的源码版本，把 `.zip.sha256` 放在 ZIP 旁边。

```powershell
pwsh -NoProfile -File .\scripts\verify-portable.ps1 -PackagePath .\dist\zbox-0.1.40-windows-x64-portable.zip
```

[校验脚本](../scripts/verify-portable.ps1)核对 ZIP 的 SHA-256、宿主版本、PE 架构、轻应用清单和入口、运行库与许可，并核对 FFmpeg 对应源码的 SHA-256。它会拒绝重复路径和意外载荷。SHA-256 用于校验文件完整性。此流程生成的文件没有分发签名。

## 实际运行验收

1. 从最终 ZIP 解压到可写的本地 NTFS 路径，启动其中的 `zbox-host.exe`。
2. 完成首次初始化，确认 `Data/Local/zBox` 写入包目录，并核对首页与上一版本说明中的轻应用清单。
3. 打开一个原生轻应用和一个 Web 轻应用。可用 JSON 助手格式化虚构样本。关闭并重新启动，确认数据可复用。
4. 若同机运行常规版，按可执行文件路径确认目标实例，再抽查常规版的偏好和登录启动项。验收记录应区分静态校验、实际运行和自动化回归。

初始化后的便携数据目录与当前路径绑定。使用同一路径继续运行，或者另行选择一个空目录做全新验证。打包脚本只构建和校验产品文件。CTest 的运行方式见[开发指南](development.md)。

## 版本记录

打包脚本沿用当前 `VERSION`。准备一个新交付版本时，先核对上一实际交付包，再按[贡献指南](../CONTRIBUTING.md)更新宿主与受影响轻应用的独立版本。发布说明记录实际 ZIP 的大小、摘要、签名状态、各组件的版本变化和已完成的验证。`dist/` 和构建缓存用于本地交付与调试。
