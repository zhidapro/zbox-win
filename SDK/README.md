# zbox 离线 Web 轻应用开发包

一份静态网页，一份清单，一个 `.zbox`。把同一份文件交给 Windows 和 Mac 用户，在「我的轻应用 → 本地导入」中确认权限后打开。两端各自保存设置、授权和业务数据。Windows 只接受 `.zbox` 轻应用包。混选其他格式时，整批都不会导入。

宿主需使用支持 v3 的版本。本次示例要求 macOS 宿主 2.0.5 起、Windows x64 宿主 1.1.2 起，Windows 还需要 WebView2。早期发布的同版本宿主可能没有 v3 支持。这里的版本号指 zbox 宿主，不是操作系统版本。

## 在 Windows 上制作一个包

独立工具包解压后，在包含 `zbox.py` 和 `zbox-web-check.exe` 的目录运行。需要 Python 3.10 或更高版本，无需安装第三方 Python 库。开发工具不能放入轻应用包。

```powershell
python zbox.py create my-tool --web
python zbox.py validate my-tool
python zbox.py pack my-tool --output my-tool.zbox
python zbox.py inspect my-tool.zbox --json
python zbox.py validate my-tool.zbox --target windows-x86_64
python zbox.py validate my-tool.zbox --target macos
Get-FileHash my-tool.zbox -Algorithm SHA256
```

1. 将 `manifest.json` 中的 `id`、`name`、`publisher.name` 和翻译改为自己的信息。使用稳定的反向域名 ID，避开 `official.*`、`dev.*` 和 Windows 保留设备名。
2. 编辑 HTML、CSS 和 JS。入口、两张 PNG 图标和所有相对引用要与归档路径一致，特别注意大小写。推荐统一为 Unicode NFC。使用外部 JS 文件和本地资源，避免内联脚本、网络依赖、Worker、绝对路径和平台专用 API。
3. 将输出放在载荷目录之外。工具沿用 Windows 导入检查，按清单分别校验双端版本范围。失败时保留原输出。需要模拟其他版本时，为 `validate` 增加 `--host-version x.y.z`。检查通过后仍需在目标宿主中验收交互。
4. 一次发布只分发一次打包的原件。两台机器应显示相同的 SHA-256。不要在另一端重新生成、编辑或解压再压缩。同一 ID 内容变化需要递增 `version`。回退后可重新导入原来的最高版本，摘要必须与首次导入该版本时一致。

源码仓库可在根目录运行 `python SDK/zbox.py`，默认使用 `build-release`。其他构建目录通过 `--build` 指定。若已构建验证宿主，可运行 `python SDK/zbox.py dev my-tool.zbox --build build-release`，在临时数据目录中走正常的确认、安装和启动流程。关闭预览宿主会清除临时数据，请勿录入真实资料。导出的文件和主动复制的内容仍会保留。

## 双端版本声明

默认范围适用于未单独声明的平台。平台覆盖替换整个范围，省略上限代表不设上限。以下片段让 Mac 使用 2.0.5 起的默认范围，Windows 使用独立的 1.1.2 起的范围。

```json
{
  "schemaVersion": 3,
  "runtime": "web",
  "hostProtocol": 1,
  "minimumHostVersion": "2.0.5",
  "platforms": ["macos", "windows-x86_64"],
  "platformVersions": {
    "windows-x86_64": { "minimumHostVersion": "1.1.2" }
  },
  "web": { "bridgeVersion": 1 }
}
```

参考[文本整理](Examples/text-cleaner/manifest.json)和[本地草稿](Examples/drafts/manifest.json)填写完整字段。编辑器可关联 [JSON Schema](manifest-v3.schema.json) 和 [TypeScript 声明](toolbox.d.ts)。不要在清单中加入 `$schema`。包内仅放交付资源，排除开发依赖、源码映射、配置文件、密钥和可执行文件。

## 与宿主交互

两端都在页面加载前注入 `window.toolbox`。每项能力都要在 `capabilities` 中声明，并用 `purposes` 解释用途。处理授权被拒绝和用户取消的情况，保存失败时保留编辑内容。

| 使用场景 | 接口和约束 |
| --- | --- |
| 主题、语言与权限 | `getContext()`、`onContextChanged()`、`capabilities.get()` 和 `capabilities.onChanged()`。重新打开时读取当前授权 |
| 宿主设置 | `settings.get()`、`settings.onChanged()`、`settings.open()`。布尔、整数、文本和枚举项在 `integration.settings` 声明 |
| 草稿与关闭 | `storage.readText()`、`storage.writeText()` 仅访问声明目录。单项 128 KiB，共 32 MiB、4096 项。用 `lifecycle.setDirty()` 标记未保存修改 |
| 复制和导出 | 用户主动操作时调用 `clipboard.writeText()`。导出须单独授权 `file.export`，并由用户选择保存位置。参考[分块导出](Examples/drafts/export-text.js) |
| 恢复与动作 | 重复打开可复用原窗口，勿覆盖输入。额外动作使用 `actions.register()`，只接受清单声明的参数和返回字段 |

Windows 版本在运行期间更改权限会先请求关闭轻应用。若取消关闭，原授权和编辑内容均保留。更新或回退要重新授权文件导出，变更存储目录集合要重新授权读写。导入时展示的作者信息由开发者填写。

## 在 Mac 上验收原包

在 zbox-mac 源码仓库或独立 Mac SDK 中运行对应校验工具。以下命令假定已把原包复制到 Mac 源码仓库的 `examples` 目录，且已经构建验证宿主。

```sh
shasum -a 256 examples/*.zbox
./scripts/zbox validate examples/drafts.zbox --target macos --json
./scripts/zbox validate examples/drafts.zbox --target windows-x86_64 --json
python3 scripts/verify_cross_platform_web.py examples
```

最后一条命令专门验证随附的 `text-cleaner.zbox` 和 `drafts.zbox`，会在独立数据目录中检查导入、文本整理、保存草稿和重复打开。自建轻应用可通过「我的轻应用 → 本地导入」验收。
