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

默认在 `build-release/` 中构建 Release 宿主、生成签名市场并运行 CTest。用 `-Configuration Debug` 构建调试版，或者用 `-BuildDirectory` 选择独立的目录。若要和已安装的常规版并行验证，构建便携版并从其输出目录启动主程序。

旧目录布局生成的 CMake 缓存记录了源码绝对路径。迁移后请使用新的构建目录。

```powershell
pwsh -NoProfile -File .\scripts\build.ps1 -Portable -BuildDirectory .\build-portable-dev
pwsh -NoProfile -File .\scripts\verify-market.ps1 -BuildDirectory .\build-portable-dev
.\build-portable-dev\ZBox.exe
```

首次打开时可在欢迎页选择轻应用，或先跳过，再从「发现」安装。保留 `ZBox.exe` 旁的 `zbox-web-container.exe`、`velopack_libc.dll`、`generated/Brand/` 和 `generated/CatalogIcons/`。便携模式将数据放在主程序旁的 `Data/Local/zBox`。常规模式使用 Windows 用户数据目录，详见[数据与隐私](data-and-privacy.md)。

## 本地市场

未设置 `ZBOX_MARKET_SIGNING_KEY` 时，构建过程使用临时密钥签名。开发宿主从同级的 `Market/catalog.json`、`Market/packages/` 和 `Market/screenshots/` 读取目录、应用包和预览图。重新生成开发目录会更换密钥，须使用同一次构建的宿主和镜像。`Bundled/*.zbox` 供构建和测试使用，市场按版本分发同一份包。

正式发布需要显式密钥，使用 `build.ps1 -RequireSigning` 和 `verify-market.ps1 -RequireSigning` 构建、验签。正式宿主只访问固定的 Windows 线上市场。密钥格式、复用上次发布文件和目录续签步骤见[市场分发](market-distribution.md)。

| 现象 | 排查 |
| --- | --- |
| 无法定位 MSVC | 从 Visual Studio Installer 核对 x64 编译工具和 Windows SDK。脚本通过 `vswhere` 发现工具链。 |
| CMake 或 Ninja 路径报错 | 检查 Visual Studio 的 C++ CMake 工具。也可以使用同版本的独立 CMake，并确保 Ninja 安装在 Visual Studio 工具路径中。 |
| Windows 资源生成报错 | 从 PowerShell 7 启动，检查 `pwsh`、构建目录的写入权限，以及资源相对路径。 |
| 依赖摘要或下载失败 | 核对网络与锁定下载来源，重新下载失败的缓存项，继续保留校验。 |
| 能浏览但不能安装 | 检查目录是否过期。开发版还需确认完整的配套 `Market/` 在主程序旁，并对该构建目录运行 `verify-market.ps1`。 |
| Web 容器启动失败 | 编译需要 SDK，运行需要 Evergreen Runtime。核对运行时安装以及该轻应用的启用状态。 |
| 便携首启失败 | 使用可写的本地固定 NTFS 目录，检查目录祖先是否存在联接或重解析点。已初始化的便携数据按原路径复用。 |

## 运行有针对性的测试

```powershell
pwsh -NoProfile -File .\scripts\build.ps1 -TestFilter '^(market|manifest|package|wire|channel|session|web-session|clipboard|artwork)$'
```

通过 `-SkipTests` 执行只编译检查。可用同一套 CMake 工具附带的 `ctest -N --test-dir <构建目录>` 查看当前工具链发现的测试。包、清单与通信测试覆盖轻应用接入。界面相关目标包括 `screenshot-preview` 和 `recovery-ui`，可能需要可用的交互桌面。进程生命周期与句柄采样优先单独运行，便于辨认时序波动。

完整构建后，在可交互的 Windows 桌面用验证宿主和本地镜像检查欢迎页、安装、取消、失败重试及卸载后的数据保留。脚本在构建目录下创建独立的测试数据，安装 Pillow 后还会保存窗口截图。

```powershell
python tests/market_flow.py build-release
```

仅检查四列首页时，可运行 `python tests/market_flow.py build-release --home-only`。该用例在独立目录安装 7 款应用，检查末行对齐、跨行拖动、空位和 Esc 取消、搜索混合结果翻页、输入法确认、回车、快捷键显隐和重启保序。完整运行还会覆盖首次安装和市场管理。

如需验证升级，在同一命令后同时传入 `--legacy-host` 指定旧版验证宿主、`--legacy-full` 指定对应的完整发行包。构建验证和便携 ZIP 的实际运行应分别记录。打包步骤见[便携打包](packaging.md)，界面回归范围见[贡献指南](../CONTRIBUTING.md)。

构建选项以[构建脚本](../scripts/build.ps1)和 [CMake 测试定义](../CMakeLists.txt)为准。

## 验证双端离线 Web 包

在含 WebView2 的 Windows x64 交互桌面完成上述源码构建，使用 Python 3.10+。以下命令生成独立的 Windows [开发包](../SDK/README.md)、两个示例及校验清单。构建工具会拒绝已存在的输出目录，可用 `--output` 指定新目录。

```powershell
python scripts/build_web_sdk.py build-release
$env:ZBOX_WEB_EXAMPLES = (Resolve-Path .\build-release\WebSDK).Path
Get-FileHash "$env:ZBOX_WEB_EXAMPLES\*.zbox" -Algorithm SHA256
python tests/web_offline_session.py build-release/zbox-web-session-tests.exe
python tests/verify_cross_platform_web.py $env:ZBOX_WEB_EXAMPLES --build build-release
python tests/market_flow.py build-release --import-only
```

CTest 的 `web-sdk` 检查独立版本范围、单平台拒绝、重打包稳定性和失败时原文件保留。`web-offline-session` 在真实 WebView2 中验证组合重音文件名、页面切换后读取设置和保存草稿，并实际安装、打开、重复唤起、停用和卸载两个示例。未设置 `ZBOX_WEB_EXAMPLES` 时使用本仓库示例生成测试包。该变量也可指向 Mac SDK 生成的两个原包所在目录。

将同一份 `text-cleaner.zbox` 与 `drafts.zbox` 复制到另一端。Windows 的 `tests/verify_cross_platform_web.py` 需要 PowerShell 7 和交互式桌面。它核对示例内容，在独立验证宿主中确认导入、输入多行文本并核对整理结果，点击保存后读回中文草稿。Mac 上使用 zbox-mac 的 `python3 scripts/verify_cross_platform_web.py <目录>` 实测，检查两个宿主报告的 SHA-256 与原包完全一致。Windows 的 `--target macos` 检查声明的版本范围和通用资源约束，不能代替 WebKit 实机验证。

另从「我的 → 本地导入」核对来源、权限和确认流程。打开文本整理，粘贴多行带空白的文字，检查整理、复制与切换主题。打开本地草稿，检查保存、关闭再打开、取消放弃修改、撤销授权、显式授权导出及系统保存面板。限制和字段见[轻应用开发](light-app-development.md#双端离线-web-轻应用)。
