# Windows 架构导览

zbox 由 Win32 宿主、独立的原生轻应用进程和共享的 WebView2 容器组成。宿主决定何时启动轻应用。原生轻应用执行业务和窗口逻辑。Web 轻应用的静态资源由共享容器加载，每次会话复用同一套容器程序。

| 改动内容 | 起点 |
| --- | --- |
| 首页、发现、轻应用设置和快捷键 | [宿主](../src/host.cpp)、[宿主界面](../src/host_ui.inc)、[目录清单](../resources/catalog.json) |
| 首次初始化、目录检查与注册 | [启动流程](../src/host_bootstrap.cpp)、[数据根](../src/data_root.cpp)、[首次初始化事务](../src/formal_root.cpp) |
| 清单、包读取和安装 | [清单解析](../src/plugin_manifest.cpp)、[归档准备](../src/plugin_package.cpp)、[安装事务](../src/plugin_install.cpp)、[内置更新](../src/plugin_updates.cpp) |
| 动作和原生会话 | [会话](../src/plugin_session.cpp)、[控制通道](../src/plugin_channel.cpp)、[原生端点](../src/native_endpoint.cpp) |
| Web 生命周期及能力 | [共享容器](../src/web_container.cpp)、[存储与桥接服务](../src/web_services.cpp)、[网络请求](../src/web_request.cpp)、[文件导出](../src/web_export.cpp) |
| UI 复用与 DPI | [共享控件和提醒](../src/ui.cpp)、[原生滚动条](../src/scrollbar.cpp) |
| 编译、清单和打包 | [CMake 目标](../CMakeLists.txt)、[内置包生成](../scripts/build-bundled.ps1)、[录屏包生成](../scripts/build-recording-bundle.ps1)、[目录生成](../scripts/build-catalog.ps1) |

## 生命周期

1. 宿主检查数据根，第一次运行从 `Bundled/` 读取内置包，验证清单和载荷，用户确认后在私有暂存目录准备数据，再通过同卷重命名提交。
2. 已安装轻应用使用 `plugins/<id>/current`。业务数据保存在 `business/<id>`。内置更新从随包载荷提供，在启动阶段根据兼容性和已安装状态决定是否替换。失败时保留可用状态，宿主显示失败或可重试的结果。
3. 首页、快捷键和后台功能各自触发声明过的动作。停用、切换版本和退出通过会话处理关闭协商，回收受监督的子进程。保留未保存内容时，当前实例继续运行。
4. Web 容器启动后建立界面、加载本地资源并提供受限桥接。按需创建每个轻应用的 WebView2 配置目录。C++ 原生进程的启动与通信走同一套宿主机制。

包格式、动作声明和开发流程见[轻应用开发](light-app-development.md)。数据布局和网络范围见[数据与隐私](data-and-privacy.md)。
