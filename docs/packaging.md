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

## 宿主与市场分开交付

| 产物 | 内容 |
| --- | --- |
| 便携 ZIP | `ZBox.exe`、WebView2 容器、运行库、离线资料和图标、便携说明及 `licenses/`。宿主内嵌签名目录和公钥，零预装。 |
| `build-portable/Market/` | 签名目录 `catalog.json`、独立的 `packages/<id>/<version>.zbox`、详情截图和录屏配套源码。此目录单独生成，不进入 ZIP。 |

默认开发构建使用临时市场密钥。**本地安装验收时，把同一次构建的完整 `Market` 文件夹放在解压后的 `ZBox.exe` 旁**。只有宿主 ZIP 也可浏览离线资料。正式市场需使用稳定的私钥和 `-RequireSigning` 构建及验证，按[市场分发](market-distribution.md)发布到指定的 Windows COS 路径。正式宿主忽略本地镜像。市场签名与宿主代码签名分别处理，便携打包脚本不会上传文件或签署 Windows 程序。

首次构建会从上游恢复经过校验的 SDK 和 FFmpeg 源码。录屏运行组件、构建配方及 LGPL、libwinpthread 和 GCC 运行库许可位于 `Market/packages/official.recording/<version>.zbox` 的 `recording-media/` 中。配套源码位于 `Market/licenses/ffmpeg-source/ffmpeg-d7643a0fe3.tar.gz`。更多信息见[第三方许可](../THIRD_PARTY_NOTICES.md)。

## 校验最终文件

选择与待验包目录清单一致的源码版本，把 `.zip.sha256` 放在 ZIP 旁边。

```powershell
$version = (Get-Content -Raw .\VERSION).Trim()
$zip = ".\dist\zbox-$version-windows-x64-portable.zip"
.\scripts\verify-portable.ps1 -PackagePath $zip -MarketDirectory .\build-portable\Market
.\scripts\verify-market.ps1 -BuildDirectory .\build-portable
```

[便携包校验](../scripts/verify-portable.ps1)核对 ZIP 摘要、宿主版本、PE 架构、离线图标、运行库和许可，拒绝重复路径和意外载荷。加上 `-MarketDirectory` 还会检查应用包摘要、清单、入口、运行库许可和 FFmpeg 源码摘要。单独执行[市场校验](../scripts/verify-market.ps1)核对目录签名、有效期、包和预览图。仅验证 ZIP 时可省略市场目录和市场校验命令。

## 实际运行验收

1. 从最终 ZIP 解压到可写的本地固定 NTFS 卷上的新目录。开发版先放入配套的 `Market/`，再启动 `ZBox.exe`。
2. 首次启动选择「暂时跳过」，确认首页为空，`Data/Local/zBox` 位于包目录内。退出再启动，确认没有自动安装。
3. 从「发现」按需安装原生轻应用和 Web 轻应用，分别使用。例如用 JSON 助手格式化测试样本。在「我的」检查停用、启用、取消卸载、确认卸载和重装后数据保留。
4. 在独立的旧版测试环境中原地升级，确认原有应用和启停状态保留，手动更新后再次核对数据。验收记录应区分静态校验、实际运行和自动化回归。

初始化后的便携数据目录与当前路径绑定。使用同一路径继续运行，或者另行选择一个空目录做全新验证。打包脚本只构建和校验产品文件。CTest 的运行方式见[开发指南](development.md)。

## 版本记录

打包脚本沿用当前 `VERSION`。准备一个新交付版本时，先核对上一实际交付包，再按[贡献指南](../CONTRIBUTING.md)更新宿主与受影响轻应用的独立版本。发布说明记录实际 ZIP 的大小、摘要、签名状态、各组件的版本变化和已完成的验证。`dist/` 和构建缓存用于本地交付与调试。
