# Windows 轻应用开发

本指南面向随 zbox 构建的内置轻应用。0.1.40 的宿主 UI 提供内置轻应用的管理入口。项目的测试夹具可单独验证归档准备、清单兼容、安装事务和通信。

## 选定入口与运行方式

1. 先确定首页行为。`settings` 打开设置页，`window` 打开或唤起窗口，`direct` 直接启动核心动作。首页、搜索和键盘激活共用同一语义。业务快捷键可以绑定独立动作。
2. 独立静态页面使用 `web` 和共享 WebView2 容器。需要 Win32 窗口或直接使用系统 API 时考虑 `native`。复用宿主的安装、启停、快捷键及主题行为。
3. 更新 [Windows 目录](../resources/catalog.json)的 `apps` 和 `order`、[内置包生成](../scripts/build-bundled.ps1)及相关 [CMake 目标](../CMakeLists.txt)。需要新开入口时同步核对[宿主路由](../src/host.cpp)。宿主、生成目录和 ZIP 内的 ID 应一致。

## 归档与清单

`.zhplugin` 使用 ZIP，根目录放置 `manifest.json`，其余路径相对于包根。以下示例展示 JSON 助手的核心字段，可对照实际构建输出查看完整清单与各皮肤图标。

```json
{
  "schemaVersion": 2,
  "id": "official.json",
  "name": "JSON助手",
  "version": "1.9.14",
  "hostProtocol": 1,
  "minimumHostVersion": "0.1.0",
  "platforms": ["windows-x86_64"],
  "runtime": "web",
  "entry": "index.html",
  "icon": "icon.png",
  "hoverIcon": "icon-hover.png",
  "capabilities": ["clipboard.writeText"],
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

- ID 在版本变更时保持稳定。`official.*` 和 `dev.*` 是保留命名空间。入口、图标和其他资源均位于包内。
- `version` 对应轻应用自身的语义版本。宿主版本范围与 `hostProtocol` 一同决定兼容性。版本范围按包含边界处理，具体字段以[解析器](../src/plugin_manifest.cpp)为准。
- 动作声明输入、输出和 UI 要求。`agentCallable` 是动作元数据。自动化集成应按宿主实际提供的入口判断。
- 包内默认与悬浮图标应和宿主目录使用的资源同源。修改皮肤资源后可通过 `artwork` 检查构建产物。

## 运行和通信

原生轻应用可参考[原生端点](../src/native_endpoint.cpp)。握手发送 `ready`，收到宿主 `context` 后才接受业务请求。控制消息使用有界 JSON，以 LF 分帧，与请求 ID 对应。当前上限为每条 JSON 内容 64 KiB，声明和解析规则见[控制消息](../src/plugin_wire.hpp)。处理 `prepareClose`、`stop` 和宿主进程退出，保留确认取消时的未保存内容。

Web 轻应用可参考 [JSON 助手](../resources/web/json/app.js) 中通过 `toolbox.clipboard.writeText` 复制结果的实现。共享容器根据清单能力、请求来源和参数检查桥接调用。存储、导出、网络或剪贴板权限按实际需要添加。Web 窗口内使用共享外观和控件样式。业务数据归口到 `business/<id>` 或已声明的用户保存位置，宿主设置与轻应用共用同一份配置。

## 验证

用小型测试样本验证清单、归档边界、入口和动作返回；实际运行时检查安装、停用、重复唤起、关闭取消和数据保留。共享改动应验证受影响的轻应用。自动化测试定义见 [CMake](../CMakeLists.txt)，贡献约定和版本规则见[贡献指南](../CONTRIBUTING.md)。
