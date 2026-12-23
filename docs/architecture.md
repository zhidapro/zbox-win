# Windows 架构导览

zbox 由 Win32 宿主、独立的原生轻应用进程和共享的 WebView2 容器组成。宿主决定何时启动轻应用。原生轻应用执行业务和窗口逻辑。Web 轻应用的静态资源由共享容器加载，每次会话复用同一套容器程序。

| 改动内容 | 起点 |
| --- | --- |
| 首页、发现、统计、我的 | [宿主](../src/host.cpp)、[首页](../src/host_ui.inc)、[顶部导航和市场页面](../src/host_market_views.inc)、[统计](../src/host_statistics.inc) |
| 欢迎页、市场状态与下载队列 | [目录清单](../resources/catalog.json)、[目录状态](../src/host_market_state.inc)、[操作与提交](../src/host_market.inc) |
| 首次初始化、目录检查与注册 | [启动流程](../src/host_bootstrap.cpp)、[数据根](../src/data_root.cpp)、[首次初始化事务](../src/formal_root.cpp) |
| 官方目录验签、下载和安装 | [市场](../src/market.cpp)、[清单解析](../src/plugin_manifest.cpp)、[归档准备](../src/plugin_package.cpp)、[安装事务](../src/plugin_install.cpp) |
| 动作和原生会话 | [会话](../src/plugin_session.cpp)、[控制通道](../src/plugin_channel.cpp)、[原生端点](../src/native_endpoint.cpp) |
| Web 生命周期及能力 | [共享容器](../src/web_container.cpp)、[存储与桥接服务](../src/web_services.cpp)、[网络请求](../src/web_request.cpp)、[文件导出](../src/web_export.cpp) |
| UI 复用与 DPI | [共享控件和提醒](../src/ui.cpp)、[原生滚动条](../src/scrollbar.cpp) |
| 编译、清单和打包 | [CMake 目标](../CMakeLists.txt)、[轻应用构建](../scripts/build-bundled.ps1)、[录屏包生成](../scripts/build-recording-bundle.ps1)、[离线资料](../scripts/build-catalog.ps1)、[签名和分发文件](../scripts/build-market.ps1) |

## 生命周期

1. 首次运行只建立用户数据目录并记录欢迎页状态。已有资料按原路径读取，保留已安装、已停用和已卸载状态，不补装或替换轻应用。
2. 宿主读取内嵌的签名目录和已验证的本地缓存。后台刷新目录只更新可浏览的版本信息。打开详情时才读取对应预览。下载任务独立于当前页面，切换页面时可以继续。
3. 用户选择安装或更新后，宿主校验版本、平台、包大小和摘要，解包并核对应用身份。更新运行中的应用时先协商关闭，取消时保留原版本。安装事务只替换 `plugins/<id>/current`，业务数据保存在 `business/<id>`。批量操作逐项提交，成功项可立即使用。
4. 首页、快捷键和后台功能各自触发声明过的动作。Web 容器加载本地资源并提供受限桥接，按需创建每个轻应用的 WebView2 配置目录。原生进程使用同一套宿主会话机制。
5. 停用会停止对应的后台进程并释放快捷键。卸载移除运行文件，保留设置和个人数据。升级宿主与更新轻应用分别进行，官方应用的版本由签名目录决定。

包格式与动作声明见[轻应用开发](light-app-development.md)，发布和验签规则见[市场分发](market-distribution.md)，数据布局和网络范围见[数据与隐私](data-and-privacy.md)。
