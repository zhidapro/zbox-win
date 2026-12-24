# 正式发行打包与升级验收

## 发行附件

以实际公开发行及其 Full 包为基线。下列九个附件是每次正式发行的必备文件，全部直接位于仓库的 `dist/` 根目录。`<version>` 为目标 `VERSION`，文件名大小写按表填写。可参考 [Gitee 0.1.38 发行](https://gitee.com/zhidapro/zbox-win/releases/tag/0.1.38)。

| 文件 | 用途 |
| --- | --- |
| `build-metadata.json` | 版本、实际发行标签、架构、渠道、签名和构建来源 |
| `assets.win.json` | Velopack 四种载荷的最终文件名和类型 |
| `release-notes.md` | 版本说明与实际验证范围 |
| `releases.win.json` | 已安装版读取的更新清单 |
| `SHA256SUMS.txt` | 同版本其他附件的 SHA-256 |
| `zbox-<version>-full.nupkg` | Setup 安装版使用的 Full 更新包 |
| `zbox-<version>-windows-x64-portable.zip` | Velopack 便携 ZIP |
| `zbox-<version>-windows-x64-setup.exe` | Windows x64 初装程序 |
| `zbox-<version>-windows-x64.msi` | MSI 初装及原地更新 |

旧版要求签名时，还要交付 `zbox-<version>-full.nupkg.cat` 并写入 feed 和 SHA-256 清单。Gitee 自动生成的源码 ZIP 与 tar.gz 不属于本地附件集。

## 绑定腾讯云 COS 正式市场

整套发行和独立便携包共用以下流程。按[市场分发](../../../../docs/market-distribution.md)使用 Windows 渠道现有的 ECDSA P-256 密钥。宿主只携带公钥、签名目录、基本资料和图标。正式宿主忽略本地镜像。

1. 匿名读取 [Windows 正式目录](https://zbox-1311786908.cos.ap-guangzhou.myqcloud.com/apps/windows/catalog.json)，禁止重定向。以线上原始字节核对 `dist/apps/windows/catalog.json`。若本地副本缺失或过旧，在本次工作目录单独恢复线上快照，保留 `packages/`、`screenshots/`、`licenses/ffmpeg-source/` 相对路径。恢复时先用可信公钥验签，再按固定 COS 路径读取对象和录屏包 `recording-media/source.json` 指定的配套源码。
2. 从仓库根目录使用 PowerShell 7.2+。下例中 `$work` 为 `.artifacts/` 下本次新建的工作目录绝对路径。若使用恢复的快照，把 `$baseline` 指向其 `catalog.json`。私钥仅通过当前构建进程环境传入文件路径，禁止输出内容或复制到仓库、暂存和交付目录。检查路径后再构建。市场验签使用 `verify-market.ps1 -RequireSigning -PublicKey`。`build.ps1 -RequireSigning` 还影响 Windows 宿主更新的发布者校验，按旧版信任策略及实际代码签名配置决定是否在两次构建中同时启用。

```powershell
$ErrorActionPreference = 'Stop'
$build = Join-Path $work 'build'
$baseline = 'dist/apps/windows/catalog.json'
$env:ZBOX_MARKET_SIGNING_KEY = (Resolve-Path -LiteralPath "$HOME/.config/zbox-windows-market/windows-market.key").Path
$env:ZBOX_MARKET_BASE_CATALOG = (Resolve-Path -LiteralPath $baseline).Path
$marketTool = './.codex/skills/zbox-win-package/scripts/use-production-market.ps1'
$config = @{ Configuration = 'Release'; BuildDirectory = $build; SkipTests = $true }
# 仅单独交付便携包时，先设置 $config.Portable = $true
& ./scripts/build.ps1 @config -Target zbox-market
& $marketTool -BuildDirectory $build -Pin
```

3. 保持同一进程环境、构建目录和配置。构建脚本默认产生更高的本地序号，宿主会拒绝序号更低的线上目录。`-Pin` 在本次构建目录中验签并将 `Market/catalog.json` 和 `generated/market_public.hpp` 的目录分片对齐 COS 原文。不要把未发布的新目录嵌入宿主。若本地轻应用有未发布的变更，宿主仅使用已发布且兼容的版本，必要时将已核验快照的配套对象补入本次构建的 `Market/` 后复验。若目录过期、清单不兼容或需要上线新应用，说明具体阻塞。仅当用户授权更新市场时，先发布并回读版本化对象，最后发布并回读签名目录，再以新基线打包。
4. 根据交付类型选一条路径，然后运行只读复验。

```powershell
if ($config.Portable) {
    & ./scripts/package-portable.ps1 -BuildDirectory $build -OutputDirectory "$work/candidate"
} else {
    & ./scripts/build.ps1 @config -Target @('zbox-host','zbox-updater','zbox-msi-data-guard')
}
$market = & $marketTool -BuildDirectory $build
```

5. [校验脚本](../scripts/use-production-market.ps1)使用仓库外的 `$HOME/.config/zbox-windows-market/windows-market-public.pem` 和已确认的公钥指纹，检查 `Development = false`、目录签名及有效期。省略 `-Pin` 时还会检查 `ZBox.exe` 内的公钥、COS 地址与签名目录，匿名下载线上轻应用包、预览及录屏配套源码，逐项核对长度与 SHA-256。若构建中目录重新生成或 COS 发生变化，重新核对基线、绑定目录并重新编译，禁止只改交付元数据。交付前确认最终附件中的宿主与通过检查的程序字节一致，不含 `Market/`、`Bundled/`、轻应用包、市场截图、FFmpeg 源码或私钥。
6. 仅交付独立便携包时，按[便携打包指南](../../../../docs/packaging.md)将 ZIP 和 `.zip.sha256` 放在 `dist/` 根目录，执行 `./scripts/verify-portable.ps1 -PackagePath <最终ZIP> -MarketDirectory "$build/Market"`。跳过后续 Velopack 步骤。

## 从空目录打包

1. 按 Skill 直接清理历次打包构建文件、旧交付附件及配套校验文件，无需备份。可以用旧 `SHA256SUMS.txt` 识别正式发行附件，用 `.zip.sha256` 识别独立便携包及其校验文件。在 `.artifacts/` 下为本次准备空的 build、stage、Velopack 原始输出、安装器资源和成品候选目录。把版本比较用的旧包、许可配置、说明源文件和验收日志放在这些生成目录之外。
2. 通过 Gitee API 核对上一正式发行的实际标签及附件，下载并校验 Full、Setup 和 MSI。宿主版本高于该发行版。旧 Full 如有 `lib/app/Bundled/*.zhplugin`，只用于核对迁移前的版本。轻应用当前版本和归档以已验证的 COS 目录为准。
3. 按上节流程构建并校验正式宿主，整套发行使用 `ZBOX_PORTABLE_BUILD=OFF`。用构建缓存里的 CMake 执行 `cmake --install <build> --prefix <stage>`，保留主程序 `ZBox.exe`、兼容启动器 `zbox-host.exe`、更新助手、Web 容器、运行库、品牌资源、离线图标和许可。轻应用和录屏配套源码留在 COS。带 Windows 代码签名的构建使用已有受信的发布者配置。
4. 查找项目的 Velopack 打包入口。本机验证过的历史工具位于相邻的 `../zhida-tools`，其 `scripts/package-velopack.ps1` 是 0.1.38 套件的编排参考。该脚本默认构建自己的 `windows/` 源码且重置自己的产物目录。当前仓库没有等价入口时，在本次空工作目录复用其 Velopack、安装器资源、MSI 后处理与验收脚本，明确传入本次构建、暂存和输出路径。应用内容一律来自第 3 步的目标 checkout，校验轻应用列表时以当前 `resources/catalog.json` 为准。若工具或版本缺失，查找原正式发布工具，记录具体阻塞。
5. 用与目标 `third_party/velopack-sdk.json` 一致的 Velopack CLI。使用历史工具目录中的已锁定工具时，从该目录运行 `dotnet tool restore`，再调用 `dotnet tool run vpk -- pack`。将构建、文档和所有产物路径传为绝对路径。打包参数为 `--packId com.zhidapro.zBox --packTitle ZBox --mainExe ZBox.exe --channel win --delta None --msi --instLocation Either --framework webview2`。从目标源码取 `--packVersion`、`--msiVersion` 和 `--runtime win<minimum>-x64`，三段版本须适配 MSI 字段，最低系统版本来自 `installer/minimum-windows-version.txt`。核对安装器的桌面和开始菜单快捷方式文件名为 `ZBox.lnk`。使用第 3 步暂存目录作为 `--packDir`，空工具输出目录作为 `--outputDir`。用历史 `generate-installer-assets.ps1` 的 `-IconPath` 和 `-OutputDirectory` 指向本次安装器图标及资源目录，沿用 Setup 动画、MSI 图形资源和发布说明参数。
6. 用历史 `finalize-installer-msi.ps1` 的 `-Path`、`-DialogBitmapPath`、`-DataGuardPath` 指向本次 MSI、MSI 对话框位图和本次构建的 `zbox-msi-data-guard.dll`，在签名之前完成 MSI 数据保护处理。校验 `ProductName=zBox`、`RustAppVersion=<version>`、`UpgradeCode={FBDFB917-DF1D-5BD8-AC84-C46857A941BF}`、内嵌 CAB、安装范围、最低系统限制和升级关系。确认只清理安装载荷，且数据保护动作包围 `RemoveExistingProducts`。合同细节见[宿主 MSI 校验](../../../../src/host_update.cpp)和[MSI 数据保护](../../../../installer/msi_data_guard.cpp)。
7. 将本次输出重命名为附件表中的文件名，同步 `releases.win.json` 的 `FileName` 和 `assets.win.json` 的 `RelativeFileName`。更新清单只列当前版本的一个 `Full`，以及签名模式匹配的 `Catalog`。核对 `PackageId`、`Version`、`MinimumSystemVersion`、实际长度、SHA-1 和 SHA-256。写入构建元数据和说明，记录实际构建来源及未提交的源码改动，按最终字节生成 `SHA256SUMS.txt`，每行使用小写 SHA-256、两个空格和精确文件名。候选目录只包含附件表所列文件及需要的签名 `.cat` 文件。
8. 候选通过静态校验后，将整套附件平铺到 `dist/` 根目录。交付前按 Windows 文件名大小写不敏感的规则检查冲突。若发现遗漏的旧打包附件，按第 1 步连同配套校验文件直接删除。按附件表逐项读回根目录文件，复验八条 SHA-256 记录及其覆盖范围，签名版额外复验 `.cat` 的记录。将根目录中的实际文件作为本次交付。

## 交付前静态校验

- 在生成校验和前，将复验得到的 `$market` 写入 `build-metadata.json` 的 `market` 字段，确认零预装后记录 `bundledCount=0`。`signed` 字段只表示 Windows 代码签名。对 Full、Setup、MSI 和便携 ZIP 逐一核对宿主与正式市场，替换历史验证器要求预装 `.zhplugin` 的检查，保留其他安装及升级校验。
- 使用历史 `scripts/validate-package.ps1 -PackageDirectory <候选目录>` 或其适配版复验。将其依赖的最低系统版本、应用清单和上一实际发行基线对齐目标 checkout。检查附件完整性、Setup 内嵌 Full、MSI 身份、安装载荷与 Full 一致性、签名和全量 SHA-256。历史验证器按 `v<version>` 校验标签。若采用无 `v` 的标签，校验器和 `build-metadata.json` 都要使用实际发布标签。
- 区分产品显示名与内部标识。核对 Setup PE 产品名和 Full 的标题均为 `ZBox`，MSI 的 `RustAppTitle`、应用列表的 `DisplayName` 和快捷方式均为 `ZBox`。MSI 的内部 `ProductName=zBox` 用于 1.0.5 的身份校验。

## 准备 1.0.5 兼容附件

- 如果 `dist/` 还包含 `apps/windows/` 等非宿主内容，将已复验的宿主附件按上表及签名模式原样复制到本次空暂存目录，用 `-PackageDirectory` 指向该目录。脚本要求输入目录只含宿主附件，保留原市场文件。
- 从已校验的 `dist/` 运行 [`./scripts/prepare-gitee-release.ps1`](../../../../scripts/prepare-gitee-release.ps1)。默认在 `.artifacts/windows-release-<version>/gitee/` 下生成 `attachments/` 和 `update-compatibility/`。发布时只上传一个 Full，使用 1.0.5 识别的 `zBox-<version>-full.nupkg`，签名版的 `.cat` 使用同一前缀。暂存脚本同步更新 feed 和附件索引。小写安装包和便携 ZIP 位于 `attachments/`，同字节的 `zBox-<version>-windows-x64-setup.exe` 和 `zBox-<version>-windows-x64.msi` 位于 `update-compatibility/`。用 `attachments/SHA256SUMS.txt` 核对全部 Gitee 附件。本地 `dist/SHA256SUMS.txt` 覆盖其余八项本地附件，签名版另含 `.cat`。
- 按实际暂存文件名和 Gitee 下载地址构造附件列表。用公开 1.0.5 标签中的 [更新逻辑](../../../../src/velopack_update.cpp)离线核对 Setup 安装版能发现并校验原有命名格式的 Full 更新包，MSI 安装版能找到旧拼写的 MSI，并用同一拼写读到正确的 SHA-256、通过 MSI 身份检查。记录离线结果及线上验证范围。

## 按需执行升级验收

用户单独要求升级验收时执行以下步骤。

- 在隔离 Windows VM 快照里分别从上一实际 Setup 和 MSI 安装。MSI 覆盖需要支持的安装范围。保留样例偏好、轻应用启停状态与业务数据。用最终候选 Full 对 Setup 安装路径、最终候选 MSI 对 MSI 路径验证原地升级、自动重启、安装范围和数据保留。用 Gitee 响应样本校验发现候选的逻辑。记录本地安装升级与线上发现的各自结果。
- 这两条安装路径由[旧客户端的更新检查与验证](../../../../src/velopack_update.cpp)决定。旧版 Inno 和便携版的迁移策略须单独核实。当前已安装版自动检查更新，按其界面确认后下载、安装并重启。

## 经授权发布后

- 将暂存目录中 `attachments/` 和 `update-compatibility/` 的附件上传到同一个发行版，并使用暂存目录里的发布用 `SHA256SUMS.txt`。
- 在 `gitee.com/zhidapro/zbox-win` 使用与 `VERSION` 对应的实际标签。先在未转正式的发行中上传整套同版本文件，最后上传 `releases.win.json`。公开前核对无漏传、重复或旧版本载荷。常规附件路径为 `https://gitee.com/zhidapro/zbox-win/releases/download/<tag>/<filename>`。以匿名访问回读附件名称、字节数和 SHA-256，确认已上传的字节与本地验证过的候选一致，再设为正式发行。
- 从匿名 API 回读精确拼写，逐个校验 Full 和四个安装包附件的 URL 及 SHA-256。全部可下载并通过校验后再公开。若 Gitee 拒绝同时保留两种安装包拼写，保留未公开状态并报告缺失的附件。
- 正式发行后，用匿名 API 和实际下载地址再次核对附件。公开发行的同版本文件保持不变，修正后用更高版本重新打包。
- 用户单独要求线上升级验收时，在隔离 VM 恢复上一版 Setup 与 MSI 快照，通过旧应用的检查、下载、安装与重启流程确认新版本已正确安装，用户设置与业务数据可继续使用。通过后记录线上自动升级已验收。
