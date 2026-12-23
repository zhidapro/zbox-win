# Windows 轻应用开发

本指南面向 Windows 轻应用。官方应用通过签名市场按需安装和更新。第三方应用可以在「我的」通过「本地导入」安装。项目的测试夹具可单独验证归档准备、清单兼容、安装事务和通信。

## 选定入口与运行方式

1. 先确定首页行为。`settings` 打开设置页，`window` 打开或唤起窗口，`direct` 直接启动核心动作。首页、搜索和键盘激活共用同一语义。业务快捷键可以绑定独立动作。
2. 独立静态页面使用 `web` 和共享 WebView2 容器。需要 Win32 窗口或直接使用系统 API 时考虑 `native`。复用宿主的安装、启停、快捷键及主题行为。
3. 接入官方市场时，更新 [Windows 目录](../resources/catalog.json)的 `apps` 和 `order`、[轻应用包生成](../scripts/build-bundled.ps1)及相关 [CMake 目标](../CMakeLists.txt)。需要新增入口时同步核对[宿主路由](../src/host.cpp)。宿主、市场目录和归档清单中的 ID 应一致。
4. 在[市场生成脚本](../scripts/build-market.ps1)中补齐中英文权限用途，按需关联 Windows 预览图。每个版本单独发布，已发布版本的归档和截图保持不变。签名及校验步骤见[市场分发](market-distribution.md)。

## 双端离线 Web 轻应用

支持 v3 的 app_plugin 宿主可以直接导入同一个 `.zbox`。Windows x64 需要 WebView2。可使用[文本整理](../SDK/Examples/text-cleaner)或[本地草稿](../SDK/Examples/drafts)作为起点。按[开发包指南](../SDK/README.md)在任意一端打包一次，将原文件复制到另一端，核对 SHA-256 后从「我的 → 本地导入」安装。单平台声明仍然生效。旧发行版即使版本号相同也需要更新到包含此功能的构建。

以下是需要对齐的清单字段片段。平台覆盖替换完整的默认版本区间，省略上限表示该平台无上限。

```json
{
  "schemaVersion": 3,
  "runtime": "web",
  "hostProtocol": 1,
  "platforms": ["macos", "windows-x86_64"],
  "minimumHostVersion": "2.0.5",
  "platformVersions": {
    "windows-x86_64": { "minimumHostVersion": "1.1.2" }
  }
}
```

- `web.bridgeVersion` 为 1。包内仅使用静态资源和独立脚本，相对路径精确匹配大小写。入口由宿主提供，使用注入的 `window.toolbox`。禁止远程页面、外部依赖、任意文件访问和原生载荷。
- 声明 `publisher.name`、两张 PNG 图标及每项能力的 `purposes`。作者信息为自述。权限范围为 `settings.read`、`settings.open`、`storage.readText`、`storage.writeText`、`clipboard.writeText`、`file.export`。设置通过 `integration.settings` 声明，存储只能使用 `web.storageDirectories` 中的目录。应用应处理授权拒绝，保留编辑内容。
- 两端的授权、配置和数据分别保存。Windows 更改授权时先关闭正在运行的应用，取消未保存提醒会保留原状态。文件导出需要用户授权并通过系统面板确认目标。升级或恢复后重新授权导出，存储目录变化时重新授权读写。支持恢复最近成功打开的版本。验收命令见[开发指南](development.md#验证双端离线-web-包)。
- 回退后允许重新导入已安装过的最高版本原包。相同版本的不同归档会被拒绝。安装记录可用时，可用原包修复丢失或损坏的文件，保留业务数据和权限。若原记录无法核对或出现额外文件，修复会停止。

## 归档与清单

分发包 `.zbox` 使用 ZIP，根目录放置 `manifest.json`，其余路径相对于包根。内部构建产物为 `Bundled/*.zbox`。Windows 本地导入和更新仅接受 `.zbox`，并检查包内清单、资源和来源。以下示例取自官方 JSON 助手。

```json
{
  "schemaVersion": 2,
  "id": "official.json",
  "name": "JSON助手",
  "version": "1.9.19",
  "hostProtocol": 1,
  "minimumHostVersion": "0.1.0",
  "platforms": ["windows-x86_64"],
  "runtime": "web",
  "entry": "index.html",
  "icon": "icon.png",
  "hoverIcon": "icon-hover.png",
  "capabilities": ["clipboard.writeText", "file.export"],
  "preparesClose": false,
  "actions": [
    {
      "id": "open",
      "title": "open",
      "input": {},
      "output": { "status": "Window status" },
      "requiresUI": true,
      "agentCallable": false
    }
  ]
}
```

- ID 在版本变更时保持稳定。本地导入请使用自己的命名空间，例如 `example.my-app`。`official.*` 和 `dev.*` 为保留命名空间，无法从本地导入。入口、图标和其他资源均位于包内。
- `version` 对应轻应用自身的语义版本。宿主版本范围与 `hostProtocol` 一同决定兼容性。版本范围按包含边界处理，具体字段以[解析器](../src/plugin_manifest.cpp)为准。
- 动作声明输入、输出和 UI 要求。`agentCallable` 是动作元数据。自动化集成应按宿主实际提供的入口判断。
- 官方包内默认与悬浮图标应和宿主离线目录使用的资源同源。修改图标后可通过 `artwork` 检查构建产物。

## 运行和通信

原生轻应用可参考[原生端点](../src/native_endpoint.cpp)。握手发送 `ready`，收到宿主 `context` 后才接受业务请求。控制消息使用有界 JSON，以 LF 分帧，与请求 ID 对应。当前上限为每条 JSON 内容 64 KiB，声明和解析规则见[控制消息](../src/plugin_wire.hpp)。处理 `prepareClose`、`stop` 和宿主进程退出，保留确认取消时的未保存内容。

Web 轻应用可参考 [JSON 助手](../resources/web/json/app.js) 中通过 `toolbox.clipboard.writeText` 复制结果的实现。共享容器根据清单能力、请求来源和参数检查桥接调用。存储、导出、网络或剪贴板权限按实际需要添加。Web 窗口内使用共享外观和控件样式。业务数据归口到 `business/<id>` 或已声明的用户保存位置，宿主设置与轻应用共用同一份配置。

## 验证

用小型测试样本验证清单、归档边界、入口和动作返回。按[开发指南](development.md)运行市场和会话测试，在隔离环境中检查安装、停用、重复唤起、关闭取消、更新和卸载后数据保留。共享改动应验证受影响的轻应用。自动化测试定义见 [CMake](../CMakeLists.txt)，贡献约定和版本规则见[贡献指南](../CONTRIBUTING.md)。
