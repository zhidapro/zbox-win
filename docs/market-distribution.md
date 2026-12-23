# Windows 轻应用市场分发

## 开发与验收

在仓库根目录使用 PowerShell 7.2 或更新版本。构建脚本负责生成签名目录、轻应用及宿主。

```powershell
./scripts/build.ps1 -Portable -BuildDirectory build-market -Target zbox-host,zbox-market-tests -TestFilter '^market$'
./scripts/verify-market.ps1 -BuildDirectory build-market
```

未指定签名密钥时，每次重新生成市场目录都会使用新的临时密钥，私钥只在构建进程中存在。开发版启动时，如果 `ZBox.exe` 同级有 `Market/catalog.json`，就从该镜像读取。便携包开发验收时，将同一次构建生成的 `Market` 文件夹放到解压后的宿主旁。单独复制其他开发构建的目录会导致验签失败。只有验证版宿主支持 `--validation-market <镜像目录>`。本地镜像也必须通过签名、大小、摘要和清单校验。

宿主包含用于离线浏览的基本资料、图标、签名目录及公钥，不包含轻应用包或详情截图。首次打开不预装，也不自动替换本机旧包。`Bundled/*.zhplugin` 仅供内部构建及旧测试使用，对外分发 `.zbox` 文件。普通本地导入兼容两种后缀，均禁止以 `official.*`、`dev.*` 名义导入。

## 正式市场

签名密钥由发布方保管，使用 NIST P-256、PKCS#8 PEM 格式。通过进程环境变量指定私钥文件位置，私钥放在源码及分发目录之外。首次发布后同一渠道持续使用同一密钥。更换密钥需同时更新宿主信任的公钥并安排旧版兼容。

```powershell
$env:ZBOX_MARKET_SIGNING_KEY = 'D:\signing\windows-market.key'
# 第二次及以后发布时，提供上次签名目录及其完整 packages 和 screenshots 目录
$env:ZBOX_MARKET_BASE_CATALOG = 'D:\releases\previous\Market\catalog.json'
./scripts/build.ps1 -RequireSigning -BuildDirectory build-publish -Target zbox-host,zbox-updater,zbox-market-tests -TestFilter '^market$'
./scripts/verify-market.ps1 -BuildDirectory build-publish -RequireSigning
```

首次发布省略 `ZBOX_MARKET_BASE_CATALOG`。切换签名配置或基准目录时使用新的构建目录，避免复用旧头文件。`-RequireSigning` 会拒绝缺失市场私钥的构建。市场签名只覆盖目录及它绑定的独立对象，Windows 宿主和安装器的代码签名另行处理。显式使用密钥的发行宿主只从固定的 HTTPS 地址读取线上市场，忽略旁边的镜像目录。

固定根地址为 [Windows COS](https://zbox-1311786908.cos.ap-guangzhou.myqcloud.com/apps/windows/)。将构建目录下的 `Market` 内容按相对路径映射到该地址。不要上传整个构建目录。

| 路径 | 说明 |
| --- | --- |
| `packages/<id>/<version>.zbox` | 独立应用包，ZIP 内保留根目录清单。 |
| `screenshots/<id>/<version>.png` | 可选的 Windows 界面预览，长边不超过 1280 像素，单张最多 2 MiB。 |
| `licenses/ffmpeg-source/ffmpeg-<revision>.tar.gz` | 与录屏组件配套、已核对摘要的源码，独立提供下载。 |
| `catalog.json` | 版本化目录的签名信封，最后发布。 |

1. 修改业务、图标、预览或依赖时递增相关轻应用版本。脚本会对上次目录验签，沿用同版本原包及预览。不要以同一版本号覆盖已发布的对象。特别注意原生程序重新链接后字节可能变化。
2. 构建后运行 `verify-market.ps1`。默认读取 `generated/market_public.pem`，也可以用 `-PublicKey` 指向独立保存的可信公钥。验证范围包括目录签名、有效期、Windows 清单、每个包的地址、字节数、摘要、入口、截图和录屏源码。此脚本只检查本地文件。
3. 先分发版本化对象和源码。核对远端返回的字节和摘要后，再发布目录。保留仍在有效期内的旧目录对应的文件。目录可使用短缓存，例如 60 秒。发布后匿名读取远端对象并用同一公钥复核。
4. 目录序号默认为生成时的 Unix 秒数，须高于上次发布。目录有效期为 90 天，到期前用原密钥和上一版完整目录重新签发。仅更新市场时，已有构建目录可直接执行 `./scripts/build-market.ps1 -BuildDirectory build-publish -RequireSigning -Serial <新序号>`，随后再次验证。脚本不会上传文件或改变云端权限。

## 宿主校验与离线行为

目录信封包含 Base64 编码的 `payload` 和 `signature`。签名采用 ECDSA P-256、SHA-256 和 IEEE P1363 固定 64 字节格式。签名覆盖原始 UTF-8 载荷。宿主先校验签名，再解析发布内容，目录上限为 2 MiB。只允许已知 Windows 入口与固定目录下对应的版本路径，拒绝重定向。

有效的较新目录原子写入用户数据目录下的 `market/catalog.json`。新目录整体替代旧目录，防止撤回的记录从旧目录重新出现。序号变小或者同一序号对应不同内容时拒绝刷新。已过期的可信目录仍用于浏览和记录序号，不能授权下载。已安装应用可继续离线使用。预览在打开详情时加载，按内容摘要缓存在 `market/previews`，缺图或加载失败不阻止安装。

一个轻应用存在多个版本时优先选择最高兼容版本。下载前检查有效期和平台，按目录中的长度限制传输，包上限 128 MiB。校验摘要后才解包，核对清单身份、版本、运行方式和兼容范围。取消、校验失败或处理期间目录撤回都会丢弃临时文件。安装和更新最后通过宿主现有的事务流程提交。
