# Windows 开发指南

## 环境与依赖

| 项目 | 要求 |
| --- | --- |
| 系统 | Windows 10 22H2 x64（内部版本 19045）起，或 Windows 11 x64 |
| 命令行 | PowerShell 7.2+ |
| 原生工具 | Visual Studio Build Tools 2022 或更新版本，启用「使用 C++ 的桌面开发」，安装 x64 MSVC 及包含 C++/WinRT 标头的 Windows SDK |
| 构建 | CMake 3.24+ 和 Ninja；优先使用 Visual Studio 附带工具 |
| Web 运行 | Microsoft Edge WebView2 Evergreen Runtime |
| 可选测试 | Node.js 22+ 和 Python 3；安装后重新配置以发现对应测试 |

首次构建需要访问 SDK 与媒体源码所在的上游下载服务。恢复器在 `.tools/` 存放 WebView2 SDK、Velopack SDK、FFmpeg 源码和 MSYS2 工具。SDK 与 FFmpeg 源码使用锁定的版本和 SHA-256 校验。

## 编译、运行与排错

在仓库根目录执行以下命令。也可以在 Windows PowerShell 5.1 中直接运行 `build.ps1`，脚本会切换到已安装的 PowerShell 7.2 或更新版本。

```powershell
pwsh -NoProfile -File .\scripts\build.ps1
```

默认构建 Release、生成轻应用包并运行 CTest，构建目录是 `build-release/`。用 `-Configuration Debug` 构建调试版，或者用 `-BuildDirectory` 选择独立的目录。若要和已安装的常规版并行验证，构建便携版并从其输出目录启动主程序。

旧目录布局生成的 CMake 缓存记录了源码绝对路径。迁移后请使用新的构建目录。

```powershell
pwsh -NoProfile -File .\scripts\build.ps1 -Portable -BuildDirectory .\build-portable-dev
```

保留构建目录的 `Bundled/`、`generated/Brand/`、`generated/CatalogIcons/` 和主程序邻接的运行文件。便携模式将数据放在主程序旁的 `Data/Local/zBox`。真实验证从一个新构建目录或最终解压目录启动。常规模式使用 Windows 用户数据目录，详见[数据与隐私](data-and-privacy.md)。

| 现象 | 排查 |
| --- | --- |
| 无法定位 MSVC | 从 Visual Studio Installer 核对 x64 编译工具和 Windows SDK。脚本通过 `vswhere` 发现工具链。 |
| CMake 或 Ninja 路径报错 | 检查 Visual Studio 的 C++ CMake 工具。也可以使用同版本的独立 CMake，并确保 Ninja 安装在 Visual Studio 工具路径中。 |
| Windows 资源生成报错 | 从 PowerShell 7 启动，检查 `pwsh`、构建目录的写入权限，以及资源相对路径。 |
| 依赖摘要或下载失败 | 核对网络与锁定下载来源，重新下载失败的缓存项，继续保留校验。 |
| Web 容器启动失败 | 编译需要 SDK，运行需要 Evergreen Runtime。核对运行时安装以及该轻应用的启用状态。 |
| 便携首启失败 | 使用可写的本地固定 NTFS 目录，检查目录祖先是否存在联接或重解析点。已初始化的便携数据按原路径复用。 |

## 运行有针对性的测试

```powershell
pwsh -NoProfile -File .\scripts\build.ps1 -TestFilter '^(manifest|package|wire|channel|session|artwork)$'
```

通过 `-SkipTests` 执行只编译检查。可用同一套 CMake 工具附带的 `ctest -N --test-dir <构建目录>` 查看当前工具链发现的测试。包、清单与通信测试覆盖轻应用接入。界面相关目标包括 `screenshot-preview` 和 `recovery-ui`，可能需要可用的交互桌面。进程生命周期与句柄采样优先单独运行，便于辨认时序波动。

构建验证和便携 ZIP 的实际运行应分别记录。打包步骤见[便携打包](packaging.md)，界面回归范围见[贡献指南](../CONTRIBUTING.md)。

构建选项以[构建脚本](../scripts/build.ps1)和 [CMake 测试定义](../CMakeLists.txt)为准。
