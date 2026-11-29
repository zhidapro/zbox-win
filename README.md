# zbox for Windows

zbox 是一个原生 Windows 工具箱，把截图、录屏、剪切板、翻译、图像处理等常用操作放在同一个入口。Windows 版由 Win32 宿主、独立的原生轻应用和共享 WebView2 容器组成。当前源码随包构建 **18 个轻应用**，宿主版本见 [VERSION](VERSION)。

[官方网站](https://zbox.zhida.pro/) · [Windows 下载](https://zbox.zhida.pro/#download) · [Gitee 发行页](https://gitee.com/zhidapro/zbox-win/releases)

- [zbox for Windows](#zbox-for-windows)
  - [下载安装](#下载安装)
    - [官网安装版](#官网安装版)
    - [便携 ZIP](#便携-zip)
  - [轻应用功能与使用场景](#轻应用功能与使用场景)
  - [从源码构建并运行](#从源码构建并运行)
    - [1. 安装开发工具](#1-安装开发工具)
    - [2. 取得完整源码并进入根目录](#2-取得完整源码并进入根目录)
    - [3. 编译并执行测试](#3-编译并执行测试)
    - [4. 启动并验证](#4-启动并验证)
    - [5. 常见构建问题](#5-常见构建问题)
  - [用 AI 和 Skill 开发轻应用](#用-ai-和-skill-开发轻应用)
    - [1. 在 AI 中打开仓库并明确需求](#1-在-ai-中打开仓库并明确需求)
    - [2. 选择实现方式和首页入口](#2-选择实现方式和首页入口)
    - [3. 把新应用接进实际构建与安装路径](#3-把新应用接进实际构建与安装路径)
  - [构建与校验便携包](#构建与校验便携包)
  - [目录和主要文件](#目录和主要文件)
  - [常用脚本](#常用脚本)
  - [参与贡献与联系](#参与贡献与联系)

## 下载安装

### 官网安装版

1. 在 Windows 上按 **Win + R**，输入 `winver`，确认系统为 Windows 10 22H2（内部版本 19045）或 Windows 11。再到「设置 → 系统 → 关于」查看「系统类型」，确认使用 x64 Windows。
2. 打开官网，点击「免费下载 Windows 版」。也可在 Gitee 发行页按版本选择 Windows x64 安装文件。官网安装包与当前源码的版本可能不同，功能和变更以所选版本为准。 [官网下载](https://zbox.zhida.pro/#download) · [Gitee 发行页](https://gitee.com/zhidapro/zbox-win/releases)
3. 双击下载的安装文件（官网当前提供 `.msi`），按向导完成安装，再从「开始」菜单搜索并打开 zbox。
4. 按首次启动界面的提示确认数据目录。出现「首次使用」弹窗时，选「准备并继续」。进入首页后，可用 `Ctrl+Alt+Space` 唤醒宿主，在「发现」查看详情并启用需要的轻应用。 [官网 Windows 使用指南](https://zbox.zhida.pro/help.html#windows)
5. 如果 JSON 助手等 Web 轻应用打不开，在「已安装的应用」中查找 **Microsoft Edge WebView2 Runtime**。缺少时，安装 Evergreen Bootstrapper 或 x64 Evergreen 独立安装程序，然后重开 zbox。 [Microsoft WebView2 下载](https://developer.microsoft.com/en-us/microsoft-edge/webview2/)

### 便携 ZIP

从对应交付渠道获取 Windows x64 便携 ZIP，或按下文[自己打包](#构建与校验便携包)。右击 ZIP 选择「全部解压」，把文件解到本机固定 NTFS 磁盘上可写的路径，例如 `C:\Tools\zbox-portable`。打开解压后的文件夹，运行里面的 `zbox-host.exe` 并完成首次初始化。

常规版使用 `%LOCALAPPDATA%\zBox`。便携版使用独立的宿主实例，数据写到程序旁的 `Data/Local/zBox`，登录启动关闭。首次初始化会记录路径和文件系统身份，后续复用数据请保留该目录的位置。常规版已经注册的全局快捷键可能需要在便携实例中改绑。 [数据与隐私](docs/data-and-privacy.md)

源码直跑与便携构建可在「关于我们」手动检查更新，有可用版本时可打开官方发行页。

## 轻应用功能与使用场景

下表对应当前 Windows 源码。首次初始化后，随包轻应用默认启用。首页可以搜索并用键盘激活，或拖动图标调整顺序。「发现」提供应用详情和启停操作。「直接执行」会发起任务，「打开窗口」会打开或唤起窗口，「打开设置」用于管理配置，核心动作可由独立快捷键触发。已保存的配置和系统快捷键占用会影响实际绑定。 [Windows 目录清单](resources/catalog.json) · [默认快捷键](src/host_preferences.hpp)

| 轻应用 | 首页入口 | 默认快捷键 | 功能与使用场景 |
| --- | --- | --- | --- |
| 屏幕截图 | 直接执行 | `Ctrl+Alt+A` | 截取区域、窗口或整屏，加箭头、文字、步骤、高亮和马赛克，再复制、保存或交给贴图展示。长截图支持手动或自动滚动拼接。文字识别使用 Windows 本地 OCR，语言取决于系统识别组件。适合制作步骤说明、反馈界面问题和保存长网页。 |
| 任意录屏 | 直接执行 | `Alt+V` | 框选屏幕范围，倒计时后录制。MP4、MOV 可按设置录入系统声音和麦克风，GIF 输出无声动图，也可选摄像头叠加。适合录制软件操作、故障复现或短演示。 |
| 屏幕取色 | 直接执行 | `Alt+C` | 放大查看屏幕像素，拾取并复制 HEX、RGB 或 HSL。适合核对设计稿和实际界面的颜色。 |
| 贴图展示 | 打开窗口 | `Ctrl+Alt+P` 从剪贴板贴图，`Ctrl+Alt+H` 切换贴图可见状态 | 将剪贴板、本地文件或截图得到的图片置顶，可拖动、缩放、调透明度及统一隐藏。适合在写作、录入或改界面时查看参考图。 |
| 截屏贴图 | 打开设置 | `Alt+S` 发起截屏贴图 | 框选后直接生成悬浮参考图，可拖动并用 `Esc` 关闭。适合临时对照一小块屏幕内容。 |
| 应用快切 | 打开设置 | 按应用配置 | 为常用应用分别绑定全局快捷键。应用未运行时启动，正在运行时唤起并尝试恢复最近窗口。适合在浏览器、编辑器和聊天工具间切换。 |
| 桌面排列 | 打开设置 | 按动作配置 | 用快捷键或已启用的悬停菜单将窗口居中、排到半屏或四角、恢复布局或移到另一显示器。适合左右对稿、双屏演示和整理工作区。 |
| 多剪切板 | 打开设置 | `Alt+X` 打开调用面板 | 明确开启采集后，在本机保存文本、图片、文件引用。可搜索、预览、复制或回填原窗口，并配置保留时间和应用黑名单。适合找回之前复制的片段、复用图片或文件。 |
| 快捷回复 | 打开设置 | `Alt+K` 打开调用面板 | 在设置里分组维护常用短语，从面板复制或填入原光标位置，再由你确认发送。适合客服、协作沟通和重复填写模板。 |
| 录音机 | 打开窗口 | 开始、暂停或继续、停止可分别配置 | 可录麦克风、系统声音或两者混录，支持暂停续录及保存为 M4A/AAC 或 WAV/PCM。打开窗口后手动开始。适合录制口述、旁白和本机播放的音频。 |
| 习惯提醒 | 打开窗口 | `Alt+L` | 设置重复提醒，通过日历、打卡、日志和统计回顾，支持 CSV 导出及备份恢复。关闭窗口后继续提醒需要开启后台提醒并保持 zbox 运行。适合安排喝水、起立、锻炼或学习计划。 |
| 输入法切换 | 打开设置 | 按应用配置切换规则 | 为前台应用指定输入法，开启自动切换后应用规则，同次使用可临时手动更改。适合在写代码和中文沟通之间切换。 |
| 文本比对 | 打开窗口 | `Alt+D` | 双栏输入或导入文本，查看行级和行内高亮，支持同步滚动、忽略空白及双向合并。适合核对合同草稿、配置文件或两版文案。 |
| JSON助手 | 打开窗口 | `Alt+J` | 本地校验、格式化和压缩 JSON，能定位错误、折叠内容并提示重复键，保留数字精度、键顺序和重复键。适合查看接口返回和排查配置格式。 |
| 中华日历 | 打开窗口 | `Alt+Z` | 离线查看公历、农历、节气及节日倒计时。中国放假和补班使用独立年度数据，打开时可联网更新并缓存。适合安排假期、查看调休和传统节日。 |
| 外语翻译 | 打开窗口 | `Alt+T` | 在轻应用设置添加 OpenAI 兼容 Chat Completions 地址和模型 ID，按需填写密钥，保存后开启「参与翻译」。可以比较所选模型的结果，也可按需开启唤起时读取一次剪切板。适合阅读外文资料、翻译邮件或对照术语。 |
| 公众号排版 | 打开窗口 | `Alt+W` | 编辑或导入 Markdown，预览内置或自定义样式，保存原稿、排版结果和图片，复制后在公众号后台检查效果。适合整理文章草稿和复用排版风格。 |
| 图像处理 | 打开窗口 | `Alt+P` | 本地压缩、裁剪、水印、翻转与旋转、多图拼接、批量缩放、格式转换、九宫格、形状拼图和批量命名。适合整理活动图片、电商素材或导出统一尺寸的配图。 |

录屏和录音使用所选设备及 Windows 的访问权限。翻译文本会发往启用的模型地址，API Key 保存在 Windows 凭据管理器中。 [数据与隐私](docs/data-and-privacy.md) · [Windows 轻应用手册](docs/light-apps.md)

## 从源码构建并运行

### 1. 安装开发工具

| 工具 | 安装时需要确认的内容 |
| --- | --- |
| PowerShell 7.2 或更新版本 | 安装后重新打开终端，用 `pwsh` 进入 PowerShell 7。 [Microsoft 安装指南](https://learn.microsoft.com/zh-cn/powershell/scripting/install/install-powershell-on-windows) |
| Visual Studio Build Tools 2022 或更新版本 | 在 Visual Studio Installer 中选「使用 C++ 的桌面开发」，确认勾选 x64 MSVC、包含 C++/WinRT 头文件的 Windows SDK，以及「适用于 Windows 的 C++ CMake 工具」。构建需要 CMake 3.24+ 和 Ninja，脚本优先使用 Visual Studio 附带的版本。 [Visual Studio 下载](https://visualstudio.microsoft.com/downloads/) |
| Microsoft Edge WebView2 Evergreen Runtime | 用于运行 Web 轻应用。编译用的 WebView2 SDK 会由脚本恢复。 [Microsoft WebView2 下载](https://developer.microsoft.com/en-us/microsoft-edge/webview2/) |
| Git for Windows | 使用 `git clone` 获取源码时需要。 [Git 下载](https://git-scm.com/download/win) |
| Node.js 22+、Python 3 | 可选。安装到 PATH 后重新构建，CMake 会发现相应的 JavaScript 和 Python 测试。 |

### 2. 取得完整源码并进入根目录

已有包含 `CMakeLists.txt`、`VERSION`、`src/`、`resources/` 和 `scripts/` 的完整项目目录时，可在资源管理器地址栏输入 `pwsh`，从该目录打开终端。建议把源码放在较短的本地路径，例如 `C:\dev\zbox-win`。

使用 Gitee 时，先确认目标分支已包含上述文件。默认分支含完整源码时，可在自选的父目录执行下面的命令。完整源码在其他分支时，克隆时用 `--branch` 指定分支。若公开仓库只提供项目介绍和图片，需要取得完整源码后再继续。

```powershell
git clone https://gitee.com/zhidapro/zbox-win.git
Set-Location .\zbox-win
```

在项目根目录确认源码及 PowerShell 版本。

```powershell
Get-Item .\CMakeLists.txt, .\VERSION, .\scripts\build.ps1
$PSVersionTable.PSVersion
```

### 3. 编译并执行测试

在仓库根目录执行以下命令。

```powershell
pwsh -NoProfile -File .\scripts\build.ps1
```

脚本通过 `vswhere` 查找 MSVC，恢复并校验锁定的 WebView2 和 Velopack SDK，再用 CMake 和 Ninja 构建 `Release`、生成轻应用包并运行 CTest。首次构建还需要从上游准备 FFmpeg 源码与 MSYS2 工具，因此需要访问 GitHub、NuGet 和 MSYS2，耗时会比后续增量编译长。依赖缓存位于 `.tools/`。

默认产物写到 `build-release/`。命令成功退出后，可以检查宿主、容器和应用包。

```powershell
Get-Item .\build-release\zbox-host.exe, .\build-release\zbox-web-container.exe
Get-ChildItem .\build-release\Bundled\*.zhplugin
```

### 4. 启动并验证

在尚未安装官网版的 Windows 账户中，可直接启动常规构建。常规构建和官网版共用当前账户的数据目录。

```powershell
& .\build-release\zbox-host.exe
```

保留输出目录中的 `Bundled/`、`generated/Brand/`、`generated/CatalogIcons/`、`licenses/`、`zbox-web-container.exe` 和 `velopack_libc.dll`。若已安装常规版，以下命令会在单独的目录构建并启动便携开发实例，避免共用常规版数据。`-Run` 在编译成功后启动宿主，`-SkipTests` 跳过测试。

```powershell
pwsh -NoProfile -File .\scripts\build.ps1 -Portable -BuildDirectory .\build\portable-dev -Run -SkipTests
```

同一 Windows 会话一次运行一个便携宿主。换到另一套便携构建前，请先从托盘退出当前便携实例。

1. 首次弹窗选择「准备并继续」，确认首页和「发现」能显示随包轻应用。
2. 打开「屏幕取色」，确认可以进入取色并用 `Esc` 退出。
3. 打开「JSON助手」，用 `{"ready":true,"count":2}` 试一次格式化和复制，确认 WebView2 与桥接可用。
4. 通过托盘菜单退出 zbox，再从同一目录重开，确认可以复用刚初始化的数据。

### 5. 常见构建问题

| 现象 | 排查方法 |
| --- | --- |
| 找不到 `pwsh` 或 MSVC | 安装 PowerShell 7、重新打开终端，在 Visual Studio Installer 确认 x64 C++ 工具和 Windows SDK。 |
| CMake、Ninja 找不到，或提示源码绝对路径不一致 | 核对 C++ CMake 工具组件。移动或复制过源码时，用 `-BuildDirectory` 选择全新的构建目录。 |
| SDK、FFmpeg 下载或校验失败 | 根据报错检查上游网络和对应缓存文件，保留 SHA-256 校验后重试。 |
| 原生窗口可开，Web 窗口打不开 | 检查轻应用启用状态及 WebView2 Evergreen Runtime。 |
| 便携版无法初始化 | 检查目录写入权限、是否为固定 NTFS 卷，以及路径上是否有联接或重解析点。已有便携数据曾被移动时，从原位置复用，或选空目录重新验收。 |
| 测试需要窗口或桌面交互 | 在可用的 Windows 交互桌面执行。只做编译检查时可用 `-SkipTests`，后续单独跑相关测试。 |

更多工具链和测试说明见 [Windows 开发指南](docs/development.md)。

## 用 AI 和 Skill 开发轻应用

### 1. 在 AI 中打开仓库并明确需求

在 Codex 中打开仓库根目录。若能在 Skill 选择器里看到项目 Skill，在提示词中用 `$` 选择相应名称。项目文件放在 `.codex/skills/`，也可以把下列 `SKILL.md` 路径交给 Codex 或其他能读取仓库的 AI 助手。 [Codex Skill 调用说明](https://learn.chatgpt.com/docs/build-skills#how-chatgpt-and-codex-use-skills)

| Skill | 何时使用 |
| --- | --- |
| [zbox-win-light-app-dev](.codex/skills/zbox-win-light-app-dev/SKILL.md) | 新增或重做轻应用，选入口和运行方式，评审原型，接入构建与验收。 |
| [zbox-win-ui-qa](.codex/skills/zbox-win-ui-qa/SKILL.md) | 实机核对首页、窗口、主题、高 DPI、启停与数据保留。 |
| [zbox-win-package](.codex/skills/zbox-win-package/SKILL.md) | 构建和校验 Windows x64 便携 ZIP，核对宿主及轻应用版本。 |

可复制下例，把「字数统计」替换成你的轻应用。

```text
使用 $zbox-win-light-app-dev。若未发现 Skill，请读取
.codex/skills/zbox-win-light-app-dev/SKILL.md，并阅读 CONTRIBUTING.md 和 docs/light-app-development.md。
我想增加一个本地字数统计 Web 轻应用，输入文本后统计字数和行数，支持复制结果。
首页打开窗口，输入不落盘，只有点击复制时才调用宿主剪贴板能力。
先给出入口、清单、要改的文件、核心界面原型和验收步骤，等我确认后实现。
实现后使用 $zbox-win-ui-qa 在便携开发目录验证首次打开、重复唤起和停用，
再使用 $zbox-win-package 生成 ZIP 和 SHA-256，报告实际通过的检查及产物路径。
```

### 2. 选择实现方式和首页入口

- **Web**。可参考现有 JSON 助手，在 `resources/web/<slug>/` 放 `index.html`、CSS、JavaScript。用共享容器加载本地资源，像 `toolbox.clipboard.writeText` 这样的桥接按需要声明能力。 [JSON 助手源码](resources/web/json)
- **原生**。需要 Win32 窗口或 Windows API 时，在 `src/` 下实现进程，在 CMake 中注册 x64 目标，并处理宿主握手、动作和关闭协商。 [屏幕取色](src/colorpicker.cpp) · [原生端点](src/native_endpoint.cpp)
- 根据首页行为选择 `window`（打开或唤起窗口）、`direct`（直接执行核心动作）或 `settings`（打开设置）。先明确业务快捷键、后台动作、最少能力、关闭时的行为及数据保存位置，再开始实现。

### 3. 把新应用接进实际构建与安装路径

1. 为内置轻应用选定稳定的 `official.<slug>` ID，同步更新目录中的 `apps` 和 `order`，填写 `homeEntry` 和发现页排序。参照 JSON 助手准备 `tools/png/` 下的 120 像素图标，以及各皮肤目录下的 1024 像素普通和悬停图标。`official.*` 命名空间供当前内置包机制使用。 [目录清单](resources/catalog.json) · [图标素材](assets/visual-identity/tools/)
2. 更新内置包生成脚本，生成 `Bundled/<id>.zhplugin`。`.zhplugin` 是 ZIP，根目录放 `manifest.json`，清单声明应用版本、宿主协议与兼容范围、`windows-x86_64` 平台、运行方式、入口、图标、动作和实际使用的能力。检查包内路径与清单一致。`agentCallable` 是动作元数据，能否通过自动化调用取决于宿主提供的入口。 [内置包生成脚本](scripts/build-bundled.ps1)
3. 在 CMake 中添加包输出及依赖。Web 应用将资源目录纳入 `ZBOX_WEB_RESOURCES`，原生应用将可执行目标纳入依赖。目录生成器会从构建出的包读版本和动作。 [CMakeLists.txt](CMakeLists.txt) · [目录生成脚本](scripts/build-catalog.ps1)
4. 在 `WindowsBundles()` 增加同一 ID，使首次初始化和内置更新能找到包。在 `RefreshInstalled()` 把新包纳入宿主读取清单的逻辑，核对 `OpenImported()` 及首页动作路由。新增专用设置、直接动作或默认快捷键时，检查相关入口是否都能执行对应动作。 [启动与注册](src/host_bootstrap.cpp) · [宿主动作路由](src/host.cpp)
5. 在新目录构建便携开发实例，检查 `Bundled/` 下的新包及其清单，然后验证首次打开、重复唤起、停用、关闭取消及重启后数据保留。用已有数据验证时，尚未安装的内置应用可从「发现」启用。测试已安装包的更新时，使用更高的应用版本，同版本的不同包内容会被升级逻辑拒绝。业务配置可按 `business/<id>` 保存，由设置页和轻应用共用。 [内置升级实现](src/plugin_updates.cpp)

以 `official.word-count` 为例，按下方命令构建并启动单独的开发实例，再读取实际归档的清单。

```powershell
pwsh -NoProfile -File .\scripts\build.ps1 -Portable -BuildDirectory .\build\word-count-dev -Run
tar.exe -xOf .\build\word-count-dev\Bundled\official.word-count.zhplugin manifest.json
```

当前 Windows 界面面向随宿主构建的内置应用。完成接入后，从新构建输出启动宿主便可测试。 [清单字段、通信与能力说明](docs/light-app-development.md) · [贡献与版本约定](CONTRIBUTING.md)

## 构建与校验便携包

1. 从仓库根目录运行打包脚本。脚本读取 `VERSION`，构建便携产品目标，暂存宿主、Web 容器、轻应用、运行库和许可证，在静态校验成功后写出 ZIP 与 SHA-256。

   ```powershell
   pwsh -NoProfile -File .\scripts\package-portable.ps1
   ```

2. `dist/` 下会生成 `zbox-<version>-windows-x64-portable.zip` 和同名 `.zip.sha256`。用与待验包目录清单一致的源码版本校验最终文件。

   ```powershell
   $version = (Get-Content -Raw .\VERSION).Trim()
   $package = ".\dist\zbox-$version-windows-x64-portable.zip"
   pwsh -NoProfile -File .\scripts\verify-portable.ps1 -PackagePath $package
   ```

3. 解压最终 ZIP 至新的本地可写 NTFS 目录，运行 `zbox-host.exe`。确认程序旁生成 `Data/Local/zBox`，抽测一个原生轻应用、一个 Web 轻应用及本次新增或改动的功能，再退出重开检查数据。
4. 交付时一起提供 ZIP 和 SHA-256 文件。此脚本生成的包未签名，SHA-256 用于检查文件完整性。记录实际做过的静态校验、产品测试和 Windows 实机验收。

已存在同名文件时，脚本会保留旧产物。重打同一版本可为本次验证指定一个新目录。

```powershell
$validationOut = Join-Path ([IO.Path]::GetTempPath()) ('zbox-package-' + [Guid]::NewGuid().ToString('N'))
pwsh -NoProfile -File .\scripts\package-portable.ps1 -OutputDirectory $validationOut
```

重复本地开发与验证可沿用当前版本。准备新交付时，对照上一实际交付包分别确定宿主和受影响轻应用的版本。这里提供的本地打包入口产出便携 ZIP，官网安装包见[下载安装](#下载安装)。 [便携打包指南](docs/packaging.md)

## 目录和主要文件

| 路径 | 作用 |
| --- | --- |
| [CMakeLists.txt](CMakeLists.txt) | 定义 C++20 和 Windows 资源编译、宿主及轻应用目标、包与目录生成、CTest 和安装文件清单。 |
| [VERSION](VERSION) · [minimum-windows-version.txt](installer/minimum-windows-version.txt) | 宿主产品版本和最低 Windows 系统版本。各轻应用版本由对应的包生成脚本维护。 |
| [RELEASE_NOTES.md](RELEASE_NOTES.md) · [CONTRIBUTING.md](CONTRIBUTING.md) | 已记录的交付版本、对应验证与贡献规则。 |
| [src/](src/) | Win32 宿主、原生轻应用、WebView2 容器、共享 UI、数据管理和 IPC。 |
| [src/host.cpp](src/host.cpp) · [src/host_ui.inc](src/host_ui.inc) · [src/host_settings.inc](src/host_settings.inc) | 宿主动作路由和生命周期，首页、发现、统计、我的及通用设置。按应用拆分的 `host_*.inc` 提供特定设置和动作。 |
| [src/host_bootstrap.cpp](src/host_bootstrap.cpp) · [src/data_root.cpp](src/data_root.cpp) · [src/formal_root.cpp](src/formal_root.cpp) | 内置包清单、数据路径检查、首次初始化事务和已有数据识别。 |
| [src/plugin_manifest.cpp](src/plugin_manifest.cpp) · [src/plugin_package.cpp](src/plugin_package.cpp) · [src/plugin_install.cpp](src/plugin_install.cpp) · [src/plugin_updates.cpp](src/plugin_updates.cpp) | 轻应用清单解析、归档准备、安装事务和内置升级。 |
| [src/plugin_session.cpp](src/plugin_session.cpp) · [src/plugin_channel.cpp](src/plugin_channel.cpp) · [src/native_endpoint.cpp](src/native_endpoint.cpp) | 轻应用会话、通信通道和进程端点。 |
| [src/web_container.cpp](src/web_container.cpp) · [src/web_services.cpp](src/web_services.cpp) | WebView2 容器和宿主桥接，包括按清单检查访问权限、来源与参数。 |
| [resources/catalog.json](resources/catalog.json) · [resources/web/](resources/web/) | Windows 轻应用目录、六款 Web 轻应用的静态资源、共享滚动和控件样式。`resources/` 下另有界面图标、日历年度数据和提醒资源。 |
| [assets/visual-identity/](assets/visual-identity/) · [assets/img/](assets/img/) | 品牌和各皮肤轻应用图标的源素材，以及介绍和联系图片。 |
| [plugins/](plugins/) | 包生成器使用的翻译 Web 配置及早期截图、贴图原型清单。当前应用的完整清单位于生成的 `.zhplugin` 内。 |
| [installer/](installer/) | 最低系统版本配置与 Windows Installer 数据保护辅助组件。 |
| [scripts/](scripts/) · [tests/](tests/) | Windows 构建、依赖恢复、资源和包生成脚本，以及 CTest 集成的 C++、PowerShell、JavaScript、Python 验证和夹具。 |
| [third_party/](third_party/) | yyjson、miniz 源码，以及 WebView2 和 Velopack 的依赖信息及许可证。Web 应用还可在自己的 `vendor/` 中包含第三方资源。 |
| [docs/](docs/) · [.codex/skills/](.codex/skills/) | 使用、架构、开发和打包指南，以及给 AI 助手的项目工作流程。 |
| `.tools/` · `build-*/` · `build/` · `dist/` | 本地依赖缓存、默认配置和便携构建、自选构建目录，以及便携交付产物。这些目录由工具生成。 |

构建输出里，`Bundled/` 存放 `.zhplugin` 包，`generated/` 存放宿主编译使用的目录和界面资源，`licenses/` 存放随产物提供的许可。首次初始化后，已安装载荷位于数据根下的 `plugins/<id>/current`，应用数据通常位于 `business/<id>`。 [Windows 架构导览](docs/architecture.md)

## 常用脚本

| 脚本 | 适用场景 |
| --- | --- |
| [build.ps1](scripts/build.ps1) | 日常编译、运行和测试。`-Configuration Debug` 生成调试版，`-BuildDirectory` 选择构建目录，`-Portable` 启用便携数据路径，`-SkipTests` 跳过测试，`-TestFilter` 按 CTest 名称筛选，`-Run` 构建后启动，`-Target` 指定 CMake 目标。 |
| [restore-dependencies.ps1](scripts/restore-dependencies.ps1) | 只恢复并校验编译用的 WebView2、Velopack SDK，便于单独排查下载问题。正常构建会自动调用。 |
| [build-bundled.ps1](scripts/build-bundled.ps1) · [build-recording-bundle.ps1](scripts/build-recording-bundle.ps1) | 将 Web 资源和原生可执行文件打成 `.zhplugin`。录屏包额外处理 FFmpeg 媒体组件和许可。由 CMake 构建触发。 |
| [build-app-icons.ps1](scripts/build-app-icons.ps1) · [build-catalog.ps1](scripts/build-catalog.ps1) | 生成 Windows ICO、宿主目录和品牌及应用图标。改图标或目录时从构建入口重新生成。 |
| [prepare-recording-media.ps1](scripts/prepare-recording-media.ps1) · [build-recording-media.sh](scripts/build-recording-media.sh) | 恢复 FFmpeg 源码、准备 MSYS2 工具并调用构建配方，主要用于维护录屏依赖，由 CMake 触发。 |
| [verify-artwork.ps1](scripts/verify-artwork.ps1) | 核对构建出的品牌和各皮肤图标，CTest 的 `artwork` 测试会调用。 |
| [package-portable.ps1](scripts/package-portable.ps1) · [verify-portable.ps1](scripts/verify-portable.ps1) | 前者构建交付 ZIP 与 SHA-256，后者单独校验最终 ZIP。 |

```powershell
# 编译 Release 版并启动 zbox，跳过测试
pwsh -NoProfile -File .\scripts\build.ps1 -Run -SkipTests

# 编译调试版并运行测试
pwsh -NoProfile -File .\scripts\build.ps1 -Configuration Debug

# 修改清单、包、通信或图标后运行相关测试
pwsh -NoProfile -File .\scripts\build.ps1 -TestFilter '^(manifest|package|wire|channel|session|artwork)$'

# 构建宿主及其依赖
pwsh -NoProfile -File .\scripts\build.ps1 -Target zbox-host -SkipTests
```

## 参与贡献与联系

提交改动时附上使用或复现步骤，以及实际通过的构建、测试或 UI 检查。zbox 自有材料使用 MIT 许可证，各第三方组件保留其对应许可。 [贡献指南](CONTRIBUTING.md) · [MIT 许可证](LICENSE) · [第三方许可告知](THIRD_PARTY_NOTICES.md)

- 微信公众号「AI造物说」
- 微信 `zhidapro`
- 邮箱 `380558146@qq.com`

![AI造物说微信二维码](assets/img/weixin.jpg)
